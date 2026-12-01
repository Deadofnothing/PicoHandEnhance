#pragma once

// Lightweight zero-dependency 3D linear algebra, quaternion, SE(3), and 3x3 Kabsch SVD
// for Quest 2 v2.10.0 hand tracking runtime on PICO 4 Pro.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace qmath {

struct Vec3f {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    Vec3f() = default;
    Vec3f(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

    Vec3f operator+(const Vec3f& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3f operator-(const Vec3f& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3f operator-() const { return {-x, -y, -z}; }
    Vec3f operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3f operator/(float s) const { return {x / s, y / s, z / s}; }
    Vec3f& operator+=(const Vec3f& o) { x += o.x; y += o.y; z += o.z; return *this; }
};

struct Vec3d {
    double x = 0.0, y = 0.0, z = 0.0;
    Vec3d() = default;
    Vec3d(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}
    explicit Vec3d(const Vec3f& v) : x(v.x), y(v.y), z(v.z) {}

    Vec3d operator+(const Vec3d& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3d operator-(const Vec3d& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3d operator-() const { return {-x, -y, -z}; }
    Vec3d operator*(double s) const { return {x * s, y * s, z * s}; }
    Vec3d operator/(double s) const { return {x / s, y / s, z / s}; }
    Vec3f to_f() const { return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)}; }
};

inline float dot(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline double dot(const Vec3d& a, const Vec3d& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

inline Vec3f cross(const Vec3f& a, const Vec3f& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline Vec3d cross(const Vec3d& a, const Vec3d& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline float norm(const Vec3f& v) { return std::sqrt(dot(v, v)); }
inline double norm(const Vec3d& v) { return std::sqrt(dot(v, v)); }

inline bool is_finite(const Vec3f& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
inline bool is_finite(const Vec3d& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline Vec3f normalized(const Vec3f& v, const Vec3f& fallback = {0.0f, 0.0f, 1.0f}) {
    if (!is_finite(v)) return fallback;
    float n = norm(v);
    return (std::isfinite(n) && n > 1e-8f) ? v / n : fallback;
}
inline Vec3d normalized(const Vec3d& v, const Vec3d& fallback = {0.0, 0.0, 1.0}) {
    if (!is_finite(v)) return fallback;
    double n = norm(v);
    return (std::isfinite(n) && n > 1e-12) ? v / n : fallback;
}

// Quaternion in (x, y, z, w) order (matches OpenXR / PICO Quatf / Quest restSkeletons).
struct Quatf {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;
    Quatf() = default;
    Quatf(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}

    Quatf conjugate() const { return {-x, -y, -z, w}; }
    Quatf operator-() const { return {-x, -y, -z, -w}; }
    Quatf normalized() const {
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(w)) {
            return {0.0f, 0.0f, 0.0f, 1.0f};
        }
        float n = std::sqrt(x * x + y * y + z * z + w * w);
        if (!(n > 1e-8f) || !std::isfinite(n)) return {0.0f, 0.0f, 0.0f, 1.0f};
        float inv = 1.0f / n;
        return {x * inv, y * inv, z * inv, w * inv};
    }
};

struct Quatd {
    double x = 0.0, y = 0.0, z = 0.0, w = 1.0;
    Quatd() = default;
    Quatd(double x_, double y_, double z_, double w_) : x(x_), y(y_), z(z_), w(w_) {}
    explicit Quatd(const Quatf& q) : x(q.x), y(q.y), z(q.z), w(q.w) {}

    Quatd conjugate() const { return {-x, -y, -z, w}; }
    Quatd operator-() const { return {-x, -y, -z, -w}; }
    Quatd normalized() const {
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(w)) {
            return {0.0, 0.0, 0.0, 1.0};
        }
        double n = std::sqrt(x * x + y * y + z * z + w * w);
        if (!(n > 1e-12) || !std::isfinite(n)) return {0.0, 0.0, 0.0, 1.0};
        double inv = 1.0 / n;
        return {x * inv, y * inv, z * inv, w * inv};
    }
    Quatf to_f() const {
        return {static_cast<float>(x), static_cast<float>(y),
                static_cast<float>(z), static_cast<float>(w)};
    }
};

inline float dot(const Quatf& a, const Quatf& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}
inline double dot(const Quatd& a, const Quatd& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

inline Quatf mul(const Quatf& a, const Quatf& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    };
}

inline Quatd mul(const Quatd& a, const Quatd& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    };
}

inline Vec3d rotate(const Quatd& q, const Vec3d& v) {
    Vec3d u{q.x, q.y, q.z};
    Vec3d t = cross(u, v) * 2.0;
    return v + t * q.w + cross(u, t);
}

inline Vec3f rotate(const Quatf& q, const Vec3f& v) {
    Vec3f u{q.x, q.y, q.z};
    Vec3f t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}

inline Quatf slerp(const Quatf& a_in, const Quatf& b_in, float t) {
    Quatf a = a_in.normalized();
    Quatf b = b_in.normalized();
    float d = dot(a, b);
    if (d < 0.0f) {
        b = -b;
        d = -d;
    }
    if (d > 0.9995f) {
        return Quatf{
            a.x + t * (b.x - a.x),
            a.y + t * (b.y - a.y),
            a.z + t * (b.z - a.z),
            a.w + t * (b.w - a.w),
        }.normalized();
    }
    float theta = std::acos(std::clamp(d, -1.0f, 1.0f));
    float sin_t = std::sin(theta);
    float wa = std::sin((1.0f - t) * theta) / sin_t;
    float wb = std::sin(t * theta) / sin_t;
    return Quatf{
        wa * a.x + wb * b.x,
        wa * a.y + wb * b.y,
        wa * a.z + wb * b.z,
        wa * a.w + wb * b.w,
    }.normalized();
}

inline Quatd slerp(const Quatd& a_in, const Quatd& b_in, double t) {
    Quatd a = a_in.normalized();
    Quatd b = b_in.normalized();
    double d = dot(a, b);
    if (d < 0.0) {
        b = -b;
        d = -d;
    }
    if (d > 0.999995) {
        return Quatd{
            a.x + t * (b.x - a.x),
            a.y + t * (b.y - a.y),
            a.z + t * (b.z - a.z),
            a.w + t * (b.w - a.w),
        }.normalized();
    }
    double theta = std::acos(std::clamp(d, -1.0, 1.0));
    double sin_t = std::sin(theta);
    double wa = std::sin((1.0 - t) * theta) / sin_t;
    double wb = std::sin(t * theta) / sin_t;
    return Quatd{
        wa * a.x + wb * b.x,
        wa * a.y + wb * b.y,
        wa * a.z + wb * b.z,
        wa * a.w + wb * b.w,
    }.normalized();
}

// Row-major 3x3 matrix.
struct Mat3f {
    float m[9] = {1, 0, 0,  0, 1, 0,  0, 0, 1};
    float& operator()(int r, int c) { return m[r * 3 + c]; }
    float operator()(int r, int c) const { return m[r * 3 + c]; }

    static Mat3f identity() { return Mat3f{}; }
    Mat3f transpose() const {
        Mat3f t;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                t(r, c) = (*this)(c, r);
        return t;
    }
};

struct Mat3d {
    double m[9] = {1, 0, 0,  0, 1, 0,  0, 0, 1};
    double& operator()(int r, int c) { return m[r * 3 + c]; }
    double operator()(int r, int c) const { return m[r * 3 + c]; }

    static Mat3d identity() { return Mat3d{}; }
    Mat3d transpose() const {
        Mat3d t;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                t(r, c) = (*this)(c, r);
        return t;
    }
    Mat3f to_f() const {
        Mat3f out;
        for (int i = 0; i < 9; ++i) out.m[i] = static_cast<float>(m[i]);
        return out;
    }
};

inline Mat3f mul(const Mat3f& a, const Mat3f& b) {
    Mat3f o;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            o(r, c) = a(r, 0) * b(0, c) + a(r, 1) * b(1, c) + a(r, 2) * b(2, c);
        }
    }
    return o;
}

inline Mat3d mul(const Mat3d& a, const Mat3d& b) {
    Mat3d o;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            o(r, c) = a(r, 0) * b(0, c) + a(r, 1) * b(1, c) + a(r, 2) * b(2, c);
        }
    }
    return o;
}

inline Vec3f mul_vec(const Mat3f& a, const Vec3f& v) {
    return {
        a(0, 0) * v.x + a(0, 1) * v.y + a(0, 2) * v.z,
        a(1, 0) * v.x + a(1, 1) * v.y + a(1, 2) * v.z,
        a(2, 0) * v.x + a(2, 1) * v.y + a(2, 2) * v.z,
    };
}

inline Vec3d mul_vec(const Mat3d& a, const Vec3d& v) {
    return {
        a(0, 0) * v.x + a(0, 1) * v.y + a(0, 2) * v.z,
        a(1, 0) * v.x + a(1, 1) * v.y + a(1, 2) * v.z,
        a(2, 0) * v.x + a(2, 1) * v.y + a(2, 2) * v.z,
    };
}

inline double det(const Mat3d& a) {
    return a(0, 0) * (a(1, 1) * a(2, 2) - a(1, 2) * a(2, 1))
         - a(0, 1) * (a(1, 0) * a(2, 2) - a(1, 2) * a(2, 0))
         + a(0, 2) * (a(1, 0) * a(2, 1) - a(1, 1) * a(2, 0));
}

inline Mat3f quat_to_mat3(const Quatf& q_in) {
    Quatf q = q_in.normalized();
    float x = q.x, y = q.y, z = q.z, w = q.w;
    Mat3f R;
    R(0, 0) = 1.0f - 2.0f * (y * y + z * z);
    R(0, 1) = 2.0f * (x * y - z * w);
    R(0, 2) = 2.0f * (x * z + y * w);
    R(1, 0) = 2.0f * (x * y + z * w);
    R(1, 1) = 1.0f - 2.0f * (x * x + z * z);
    R(1, 2) = 2.0f * (y * z - x * w);
    R(2, 0) = 2.0f * (x * z - y * w);
    R(2, 1) = 2.0f * (y * z + x * w);
    R(2, 2) = 1.0f - 2.0f * (x * x + y * y);
    return R;
}

inline Mat3d quat_to_mat3(const Quatd& q_in) {
    Quatd q = q_in.normalized();
    double x = q.x, y = q.y, z = q.z, w = q.w;
    Mat3d R;
    R(0, 0) = 1.0 - 2.0 * (y * y + z * z);
    R(0, 1) = 2.0 * (x * y - z * w);
    R(0, 2) = 2.0 * (x * z + y * w);
    R(1, 0) = 2.0 * (x * y + z * w);
    R(1, 1) = 1.0 - 2.0 * (x * x + z * z);
    R(1, 2) = 2.0 * (y * z - x * w);
    R(2, 0) = 2.0 * (x * z - y * w);
    R(2, 1) = 2.0 * (y * z + x * w);
    R(2, 2) = 1.0 - 2.0 * (x * x + y * y);
    return R;
}

inline Quatf mat3_to_quat(const Mat3f& R) {
    // Shepperd's method
    float tr = R(0, 0) + R(1, 1) + R(2, 2);
    Quatf q;
    if (tr > 0.0f) {
        float s = std::sqrt(tr + 1.0f) * 2.0f;
        q.w = 0.25f * s;
        q.x = (R(2, 1) - R(1, 2)) / s;
        q.y = (R(0, 2) - R(2, 0)) / s;
        q.z = (R(1, 0) - R(0, 1)) / s;
    } else if (R(0, 0) > R(1, 1) && R(0, 0) > R(2, 2)) {
        float s = std::sqrt(1.0f + R(0, 0) - R(1, 1) - R(2, 2)) * 2.0f;
        q.w = (R(2, 1) - R(1, 2)) / s;
        q.x = 0.25f * s;
        q.y = (R(0, 1) + R(1, 0)) / s;
        q.z = (R(0, 2) + R(2, 0)) / s;
    } else if (R(1, 1) > R(2, 2)) {
        float s = std::sqrt(1.0f + R(1, 1) - R(0, 0) - R(2, 2)) * 2.0f;
        q.w = (R(0, 2) - R(2, 0)) / s;
        q.x = (R(0, 1) + R(1, 0)) / s;
        q.y = 0.25f * s;
        q.z = (R(1, 2) + R(2, 1)) / s;
    } else {
        float s = std::sqrt(1.0f + R(2, 2) - R(0, 0) - R(1, 1)) * 2.0f;
        q.w = (R(1, 0) - R(0, 1)) / s;
        q.x = (R(0, 2) + R(2, 0)) / s;
        q.y = (R(1, 2) + R(2, 1)) / s;
        q.z = 0.25f * s;
    }
    return q.normalized();
}

inline Mat3f axis_angle_to_mat3(const Vec3f& axis_in, float angle) {
    float n = norm(axis_in);
    if (n < 1e-8f || std::fabs(angle) < 1e-10f) return Mat3f::identity();
    Vec3f a = axis_in / n;
    float c = std::cos(angle);
    float s = std::sin(angle);
    float t = 1.0f - c;
    Mat3f R;
    R(0, 0) = t * a.x * a.x + c;
    R(0, 1) = t * a.x * a.y - s * a.z;
    R(0, 2) = t * a.x * a.z + s * a.y;
    R(1, 0) = t * a.x * a.y + s * a.z;
    R(1, 1) = t * a.y * a.y + c;
    R(1, 2) = t * a.y * a.z - s * a.x;
    R(2, 0) = t * a.x * a.z - s * a.y;
    R(2, 1) = t * a.y * a.z + s * a.x;
    R(2, 2) = t * a.z * a.z + c;
    return R;
}

// Shortest-arc quaternion rotating unit ray d onto +Z = (0, 0, 1).
// Matches Quest libtrackingengines.so (0x1d5df60): normalize(dy, -dx, 0, 1 + dz).
inline Quatd shortest_arc_to_z(const Vec3d& d_in) {
    Vec3d d = normalized(d_in);
    if (1.0 + d.z < 1e-9) {
        return Quatd{0.0, 1.0, 0.0, 0.0};
    }
    return Quatd{d.y, -d.x, 0.0, 1.0 + d.z}.normalized();
}

// Row-major 4x4 homogeneous transform matrix.
struct Mat4f {
    float m[16] = {
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        0, 0, 0, 1,
    };
    float& operator()(int r, int c) { return m[r * 4 + c]; }
    float operator()(int r, int c) const { return m[r * 4 + c]; }

    static Mat4f identity() { return Mat4f{}; }
    static Mat4f from_rt(const Mat3f& R, const Vec3f& t) {
        Mat4f T;
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) T(r, c) = R(r, c);
        }
        T(0, 3) = t.x;
        T(1, 3) = t.y;
        T(2, 3) = t.z;
        return T;
    }
    Mat3f rot() const {
        Mat3f R;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                R(r, c) = (*this)(r, c);
        return R;
    }
    Vec3f trans() const { return {m[3], m[7], m[11]}; }
};

