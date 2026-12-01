#include "pico_camera_native.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <vector>

namespace {

bool file_exists(const std::string& p) {
    std::ifstream f(p);
    return f.good();
}

std::string strip_comment(const std::string& line) {
    size_t pos = line.find('#');
    return pos == std::string::npos ? line : line.substr(0, pos);
}

// Parse numbers inside '[' ... ']' starting from line_idx across potentially multiple lines.
bool parse_bracket_doubles(const std::vector<std::string>& lines,
                           size_t start_line,
                           std::vector<double>& out) {
    out.clear();
    std::string acc;
    bool found_open = false;
    for (size_t i = start_line; i < lines.size(); ++i) {
        std::string s = strip_comment(lines[i]);
        if (!found_open) {
            size_t ob = s.find('[');
            if (ob == std::string::npos) continue;
            found_open = true;
            s = s.substr(ob + 1);
        }
        size_t cb = s.find(']');
        if (cb != std::string::npos) {
            acc += ' ';
            acc += s.substr(0, cb);
            break;
        }
        acc += ' ';
        acc += s;
    }
    if (!found_open) return false;
    for (char& ch : acc) {
        if (ch == ',') ch = ' ';
    }
    std::istringstream iss(acc);
    double v = 0.0;
    while (iss >> v) {
        out.push_back(v);
    }
    return !out.empty();
}

bool load_sensor_yaml(const std::string& yaml_path, int cam_id, PicoCameraCalib& out, std::string* err) {
    std::ifstream ifs(yaml_path);
    if (!ifs.is_open()) {
        if (err) *err = "Cannot open sensor.yaml: " + yaml_path;
        return false;
    }
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(ifs, line)) {
        lines.push_back(line);
    }

    bool got_tbs = false, got_res = false, got_intr = false, got_dist = false;
    bool in_tbs = false;
    std::vector<double> vals;

    for (size_t i = 0; i < lines.size(); ++i) {
        std::string s = strip_comment(lines[i]);
        if (s.find("T_BS:") != std::string::npos) {
            in_tbs = true;
            continue;
        }
        if (in_tbs && s.find("data:") != std::string::npos) {
            if (parse_bracket_doubles(lines, i, vals) && vals.size() == 16) {
                for (int k = 0; k < 16; ++k) out.T_BS.m[k] = vals[k];
                got_tbs = true;
            }
            in_tbs = false;
            continue;
        }
        if (s.find("resolution:") != std::string::npos) {
            if (parse_bracket_doubles(lines, i, vals) && vals.size() >= 2) {
                out.width = static_cast<int>(std::llround(vals[0]));
                out.height = static_cast<int>(std::llround(vals[1]));
                got_res = true;
            }
        } else if (s.find("intrinsics:") != std::string::npos) {
            if (parse_bracket_doubles(lines, i, vals) && vals.size() >= 5) {
                out.xi = vals[0];
                out.fu = vals[1];
                out.fv = vals[2];
                out.pu = vals[3];
                out.pv = vals[4];
                got_intr = true;
            }
        } else if (s.find("distortion_coefficients:") != std::string::npos) {
            if (parse_bracket_doubles(lines, i, vals) && vals.size() >= 4) {
                out.k1 = vals[0];
                out.k2 = vals[1];
                out.p1 = vals[2];
                out.p2 = vals[3];
                got_dist = true;
            }
        }
    }

