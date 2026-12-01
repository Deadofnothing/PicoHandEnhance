#pragma once

// Exact Quest 2 v2.10.0 temporal filters (verified from libtrackingengines.so):
//   - PoweredOneEuroFilterV3<Vec3f> (0x18d4280, factory defaults sub_18D3E40)
//   - PoweredOneEuroFilterV3<Quatf> (0x18d4570, factory defaults sub_18D4040 / sub_18D4190)
//   - OneEuroFilterV2<float>        (0x14d7040)
//   - OneEuroVec3                   (PICO stock HCI ray anchor smoothing sub_25F3A0)

#include <algorithm>
#include <cmath>

#include "math3d.h"

namespace qfilter {

inline float quest_alpha(float dt, float fc) {
    const float safe_fc = std::max(fc, 1e-4f);
    // Exact 2*pi constant 0x40c90fdb in libtrackingengines.so (0x18d47a0)
    const float tau = 1.0f / (6.2831855f * safe_fc);
    return dt / (tau + dt);
}

// Exact Quest SLERP matching libtrackingengines.so (0x18d4a30..0x18d4aac):
// exact endpoint branches + 0.999989986f near-linear threshold + shortest hemisphere.
inline qmath::Quatf quest_slerp(const qmath::Quatf& a_in, const qmath::Quatf& b_in, float t) {
    if (t <= 0.0f) return a_in.normalized();
    if (t >= 1.0f) return b_in.normalized();
    const qmath::Quatf a = a_in.normalized();
    qmath::Quatf b = b_in.normalized();
    float d = qmath::dot(a, b);
    if (d < 0.0f) {
        b = -b;
        d = -d;
    }
    if (d > 0.999989986f) {
        return qmath::Quatf{
            a.x + t * (b.x - a.x),
            a.y + t * (b.y - a.y),
            a.z + t * (b.z - a.z),
            a.w + t * (b.w - a.w),
        }.normalized();
    }
    const float theta = std::acos(std::clamp(d, -1.0f, 1.0f));
    const float sin_theta = std::sin(theta);
    if (std::fabs(sin_theta) < 1e-7f) {
        return qmath::Quatf{
            a.x + t * (b.x - a.x),
            a.y + t * (b.y - a.y),
            a.z + t * (b.z - a.z),
            a.w + t * (b.w - a.w),
        }.normalized();
    }
    const float w0 = std::sin((1.0f - t) * theta) / sin_theta;
    const float w1 = std::sin(t * theta) / sin_theta;
    return qmath::Quatf{
        w0 * a.x + w1 * b.x,
        w0 * a.y + w1 * b.y,
        w0 * a.z + w1 * b.z,
        w0 * a.w + w1 * b.w,
    }.normalized();
}

struct PoweredOneEuroParams {
    // Quest 2 v2.10.0 factory wrist position defaults (sub_18D3E40):
    float min_cutoff = 0.6f;
    float d_cutoff = 6.0f;
    float beta = 8.0f;
    float power = 3.5f;
    float alpha_scale = 1.0f;
    float speed_offset = 0.88f;
    float raw_vel_scale = 3.0f;
};

inline PoweredOneEuroParams quest_wrist_pos_params() {
    return {0.6f, 6.0f, 8.0f, 3.5f, 1.0f, 0.88f, 3.0f};
}

inline PoweredOneEuroParams quest_wrist_rot_params() {
    return {0.3f, 6.0f, 0.5f, 2.25f, 0.95f, 0.5f, 3.0f};
}

class PoweredOneEuroVec3 {
public:
    PoweredOneEuroVec3() : p_(quest_wrist_pos_params()) {}
    explicit PoweredOneEuroVec3(const PoweredOneEuroParams& p) : p_(p) {}

    void reset() {
        initialized_ = false;
        dx_initialized_ = false;
    }

