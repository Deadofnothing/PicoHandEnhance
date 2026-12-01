#pragma once

// Native PICO 4 Pro camera rig calibration loader (omni + radtan), head pose interpolation,
// world-to-camera extrinsics, and exact Meta Quest 96x96 virtual pinhole cropper.

#include <array>
#include <cstdint>
#include <string>

#include "math3d.h"
#include "pico_handtracking_abi.h"

struct PicoCameraCalib {
    int    cam_id = 0;
    int    width = 640;
    int    height = 480;
    double xi = 3.57;
    double fu = 1066.0;
    double fv = 1066.0;
    double pu = 320.0;
    double pv = 240.0;
    double k1 = 0.0;
    double k2 = 0.0;
    double p1 = 0.0;
    double p2 = 0.0;

    qmath::Mat4d T_BS = qmath::Mat4d::identity();    // camera optical S -> body/IMU B

    // Project 3D point in camera frame (+X right, +Y down, +Z forward) to pixel (u, v).
    bool project_cam(const qmath::Vec3d& p_cam, double& u, double& v) const;

    // Unproject pixel (u, v) through radtan + Mei omni model to unit ray in camera frame.
    bool unproject_cam(double u, double v, qmath::Vec3d& ray_out) const;
};

struct VirtualCropResult {
    bool         valid = false;
    float        fx = 0.0f;           // virtual pinhole focal length (fx == fy)
    qmath::Mat4f E_eff = qmath::Mat4f::identity(); // effective T_{virt_cam <- world} (M_x applied for Right hand)
    uint8_t      pixels[96 * 96] = {};
};

struct PicoCameraRigNative {
    static constexpr double kDefaultImuToHead[3] = {-0.01874, 0.05057, 0.04309};

    std::array<PicoCameraCalib, 4> cams{};
    qmath::Vec3d p_head_in_B{kDefaultImuToHead[0], kDefaultImuToHead[1], kDefaultImuToHead[2]}; // Body/IMU frame (+X=Up,+Y=Left,+Z=Back)
    qmath::Mat4d T_HB = qmath::Mat4d::identity(); // Body/IMU B -> Head/OpenXR H (used ONLY for head center / gaze / shoulder ray)
    std::array<qmath::Vec3d, 4> head_down_in_cam{};  // Head-Down (0,-1,0)_H expressed in each camera frame
    std::array<qmath::Vec3d, 4> head_right_in_cam{}; // Head-Right (1,0,0)_H expressed in each camera frame
    std::string loaded_calib_dir;

    // Load cam0..cam3/sensor.yaml (priority: override_dir -> /data/misc/user/0/onlineCalibrationNew -> /mnt/vendor/persist/pvr/mav0)
    // and config_head.txt (fallback default kDefaultImuToHead).
    bool load(const std::string& calib_dir_override = "",
              const std::string& config_head_override = "",
              std::string* err = nullptr);

    // Validate that all fields of an algo_result_t sample are finite and its quaternion is non-degenerate.
    static bool is_valid_algo_pose(const algo_result_t& pose);

    // Compute interpolated SLAM Body/IMU pose T_{World <- B} at target qtime_ns from bracketing algo_result_t poses.
    // Handles 3DoF (prev_pose.type == 0) IMU/head/neck offset compensation per pico_abi_spec.md §4.3.
    // Returns false if neither bracketing pose is finite/valid.
    bool try_interpolate_body_pose(const algo_result_t& prev_pose,
                                   const algo_result_t& next_pose,
                                   int64_t qtime_ns,
                                   qmath::Mat4d& out) const;

    qmath::Mat4d interpolate_body_pose(const algo_result_t& prev_pose,
                                       const algo_result_t& next_pose,
                                       int64_t qtime_ns) const;

    // Compute Head/OpenXR center pose T_{World <- H} = [R_HB, 0; 0, 1] * T_{W_B <- B} * inv_ortho(T_HB)
    // for shoulder ray, PointerPose, and system-gesture palm-to-head gaze check.
    qmath::Mat4d compute_head_pose(const qmath::Mat4d& T_World_B) const;

    // Compute Body/IMU pose in OpenXR world W_XR: T_{W_XR <- B} = [R_HB, 0; 0, 1] * T_{W_B <- B}.
    // Used to recover body-local wrist coordinates (Body +X=Up, +Y=Left, +Z=Back) for stock HCI gates.
    qmath::Mat4d compute_wxr_body_pose(const qmath::Mat4d& T_World_B) const;

    // Compute world-to-camera extrinsics E_j = T_{Cam_j <- World} = inv_ortho(T_slam * T_BS) for all 4 cameras.
    void compute_world_to_cam_extrinsics(const qmath::Mat4d& T_World_B,
                                         std::array<qmath::Mat4f, 4>& E_out) const;

    // Exact Quest 2 v2.10.0 virtual pinhole 96x96 cropper (quest_runtime_spec.md §3.2):
    // - Unprojects (cx, cy), aligns optical axis via shortest-arc quaternion
    // - Computes tangent radius from 8 points at 45 deg increments (max norm, >=3 valid, r_tan in [0.01, 100])
    // - fx = fy = 48.0 / r_tan (rejects if fx > 1152.0), cx_virt = cy_virt = 47.5
    // - Bilinearly resamples into 96x96 uint8 with horizontal flip (95 - u) when flip_x == true (Right hand)
    // - Returns E_eff = (flip_x ? M_x : I) * [R_o2v, 0; 0, 1] * E_cam
    VirtualCropResult crop_virtual_pinhole_96(int cam_idx,
                                              const uint8_t* img_gray8,
                                              float cx,
                                              float cy,
                                              float radius_px,
                                              const qmath::Mat4f& E_cam,
                                              bool flip_x,
                                              bool align_upright = false) const;
};