    out.cam_id = cam_id;
    if (!got_tbs || !got_res || !got_intr || !got_dist) {
        if (err) {
            *err = "Incomplete Kalibr fields in " + yaml_path +
                   " (T_BS=" + std::to_string(got_tbs) +
                   " res=" + std::to_string(got_res) +
                   " intr=" + std::to_string(got_intr) +
                   " dist=" + std::to_string(got_dist) + ")";
        }
        return false;
    }
    if (out.width != static_cast<int>(pvr::kCameraWidth) ||
        out.height != static_cast<int>(pvr::kCameraHeight)) {
        if (err) {
            *err = "Unsupported camera resolution " + std::to_string(out.width) + "x" +
                   std::to_string(out.height) + " in " + yaml_path +
                   " (expected " + std::to_string(pvr::kCameraWidth) + "x" +
                   std::to_string(pvr::kCameraHeight) + ")";
        }
        return false;
    }
    bool all_finite = std::isfinite(out.xi) && std::isfinite(out.fu) && std::isfinite(out.fv) &&
                      std::isfinite(out.pu) && std::isfinite(out.pv) &&
                      std::isfinite(out.k1) && std::isfinite(out.k2) &&
                      std::isfinite(out.p1) && std::isfinite(out.p2) &&
                      out.fu > 1e-6 && out.fv > 1e-6;
    for (int k = 0; k < 16 && all_finite; ++k) {
        if (!std::isfinite(out.T_BS.m[k])) all_finite = false;
    }
    if (!all_finite) {
        if (err) *err = "Non-finite or degenerate calibration parameters in " + yaml_path;
        return false;
    }
    return true;
}

} // namespace

bool PicoCameraCalib::project_cam(const qmath::Vec3d& p_cam, double& u, double& v) const {
    const double d = std::sqrt(p_cam.x * p_cam.x + p_cam.y * p_cam.y + p_cam.z * p_cam.z);
    const double denom = p_cam.z + xi * d;
    if (d <= 1e-9 || denom <= 1e-9) return false;
    if (xi > 1.0 && p_cam.z <= (-d / xi + 1e-6)) return false;

    const double inv_denom = 1.0 / denom;
    const double mx = p_cam.x * inv_denom;
    const double my = p_cam.y * inv_denom;
    const double r2 = mx * mx + my * my;
    const double rad = 1.0 + k1 * r2 + k2 * (r2 * r2);
    const double mx_d = mx * rad + 2.0 * p1 * mx * my + p2 * (r2 + 2.0 * mx * mx);
    const double my_d = my * rad + p1 * (r2 + 2.0 * my * my) + 2.0 * p2 * mx * my;

    u = fu * mx_d + pu;
    v = fv * my_d + pv;
    return true;
}

bool PicoCameraCalib::unproject_cam(double u, double v, qmath::Vec3d& ray_out) const {
    const double mx_d = (u - pu) / fu;
    const double my_d = (v - pv) / fv;

    // 2x2 Newton-Raphson inversion of radial-tangential distortion (matches pico_camera.py).
    double mx = mx_d;
    double my = my_d;
    for (int it = 0; it < 12; ++it) {
        const double r2 = mx * mx + my * my;
        const double rad = 1.0 + k1 * r2 + k2 * r2 * r2;
        const double drad = k1 + 2.0 * k2 * r2;

        const double fx = mx * rad + 2.0 * p1 * mx * my + p2 * (r2 + 2.0 * mx * mx) - mx_d;
        const double fy = my * rad + p1 * (r2 + 2.0 * my * my) + 2.0 * p2 * mx * my - my_d;
        if (std::fabs(fx) < 1e-11 && std::fabs(fy) < 1e-11) break;

        const double j00 = rad + 2.0 * mx * mx * drad + 2.0 * p1 * my + 6.0 * p2 * mx;
        const double j01 = 2.0 * mx * my * drad + 2.0 * p1 * mx + 2.0 * p2 * my;
        const double j11 = rad + 2.0 * my * my * drad + 6.0 * p1 * my + 2.0 * p2 * mx;

        const double det = j00 * j11 - j01 * j01;
        if (std::fabs(det) < 1e-15) break;
        const double inv_det = 1.0 / det;
        const double dx = std::clamp((j11 * fx - j01 * fy) * inv_det, -1.0, 1.0);
        const double dy = std::clamp((-j01 * fx + j00 * fy) * inv_det, -1.0, 1.0);
        mx -= dx;
        my -= dy;
        if (!std::isfinite(mx) || !std::isfinite(my)) return false;
    }

    // P2-1: Verify Newton-Raphson convergence residual on exit to reject diverged off-sensor rays.
    {
        const double r2_chk = mx * mx + my * my;
        const double rad_chk = 1.0 + k1 * r2_chk + k2 * r2_chk * r2_chk;
        const double fx_chk = mx * rad_chk + 2.0 * p1 * mx * my + p2 * (r2_chk + 2.0 * mx * mx) - mx_d;
        const double fy_chk = my * rad_chk + p1 * (r2_chk + 2.0 * my * my) + 2.0 * p2 * mx * my - my_d;
        if (!std::isfinite(fx_chk) || !std::isfinite(fy_chk) || std::hypot(fx_chk, fy_chk) >= 1e-4) {
            return false;
        }
    }

    const double r2 = mx * mx + my * my;
    const double disc = 1.0 + (1.0 - xi * xi) * r2;
    if (disc < 0.0) return false;

    const double factor = (xi + std::sqrt(disc)) / (r2 + 1.0);
    qmath::Vec3d ray{factor * mx, factor * my, factor - xi};
    const double n = qmath::norm(ray);
    if (n < 1e-12 || !std::isfinite(n)) return false;
    ray_out = ray / n;
    return true;
}

