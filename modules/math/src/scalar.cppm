// ============================================================================
// 模块分区：vx.math:scalar（标量数学与缓动函数）
// 功能：提供浮点常量（π、弧度换算、容差）、constexpr 近似比较与插值工具、
//       smoothstep/smootherstep 及常用二次/三次/回弹缓动曲线。
// 核心接口：
//   kPi, kTwoPi, kHalfPi, kInvPi, kDegToRad, kRadToDeg, kEpsilon, kEpsilon64
//   to_radians, to_degrees, abs_f32, approx_eq, clamp, saturate, lerp, inverse_lerp
//   remap, smoothstep, smootherstep, sign, fract
//   ease::in_quad/out_quad/in_out_quad/in_cubic/out_cubic/in_out_cubic/out_back
// 用法：
//   import vx.math;
//   float rad = vx::math::to_radians(90.0f);
//   float w = vx::math::ease::out_cubic(0.5f);
// ============================================================================
export module vx.math:scalar;

import std;
import vx.core;

export namespace vx::math {

inline constexpr f32 kPi = std::numbers::pi_v<f32>;
inline constexpr f32 kTwoPi = kPi * 2.0f;
inline constexpr f32 kHalfPi = kPi * 0.5f;
inline constexpr f32 kInvPi = std::numbers::inv_pi_v<f32>;
inline constexpr f32 kDegToRad = kPi / 180.0f;
inline constexpr f32 kRadToDeg = 180.0f / kPi;
inline constexpr f32 kEpsilon = 1e-6f;
inline constexpr f64 kEpsilon64 = 1e-12;

constexpr f32 to_radians(f32 degrees) noexcept { return degrees * kDegToRad; }
constexpr f64 to_radians(f64 degrees) noexcept { return degrees * (std::numbers::pi_v<f64> / 180.0); }
constexpr f32 to_degrees(f32 radians) noexcept { return radians * kRadToDeg; }
constexpr f64 to_degrees(f64 radians) noexcept { return radians * (180.0 / std::numbers::pi_v<f64>); }

constexpr f32 abs_f32(f32 x) noexcept {
    return x < 0.0f ? -x : x;
}

constexpr bool approx_eq(f32 a, f32 b, f32 eps = kEpsilon) noexcept {
    const f32 diff = a >= b ? (a - b) : (b - a);
    return diff <= eps;
}

constexpr bool approx_eq(f64 a, f64 b, f64 eps = kEpsilon64) noexcept {
    const f64 diff = a >= b ? (a - b) : (b - a);
    return diff <= eps;
}

template <typename T>
constexpr T clamp(T value, T lo, T hi) noexcept {
    return value < lo ? lo : (value > hi ? hi : value);
}

constexpr f32 saturate(f32 value) noexcept {
    return clamp(value, 0.0f, 1.0f);
}

constexpr f32 lerp(f32 a, f32 b, f32 t) noexcept {
    return a + (b - a) * t;
}

constexpr f32 inverse_lerp(f32 a, f32 b, f32 value) noexcept {
    const f32 denom = b - a;
    if (approx_eq(denom, 0.0f)) {
        return 0.0f;
    }
    return (value - a) / denom;
}

constexpr f32 remap(f32 value, f32 in_min, f32 in_max, f32 out_min, f32 out_max) noexcept {
    return lerp(out_min, out_max, inverse_lerp(in_min, in_max, value));
}

constexpr f32 smoothstep(f32 edge0, f32 edge1, f32 x) noexcept {
    const f32 t = saturate(inverse_lerp(edge0, edge1, x));
    return t * t * (3.0f - 2.0f * t);
}

constexpr f32 smootherstep(f32 edge0, f32 edge1, f32 x) noexcept {
    const f32 t = saturate(inverse_lerp(edge0, edge1, x));
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

constexpr f32 sign(f32 x) noexcept {
    return x > 0.0f ? 1.0f : (x < 0.0f ? -1.0f : 0.0f);
}

inline f32 fract(f32 x) noexcept {
    return x - std::floor(x);
}

namespace ease {

constexpr f32 in_quad(f32 t) noexcept { return t * t; }
constexpr f32 out_quad(f32 t) noexcept { return 1.0f - (1.0f - t) * (1.0f - t); }
constexpr f32 in_out_quad(f32 t) noexcept {
    return t < 0.5f ? 2.0f * t * t : 1.0f - (-2.0f * t + 2.0f) * (-2.0f * t + 2.0f) * 0.5f;
}

constexpr f32 in_cubic(f32 t) noexcept { return t * t * t; }
constexpr f32 out_cubic(f32 t) noexcept {
    const f32 u = 1.0f - t;
    return 1.0f - u * u * u;
}
constexpr f32 in_out_cubic(f32 t) noexcept {
    if (t < 0.5f) {
        return 4.0f * t * t * t;
    }
    const f32 u = -2.0f * t + 2.0f;
    return 1.0f - u * u * u * 0.5f;
}

constexpr f32 out_back(f32 t) noexcept {
    constexpr f32 c1 = 1.70158f;
    constexpr f32 c3 = c1 + 1.0f;
    const f32 u = t - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}

} // namespace ease

} // namespace vx::math
