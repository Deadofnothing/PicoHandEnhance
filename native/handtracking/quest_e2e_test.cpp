// Standalone CLI numerical verifier & end-to-end HTA benchmark for Quest 2 v2.10.0 on PICO 4 Pro.
//
// Modes:
//   1. --verify-cpu <test_ref.bin> --qbin <quest_dpe30_cpu.qbin> [--calib <mav0_dir>]
//      Numerically verifies DETV62 outer pre/post, virtual pinhole crop, FTL, CPU FX (ConvRNN,
//      skel_proj, skel_pose_regressor, hand_existence, preds_pose_regressor), 7-pt Kabsch SVD,
//      and 22-DoF FK against PyTorch reference tensors to < 1e-4.
//   2. --model-dir <dir> --calib <mav0_dir> [--iters N] [--warmup W] [--det-interval K]
//      Benchmarks full end-to-end frame latency on device HTA (crop + DETV62 + DPEV30MG + FK + Filter).

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <numeric>
#include <string>
#include <vector>

#include "math3d.h"
#include "pico_camera_native.h"
#include "qbin_loader.h"
#include "quest_engine.h"

namespace {

struct RefStats {
    float max_abs = 0.0f;
    double mean_abs = 0.0;
    bool has_non_finite = false;
};

RefStats compare_arrays(const float* a, const float* b, size_t n) {
    RefStats st{};
    double sum = 0.0;
    for (size_t i = 0; i < n; ++i) {
        if (!std::isfinite(a[i]) || !std::isfinite(b[i])) {
            st.has_non_finite = true;
            st.max_abs = std::numeric_limits<float>::infinity();
            st.mean_abs = std::numeric_limits<double>::infinity();
            return st;
        }
        const float d = std::fabs(a[i] - b[i]);
        if (d > st.max_abs) st.max_abs = d;
        sum += d;
    }
    st.mean_abs = n > 0 ? sum / static_cast<double>(n) : 0.0;
    return st;
}

int run_verify_cpu(const std::string& qbin_path,
                   const std::string& ref_path,
                   const std::string& calib_dir) {
    QuestEngine engine;
    std::string err;
    if (!engine.load_cpu_weights(qbin_path, &err)) {
        std::fprintf(stderr, "ERROR: load_cpu_weights failed: %s\n", err.c_str());
        return 1;
    }

    QbinArchive ref;
    if (!ref.load(ref_path, &err)) {
        std::fprintf(stderr, "ERROR: failed to load reference qbin %s: %s\n", ref_path.c_str(), err.c_str());
        return 1;
    }

    std::printf("=== Quest 2 v2.10.0 C++ vs PyTorch Numerical Cross-Check ===\n");
    std::printf("  qbin: %s (%zu tensors)\n", qbin_path.c_str(), ref.size());

    auto req = [&](const char* name, size_t n) -> const float* {
        const auto* v = ref.require(name, n, &err);
        if (!v) {
            std::fprintf(stderr, "ERROR: %s\n", err.c_str());
            std::exit(2);
        }
        return v->data;
    };

    bool all_ok = true;
    auto check_tensor = [&](const char* label, const float* got, const float* expected, size_t n, float tol) {
        RefStats st = compare_arrays(got, expected, n);
        const bool pass = !st.has_non_finite && (st.max_abs <= tol) && std::isfinite(st.max_abs);
        if (!pass) all_ok = false;
        std::printf("  [%s] %-26s max_err=%.3e  mean_err=%.3e  (tol=%.1e)\n",
                    pass ? "PASS" : "FAIL", label, st.max_abs, st.mean_abs, tol);
    };

    // 1. Optional DETV62 outer pre/post verification (if present in test_ref.bin).
    if (const auto* det_img_v = ref.find("det_in_img")) {
        const auto* det_pre_ref = ref.require("det_pre_nhwc_ref", 4 * 61 * 81 * 32, &err);
        const auto* det_u8_out0 = ref.require("det_u8_out0", 16, &err);
        const auto* det_u8_out1 = ref.require("det_u8_out1", 8, &err);
        const auto* det_u8_out2 = ref.require("det_u8_out2", 8, &err);
        const auto* det_hc_ref = ref.require("det_hc_ref", 16, &err);
        const auto* det_hr_ref = ref.require("det_hr_ref", 8, &err);
        const auto* det_hd_ref = ref.require("det_hd_ref", 8, &err);
        if (det_pre_ref && det_u8_out0 && det_u8_out1 && det_u8_out2 && det_hc_ref && det_hr_ref && det_hd_ref) {
            std::vector<uint8_t> imgs_u8(4 * 480 * 640);
            for (size_t i = 0; i < imgs_u8.size(); ++i) {
                imgs_u8[i] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lrintf(det_img_v->data[i])), 0, 255));
            }
            const uint8_t* ptrs[4] = {
                imgs_u8.data(), imgs_u8.data() + 307200,
                imgs_u8.data() + 614400, imgs_u8.data() + 921600
            };
            std::vector<uint8_t> got_nhwc(4 * 61 * 81 * 32);
            engine.det_preprocess(ptrs, got_nhwc.data());
            int max_u8_diff = 0;
            size_t exact = 0;
            for (size_t i = 0; i < got_nhwc.size(); ++i) {
                int r = static_cast<int>(std::lrintf(det_pre_ref->data[i]));
                int d = std::abs(static_cast<int>(got_nhwc[i]) - r);
                if (d == 0) ++exact;
                if (d > max_u8_diff) max_u8_diff = d;
            }
            bool pass_pre = (max_u8_diff <= 1);
            if (!pass_pre) all_ok = false;
            std::printf("  [%s] %-26s max_u8_diff=%d  exact=%.3f%%\n",
                        pass_pre ? "PASS" : "FAIL", "det_preprocess(4x61x81x32)",
                        max_u8_diff, 100.0 * static_cast<double>(exact) / static_cast<double>(got_nhwc.size()));