bool PicoCameraRigNative::load(const std::string& calib_dir_override,
                               const std::string& config_head_override,
                               std::string* err) {
    // 1. Load IMU-to-head offset from config_head.txt (fallback default kDefaultImuToHead).
    p_head_in_B = qmath::Vec3d{kDefaultImuToHead[0], kDefaultImuToHead[1], kDefaultImuToHead[2]};
    const std::string cfg_head_path =
        config_head_override.empty() ? "/system/etc/pvr/config/config_head.txt" : config_head_override;
    if (FILE* fp = std::fopen(cfg_head_path.c_str(), "r")) {
        char buf[256];
        if (std::fgets(buf, sizeof(buf), fp)) {
            double vy = 0.0, vx = 0.0, vz = 0.0;
            if (std::sscanf(buf, "%lf %lf %lf", &vy, &vx, &vz) == 3) {
                vy = -vy;
                p_head_in_B = qmath::Vec3d{vx, vy, vz};
            }
        }
        std::fclose(fp);
    }

    // 2. Resolve calibration directory: validate ALL 4 cameras into a staging rig before accepting.
    // Prevents a partial onlineCalibrationNew directory from blocking the complete factory calibration.
    std::vector<std::string> candidates;
    if (!calib_dir_override.empty()) {
        candidates.push_back(calib_dir_override);
    } else {
        candidates.push_back("/data/misc/user/0/onlineCalibrationNew");
        candidates.push_back("/mnt/vendor/persist/pvr/mav0");
    }

    // R_{H<-B}: maps Body (+X=Up, +Y=Left, +Z=Back) -> Head/OpenXR (+X=Right, +Y=Up, +Z=Back):
    //   p_H = (-y_B, x_B, z_B)
    // Kept ONLY for computing Head center pose T_World_H = [R_HB, 0; 0, 1] * T_slam * inv_ortho(T_HB)
    // (shoulder ray / PointerPose / system gesture gaze) and world-frame basis W_B -> W_XR.
    qmath::Mat3d R_HB{};
    R_HB(0, 0) = 0.0; R_HB(0, 1) = -1.0; R_HB(0, 2) = 0.0;
    R_HB(1, 0) = 1.0; R_HB(1, 1) =  0.0; R_HB(1, 2) = 0.0;
    R_HB(2, 0) = 0.0; R_HB(2, 1) =  0.0; R_HB(2, 2) = 1.0;

    qmath::Vec3d t_HB = -qmath::mul_vec(R_HB, p_head_in_B);
    T_HB = qmath::Mat4d::from_rt(R_HB, t_HB);

    std::string last_err;
    for (const auto& dir : candidates) {
        if (!file_exists(dir + "/cam0/sensor.yaml")) {
            continue;
        }
        std::array<PicoCameraCalib, 4> staged_cams{};
        bool ok_all = true;
        std::string cand_err;
        for (int i = 0; i < 4; ++i) {
            std::string yp = dir + "/cam" + std::to_string(i) + "/sensor.yaml";
            if (!load_sensor_yaml(yp, i, staged_cams[i], &cand_err)) {
                ok_all = false;
                break;
            }
        }
        if (ok_all) {
            cams = staged_cams;
            loaded_calib_dir = dir;
            for (int i = 0; i < 4; ++i) {
                const qmath::Mat3d R_HC = qmath::mul(R_HB, cams[i].T_BS.rot());
                // R_{Cam <- H} = R_HC^T; columns of R_HC^T are rows of R_HC.
                // Head-Down = (0, -1, 0)_H -> -row1(R_HC); Head-Right = (1, 0, 0)_H -> +row0(R_HC).
                head_down_in_cam[i] = qmath::normalized(
                    qmath::Vec3d{-R_HC(1, 0), -R_HC(1, 1), -R_HC(1, 2)}, {0.0, 1.0, 0.0});
                head_right_in_cam[i] = qmath::normalized(
                    qmath::Vec3d{R_HC(0, 0), R_HC(0, 1), R_HC(0, 2)}, {1.0, 0.0, 0.0});
            }
            return true;
        }
        last_err = cand_err;
    }

    if (err) {
        *err = last_err.empty()
                   ? "Could not locate valid 4-camera Kalibr calibration"
                   : ("Calibration validation failed: " + last_err);
    }
    return false;
}