    // Exact 0x18d4280 math:
    //   - If already initialized and dt <= 0: return cached x_filt_ without consuming sample.
    //   - Converts raw & filtered displacements to speed (* inv_dt) before adding 1e-6 in weight denominator
    //     (0x18d4308..0x18d4354), blends displacements, initializes dx_filt_ on frame 2, low-pass filters
    //     displacement with raw positive dt, then scales |dx_filt_| by inv_dt before powf.
    //   - Optional extra_alpha_scale in (0, 1] attenuates responsiveness under high unc_sigma.
    qmath::Vec3f filter(const qmath::Vec3f& x, float dt, float extra_alpha_scale = 1.0f) {
        if (!initialized_) {
            x_filt_ = x;
            x_raw_prev_ = x;
            dx_filt_ = {0.0f, 0.0f, 0.0f};
            initialized_ = true;
            dx_initialized_ = false;
            return x_filt_;
        }
        if (!(dt > 0.0f) || !std::isfinite(dt)) {
            return x_filt_;
        }

        const float inv_dt = 1.0f / std::max(dt, 1e-5f);
        const qmath::Vec3f disp_f = x - x_filt_;
        const qmath::Vec3f disp_r = x - x_raw_prev_;
        const float v_r = qmath::norm(disp_r) * inv_dt;
        const float v_f_scaled = p_.raw_vel_scale * qmath::norm(disp_f) * inv_dt;
        const float w = (v_r > v_f_scaled) ? 1.0f : (v_r / (v_f_scaled + 1e-6f));
        const qmath::Vec3f disp_blend = disp_f + (disp_r - disp_f) * w;

        if (!dx_initialized_) {
            dx_filt_ = disp_blend;
            dx_initialized_ = true;
        } else {
            const float ad = quest_alpha(dt, p_.d_cutoff);
            dx_filt_ = dx_filt_ + (disp_blend - dx_filt_) * ad;
        }

        const float speed = qmath::norm(dx_filt_) * inv_dt;
        const float fc = p_.min_cutoff +
                         p_.beta * (std::pow(p_.speed_offset + speed, p_.power) -
                                    std::pow(p_.speed_offset, p_.power));
        const float safe_extra = std::isfinite(extra_alpha_scale) ? std::clamp(extra_alpha_scale, 0.0f, 1.0f) : 1.0f;
        const float ax = std::clamp(p_.alpha_scale * safe_extra * quest_alpha(dt, fc), 0.0f, 1.0f);
        x_filt_ = x_filt_ + (x - x_filt_) * ax;
        x_raw_prev_ = x;
        return x_filt_;
    }

private:
    PoweredOneEuroParams p_;
    bool initialized_ = false;
    bool dx_initialized_ = false;
    qmath::Vec3f x_filt_{};
    qmath::Vec3f x_raw_prev_{};
    qmath::Vec3f dx_filt_{};
};

class PoweredOneEuroQuat {
public:
    PoweredOneEuroQuat() : p_(quest_wrist_rot_params()) {}
    explicit PoweredOneEuroQuat(const PoweredOneEuroParams& p) : p_(p) {}

    void reset() {
        initialized_ = false;
        dq_initialized_ = false;
    }

    // Exact 0x18d4570 math:
    //   - If already initialized and dt <= 0: return cached q_filt_ without consuming sample.
    //   - Computes delta quaternions dq_f = q * q_filt^-1 and dq_r = q * q_raw_prev^-1,
    //     blends via quest_slerp(dq_f, dq_r, w), low-pass filters delta quaternion with d_cutoff
    //     (initialized on frame 2, raw positive dt), computes speed = 2*acos(|dq_filt.w|)*inv_dt,
    //     then quest_slerp(q_filt, q, ax).
    qmath::Quatf filter(const qmath::Quatf& q_in, float dt, float extra_alpha_scale = 1.0f) {
        const qmath::Quatf q = q_in.normalized();
        if (!initialized_) {
            q_filt_ = q;
            q_raw_prev_ = q;
            dq_filt_ = {0.0f, 0.0f, 0.0f, 1.0f};
            initialized_ = true;
            dq_initialized_ = false;
            return q_filt_;
        }
        if (!(dt > 0.0f) || !std::isfinite(dt)) {
            return q_filt_;
        }

        auto quat_angle = [](const qmath::Quatf& dq) -> float {
            const float aw = std::fabs(dq.w);
            return (aw >= 1.0f) ? 0.0f : (2.0f * std::acos(aw));
        };

        const float inv_dt = 1.0f / std::max(dt, 1e-5f);
        const qmath::Quatf dq_f = qmath::mul(q, q_filt_.conjugate());
        const qmath::Quatf dq_r = qmath::mul(q, q_raw_prev_.conjugate());

        const float v_f_scaled = quat_angle(dq_f) * inv_dt * p_.raw_vel_scale;
        const float v_r = quat_angle(dq_r) * inv_dt;
        const float w = (v_r > v_f_scaled) ? 1.0f : (v_r / (v_f_scaled + 1e-6f));

        const qmath::Quatf dq_blend = quest_slerp(dq_f, dq_r, w);

        if (!dq_initialized_) {
            dq_filt_ = dq_blend;
            dq_initialized_ = true;
        } else {
            const float ad = quest_alpha(dt, p_.d_cutoff);
            dq_filt_ = quest_slerp(dq_filt_, dq_blend, ad);
        }

        const float speed = quat_angle(dq_filt_) * inv_dt;
        const float fc = p_.min_cutoff +
                         p_.beta * (std::pow(p_.speed_offset + speed, p_.power) -
                                    std::pow(p_.speed_offset, p_.power));
        const float safe_extra = std::isfinite(extra_alpha_scale) ? std::clamp(extra_alpha_scale, 0.0f, 1.0f) : 1.0f;
        const float ax = std::clamp(p_.alpha_scale * safe_extra * quest_alpha(dt, fc), 0.0f, 1.0f);
        q_filt_ = quest_slerp(q_filt_, q, ax);
        q_raw_prev_ = q;
        return q_filt_;
    }

private:
    PoweredOneEuroParams p_;
    bool initialized_ = false;
    bool dq_initialized_ = false;
    qmath::Quatf q_filt_{};
    qmath::Quatf q_raw_prev_{};
    qmath::Quatf dq_filt_{};
};

class OneEuroScalar {
public:
    OneEuroScalar(float min_cutoff = 0.8f, float beta = 3.5f, float d_cutoff = 1.0f)
        : min_cutoff_(min_cutoff), beta_(beta), d_cutoff_(d_cutoff) {}

