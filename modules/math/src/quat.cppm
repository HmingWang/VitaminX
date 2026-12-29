// ============================================================================
// 模块分区：vx.math:quat（四元数旋转）
// 功能：提供紧凑的 16 字节单位四元数表示，支持轴角、Z-Y-X 欧拉角与旋转矩阵
//       （Shepperd 稳定算法）互转、向量旋转、共轭求逆以及 nlerp/slerp 最短弧插值。
// 核心接口：
//   Quat（identity/from_axis_angle/from_euler_xyz/from_mat3/to_mat3/to_mat4/to_euler_xyz）
//   conjugate/length/normalize/inverse/rotate, operator*, dot, nlerp, slerp
//   approx_eq, same_rotation
// 用法：
//   import vx.math;
//   using namespace vx::math;
//   Quat q = Quat::from_axis_angle(Vec3::up(), to_radians(90.0f));
//   Vec3 dir = q * Vec3::forward();
// ============================================================================
export module vx.math:quat;

import std;
import vx.core;
import :scalar;
import :vec;
import :mat;

export namespace vx::math {

struct Quat {
    f32 x{0.0f};
    f32 y{0.0f};
    f32 z{0.0f};
    f32 w{1.0f};

    constexpr Quat() noexcept = default;
    constexpr Quat(f32 qx, f32 qy, f32 qz, f32 qw) noexcept : x(qx), y(qy), z(qz), w(qw) {}

    static constexpr Quat identity() noexcept { return {0.0f, 0.0f, 0.0f, 1.0f}; }

    static Quat from_axis_angle(Vec3 axis, f32 radians) noexcept {
        const Vec3 a = math::normalize(axis);
        const f32 half = radians * 0.5f;
        const f32 s = std::sin(half);
        return {a.x * s, a.y * s, a.z * s, std::cos(half)};
    }

    // 内旋 Z-Y-X / 外旋 X-Y-Z 欧拉角组合：R = Rz * Ry * Rx
    static Quat from_euler_xyz(Vec3 euler_rad) noexcept {
        const f32 hx = euler_rad.x * 0.5f;
        const f32 hy = euler_rad.y * 0.5f;
        const f32 hz = euler_rad.z * 0.5f;
        const f32 cx = std::cos(hx);
        const f32 sx = std::sin(hx);
        const f32 cy = std::cos(hy);
        const f32 sy = std::sin(hy);
        const f32 cz = std::cos(hz);
        const f32 sz = std::sin(hz);
        return {
            sx * cy * cz - cx * sy * sz,
            cx * sy * cz + sx * cy * sz,
            cx * cy * sz - sx * sy * cz,
            cx * cy * cz + sx * sy * sz,
        };
    }

    // 使用 Shepperd 算法将旋转矩阵稳定转换为四元数
    static Quat from_mat3(const Mat3& m) noexcept {
        const f32 m00 = m[0].x, m01 = m[1].x, m02 = m[2].x;
        const f32 m10 = m[0].y, m11 = m[1].y, m12 = m[2].y;
        const f32 m20 = m[0].z, m21 = m[1].z, m22 = m[2].z;
        const f32 trace = m00 + m11 + m22;

        Quat q;
        if (trace > 0.0f) {
            const f32 s = std::sqrt(trace + 1.0f) * 2.0f;
            q.w = 0.25f * s;
            q.x = (m21 - m12) / s;
            q.y = (m02 - m20) / s;
            q.z = (m10 - m01) / s;
        } else if (m00 > m11 && m00 > m22) {
            const f32 s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
            q.w = (m21 - m12) / s;
            q.x = 0.25f * s;
            q.y = (m01 + m10) / s;
            q.z = (m02 + m20) / s;
        } else if (m11 > m22) {
            const f32 s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
            q.w = (m02 - m20) / s;
            q.x = (m01 + m10) / s;
            q.y = 0.25f * s;
            q.z = (m12 + m21) / s;
        } else {
            const f32 s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
            q.w = (m10 - m01) / s;
            q.x = (m02 + m20) / s;
            q.y = (m12 + m21) / s;
            q.z = 0.25f * s;
        }
        return q.normalize();
    }

    constexpr Quat conjugate() const noexcept { return {-x, -y, -z, w}; }
    constexpr f32 length_sq() const noexcept { return x * x + y * y + z * z + w * w; }
    inline f32 length() const noexcept { return std::sqrt(length_sq()); }