bool PicoCameraRigNative::is_valid_algo_pose(const algo_result_t& pose) {
    if (!std::isfinite(pose.x) || !std::isfinite(pose.y) || !std::isfinite(pose.z) ||
        !std::isfinite(pose.rw) || !std::isfinite(pose.rx) ||
        !std::isfinite(pose.ry) || !std::isfinite(pose.rz)) {
        return false;
    }
    const double qn2 = pose.rw * pose.rw + pose.rx * pose.rx + pose.ry * pose.ry + pose.rz * pose.rz;
    if (!std::isfinite(qn2) || qn2 < 1e-12) {
        return false;
    }
    if (pose.type == 0) {
        if (!std::isfinite(pose.head_offset_0) ||
            !std::isfinite(pose.head_offset_1) ||
            !std::isfinite(pose.head_offset_2)) {
            return false;
        }
    }
    return true;
}

bool PicoCameraRigNative::try_interpolate_body_pose(const algo_result_t& prev_pose,
                                                    const algo_result_t& next_pose,
                                                    int64_t qtime_ns,
                                                    qmath::Mat4d& out) const {
    const bool prev_ok = is_valid_algo_pose(prev_pose);
    const bool next_ok = is_valid_algo_pose(next_pose);
    if (!prev_ok && !next_ok) {
        return false;
    }
    const algo_result_t& a = prev_ok ? prev_pose : next_pose;
    const algo_result_t& b = next_ok ? next_pose : prev_pose;

    qmath::Vec3d p0{a.x, a.y, a.z};
    qmath::Vec3d p1{b.x, b.y, b.z};
    // algo_result_t quaternion is W-first (rw, rx, ry, rz); convert to XYZW.
    qmath::Quatd q0 = qmath::Quatd{a.rx, a.ry, a.rz, a.rw}.normalized();
    qmath::Quatd q1 = qmath::Quatd{b.rx, b.ry, b.rz, b.rw}.normalized();

    // 3DoF / uncompensated IMU-to-head + neck offset handling (pico_abi_spec.md §4.3, 0x1e862c).
    if (a.type == 0) {
        const qmath::Vec3d neck{0.075, 0.0, -0.0805};
        const qmath::Vec3d delta = neck - p_head_in_B;
        const qmath::Vec3d neck_x{neck.x, 0.0, 0.0};
        const qmath::Vec3d ho0{-a.head_offset_1, a.head_offset_0, -a.head_offset_2};
        p0 = p0 + qmath::rotate(q0, delta) - neck_x - ho0;
    }
    if (b.type == 0) {
        const qmath::Vec3d neck{0.075, 0.0, -0.0805};
        const qmath::Vec3d delta = neck - p_head_in_B;
        const qmath::Vec3d neck_x{neck.x, 0.0, 0.0};
        const qmath::Vec3d ho1{-b.head_offset_1, b.head_offset_0, -b.head_offset_2};
        p1 = p1 + qmath::rotate(q1, delta) - neck_x - ho1;
    }

    double t = static_cast<double>(qtime_ns) * 1e-9;
    const double t0 = static_cast<double>(a.timestamp) * 1e-9;
    const double t1 = static_cast<double>(b.timestamp) * 1e-9;
    if (t < 0.1) t = t0;

    // P1-8: Symmetric [0, 1] clamping for BOTH translation and SLERP to prevent pose shear.
    double alpha = 0.0;
    const double dt = t1 - t0;
    if (std::fabs(dt) > 1e-9) {
        alpha = std::clamp((t - t0) / dt, 0.0, 1.0);
    }

    const qmath::Vec3d p_interp = p0 + (p1 - p0) * alpha;
    const qmath::Quatd q_interp = qmath::slerp(q0, q1, alpha);
    out = qmath::Mat4d::from_rt(qmath::quat_to_mat3(q_interp), p_interp);
    for (int k = 0; k < 16; ++k) {
        if (!std::isfinite(out.m[k])) return false;
    }
    return true;
}