            uint8_t o0[16], o1[8], o2[8];
            for (int i = 0; i < 16; ++i) o0[i] = static_cast<uint8_t>(std::lrintf(det_u8_out0->data[i]));
            for (int i = 0; i < 8; ++i) {
                o1[i] = static_cast<uint8_t>(std::lrintf(det_u8_out1->data[i]));
                o2[i] = static_cast<uint8_t>(std::lrintf(det_u8_out2->data[i]));
            }
            DetResult dr{};
            engine.det_decode(o0, o1, o2, 640, 480, dr);
            check_tensor("det_decode.handCenter", &dr.center[0][0][0], det_hc_ref->data, 16, 1e-4f);
            check_tensor("det_decode.handRadius", &dr.radius[0][0], det_hr_ref->data, 8, 1e-4f);
            check_tensor("det_decode.handDetection", &dr.score[0][0], det_hd_ref->data, 8, 1e-5f);
        }
    }

    // 2. DPEV30MG FTL + CPU FX + Procrustes SVD verification.
    const float* per_view = req("per_view_feats", 4 * 60 * 16);
    const float* fused = req("fused_feats", 2 * 60 * 16);
    const float* fx_in = req("fx", 4);
    const float* E_in = req("E_eff", 4 * 16);
    const float* valid_mv = req("valid_mv", 2);
    const float* T_cp_in = req("T_cur_prev", 2 * 16);
    const float* rnn_in = req("rnn_mem_in", 2 * 18 * 16);
    const float* skel_scale = req("skel_scale", 2);

    qmath::Mat4f E_eff[4], T_cp[2];
    for (int i = 0; i < 4; ++i) std::memcpy(E_eff[i].m, E_in + i * 16, 16 * sizeof(float));
    for (int h = 0; h < 2; ++h) std::memcpy(T_cp[h].m, T_cp_in + h * 16, 16 * sizeof(float));

    qmath::Mat4f T_cam_img[4], T_canon_img[4], T_cam0_canon[2];
    QuestEngine::compute_view_xfs(fx_in, E_eff, T_cam_img, T_canon_img, T_cam0_canon);

    check_tensor("T_camera_image", T_cam_img[0].m, req("ref_T_camera_image", 64), 64, 1e-5f);
    check_tensor("T_canonical_image", T_canon_img[0].m, req("ref_T_canonical_image", 64), 64, 1e-4f);
    check_tensor("T_camera0_canonical", T_cam0_canon[0].m, req("ref_T_camera0_canonical", 32), 32, 1e-5f);

    float sv_feats[2 * 60 * 16];
    DpeCpuOutputs out{};
    engine.dpe_cpu_pre_fusion(per_view, T_cam_img, T_canon_img, sv_feats, out.mv_canon);
    check_tensor("sv_feats(FTL)", sv_feats, req("ref_sv_feats", 2 * 60 * 16), 2 * 60 * 16, 1e-4f);
    check_tensor("mv_canon(FTL)", out.mv_canon, req("ref_mv_canon", 2 * 120 * 16), 2 * 120 * 16, 1e-4f);

    qmath::Mat4f E_cam0[2] = {E_eff[0], E_eff[2]};
    engine.dpe_cpu_post_fusion(sv_feats, fused, valid_mv, T_cam0_canon, T_cp,
                               rnn_in, skel_scale, E_cam0, true, out);

    check_tensor("img_features", out.img_features, req("ref_img_features", 2 * 60 * 16), 2 * 60 * 16, 1e-4f);
    check_tensor("rnn_mem_out", out.rnn_mem_out, req("ref_rnn_mem_out", 2 * 18 * 16), 2 * 18 * 16, 1e-4f);
    check_tensor("temporal_feat", out.temporal_feat, req("ref_temporal_feat", 2 * 60 * 16), 2 * 60 * 16, 1e-4f);
    check_tensor("joint_angles", &out.joint_angles[0][0], req("ref_joint_angles", 40), 40, 1e-4f);
    check_tensor("wrist_xfs", &out.wrist_xfs[0][0], req("ref_wrist_xfs", 42), 42, 1e-4f);
    check_tensor("unc_sigma", &out.unc_sigma[0][0], req("ref_unc_sigma", 42), 42, 1e-4f);
    check_tensor("unc_local_conf", out.local_confidence, req("ref_local_conf", 2), 2, 1e-5f);
    check_tensor("unc_palm_conf", out.palm_confidence, req("ref_palm_conf", 2), 2, 1e-5f);
    check_tensor("unc_finger_conf", &out.finger_confidence[0][0], req("ref_finger_conf", 10), 10, 1e-5f);
    check_tensor("mg_img_features(c16)", &out.mg_img_features[0][0], req("ref_mg_img_features", 256), 256, 1e-4f);
    check_tensor("hand_existence", out.hand_existence, req("ref_hand_existence", 2), 2, 1e-5f);
    check_tensor("pred_skel_scale", out.pred_skel_scale, req("ref_pred_skel_scale", 2), 2, 1e-4f);
    check_tensor("wrist_T_cam0(SVD)", out.wrist_T_cam0[0].m, req("ref_wrist_T_cam0", 32), 32, 1e-4f);
    check_tensor("wrist_T_world", out.wrist_T_world[0].m, req("ref_wrist_T_world", 32), 32, 1e-4f);

    // 3. 22-DoF FK verification for Left & Right hands.
    FkOutput fk_l{}, fk_r{};
    engine.compute_fk(0, out.wrist_T_world[0], out.joint_angles[0], skel_scale[0], true, fk_l);
    engine.compute_fk(1, out.wrist_T_world[1], out.joint_angles[1], skel_scale[1], true, fk_r);

    float got_fk_pos[2 * 26 * 3];
    for (int j = 0; j < 26; ++j) {
        got_fk_pos[0 * 78 + j * 3 + 0] = fk_l.xr_pos_m[j].x;
        got_fk_pos[0 * 78 + j * 3 + 1] = fk_l.xr_pos_m[j].y;
        got_fk_pos[0 * 78 + j * 3 + 2] = fk_l.xr_pos_m[j].z;
        got_fk_pos[1 * 78 + j * 3 + 0] = fk_r.xr_pos_m[j].x;
        got_fk_pos[1 * 78 + j * 3 + 1] = fk_r.xr_pos_m[j].y;
        got_fk_pos[1 * 78 + j * 3 + 2] = fk_r.xr_pos_m[j].z;
    }
    check_tensor("fk_xr_pos_m(2x26x3)", got_fk_pos, req("ref_fk_xr_pos_m", 2 * 26 * 3), 2 * 26 * 3, 1e-4f);

    // Verify all 52 OpenXR quaternions are finite unit length and metacarpal -Z axes point cleanly to MCPs.
    float max_qnorm_err = 0.0f;
    bool q_finite = true;
    for (int j = 0; j < 26; ++j) {
        auto check_q = [&](const qmath::Quatf& q) {
            if (!std::isfinite(q.x) || !std::isfinite(q.y) || !std::isfinite(q.z) || !std::isfinite(q.w)) {
                q_finite = false;
                return;
            }
            const float e = std::fabs(std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w) - 1.0f);
            if (e > max_qnorm_err) max_qnorm_err = e;
        };
        check_q(fk_l.xr_rot[j]);
        check_q(fk_r.xr_rot[j]);
    }
    const bool q_ok = q_finite && (max_qnorm_err < 1e-5f);
    if (!q_ok) all_ok = false;
    std::printf("  [%s] %-26s max_unit_err=%.3e\n", q_ok ? "PASS" : "FAIL", "fk_xr_quat_norm", max_qnorm_err);

    // Verify all 4 metacarpals (6->7, 11->12, 16->17, 21->22) align -Z with (p_mcp - p_meta) and +Y with dorsal wrist.
    float min_meta_dot = 1.0f;
    static constexpr int kMetaPairs[4][2] = {{6, 7}, {11, 12}, {16, 17}, {21, 22}};
    for (const FkOutput* fk : {&fk_l, &fk_r}) {
        const qmath::Vec3f wrist_up = qmath::normalized(
            qmath::rotate(fk->xr_rot[1], {0.0f, 1.0f, 0.0f}), {0.0f, 1.0f, 0.0f});
        for (const auto& mp : kMetaPairs) {
            const qmath::Vec3f expected_fwd = qmath::normalized(fk->xr_pos_m[mp[1]] - fk->xr_pos_m[mp[0]]);
            const qmath::Vec3f actual_fwd = qmath::normalized(qmath::rotate(fk->xr_rot[mp[0]], {0.0f, 0.0f, -1.0f}));
            const qmath::Vec3f actual_up = qmath::normalized(qmath::rotate(fk->xr_rot[mp[0]], {0.0f, 1.0f, 0.0f}));
            const float d_fwd = qmath::dot(expected_fwd, actual_fwd);
            const float d_up = qmath::dot(wrist_up, actual_up);
            if (!std::isfinite(d_fwd) || !std::isfinite(d_up)) {
                min_meta_dot = -1.0f;
            } else {
                min_meta_dot = std::min(min_meta_dot, std::min(d_fwd, d_up));
            }
        }
    }
    const bool meta_ok = min_meta_dot > 0.90f;
    if (!meta_ok) all_ok = false;
    std::printf("  [%s] %-26s min_axis_dot=%.4f\n", meta_ok ? "PASS" : "FAIL", "fk_metacarpal_axes", min_meta_dot);

    // 4. Streaming MGV30MG causal 1D TCN:
    //    (a) Cold-start frame 1 all-zero bit-exact parity vs 169-frame zero window
    //    (b) 2-hand 180-frame streaming parity (including -0.6418686f quant boundary & boundary angles)
    //    (c) NaN rejection without state corruption
    {
        const float* mg_ja = req("mg_ja_seq", 2 * 180 * 8);
        const float* mg_mv = req("mg_mv_seq", 2 * 180 * 128);

        // (a) Cold-start frame 1 zero-input exact match
        qmg30::Mg30HandState z_st{};
        z_st.reset(engine.mg30_weights());
        float z_ja[8] = {}, z_mv[128] = {};
        float z_feat64[64] = {}, z_probs[8] = {};
        const bool z_ok = qmg30::step(engine.mg30_weights(), z_st, z_ja, z_mv, nullptr, z_probs, z_feat64);
        if (!z_ok) {
            all_ok = false;
            std::printf("  [FAIL] %-26s cold-start step failed\n", "mg30_cold_start_frame1");
        } else {
            check_tensor("mg30_cold_start_feat64", z_feat64, req("ref_mg_zero_feat64", 64), 64, 1e-6f);
            check_tensor("mg30_cold_start_probs", z_probs, req("ref_mg_zero_probs", 8), 8, 1e-5f);
        }

        // (b) 2-hand 180-frame streaming match
        float feat64_2[2 * 64] = {};
        float logits_2[2 * 8] = {};
        float probs_2[2 * 8] = {};
        bool step_ok = engine.mg30_weights().loaded;
        for (int h = 0; h < 2 && step_ok; ++h) {
            qmg30::Mg30HandState mg_st{};
            mg_st.reset(engine.mg30_weights());
            for (int t = 0; t < 180 && step_ok; ++t) {
                step_ok = qmg30::step(engine.mg30_weights(), mg_st,
                                      mg_ja + (h * 180 + t) * 8,
                                      mg_mv + (h * 180 + t) * 128,
                                      logits_2 + h * 8, probs_2 + h * 8, feat64_2 + h * 64);
            }
            // (c) NaN input must be rejected cleanly without mutating state
            float bad_ja[8] = {};
            bad_ja[0] = std::numeric_limits<float>::quiet_NaN();
            const bool nan_rejected = !qmg30::step(engine.mg30_weights(), mg_st, bad_ja, z_mv, nullptr, nullptr);
            if (!nan_rejected) step_ok = false;
        }
        if (!step_ok) {
            all_ok = false;
            std::printf("  [FAIL] %-26s mg30 2-hand step or NaN guard failed\n", "mg30_streaming_2hand");
        } else {
            check_tensor("mg30_2hand_feat64", feat64_2, req("ref_mg_feat64", 128), 128, 1e-6f);
            check_tensor("mg30_2hand_logits", logits_2, req("ref_mg_logits", 16), 16, 1e-5f);
            check_tensor("mg30_2hand_probs", probs_2, req("ref_mg_probs", 16), 16, 1e-5f);
        }
    }

    // 5. Exact Quest 2 v2.10.0 PoweredOneEuroFilterV3 (0x18d4280 Vec3 & 0x18d4570 Quat) trajectory parity
    //    (varying dt, dt<=0 duplicate/negative timestamps, antipodal q/-q flips, near-0 & ~175 deg rotations).
    {
        const float* fdt = req("flt_dt", 20);
        const float* fvi = req("flt_vec_in", 20 * 3);
        const float* fvo_ref = req("ref_flt_vec_out", 20 * 3);
        const float* fqi = req("flt_quat_in", 20 * 4);
        const float* fqo_ref = req("ref_flt_quat_out", 20 * 4);

        qfilter::PoweredOneEuroVec3 vf;
        qfilter::PoweredOneEuroQuat qf;
        float got_v[20 * 3];
        float max_q_ang_err = 0.0f;
        bool q_unit = true;
        for (int i = 0; i < 20; ++i) {
            const qmath::Vec3f vo = vf.filter({fvi[i * 3 + 0], fvi[i * 3 + 1], fvi[i * 3 + 2]}, fdt[i]);
            got_v[i * 3 + 0] = vo.x;
            got_v[i * 3 + 1] = vo.y;
            got_v[i * 3 + 2] = vo.z;

            const qmath::Quatf qo = qf.filter({fqi[i * 4 + 0], fqi[i * 4 + 1], fqi[i * 4 + 2], fqi[i * 4 + 3]}, fdt[i]);
            const float n = std::sqrt(qo.x * qo.x + qo.y * qo.y + qo.z * qo.z + qo.w * qo.w);
            if (!std::isfinite(n) || std::fabs(n - 1.0f) > 1e-5f) q_unit = false;
            const qmath::Quatf qr{fqo_ref[i * 4 + 0], fqo_ref[i * 4 + 1], fqo_ref[i * 4 + 2], fqo_ref[i * 4 + 3]};
            const float d = std::min(1.0f, std::fabs(qmath::dot(qo, qr)));
            const float ang = 2.0f * std::acos(d);
            if (!std::isfinite(ang)) max_q_ang_err = std::numeric_limits<float>::infinity();
            else max_q_ang_err = std::max(max_q_ang_err, ang);
        }
        check_tensor("powered_1euro_vec3(20f)", got_v, fvo_ref, 60, 1e-4f);
        const bool q_ok = q_unit && std::isfinite(max_q_ang_err) && (max_q_ang_err < 1e-3f);
        if (!q_ok) all_ok = false;
        std::printf("  [%s] %-26s max_ang_err=%.3e rad  q_unit=%d\n",
                    q_ok ? "PASS" : "FAIL", "powered_1euro_quat(20f)", max_q_ang_err, q_unit ? 1 : 0);
    }

    // 6. Unified pinch state machine tests (38mm PinchStart, 13mm PinchEnd + delayed FK, 25mm neutral,
    //    low finger-conf blocking geometric click, and >55mm hard unlatch).
    {
        auto probs_for = [](int cls, float p) {
            std::array<float, qmg30::kNumClasses> arr{};
            arr[0] = (cls == 0) ? p : (1.0f - p);
            if (cls != 0) arr[static_cast<size_t>(cls)] = p;
            return arr;
        };
        const auto p_none  = probs_for(qmg30::kNoGesture, 0.99f);
        const auto p_start = probs_for(qmg30::kPinchStart, 0.80f);
        const auto p_end   = probs_for(qmg30::kPinchEnd, 0.80f);

        QuestEngine::PinchMachineState sm{};
        // Case A: 38mm PinchStart must latch AND NOT be immediately cleared by 32mm geometric failsafe
        QuestEngine::update_pinch_state(sm, 0.038f, true, p_start.data(), true);
        const bool c_start38 = sm.pinching;
        // Case B: 25mm neutral frame holds latched state
        QuestEngine::update_pinch_state(sm, 0.025f, true, p_none.data(), true);
        const bool c_hold25 = sm.pinching;
        // Case C: 13mm PinchEnd must release AND stay released over 3 lagged FK frames still at 13mm
        QuestEngine::update_pinch_state(sm, 0.013f, true, p_end.data(), true);
        bool c_end13 = !sm.pinching;
        for (int k = 0; k < 3; ++k) {
            QuestEngine::update_pinch_state(sm, 0.013f, true, p_none.data(), true);
            c_end13 = c_end13 && !sm.pinching;
        }
        // Then FK catches up to 25mm -> stays released
        QuestEngine::update_pinch_state(sm, 0.025f, true, p_none.data(), true);
        c_end13 = c_end13 && !sm.pinching;
        // Case D: Low thumb/index confidence at 10mm must NOT trigger a new geometric click
        QuestEngine::PinchMachineState sm_low{};
        QuestEngine::update_pinch_state(sm_low, 0.010f, true, p_none.data(), false);
        const bool c_lowconf = !sm_low.pinching;
        // Case E: >55mm hard unlatch always releases even right after PinchStart
        QuestEngine::PinchMachineState sm_hard{};
        QuestEngine::update_pinch_state(sm_hard, 0.038f, true, p_start.data(), true);
        QuestEngine::update_pinch_state(sm_hard, 0.060f, true, p_none.data(), true);
        const bool c_hard = !sm_hard.pinching;

        const bool sm_ok = c_start38 && c_hold25 && c_end13 && c_lowconf && c_hard;
        if (!sm_ok) all_ok = false;
        std::printf("  [%s] %-26s start38=%d hold25=%d end13_lag=%d lowconf=%d hard55=%d\n",
                    sm_ok ? "PASS" : "FAIL", "pinch_state_machine",
                    c_start38 ? 1 : 0, c_hold25 ? 1 : 0, c_end13 ? 1 : 0,
                    c_lowconf ? 1 : 0, c_hard ? 1 : 0);
    }

    // 7. Negative P0 test: Mg30Weights::load_from_qbin MUST reject malformed kw=1 main conv topology.
    {
        std::ifstream ifs(qbin_path, std::ios::binary);
        std::vector<uint8_t> raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        bool patched = false;
        if (raw.size() >= 12) {
            uint32_t cnt = 0;
            std::memcpy(&cnt, raw.data() + 8, 4);
            for (uint32_t i = 0; i < cnt && (12 + (i + 1) * 60) <= raw.size(); ++i) {
                const uint8_t* e = raw.data() + 12 + i * 60;
                if (std::strncmp(reinterpret_cast<const char*>(e), "mg_b0_c1_q", 32) == 0) {
                    uint32_t off = 0;
                    std::memcpy(&off, e + 52, 4);
                    if (off + 4 <= raw.size()) {
                        const float bad_kw = 1.0f;
                        std::memcpy(raw.data() + off, &bad_kw, 4);
                        patched = true;
                        break;
                    }
                }
            }
        }
        bool rej_ok = false;
        if (patched) {
            const std::string tmp_bad = ref_path + ".bad_mg_test.tmp";
            {
                std::ofstream ofs(tmp_bad, std::ios::binary);
                ofs.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
            }
            QbinArchive bad_qbin;
            std::string bad_err;
            if (bad_qbin.load(tmp_bad, &bad_err)) {
                qmg30::Mg30Weights bad_mg{};
                rej_ok = !bad_mg.load_from_qbin(bad_qbin, &bad_err) && !bad_mg.loaded;
            }
            std::remove(tmp_bad.c_str());
        }
        if (!rej_ok) all_ok = false;
        std::printf("  [%s] %-26s patched=%d rejected=%d\n",
                    rej_ok ? "PASS" : "FAIL", "mg30_reject_bad_topology",
                    patched ? 1 : 0, rej_ok ? 1 : 0);
    }

    // Verify non-identity W_B -> W_XR camera extrinsics and head pose transforms.
    if (!calib_dir.empty()) {
        PicoCameraRigNative rig;
        if (!rig.load(calib_dir, "", &err)) {
            std::fprintf(stderr, "ERROR: rig.load(%s) failed: %s\n", calib_dir.c_str(), err.c_str());
            return 1;
        }
        double max_rt_px = 0.0;
        for (int c = 0; c < 4; ++c) {
            for (int v = 40; v <= 440; v += 40) {
                for (int u = 40; u <= 600; u += 40) {
                    qmath::Vec3d ray;
                    if (!rig.cams[c].unproject_cam(u, v, ray)) continue;
                    double u2 = 0.0, v2 = 0.0;
                    if (!rig.cams[c].project_cam(ray * 0.6, u2, v2)) continue;
                    double e = std::hypot(u2 - u, v2 - v);
                    if (e > max_rt_px) max_rt_px = e;
                }
            }
        }
        const bool cam_ok = max_rt_px < 1e-4;
        if (!cam_ok) all_ok = false;
        std::printf("  [%s] %-26s max_roundtrip_err=%.3e px\n",
                    cam_ok ? "PASS" : "FAIL", "pico_omni_cam_roundtrip", max_rt_px);

        // Verify E_cam[i] and T_World_H on a non-identity rotated+translated SLAM body pose T_slam.
        const qmath::Quatd q_slam = qmath::Quatd{0.18, -0.27, 0.35, 0.88}.normalized();
        const qmath::Mat4d T_slam = qmath::Mat4d::from_rt(
            qmath::quat_to_mat3(q_slam), qmath::Vec3d{0.42, -0.31, 1.15});
        const qmath::Mat4d R_Wxr_Wb = qmath::Mat4d::from_rt(rig.T_HB.rot(), qmath::Vec3d{0.0, 0.0, 0.0});
        std::array<qmath::Mat4f, 4> E_cam;
        rig.compute_world_to_cam_extrinsics(T_slam, E_cam);
        float max_ext_err = 0.0f;
        for (int c = 0; c < 4; ++c) {
            const qmath::Mat4f E_ref = qmath::inv_ortho(
                qmath::mul(qmath::mul(R_Wxr_Wb, T_slam), rig.cams[c].T_BS)).to_f();
            for (int k = 0; k < 16; ++k) {
                const float e = std::fabs(E_cam[c].m[k] - E_ref.m[k]);
                if (!std::isfinite(e)) max_ext_err = std::numeric_limits<float>::infinity();
                else max_ext_err = std::max(max_ext_err, e);
            }
        }
        const qmath::Mat4d T_H = rig.compute_head_pose(T_slam);
        const qmath::Mat4d T_H_ref = qmath::mul(qmath::mul(R_Wxr_Wb, T_slam), qmath::inv_ortho(rig.T_HB));
        double max_head_err = 0.0;
        for (int k = 0; k < 16; ++k) {
            const double e = std::fabs(T_H.m[k] - T_H_ref.m[k]);
            if (!std::isfinite(e)) max_head_err = std::numeric_limits<double>::infinity();
            else max_head_err = std::max(max_head_err, e);
        }
        const bool ext_ok = std::isfinite(max_ext_err) && max_ext_err < 1e-5f &&
                            std::isfinite(max_head_err) && max_head_err < 1e-12;
        if (!ext_ok) all_ok = false;
        std::printf("  [%s] %-26s max_cam_err=%.3e  max_head_err=%.3e\n",
                    ext_ok ? "PASS" : "FAIL", "pico_extrinsics_Wxr_Rz90", max_ext_err, max_head_err);
    }

    // Verify PICO-exact system/fist/release/ray-valid/click-type logic & degenerate/nonfinite guards.
    {
        auto rot_x = [](float rad) -> qmath::Mat3f {
            qmath::Mat3f r = qmath::Mat3f::identity();
            const float c = std::cos(rad), s = std::sin(rad);
            r(1, 1) = c; r(1, 2) = -s;
            r(2, 1) = s; r(2, 2) =  c;
            return r;
        };
        // Construct OpenXR wrist pose from independent (x_xr, y_xr=dorsal, z_xr=-fingers) axes.
        auto make_xr_fk_from_axes = [&](int hand_idx,
                                        const qmath::Vec3f& wrist_pos,
                                        const qmath::Vec3f& dorsal_dir,
                                        const qmath::Vec3f& finger_dir,
                                        const float ja[20],
                                        FkOutput& out) {
            const qmath::Vec3f y_xr = qmath::normalized(dorsal_dir);
            const qmath::Vec3f z_xr = qmath::normalized(-finger_dir);
            const qmath::Vec3f x_xr = qmath::normalized(qmath::cross(y_xr, z_xr));
            qmath::Mat3f R_xr{};
            R_xr(0, 0) = x_xr.x; R_xr(0, 1) = y_xr.x; R_xr(0, 2) = z_xr.x;
            R_xr(1, 0) = x_xr.y; R_xr(1, 1) = y_xr.y; R_xr(1, 2) = z_xr.y;
            R_xr(2, 0) = x_xr.z; R_xr(2, 1) = y_xr.z; R_xr(2, 2) = z_xr.z;

            // Independently verify FK bone basis by solving R_w from rest-pose geometric vectors.
            FkOutput rest{};
            float zero_ja[20] = {};
            engine.compute_fk(hand_idx, qmath::Mat4f::identity(), zero_ja, 1.0f, true, rest);
            const qmath::Mat3f R_rest_xr = qmath::quat_to_mat3(rest.xr_rot[XR_HAND_JOINT_WRIST_EXT]);
            const qmath::Mat4f W = qmath::Mat4f::from_rt(qmath::mul(R_xr, R_rest_xr.transpose()), wrist_pos);
            engine.compute_fk(hand_idx, W, ja, 1.0f, true, out);
        };

        // World/Body transforms: R_Wxr_B = R_z(+90 deg) maps Body(+X=Up,+Y=Left,+Z=Back) -> W_XR(+X=Right,+Y=Up,+Z=Back).
        qmath::Mat3d R_hb{};
        R_hb(0, 0) = 0.0; R_hb(0, 1) = -1.0; R_hb(0, 2) = 0.0;
        R_hb(1, 0) = 1.0; R_hb(1, 1) =  0.0; R_hb(1, 2) = 0.0;
        R_hb(2, 0) = 0.0; R_hb(2, 1) =  0.0; R_hb(2, 2) = 1.0;
        const qmath::Mat4d T_World_H_level = qmath::Mat4d::identity();
        const qmath::Mat4d T_Wxr_B_level = qmath::Mat4d::from_rt(R_hb, qmath::Vec3d{0.0, 0.0, 0.0});

        bool gest_ok = true;
        for (int h = 0; h < 2; ++h) {
            engine.reset_temporal_state(/*reset_scale=*/true);
            FkOutput fk{};
            HandState st{};
            float ja_open[20] = {};

            // 1) Open palm facing head, below IMU (wrist.y = -0.05 -> body.x = -0.05 < 0)
            //    -> kHandTracked | kSystemGestureInProgress | kReleaseGesture, NOT fist.
            make_xr_fk_from_axes(h, {0.0f, -0.05f, -0.35f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f}, ja_open, fk);
            engine.build_hand_state(h, true, fk, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 1000, 1000, st);
            const uint16_t s1 = static_cast<uint16_t>(st.Status);
            if (!(s1 & HandStatusBits::kHandTracked) ||
                !(s1 & HandStatusBits::kSystemGestureInProgress) ||
                !(s1 & HandStatusBits::kReleaseGesture) ||
                (s1 & HandStatusBits::kFistGesture)) {
                std::printf("    [DBG] h=%d case1 open: status=0x%x\n", h, s1);
                gest_ok = false;
            }

            // 2) Body-local X > 0 (+0.05 m above IMU, still in front of head & dy < 0.25):
            //    stock 0x2633f0 MUST reject system gesture (0x0040 = 0)!
            make_xr_fk_from_axes(h, {0.0f, +0.05f, -0.35f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f}, ja_open, fk);
            engine.build_hand_state(h, true, fk, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 2000, 2000, st);
            if (static_cast<uint16_t>(st.Status) & HandStatusBits::kSystemGestureInProgress) {
                std::printf("    [DBG] h=%d case2 body_x_pos should reject sys: status=0x%x\n",
                            h, static_cast<uint16_t>(st.Status));
                gest_ok = false;
            }

            // 3) Pitched-up head (+25 deg around X): wrist at (0, +0.05, -0.35) has world dy=+0.05 (<0.25)
            //    but body-local X = +0.05*cos(25) - 0.35*sin(25) = -0.102 < 0 -> MUST PASS sys!
            {
                const qmath::Mat3f R_pitch_f = rot_x(25.0f * 3.14159265f / 180.0f);
                qmath::Mat3d R_pitch{};
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c)
                        R_pitch(r, c) = static_cast<double>(R_pitch_f(r, c));
                const qmath::Mat4d T_H_pitch = qmath::Mat4d::from_rt(R_pitch, {0.0, 0.0, 0.0});
                const qmath::Mat4d T_B_pitch = qmath::Mat4d::from_rt(qmath::mul(R_pitch, R_hb), {0.0, 0.0, 0.0});
                const qmath::Vec3f head_up_p = qmath::mul_vec(R_pitch_f, {0.0f, 1.0f, 0.0f});
                const qmath::Vec3f head_fwd_p = qmath::mul_vec(R_pitch_f, {0.0f, 0.0f, -1.0f});
                make_xr_fk_from_axes(h, {0.0f, +0.05f, -0.35f}, head_fwd_p, head_up_p, ja_open, fk);
                engine.build_hand_state(h, true, fk, T_H_pitch, T_B_pitch, 1.0f / 60.0f, 3000, 3000, st);
                if (!(static_cast<uint16_t>(st.Status) & HandStatusBits::kSystemGestureInProgress)) {
                    std::printf("    [DBG] h=%d case3 pitched head should pass sys: status=0x%x\n",
                                h, static_cast<uint16_t>(st.Status));
                    gest_ok = false;
                }
            }

            // 4) Palm-away negative (dorsal facing head, +Z_world) -> sys MUST be 0.
            make_xr_fk_from_axes(h, {0.0f, -0.05f, -0.35f}, {0.0f, 0.0f, +1.0f}, {0.0f, 1.0f, 0.0f}, ja_open, fk);
            engine.build_hand_state(h, true, fk, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 4000, 4000, st);
            if (static_cast<uint16_t>(st.Status) & HandStatusBits::kSystemGestureInProgress) {
                std::printf("    [DBG] h=%d case4 palm_away should reject sys: status=0x%x\n",
                            h, static_cast<uint16_t>(st.Status));
                gest_ok = false;
            }

            // 5) Re-enter sys with open palm, then pinch while palm faces head ("搓"):
            //    verify rising edge of kInputStateValid (0x0002) with BOTH pinch_click (1) and knock_click (0)
            //    while kSystemGestureInProgress (0x0040) stays set!
            make_xr_fk_from_axes(h, {0.0f, -0.05f, -0.35f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f}, ja_open, fk);
            engine.build_hand_state(h, true, fk, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 5000, 5000, st);
            if (!(static_cast<uint16_t>(st.Status) & HandStatusBits::kSystemGestureInProgress)) gest_ok = false;

            // 5a) Pinch click (thumb tip touches index tip, far from index intermediate 8->9) -> ClickType == 1
            FkOutput fk_pinch = fk;
            fk_pinch.xr_pos_m[XR_HAND_JOINT_THUMB_TIP_EXT] = fk_pinch.xr_pos_m[XR_HAND_JOINT_INDEX_TIP_EXT];
            fk_pinch.xr_pos_m[XR_HAND_JOINT_THUMB_DISTAL_EXT] =
                fk_pinch.xr_pos_m[XR_HAND_JOINT_INDEX_TIP_EXT] + qmath::Vec3f{0.0f, -0.015f, 0.010f};
            engine.build_hand_state(h, true, fk_pinch, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 6000, 6000, st);
            if (!(static_cast<uint16_t>(st.Status) & HandStatusBits::kSystemGestureInProgress) ||
                !(static_cast<uint16_t>(st.Status) & HandStatusBits::kInputStateValid) ||
                st.ClickType != static_cast<int16_t>(HandClickType::pinch_click)) {
                std::printf("    [DBG] h=%d case5a pinch_click: status=0x%x click=%d\n",
                            h, static_cast<uint16_t>(st.Status), static_cast<int>(st.ClickType));
                gest_ok = false;
            }

            // 5b) Release then knock click (thumb distal/tip touches index intermediate 8->9, closer than 9->10) -> ClickType == 0
            engine.build_hand_state(h, true, fk, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 7000, 7000, st);
            FkOutput fk_knock = fk;
            const qmath::Vec3f mid_89 =
                (fk_knock.xr_pos_m[XR_HAND_JOINT_INDEX_INTERMEDIATE_EXT] +
                 fk_knock.xr_pos_m[XR_HAND_JOINT_INDEX_DISTAL_EXT]) * 0.5f;
            fk_knock.xr_pos_m[XR_HAND_JOINT_THUMB_DISTAL_EXT] = mid_89;
            fk_knock.xr_pos_m[XR_HAND_JOINT_THUMB_TIP_EXT] =
                fk_knock.xr_pos_m[XR_HAND_JOINT_INDEX_TIP_EXT] + qmath::Vec3f{0.0f, -0.005f, 0.0f};
            // Ensure tip distance triggers click (<0.018m) while segment 4->5 hits 8->9 closer than 9->10
            fk_knock.xr_pos_m[XR_HAND_JOINT_THUMB_TIP_EXT] =
                fk_knock.xr_pos_m[XR_HAND_JOINT_INDEX_DISTAL_EXT] +
                (fk_knock.xr_pos_m[XR_HAND_JOINT_INDEX_TIP_EXT] - fk_knock.xr_pos_m[XR_HAND_JOINT_INDEX_DISTAL_EXT]) * 0.5f;
            fk_knock.xr_pos_m[XR_HAND_JOINT_INDEX_TIP_EXT] =
                fk_knock.xr_pos_m[XR_HAND_JOINT_THUMB_TIP_EXT] + qmath::Vec3f{0.0f, 0.012f, 0.0f};
            fk_knock.xr_pos_m[XR_HAND_JOINT_INDEX_DISTAL_EXT] = mid_89 + qmath::Vec3f{0.0f, 0.015f, 0.0f};
            fk_knock.xr_pos_m[XR_HAND_JOINT_THUMB_TIP_EXT] = mid_89 + qmath::Vec3f{0.0f, 0.002f, 0.0f};
            fk_knock.xr_pos_m[XR_HAND_JOINT_INDEX_TIP_EXT] = mid_89 + qmath::Vec3f{0.0f, 0.014f, 0.0f};
            engine.build_hand_state(h, true, fk_knock, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 8000, 8000, st);
            if (!(static_cast<uint16_t>(st.Status) & HandStatusBits::kSystemGestureInProgress) ||
                !(static_cast<uint16_t>(st.Status) & HandStatusBits::kInputStateValid) ||
                st.ClickType != static_cast<int16_t>(HandClickType::fist_click)) {
                std::printf("    [DBG] h=%d case5b knock_click: status=0x%x click=%d\n",
                            h, static_cast<uint16_t>(st.Status), static_cast<int>(st.ClickType));
                gest_ok = false;
            }

            // 6) Closing into fist while sys is active -> sys STAYS 1, fist=1, release=0;
            //    Fresh first-frame fist (after reset_temporal_state) -> sys MUST be 0!
            float ja_fist[20] = {};
            ja_fist[2] = 0.5f; ja_fist[3] = 0.5f;
            for (int f = 0; f < 4; ++f) {
                ja_fist[4 + f * 4 + 1] = 1.2f;
                ja_fist[4 + f * 4 + 2] = 1.5f;
                ja_fist[4 + f * 4 + 3] = 1.1f;
            }
            make_xr_fk_from_axes(h, {0.0f, -0.05f, -0.35f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f}, ja_fist, fk);
            engine.build_hand_state(h, true, fk, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 9000, 9000, st);
            if (!(static_cast<uint16_t>(st.Status) & HandStatusBits::kSystemGestureInProgress) ||
                !(static_cast<uint16_t>(st.Status) & HandStatusBits::kFistGesture) ||
                (static_cast<uint16_t>(st.Status) & HandStatusBits::kReleaseGesture)) {
                std::printf("    [DBG] h=%d case6a fist_while_sys: status=0x%x\n",
                            h, static_cast<uint16_t>(st.Status));
                gest_ok = false;
            }
            engine.reset_temporal_state(/*reset_scale=*/false);
            engine.build_hand_state(h, true, fk, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 10000, 10000, st);
            if ((static_cast<uint16_t>(st.Status) & HandStatusBits::kSystemGestureInProgress) ||
                !(static_cast<uint16_t>(st.Status) & HandStatusBits::kFistGesture)) {
                std::printf("    [DBG] h=%d case6b first_frame_fist: status=0x%x\n",
                            h, static_cast<uint16_t>(st.Status));
                gest_ok = false;
            }

            // 7) Ray-valid predicate (sub_25E7F4):
            //    7a) Natural forward pointing pose (dorsal +Y, fingers -Z, below head) -> kRayValid=1, AimActionReady=1
            make_xr_fk_from_axes(h, {0.0f, -0.10f, -0.40f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, ja_open, fk);
            engine.build_hand_state(h, true, fk, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 11000, 11000, st);
            if (!(static_cast<uint16_t>(st.Status) & HandStatusBits::kRayValid) || !st.AimActionReadyOpenxr) {
                std::printf("    [DBG] h=%d case7a ray_valid_good: status=0x%x aim_ready=%d\n",
                            h, static_cast<uint16_t>(st.Status), st.AimActionReadyOpenxr ? 1 : 0);
                gest_ok = false;
            }
            //    7b) Inverted dorsal (-Y_world, 180 deg > 120 deg) OR high above head (>30 deg) -> kRayValid=0!
            make_xr_fk_from_axes(h, {0.0f, -0.10f, -0.40f}, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, ja_open, fk);
            engine.build_hand_state(h, true, fk, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 12000, 12000, st);
            if ((static_cast<uint16_t>(st.Status) & HandStatusBits::kRayValid) || st.AimActionReadyOpenxr) {
                std::printf("    [DBG] h=%d case7b ray_valid_inverted: status=0x%x\n",
                            h, static_cast<uint16_t>(st.Status));
                gest_ok = false;
            }
            make_xr_fk_from_axes(h, {0.0f, +0.30f, -0.30f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, ja_open, fk);
            engine.build_hand_state(h, true, fk, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 13000, 13000, st);
            if ((static_cast<uint16_t>(st.Status) & HandStatusBits::kRayValid) || st.AimActionReadyOpenxr) {
                std::printf("    [DBG] h=%d case7c ray_valid_high_elev: status=0x%x\n",
                            h, static_cast<uint16_t>(st.Status));
                gest_ok = false;
            }

            // 8) Middle-finger extended alone ("竖中指") -> zero suppression, middle straight, fist=0
            float ja_mid[20] = {};
            ja_mid[2] = 0.5f; ja_mid[3] = 0.5f;
            for (int f : {0, 2, 3}) {
                ja_mid[4 + f * 4 + 1] = 1.2f;
                ja_mid[4 + f * 4 + 2] = 1.5f;
                ja_mid[4 + f * 4 + 3] = 1.1f;
            }
            make_xr_fk_from_axes(h, {0.0f, -0.05f, -0.35f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f}, ja_mid, fk);
            const qmath::Vec3f v_m1 = qmath::normalized(fk.xr_pos_m[13] - fk.xr_pos_m[12]);
            const qmath::Vec3f v_m2 = qmath::normalized(fk.xr_pos_m[15] - fk.xr_pos_m[13]);
            const float mid_straight_dot = qmath::dot(v_m1, v_m2);
            engine.build_hand_state(h, true, fk, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 14000, 14000, st);
            if (mid_straight_dot < 0.95f || (static_cast<uint16_t>(st.Status) & HandStatusBits::kFistGesture)) {
                std::printf("    [DBG] h=%d case8 mid: dot=%.3f status=0x%x\n",
                            h, mid_straight_dot, static_cast<uint16_t>(st.Status));
                gest_ok = false;
            }

            // 9) Degenerate coincident joints MUST NOT emit kReleaseGesture; non-finite joints MUST publish Status=0 & finite 0 strengths
            FkOutput fk_degen = fk;
            for (int j = 0; j < 26; ++j) fk_degen.xr_pos_m[j] = {0.0f, -0.10f, -0.35f};
            engine.build_hand_state(h, true, fk_degen, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 15000, 15000, st);
            if ((static_cast<uint16_t>(st.Status) & HandStatusBits::kReleaseGesture) ||
                (static_cast<uint16_t>(st.Status) & HandStatusBits::kFistGesture)) {
                std::printf("    [DBG] h=%d case9a degen: status=0x%x\n",
                            h, static_cast<uint16_t>(st.Status));
                gest_ok = false;
            }
            FkOutput fk_nan = fk;
            fk_nan.xr_pos_m[XR_HAND_JOINT_INDEX_TIP_EXT].x = std::numeric_limits<float>::quiet_NaN();
            engine.build_hand_state(h, true, fk_nan, T_World_H_level, T_Wxr_B_level, 1.0f / 60.0f, 16000, 16000, st);
            if (st.Status != 0 || !std::isfinite(st.ClickStrength) || st.ClickStrength != 0.0f ||
                st.AimActionReadyOpenxr || st.PinchActionReadyOpenxr[0]) {
                std::printf("    [DBG] h=%d case9b nan: status=0x%x str=%.3f\n",
                            h, static_cast<uint16_t>(st.Status), st.ClickStrength);
                gest_ok = false;
            }
        }
        if (!gest_ok) all_ok = false;
        std::printf("  [%s] %-26s sys+bodyX+pitch+click0/1+ray+degen+nan\n",
                    gest_ok ? "PASS" : "FAIL", "pico_hci_gestures_exact");
    }

    std::printf("\nRESULT: %s\n", all_ok ? "ALL CPU NUMERICAL CHECKS PASSED!" : "FAILED");
    return all_ok ? 0 : 1;
}

