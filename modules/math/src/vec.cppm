// ============================================================================
// 模块分区：vx.math:vec（2D/3D/4D 向量）
// 功能：提供平凡可拷贝的整型与浮点向量类型，内置右手 Y-up 方向常量，
//       以及点积、叉积、长度、安全归一化、反射、投影与分量级运算。
// 核心接口：
//   Vec2i, Vec2u, Vec2, Vec3（right/up/forward 等方向常量）, Vec4
//   dot, cross, length_sq, length, normalize, normalize_safe, distance_sq, distance
//   lerp, min, max, abs, clamp, reflect, project, approx_eq
// 用法：
//   import vx.math;
//   using namespace vx::math;
//   Vec3 n = normalize(cross(Vec3::right(), Vec3::forward()));
//   Vec3 r = reflect(Vec3{1, -1, 0}, Vec3::up());
// ============================================================================
export module vx.math:vec;

import std;
import vx.core;
import :scalar;

export namespace vx::math {

struct Vec2i {
    i32 x{0};
    i32 y{0};

    constexpr Vec2i operator+(Vec2i r) const noexcept { return {x + r.x, y + r.y}; }
    constexpr Vec2i operator-(Vec2i r) const noexcept { return {x - r.x, y - r.y}; }
    constexpr Vec2i operator*(i32 s) const noexcept { return {x * s, y * s}; }
    constexpr bool operator==(const Vec2i&) const noexcept = default;
};

struct Vec2u {
    u32 x{0};
    u32 y{0};

    constexpr Vec2u operator+(Vec2u r) const noexcept { return {x + r.x, y + r.y}; }
    constexpr Vec2u operator-(Vec2u r) const noexcept { return {x - r.x, y - r.y}; }
    constexpr Vec2u operator*(u32 s) const noexcept { return {x * s, y * s}; }
    constexpr bool operator==(const Vec2u&) const noexcept = default;
};

struct Vec2 {
    f32 x{0.0f};
    f32 y{0.0f};

    constexpr Vec2() noexcept = default;
    constexpr Vec2(f32 vx, f32 vy) noexcept : x(vx), y(vy) {}
    constexpr explicit Vec2(f32 scalar) noexcept : x(scalar), y(scalar) {}

    static constexpr Vec2 zero() noexcept { return {0.0f, 0.0f}; }
    static constexpr Vec2 one() noexcept { return {1.0f, 1.0f}; }
    static constexpr Vec2 unit_x() noexcept { return {1.0f, 0.0f}; }
    static constexpr Vec2 unit_y() noexcept { return {0.0f, 1.0f}; }

    constexpr f32& operator[](usize i) noexcept { return i == 0 ? x : y; }
    constexpr const f32& operator[](usize i) const noexcept { return i == 0 ? x : y; }
    f32* data() noexcept { return &x; }
    const f32* data() const noexcept { return &x; }

    constexpr Vec2 operator+() const noexcept { return *this; }
    constexpr Vec2 operator-() const noexcept { return {-x, -y}; }
    constexpr Vec2 operator+(Vec2 r) const noexcept { return {x + r.x, y + r.y}; }
    constexpr Vec2 operator-(Vec2 r) const noexcept { return {x - r.x, y - r.y}; }
    constexpr Vec2 operator*(Vec2 r) const noexcept { return {x * r.x, y * r.y}; }
    constexpr Vec2 operator/(Vec2 r) const noexcept { return {x / r.x, y / r.y}; }
    constexpr Vec2 operator*(f32 s) const noexcept { return {x * s, y * s}; }
    constexpr Vec2 operator/(f32 s) const noexcept { return {x / s, y / s}; }

    constexpr Vec2& operator+=(Vec2 r) noexcept { x += r.x; y += r.y; return *this; }
    constexpr Vec2& operator-=(Vec2 r) noexcept { x -= r.x; y -= r.y; return *this; }
    constexpr Vec2& operator*=(f32 s) noexcept { x *= s; y *= s; return *this; }
    constexpr Vec2& operator/=(f32 s) noexcept { x /= s; y /= s; return *this; }
    constexpr bool operator==(const Vec2&) const noexcept = default;
};

constexpr Vec2 operator*(f32 s, Vec2 v) noexcept { return {s * v.x, s * v.y}; }

struct Vec3 {
    f32 x{0.0f};
    f32 y{0.0f};
    f32 z{0.0f};