qmath::Mat4d PicoCameraRigNative::interpolate_body_pose(const algo_result_t& prev_pose,
                                                        const algo_result_t& next_pose,
                                                        int64_t qtime_ns) const {
    qmath::Mat4d out = qmath::Mat4d::identity();
    try_interpolate_body_pose(prev_pose, next_pose, qtime_ns, out);
    return out;
}

qmath::Mat4d PicoCameraRigNative::compute_head_pose(const qmath::Mat4d& T_World_B) const {
    // algo_result_t T_World_B is in Body-World W_B (+X=Up, +Y=Left, +Z=Back).
    // HandState_alg outputs in OpenXR World W_XR = R_z(+90 deg) * W_B (+X=Right, +Y=Up, +Z=Back).
    // Therefore T_{W_XR <- H} = [R_HB, 0; 0, 1] * T_{W_B <- B} * inv_ortho(T_HB).
    const qmath::Mat4d R_Wxr_Wb = qmath::Mat4d::from_rt(T_HB.rot(), qmath::Vec3d{0.0, 0.0, 0.0});
    return qmath::mul(qmath::mul(R_Wxr_Wb, T_World_B), qmath::inv_ortho(T_HB));
}

qmath::Mat4d PicoCameraRigNative::compute_wxr_body_pose(const qmath::Mat4d& T_World_B) const {
    const qmath::Mat4d R_Wxr_Wb = qmath::Mat4d::from_rt(T_HB.rot(), qmath::Vec3d{0.0, 0.0, 0.0});
    return qmath::mul(R_Wxr_Wb, T_World_B);
}

void PicoCameraRigNative::compute_world_to_cam_extrinsics(const qmath::Mat4d& T_World_B,
                                                          std::array<qmath::Mat4f, 4>& E_out) const {
    // Live-verified against stock libHandTracking.so on PICO 4 Pro:
    //   algo_result_t is T_{W_B <- B} (Body-World +X=Up, +Y=Left, +Z=Back),
    //   sensor.yaml T_BS is T_{B <- Cam},
    //   HandState_alg world space is OpenXR W_XR = R_z(+90 deg) * W_B (+X=Right, +Y=Up, +Z=Back).
    // Therefore T_{W_XR <- Cam_i} = [R_HB, 0; 0, 1] * T_{W_B <- B} * T_BS[i].
    const qmath::Mat4d R_Wxr_Wb = qmath::Mat4d::from_rt(T_HB.rot(), qmath::Vec3d{0.0, 0.0, 0.0});
    const qmath::Mat4d T_Wxr_B = qmath::mul(R_Wxr_Wb, T_World_B);
    for (int i = 0; i < 4; ++i) {
        qmath::Mat4d T_World_Cam = qmath::mul(T_Wxr_B, cams[i].T_BS);
        E_out[i] = qmath::inv_ortho(T_World_Cam).to_f();
    }
}