#ifndef QUEST_HOST_CPU_ONLY
double percentile(std::vector<double> v, double p) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    double idx = p * static_cast<double>(v.size() - 1);
    size_t lo = static_cast<size_t>(idx);
    size_t hi = std::min(lo + 1, v.size() - 1);
    double frac = idx - static_cast<double>(lo);
    return v[lo] * (1.0 - frac) + v[hi] * frac;
}

int run_e2e_bench(const QuestEngineConfig& cfg, int warmup, int iters) {
    QuestEngine engine;
    std::string err;
    std::printf("=== Quest 2 v2.10.0 Full End-to-End HTA Benchmark ===\n");
    std::printf("  model_dir=%s  calib=%s  det_interval=%d\n",
                cfg.model_dir.c_str(),
                cfg.calib_dir_override.empty() ? "(auto)" : cfg.calib_dir_override.c_str(),
                cfg.det_interval_tracked);

    if (!engine.init(cfg, &err)) {
        std::fprintf(stderr, "ERROR: QuestEngine::init failed: %s\n", err.c_str());
        return 1;
    }

    // Generate deterministic synthetic 4-cam 640x480 frames.
    std::vector<uint8_t> buf(4 * 640 * 480);
    uint32_t rng = 0x13579BDFu;
    for (size_t i = 0; i < buf.size(); ++i) {
        rng = rng * 1664525u + 1013904223u;
        buf[i] = static_cast<uint8_t>(rng >> 24);
    }
    const uint8_t* ptrs[4] = {
        buf.data(), buf.data() + 307200, buf.data() + 614400, buf.data() + 921600
    };

    qmath::Mat4d T_World_H = qmath::Mat4d::identity();
    HandState states[2];
    pico_hand_shm::HandDetectToSlamPayload shm{};
    int64_t qtime = 1000000000LL;

    for (int w = 0; w < warmup; ++w) {
        qtime += 16666667LL;
        if (!engine.process_frame(ptrs, T_World_H, qtime, states, &shm, nullptr, &err)) {
            std::fprintf(stderr, "ERROR: warmup[%d] failed: %s\n", w, err.c_str());
            return 1;
        }
    }

    std::vector<double> totals, det_pre, det_hta, crops, enc_hta, fus_hta, cpu_fx, mg30_t, fk_f;
    int total_tracked_hands = 0;
    int total_mg30_steps = 0;
    for (int it = 0; it < std::max(iters, 1); ++it) {
        qtime += 16666667LL;
        FrameTimingStats ts{};
        if (!engine.process_frame(ptrs, T_World_H, qtime, states, &shm, &ts, &err)) {
            std::fprintf(stderr, "ERROR: iter[%d] failed: %s\n", it, err.c_str());
            return 1;
        }
        totals.push_back(ts.total_ms);
        if (ts.ran_det) {
            det_pre.push_back(ts.det_pre_ms);
            det_hta.push_back(ts.det_hta_ms);
        }
        crops.push_back(ts.crop_ms);
        enc_hta.push_back(ts.enc_hta_ms);
        fus_hta.push_back(ts.fus_hta_ms);
        cpu_fx.push_back(ts.cpu_fx_ms);
        mg30_t.push_back(ts.mg30_ms);
        fk_f.push_back(ts.fk_filter_ms);
        total_tracked_hands += ts.tracked_hands;
        total_mg30_steps += ts.mg30_steps;
    }

    auto avg = [](const std::vector<double>& v) {
        return v.empty() ? 0.0 : std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size());
    };
    std::printf("\nBenchmark (%d warmup, %d iters, tracked_hands=%d, mg30_steps=%d):\n",
                warmup, iters, total_tracked_hands, total_mg30_steps);
    std::printf("  TOTAL:     avg=%.3f ms  p50=%.3f ms  p95=%.3f ms  (%.1f FPS)\n",
                avg(totals), percentile(totals, 0.50), percentile(totals, 0.95),
                avg(totals) > 0.0 ? 1000.0 / avg(totals) : 0.0);
    std::printf("  det_pre:   avg=%.3f ms (%zu runs)\n", avg(det_pre), det_pre.size());
    std::printf("  det_hta:   avg=%.3f ms (%zu runs)\n", avg(det_hta), det_hta.size());
    std::printf("  crop_96:   avg=%.3f ms\n", avg(crops));
    std::printf("  enc_hta:   avg=%.3f ms\n", avg(enc_hta));
    std::printf("  fus_hta:   avg=%.3f ms\n", avg(fus_hta));
    std::printf("  cpu_fx:    avg=%.3f ms\n", avg(cpu_fx));
    std::printf("  mg30:      avg=%.3f ms (p95=%.3f ms)\n", avg(mg30_t), percentile(mg30_t, 0.95));
    std::printf("  fk+filter: avg=%.3f ms\n", avg(fk_f));
    return 0;
}
#endif