    constexpr Vec3() noexcept = default;
    constexpr Vec3(f32 vx, f32 vy, f32 vz) noexcept : x(vx), y(vy), z(vz) {}
    constexpr explicit Vec3(f32 scalar) noexcept : x(scalar), y(scalar), z(scalar) {}

    static constexpr Vec3 zero() noexcept { return {0.0f, 0.0f, 0.0f}; }
    static constexpr Vec3 one() noexcept { return {1.0f, 1.0f, 1.0f}; }
    static constexpr Vec3 unit_x() noexcept { return {1.0f, 0.0f, 0.0f}; }
    static constexpr Vec3 unit_y() noexcept { return {0.0f, 1.0f, 0.0f}; }
    static constexpr Vec3 unit_z() noexcept { return {0.0f, 0.0f, 1.0f}; }
// 右手 Y-up 坐标系方向约定
    static constexpr Vec3 right() noexcept { return {1.0f, 0.0f, 0.0f}; }
    static constexpr Vec3 left() noexcept { return {-1.0f, 0.0f, 0.0f}; }
    static constexpr Vec3 up() noexcept { return {0.0f, 1.0f, 0.0f}; }
    static constexpr Vec3 down() noexcept { return {0.0f, -1.0f, 0.0f}; }
    static constexpr Vec3 forward() noexcept { return {0.0f, 0.0f, -1.0f}; }
    static constexpr Vec3 backward() noexcept { return {0.0f, 0.0f, 1.0f}; }

    constexpr f32& operator[](usize i) noexcept { return i == 0 ? x : (i == 1 ? y : z); }
    constexpr const f32& operator[](usize i) const noexcept { return i == 0 ? x : (i == 1 ? y : z); }
    f32* data() noexcept { return &x; }
    const f32* data() const noexcept { return &x; }

    constexpr Vec3 operator+() const noexcept { return *this; }
    constexpr Vec3 operator-() const noexcept { return {-x, -y, -z}; }
    constexpr Vec3 operator+(Vec3 r) const noexcept { return {x + r.x, y + r.y, z + r.z}; }
    constexpr Vec3 operator-(Vec3 r) const noexcept { return {x - r.x, y - r.y, z - r.z}; }
    constexpr Vec3 operator*(Vec3 r) const noexcept { return {x * r.x, y * r.y, z * r.z}; }
    constexpr Vec3 operator/(Vec3 r) const noexcept { return {x / r.x, y / r.y, z / r.z}; }
    constexpr Vec3 operator*(f32 s) const noexcept { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator/(f32 s) const noexcept { return {x / s, y / s, z / s}; }

    constexpr Vec3& operator+=(Vec3 r) noexcept { x += r.x; y += r.y; z += r.z; return *this; }
    constexpr Vec3& operator-=(Vec3 r) noexcept { x -= r.x; y -= r.y; z -= r.z; return *this; }
    constexpr Vec3& operator*=(f32 s) noexcept { x *= s; y *= s; z *= s; return *this; }
    constexpr Vec3& operator/=(f32 s) noexcept { x /= s; y /= s; z /= s; return *this; }
    constexpr bool operator==(const Vec3&) const noexcept = default;
};

constexpr Vec3 operator*(f32 s, Vec3 v) noexcept { return {s * v.x, s * v.y, s * v.z}; }

struct Vec4 {
    f32 x{0.0f};
    f32 y{0.0f};
    f32 z{0.0f};
    f32 w{0.0f};

    constexpr Vec4() noexcept = default;
    constexpr Vec4(f32 vx, f32 vy, f32 vz, f32 vw) noexcept : x(vx), y(vy), z(vz), w(vw) {}
    constexpr Vec4(Vec3 v, f32 vw) noexcept : x(v.x), y(v.y), z(v.z), w(vw) {}
    constexpr explicit Vec4(f32 scalar) noexcept : x(scalar), y(scalar), z(scalar), w(scalar) {}