VirtualCropResult PicoCameraRigNative::crop_virtual_pinhole_96(int cam_idx,
                                                               const uint8_t* img_gray8,
                                                               float cx,
                                                               float cy,
                                                               float radius_px,
                                                               const qmath::Mat4f& E_cam,
                                                               bool flip_x,
                                                               bool align_upright) const {
    VirtualCropResult res;
    if (cam_idx < 0 || cam_idx >= 4 || !img_gray8 || radius_px <= 1.0f) {
        return res;
    }
    const PicoCameraCalib& cam = cams[cam_idx];

    // 1. Optical axis alignment: either raw shortest-arc (exact Quest 2 sensor frame)
    //    or Head-Down-aligned upright virtual pinhole (removes PICO 4 Pro +-90/180 deg sensor roll
    //    while preserving 100% exact 3D extrinsics E_virt = [R_o2v, 0; 0, 1] * E_cam).
    qmath::Vec3d center_ray;
    if (!cam.unproject_cam(static_cast<double>(cx), static_cast<double>(cy), center_ray) ||
        center_ray.z <= 1e-6) {
        return res;
    }
    qmath::Mat3d R_o2v;
    if (align_upright) {
        const qmath::Vec3d z_v = center_ray; // unit optical ray to hand
        qmath::Vec3d x_v = qmath::cross(head_down_in_cam[cam_idx], z_v);
        if (qmath::norm(x_v) < 0.05) {
            // Near straight-down/up singularity: build y_v from Head-Right instead.
            const qmath::Vec3d y_v = qmath::normalized(
                qmath::cross(z_v, head_right_in_cam[cam_idx]), {0.0, 1.0, 0.0});
            x_v = qmath::normalized(qmath::cross(y_v, z_v), {1.0, 0.0, 0.0});
        } else {
            x_v = qmath::normalized(x_v, {1.0, 0.0, 0.0});
        }
        const qmath::Vec3d y_v = qmath::normalized(qmath::cross(z_v, x_v), {0.0, 1.0, 0.0});
        R_o2v(0, 0) = x_v.x; R_o2v(0, 1) = x_v.y; R_o2v(0, 2) = x_v.z;
        R_o2v(1, 0) = y_v.x; R_o2v(1, 1) = y_v.y; R_o2v(1, 2) = y_v.z;
        R_o2v(2, 0) = z_v.x; R_o2v(2, 1) = z_v.y; R_o2v(2, 2) = z_v.z;
    } else {
        const qmath::Quatd q_o2v = qmath::shortest_arc_to_z(center_ray);
        R_o2v = qmath::quat_to_mat3(q_o2v);
    }
    const qmath::Mat3d R_v2o = R_o2v.transpose();

    // 2. 8-point perimeter circle tangent radius at 45 deg increments.
    static constexpr double kCos8[8] = {
        1.0, 0.7071067811865475, 0.0, -0.7071067811865475,
        -1.0, -0.7071067811865475, 0.0, 0.7071067811865475
    };
    static constexpr double kSin8[8] = {
        0.0, 0.7071067811865475, 1.0, 0.7071067811865475,
        0.0, -0.7071067811865475, -1.0, -0.7071067811865475
    };

    int valid_pts = 0;
    double r_tan = 0.0;
    for (int k = 0; k < 8; ++k) {
        const double px = static_cast<double>(cx) + static_cast<double>(radius_px) * kCos8[k];
        const double py = static_cast<double>(cy) + static_cast<double>(radius_px) * kSin8[k];
        qmath::Vec3d ray;
        if (!cam.unproject_cam(px, py, ray)) continue;
        const qmath::Vec3d rv = qmath::mul_vec(R_o2v, ray);
        if (rv.z <= 1e-6) continue;
        const double tx = rv.x / rv.z;
        const double ty = rv.y / rv.z;
        const double d_tan = std::sqrt(tx * tx + ty * ty);
        if (d_tan > r_tan) r_tan = d_tan;
        ++valid_pts;
    }

    if (valid_pts < 3 || r_tan < 0.01 || r_tan > 100.0) {
        return res;
    }

    const double fx_d = 48.0 / r_tan;
    if (fx_d > 1152.0 || !std::isfinite(fx_d)) {
        return res;
    }

    // 3. Bilinear resampling into 96x96 uint8 (with Right-hand horizontal flip u_sample = 95 - u).
    const double inv_fx = 1.0 / fx_d;
    const int W = cam.width;
    const int H = cam.height;
    const double r00 = R_v2o(0, 0), r01 = R_v2o(0, 1), r02 = R_v2o(0, 2);
    const double r10 = R_v2o(1, 0), r11 = R_v2o(1, 1), r12 = R_v2o(1, 2);
    const double r20 = R_v2o(2, 0), r21 = R_v2o(2, 1), r22 = R_v2o(2, 2);

    for (int v = 0; v < 96; ++v) {
        const double vy = (static_cast<double>(v) - 47.5) * inv_fx;
        const double bx = r01 * vy + r02;
        const double by = r11 * vy + r12;
        const double bz = r21 * vy + r22;
        uint8_t* dst_row = res.pixels + v * 96;

        for (int u = 0; u < 96; ++u) {
            const int u_sample = flip_x ? (95 - u) : u;
            const double ux = (static_cast<double>(u_sample) - 47.5) * inv_fx;
            const qmath::Vec3d r_orig{r00 * ux + bx, r10 * ux + by, r20 * ux + bz};

            double u_src = 0.0, v_src = 0.0;
            if (!cam.project_cam(r_orig, u_src, v_src)) {
                dst_row[u] = 0;
                continue;
            }
            // P2-1: Include right/bottom 1 px edge via clamp with x1 = min(x0 + 1, W - 1).
            if (u_src < 0.0 || u_src >= static_cast<double>(W) - 1e-3 ||
                v_src < 0.0 || v_src >= static_cast<double>(H) - 1e-3) {
                dst_row[u] = 0;
                continue;
            }
            const double uc = std::min(u_src, static_cast<double>(W - 1));
            const double vc = std::min(v_src, static_cast<double>(H - 1));
            const int u0 = static_cast<int>(std::floor(uc));
            const int v0 = static_cast<int>(std::floor(vc));
            const int u1 = std::min(u0 + 1, W - 1);
            const int v1 = std::min(v0 + 1, H - 1);
            const float du = static_cast<float>(uc - static_cast<double>(u0));
            const float dv = static_cast<float>(vc - static_cast<double>(v0));
            const uint8_t* row0 = img_gray8 + v0 * W;
            const uint8_t* row1 = img_gray8 + v1 * W;
            const float top = static_cast<float>(row0[u0]) + du * static_cast<float>(static_cast<int>(row0[u1]) - static_cast<int>(row0[u0]));
            const float bot = static_cast<float>(row1[u0]) + du * static_cast<float>(static_cast<int>(row1[u1]) - static_cast<int>(row1[u0]));
            const float val = top + dv * (bot - top);
            const int iv = static_cast<int>(std::lrintf(val));
            dst_row[u] = static_cast<uint8_t>(std::clamp(iv, 0, 255));
        }
    }

    // 4. Effective extrinsics: E_virt = [R_o2v, 0; 0, 1] * E_cam; Right hand -> E_eff = M_x * E_virt.
    qmath::Mat4f T_o2v = qmath::Mat4f::from_rt(R_o2v.to_f(), {0.0f, 0.0f, 0.0f});
    qmath::Mat4f E_eff = qmath::mul(T_o2v, E_cam);
    if (flip_x) {
        // Left-multiply by M_x = diag(-1, 1, 1, 1): negate row 0.
        for (int c = 0; c < 4; ++c) {
            E_eff(0, c) = -E_eff(0, c);
        }
    }

    res.valid = true;
    res.fx = static_cast<float>(fx_d);
    res.E_eff = E_eff;
    return res;
}