struct Mat4d {
    double m[16] = {
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        0, 0, 0, 1,
    };
    double& operator()(int r, int c) { return m[r * 4 + c]; }
    double operator()(int r, int c) const { return m[r * 4 + c]; }

    static Mat4d identity() { return Mat4d{}; }
    static Mat4d from_rt(const Mat3d& R, const Vec3d& t) {
        Mat4d T;
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) T(r, c) = R(r, c);
        }
        T(0, 3) = t.x;
        T(1, 3) = t.y;
        T(2, 3) = t.z;
        return T;
    }
    Mat3d rot() const {
        Mat3d R;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                R(r, c) = (*this)(r, c);
        return R;
    }
    Vec3d trans() const { return {m[3], m[7], m[11]}; }
    Mat4f to_f() const {
        Mat4f out;
        for (int i = 0; i < 16; ++i) out.m[i] = static_cast<float>(m[i]);
        return out;
    }
};

inline Mat4f mul(const Mat4f& a, const Mat4f& b) {
    Mat4f o;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            o(r, c) = a(r, 0) * b(0, c) + a(r, 1) * b(1, c) +
                      a(r, 2) * b(2, c) + a(r, 3) * b(3, c);
        }
    }
    return o;
}

inline Mat4d mul(const Mat4d& a, const Mat4d& b) {
    Mat4d o;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            o(r, c) = a(r, 0) * b(0, c) + a(r, 1) * b(1, c) +
                      a(r, 2) * b(2, c) + a(r, 3) * b(3, c);
        }
    }
    return o;
}