    static constexpr Vec4 zero() noexcept { return {0.0f, 0.0f, 0.0f, 0.0f}; }
    static constexpr Vec4 one() noexcept { return {1.0f, 1.0f, 1.0f, 1.0f}; }

    constexpr Vec3 xyz() const noexcept { return {x, y, z}; }

    constexpr f32& operator[](usize i) noexcept {
        return i == 0 ? x : (i == 1 ? y : (i == 2 ? z : w));
    }
    constexpr const f32& operator[](usize i) const noexcept {
        return i == 0 ? x : (i == 1 ? y : (i == 2 ? z : w));
    }
    f32* data() noexcept { return &x; }
    const f32* data() const noexcept { return &x; }

    constexpr Vec4 operator+() const noexcept { return *this; }
    constexpr Vec4 operator-() const noexcept { return {-x, -y, -z, -w}; }
    constexpr Vec4 operator+(Vec4 r) const noexcept { return {x + r.x, y + r.y, z + r.z, w + r.w}; }
    constexpr Vec4 operator-(Vec4 r) const noexcept { return {x - r.x, y - r.y, z - r.z, w - r.w}; }
    constexpr Vec4 operator*(Vec4 r) const noexcept { return {x * r.x, y * r.y, z * r.z, w * r.w}; }
    constexpr Vec4 operator/(Vec4 r) const noexcept { return {x / r.x, y / r.y, z / r.z, w / r.w}; }
    constexpr Vec4 operator*(f32 s) const noexcept { return {x * s, y * s, z * s, w * s}; }
    constexpr Vec4 operator/(f32 s) const noexcept { return {x / s, y / s, z / s, w / s}; }