    inline Quat normalize() const noexcept {
        const f32 len = length();
        return len > kEpsilon ? Quat{x / len, y / len, z / len, w / len} : identity();
    }

    constexpr Quat inverse() const noexcept {
        const f32 len_sq = length_sq();
        if (len_sq <= kEpsilon * kEpsilon) {
            return identity();
        }
        const f32 inv = 1.0f / len_sq;
        return {-x * inv, -y * inv, -z * inv, w * inv};
    }

    constexpr Mat3 to_mat3() const noexcept {
        const f32 xx = x * x, yy = y * y, zz = z * z;
        const f32 xy = x * y, xz = x * z, yz = y * z;
        const f32 wx = w * x, wy = w * y, wz = w * z;
        return {
            {1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz),        2.0f * (xz - wy)},
            {2.0f * (xy - wz),        1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx)},
            {2.0f * (xz + wy),        2.0f * (yz - wx),        1.0f - 2.0f * (xx + yy)},
        };
    }

    constexpr Mat4 to_mat4() const noexcept {
        const Mat3 r = to_mat3();
        return {
            {r[0], 0.0f},
            {r[1], 0.0f},
            {r[2], 0.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
        };
    }

    Vec3 to_euler_xyz() const noexcept {
        const f32 sinr_cosp = 2.0f * (w * x + y * z);
        const f32 cosr_cosp = 1.0f - 2.0f * (x * x + y * y);
        const f32 roll = std::atan2(sinr_cosp, cosr_cosp);

        const f32 sinp = clamp(2.0f * (w * y - z * x), -1.0f, 1.0f);
        const f32 pitch = std::asin(sinp);

        const f32 siny_cosp = 2.0f * (w * z + x * y);
        const f32 cosy_cosp = 1.0f - 2.0f * (y * y + z * z);
        const f32 yaw = std::atan2(siny_cosp, cosy_cosp);
        return {roll, pitch, yaw};
    }

    constexpr Quat operator*(Quat r) const noexcept {
        return {
            w * r.x + x * r.w + y * r.z - z * r.y,
            w * r.y - x * r.z + y * r.w + z * r.x,
            w * r.z + x * r.y - y * r.x + z * r.w,
            w * r.w - x * r.x - y * r.y - z * r.z,
        };
    }

    constexpr Vec3 rotate(Vec3 v) const noexcept {
        const Vec3 qv{x, y, z};
        const Vec3 t = 2.0f * cross(qv, v);
        return v + w * t + cross(qv, t);
    }

    constexpr Vec3 operator*(Vec3 v) const noexcept { return rotate(v); }
    constexpr bool operator==(const Quat&) const noexcept = default;
};

constexpr f32 dot(Quat a, Quat b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

inline Quat nlerp(Quat a, Quat b, f32 t) noexcept {
    if (dot(a, b) < 0.0f) {
        b = {-b.x, -b.y, -b.z, -b.w};
    }
    return Quat{
        lerp(a.x, b.x, t),
        lerp(a.y, b.y, t),
        lerp(a.z, b.z, t),
        lerp(a.w, b.w, t),
    }.normalize();
}

inline Quat slerp(Quat a, Quat b, f32 t) noexcept {
    f32 d = dot(a, b);
    if (d < 0.0f) {
        b = {-b.x, -b.y, -b.z, -b.w};
        d = -d;
    }
    if (d > 0.9995f) {
        return nlerp(a, b, t);
    }
    const f32 theta = std::acos(clamp(d, -1.0f, 1.0f));
    const f32 sin_theta = std::sin(theta);
    const f32 wa = std::sin((1.0f - t) * theta) / sin_theta;
    const f32 wb = std::sin(t * theta) / sin_theta;
    return Quat{
        wa * a.x + wb * b.x,
        wa * a.y + wb * b.y,
        wa * a.z + wb * b.z,
        wa * a.w + wb * b.w,
    }.normalize();
}

constexpr bool approx_eq(Quat a, Quat b, f32 eps = kEpsilon) noexcept {
    return approx_eq(a.x, b.x, eps) && approx_eq(a.y, b.y, eps) &&
           approx_eq(a.z, b.z, eps) && approx_eq(a.w, b.w, eps);
}

constexpr bool same_rotation(Quat a, Quat b, f32 eps = kEpsilon) noexcept {
    return approx_eq(a, b, eps) || approx_eq(a, Quat{-b.x, -b.y, -b.z, -b.w}, eps);
}

static_assert(std::is_trivially_copyable_v<Quat> && sizeof(Quat) == 16);

} // namespace vx::math