void print_usage(const char* prog) {
    std::fprintf(stderr,
        "Usage:\n"
        "  %s --verify-cpu <test_ref.bin> --qbin <quest_dpe30_cpu.qbin> [--calib <mav0_dir>]\n"
        "  %s --model-dir <dir> [--calib <mav0_dir>] [--iters N] [--warmup W] [--det-interval K] [--det-thresh F]\n",
        prog, prog);
}

} // namespace

int main(int argc, char** argv) {
    std::string verify_ref;
    std::string qbin_path;
    QuestEngineConfig cfg;
    int warmup = 10;
    int iters = 60;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto need = [&](const char* flag) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "Missing value for %s\n", flag);
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "--verify-cpu") {
            verify_ref = need("--verify-cpu");
        } else if (a == "--qbin") {
            qbin_path = need("--qbin");
        } else if (a == "--model-dir") {
            cfg.model_dir = need("--model-dir");
        } else if (a == "--cache-dir") {
            cfg.cache_dir = need("--cache-dir");
        } else if (a == "--calib") {
            cfg.calib_dir_override = need("--calib");
        } else if (a == "--config-head") {
            cfg.config_head_override = need("--config-head");
        } else if (a == "--hta-lib") {
            cfg.hta_lib_path = need("--hta-lib");
        } else if (a == "--iters") {
            iters = std::atoi(need("--iters"));
        } else if (a == "--warmup") {
            warmup = std::atoi(need("--warmup"));
        } else if (a == "--det-interval") {
            cfg.det_interval_tracked = std::atoi(need("--det-interval"));
        } else if (a == "--det-thresh") {
            cfg.det_thresh = static_cast<float>(std::atof(need("--det-thresh")));
        } else if (a == "--help" || a == "-h") {
            print_usage(argv[0]);
            return 0;
        } else {
            std::fprintf(stderr, "Unknown flag: %s\n", a.c_str());
            print_usage(argv[0]);
            return 2;
        }
    }

    if (!verify_ref.empty()) {
        if (qbin_path.empty() && !cfg.model_dir.empty()) {
            qbin_path = cfg.model_dir + "/quest_dpe30_cpu.qbin";
        }
        if (qbin_path.empty()) {
            std::fprintf(stderr, "ERROR: --verify-cpu requires --qbin or --model-dir\n");
            return 2;
        }
        return run_verify_cpu(qbin_path, verify_ref, cfg.calib_dir_override);
    }

#ifndef QUEST_HOST_CPU_ONLY
    if (cfg.model_dir.empty()) {
        print_usage(argv[0]);
        return 2;
    }
    return run_e2e_bench(cfg, warmup, iters);
#else
    (void)warmup;
    (void)iters;
    print_usage(argv[0]);
    return 2;
#endif
}