// Inverse of an orthogonal rigid/reflected transform (R^T R = I, det(R) = +/- 1).
inline Mat4f inv_ortho(const Mat4f& T) {
    Mat3f Rt = T.rot().transpose();
    Vec3f t = T.trans();
    return Mat4f::from_rt(Rt, -mul_vec(Rt, t));
}

inline Mat4d inv_ortho(const Mat4d& T) {
    Mat3d Rt = T.rot().transpose();
    Vec3d t = T.trans();
    return Mat4d::from_rt(Rt, -mul_vec(Rt, t));
}

inline Vec3d transform_point(const Mat4d& T, const Vec3d& p) {
    return {
        T(0, 0) * p.x + T(0, 1) * p.y + T(0, 2) * p.z + T(0, 3),
        T(1, 0) * p.x + T(1, 1) * p.y + T(1, 2) * p.z + T(1, 3),
        T(2, 0) * p.x + T(2, 1) * p.y + T(2, 2) * p.z + T(2, 3),
    };
}

inline Vec3f transform_point(const Mat4f& T, const Vec3f& p) {
    return {
        T(0, 0) * p.x + T(0, 1) * p.y + T(0, 2) * p.z + T(0, 3),
        T(1, 0) * p.x + T(1, 1) * p.y + T(1, 2) * p.z + T(1, 3),
        T(2, 0) * p.x + T(2, 1) * p.y + T(2, 2) * p.z + T(2, 3),
    };
}