    void reset() { initialized_ = false; }

    float filter(float x, float dt, float extra_alpha_scale = 1.0f) {
        if (!initialized_) {
            x_filt_ = x;
            dx_filt_ = 0.0f;
            initialized_ = true;
            return x_filt_;
        }
        if (!(dt > 0.0f) || !std::isfinite(dt)) {
            return x_filt_;
        }
        const float dx = (x - x_filt_) / std::max(dt, 1e-5f);
        const float ad = quest_alpha(dt, d_cutoff_);
        dx_filt_ += ad * (dx - dx_filt_);
        const float fc = min_cutoff_ + beta_ * std::fabs(dx_filt_);
        const float safe_extra = std::isfinite(extra_alpha_scale) ? std::clamp(extra_alpha_scale, 0.0f, 1.0f) : 1.0f;
        const float ax = std::clamp(safe_extra * quest_alpha(dt, fc), 0.0f, 1.0f);
        x_filt_ += ax * (x - x_filt_);
        return x_filt_;
    }

private:
    float min_cutoff_;
    float beta_;
    float d_cutoff_;
    bool initialized_ = false;
    float x_filt_ = 0.0f;
    float dx_filt_ = 0.0f;
};

// Standard 3D One-Euro filter matching PICO's dedicated HCI ray anchor smoothing (sub_25F3A0).
class OneEuroVec3 {
public:
    OneEuroVec3(float min_cutoff = 0.3f, float beta = 8.0f, float d_cutoff = 2.0f)
        : min_cutoff_(min_cutoff), beta_(beta), d_cutoff_(d_cutoff) {}

    void reset() { initialized_ = false; }

    qmath::Vec3f filter(const qmath::Vec3f& x, float dt) {
        if (!initialized_) {
            x_filt_ = x;
            dx_filt_ = {0.0f, 0.0f, 0.0f};
            initialized_ = true;
            return x_filt_;
        }
        if (!(dt > 0.0f) || !std::isfinite(dt)) {
            return x_filt_;
        }
        const qmath::Vec3f dx = (x - x_filt_) / std::max(dt, 1e-5f);
        const float ad = quest_alpha(dt, d_cutoff_);
        dx_filt_ = dx_filt_ + (dx - dx_filt_) * ad;
        const float speed = qmath::norm(dx_filt_);
        const float fc = min_cutoff_ + beta_ * speed;
        const float ax = quest_alpha(dt, fc);
        x_filt_ = x_filt_ + (x - x_filt_) * ax;
        return x_filt_;
    }

private:
    float min_cutoff_;
    float beta_;
    float d_cutoff_;
    bool initialized_ = false;
    qmath::Vec3f x_filt_{};
    qmath::Vec3f dx_filt_{};
};

} // namespace qfilter