    constexpr Vec4& operator+=(Vec4 r) noexcept { x += r.x; y += r.y; z += r.z; w += r.w; return *this; }
    constexpr Vec4& operator-=(Vec4 r) noexcept { x -= r.x; y -= r.y; z -= r.z; w -= r.w; return *this; }
    constexpr Vec4& operator*=(f32 s) noexcept { x *= s; y *= s; z *= s; w *= s; return *this; }
    constexpr Vec4& operator/=(f32 s) noexcept { x /= s; y /= s; z /= s; w /= s; return *this; }
    constexpr bool operator==(const Vec4&) const noexcept = default;
};

constexpr Vec4 operator*(f32 s, Vec4 v) noexcept { return {s * v.x, s * v.y, s * v.z, s * v.w}; }

static_assert(std::is_trivially_copyable_v<Vec2> && sizeof(Vec2) == 8);
static_assert(std::is_trivially_copyable_v<Vec3> && sizeof(Vec3) == 12);
static_assert(std::is_trivially_copyable_v<Vec4> && sizeof(Vec4) == 16);

// 点积 / 模长 / 距离 / 叉积
constexpr f32 dot(Vec2 a, Vec2 b) noexcept { return a.x * b.x + a.y * b.y; }
constexpr f32 dot(Vec3 a, Vec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
constexpr f32 dot(Vec4 a, Vec4 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }

constexpr f32 length_sq(Vec2 v) noexcept { return dot(v, v); }
constexpr f32 length_sq(Vec3 v) noexcept { return dot(v, v); }
constexpr f32 length_sq(Vec4 v) noexcept { return dot(v, v); }

inline f32 length(Vec2 v) noexcept { return std::sqrt(length_sq(v)); }
inline f32 length(Vec3 v) noexcept { return std::sqrt(length_sq(v)); }
inline f32 length(Vec4 v) noexcept { return std::sqrt(length_sq(v)); }

inline Vec2 normalize(Vec2 v) noexcept { return v / length(v); }
inline Vec3 normalize(Vec3 v) noexcept { return v / length(v); }
inline Vec4 normalize(Vec4 v) noexcept { return v / length(v); }

inline Vec2 normalize_safe(Vec2 v, Vec2 fallback = Vec2::zero()) noexcept {
    const f32 len_sq = length_sq(v);
    return len_sq > kEpsilon * kEpsilon ? (v / std::sqrt(len_sq)) : fallback;
}
inline Vec3 normalize_safe(Vec3 v, Vec3 fallback = Vec3::zero()) noexcept {
    const f32 len_sq = length_sq(v);
    return len_sq > kEpsilon * kEpsilon ? (v / std::sqrt(len_sq)) : fallback;
}
inline Vec4 normalize_safe(Vec4 v, Vec4 fallback = Vec4::zero()) noexcept {
    const f32 len_sq = length_sq(v);
    return len_sq > kEpsilon * kEpsilon ? (v / std::sqrt(len_sq)) : fallback;
}

constexpr f32 distance_sq(Vec2 a, Vec2 b) noexcept { return length_sq(a - b); }
constexpr f32 distance_sq(Vec3 a, Vec3 b) noexcept { return length_sq(a - b); }
inline f32 distance(Vec2 a, Vec2 b) noexcept { return length(a - b); }
inline f32 distance(Vec3 a, Vec3 b) noexcept { return length(a - b); }

constexpr Vec3 cross(Vec3 a, Vec3 b) noexcept {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

constexpr Vec2 lerp(Vec2 a, Vec2 b, f32 t) noexcept { return a + (b - a) * t; }
constexpr Vec3 lerp(Vec3 a, Vec3 b, f32 t) noexcept { return a + (b - a) * t; }
constexpr Vec4 lerp(Vec4 a, Vec4 b, f32 t) noexcept { return a + (b - a) * t; }

constexpr Vec2 min(Vec2 a, Vec2 b) noexcept { return {std::min(a.x, b.x), std::min(a.y, b.y)}; }
constexpr Vec3 min(Vec3 a, Vec3 b) noexcept { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
constexpr Vec2 max(Vec2 a, Vec2 b) noexcept { return {std::max(a.x, b.x), std::max(a.y, b.y)}; }
constexpr Vec3 max(Vec3 a, Vec3 b) noexcept { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }

constexpr Vec2 abs(Vec2 v) noexcept { return {v.x < 0 ? -v.x : v.x, v.y < 0 ? -v.y : v.y}; }
constexpr Vec3 abs(Vec3 v) noexcept { return {v.x < 0 ? -v.x : v.x, v.y < 0 ? -v.y : v.y, v.z < 0 ? -v.z : v.z}; }

constexpr Vec2 clamp(Vec2 v, Vec2 lo, Vec2 hi) noexcept {
    return {clamp(v.x, lo.x, hi.x), clamp(v.y, lo.y, hi.y)};
}
constexpr Vec3 clamp(Vec3 v, Vec3 lo, Vec3 hi) noexcept {
    return {clamp(v.x, lo.x, hi.x), clamp(v.y, lo.y, hi.y), clamp(v.z, lo.z, hi.z)};
}

constexpr Vec3 reflect(Vec3 incident, Vec3 normal) noexcept {
    return incident - 2.0f * dot(incident, normal) * normal;
}

constexpr Vec3 project(Vec3 v, Vec3 onto) noexcept {
    const f32 denom = length_sq(onto);
    return denom > kEpsilon * kEpsilon ? (dot(v, onto) / denom) * onto : Vec3::zero();
}

constexpr bool approx_eq(Vec2 a, Vec2 b, f32 eps = kEpsilon) noexcept {
    return approx_eq(a.x, b.x, eps) && approx_eq(a.y, b.y, eps);
}
constexpr bool approx_eq(Vec3 a, Vec3 b, f32 eps = kEpsilon) noexcept {
    return approx_eq(a.x, b.x, eps) && approx_eq(a.y, b.y, eps) && approx_eq(a.z, b.z, eps);
}
constexpr bool approx_eq(Vec4 a, Vec4 b, f32 eps = kEpsilon) noexcept {
    return approx_eq(a.x, b.x, eps) && approx_eq(a.y, b.y, eps) &&
           approx_eq(a.z, b.z, eps) && approx_eq(a.w, b.w, eps);
}

} // namespace vx::math