// Exact 3x3 SVD (A = U * diag(S) * V^T) using one-sided Jacobi rotations in double precision.
inline void svd_3x3(const Mat3d& A, Mat3d& U, double S[3], Mat3d& V) {
    Mat3d B = A;
    V = Mat3d::identity();

    constexpr int kMaxSweeps = 24;
    for (int sweep = 0; sweep < kMaxSweeps; ++sweep) {
        double max_off = 0.0;
        const int pairs[3][2] = {{0, 1}, {0, 2}, {1, 2}};
        for (int k = 0; k < 3; ++k) {
            int p = pairs[k][0];
            int q = pairs[k][1];
            double alpha = 0.0, beta = 0.0, gamma = 0.0;
            for (int r = 0; r < 3; ++r) {
                double bp = B(r, p);
                double bq = B(r, q);
                alpha += bp * bp;
                beta += bq * bq;
                gamma += bp * bq;
            }
            double denom = std::sqrt(alpha * beta);
            if (denom < 1e-30) continue;
            double off = std::fabs(gamma) / denom;
            if (off > max_off) max_off = off;
            if (std::fabs(gamma) <= 1e-15 * denom) continue;

            double zeta = (beta - alpha) / (2.0 * gamma);
            double t = ((zeta >= 0.0) ? 1.0 : -1.0) /
                       (std::fabs(zeta) + std::sqrt(1.0 + zeta * zeta));
            double c = 1.0 / std::sqrt(1.0 + t * t);
            double s = c * t;

            for (int r = 0; r < 3; ++r) {
                double bp = B(r, p), bq = B(r, q);
                B(r, p) = c * bp - s * bq;
                B(r, q) = s * bp + c * bq;
                double vp = V(r, p), vq = V(r, q);
                V(r, p) = c * vp - s * vq;
                V(r, q) = s * vp + c * vq;
            }
        }
        if (max_off < 1e-14) break;
    }

    // Column norms = singular values.
    double norms[3];
    int order[3] = {0, 1, 2};
    for (int j = 0; j < 3; ++j) {
        norms[j] = std::sqrt(B(0, j) * B(0, j) + B(1, j) * B(1, j) + B(2, j) * B(2, j));
    }
    // Sort descending by singular value.
    for (int i = 0; i < 2; ++i) {
        for (int j = i + 1; j < 3; ++j) {
            if (norms[order[j]] > norms[order[i]]) {
                std::swap(order[i], order[j]);
            }
        }
    }

    Mat3d B_sorted, V_sorted;
    for (int j = 0; j < 3; ++j) {
        int src = order[j];
        S[j] = norms[src];
        for (int r = 0; r < 3; ++r) {
            B_sorted(r, j) = B(r, src);
            V_sorted(r, j) = V(r, src);
        }
    }
    V = V_sorted;

    // Build orthonormal U columns.
    if (S[0] < 1e-15) {
        U = Mat3d::identity();
        return;
    }
    Vec3d u0{B_sorted(0, 0) / S[0], B_sorted(1, 0) / S[0], B_sorted(2, 0) / S[0]};
    Vec3d u1;
    if (S[1] > 1e-12 * S[0]) {
        u1 = {B_sorted(0, 1) / S[1], B_sorted(1, 1) / S[1], B_sorted(2, 1) / S[1]};
        // Re-orthogonalize against u0 for numerical tightness.
        u1 = normalized(u1 - u0 * dot(u0, u1));
    } else {
        Vec3d ref = (std::fabs(u0.x) < 0.9) ? Vec3d{1, 0, 0} : Vec3d{0, 1, 0};
        u1 = normalized(cross(u0, ref));
    }
    Vec3d u2;
    if (S[2] > 1e-12 * S[0]) {
        u2 = {B_sorted(0, 2) / S[2], B_sorted(1, 2) / S[2], B_sorted(2, 2) / S[2]};
        u2 = u2 - u0 * dot(u0, u2) - u1 * dot(u1, u2);
        u2 = normalized(u2, cross(u0, u1));
    } else {
        u2 = cross(u0, u1);
    }

    U(0, 0) = u0.x; U(1, 0) = u0.y; U(2, 0) = u0.z;
    U(0, 1) = u1.x; U(1, 1) = u1.y; U(2, 1) = u1.z;
    U(0, 2) = u2.x; U(1, 2) = u2.y; U(2, 2) = u2.z;
}

// Exact Kabsch / Procrustes alignment matching ops.nimble.procrustes_align (0x1e1b89c):
// Given N points src[i] (3 floats) and dst[i] (3 floats), finds proper SE(3) T=(R,t) with det(R)=+1
// minimizing sum_i ||R * src[i] + t - dst[i]||^2.
inline Mat4f procrustes_align(const float* src_pts, const float* dst_pts, int n_pts) {
    Vec3d src_mean{0, 0, 0}, dst_mean{0, 0, 0};
    for (int i = 0; i < n_pts; ++i) {
        src_mean.x += src_pts[i * 3 + 0];
        src_mean.y += src_pts[i * 3 + 1];
        src_mean.z += src_pts[i * 3 + 2];
        dst_mean.x += dst_pts[i * 3 + 0];
        dst_mean.y += dst_pts[i * 3 + 1];
        dst_mean.z += dst_pts[i * 3 + 2];
    }
    double inv_n = 1.0 / static_cast<double>(n_pts);
    src_mean = src_mean * inv_n;
    dst_mean = dst_mean * inv_n;

    // H = Y_c^T * X_c = sum_i (y_i - y_bar) * (x_i - x_bar)^T
    Mat3d H{};
    for (int r = 0; r < 9; ++r) H.m[r] = 0.0;
    for (int i = 0; i < n_pts; ++i) {
        double sx = src_pts[i * 3 + 0] - src_mean.x;
        double sy = src_pts[i * 3 + 1] - src_mean.y;
        double sz = src_pts[i * 3 + 2] - src_mean.z;
        double dx = dst_pts[i * 3 + 0] - dst_mean.x;
        double dy = dst_pts[i * 3 + 1] - dst_mean.y;
        double dz = dst_pts[i * 3 + 2] - dst_mean.z;
        H(0, 0) += dx * sx; H(0, 1) += dx * sy; H(0, 2) += dx * sz;
        H(1, 0) += dy * sx; H(1, 1) += dy * sy; H(1, 2) += dy * sz;
        H(2, 0) += dz * sx; H(2, 1) += dz * sy; H(2, 2) += dz * sz;
    }

    Mat3d U, V;
    double S[3];
    svd_3x3(H, U, S, V);

    Mat3d Vt = V.transpose();
    Mat3d R = mul(U, Vt);
    if (det(R) < 0.0) {
        U(0, 2) = -U(0, 2);
        U(1, 2) = -U(1, 2);
        U(2, 2) = -U(2, 2);
        R = mul(U, Vt);
    }

    Vec3d t = dst_mean - mul_vec(R, src_mean);
    return Mat4f::from_rt(R.to_f(), t.to_f());
}

} // namespace qmath
