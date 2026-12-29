// ============================================================================
// 模块分区：vx.math:geometry（基础几何体与相交测试）
// 功能：提供射线、平面、轴对齐包围盒（AABB）、包围球与 6 面视锥体（适配 [0, 1] 深度），
//       内置射线-平面/球/AABB/三角形（Möller-Trumbore）精确求交函数。
// 核心接口：
//   Ray, Plane, Aabb（empty/from_center_extents/expand/merge/transformed）
//   Sphere, Frustum（from_view_projection_zo/contains_point/intersects_sphere/intersects_aabb）
//   intersect_ray_plane, intersect_ray_sphere, intersect_ray_aabb, intersect_ray_triangle
// 用法：
//   import vx.math;
//   using namespace vx::math;
//   Ray ray{{0, 0, 5}, Vec3::forward()};
//   Sphere s{Vec3::zero(), 1.0f};
//   if (auto t = intersect_ray_sphere(ray, s)) { Vec3 hit = ray.at(*t); }
// ============================================================================
export module vx.math:geometry;

import std;
import vx.core;
import :scalar;
import :vec;
import :mat;

export namespace vx::math {

struct Ray {
    Vec3 origin{Vec3::zero()};
    Vec3 direction{Vec3::forward()};

    constexpr Vec3 at(f32 t) const noexcept { return origin + direction * t; }
};

// 平面方程：dot(normal, p) + distance == 0
struct Plane {
    Vec3 normal{Vec3::up()};
    f32 distance{0.0f};

    static constexpr Plane from_point_normal(Vec3 point, Vec3 n) noexcept {
        return {n, -dot(n, point)};
    }

    constexpr f32 signed_distance(Vec3 p) const noexcept {
        return dot(normal, p) + distance;
    }

    inline Plane normalized() const noexcept {
        const f32 len = length(normal);
        if (len <= kEpsilon) {
            return *this;
        }
        return {normal / len, distance / len};
    }
};

struct Aabb {
    Vec3 min{std::numeric_limits<f32>::max()};
    Vec3 max{std::numeric_limits<f32>::lowest()};

    static constexpr Aabb empty() noexcept { return {}; }

    static constexpr Aabb from_center_extents(Vec3 center, Vec3 half_extents) noexcept {
        return {center - half_extents, center + half_extents};
    }

    constexpr bool is_valid() const noexcept {
        return min.x <= max.x && min.y <= max.y && min.z <= max.z;
    }

    constexpr Vec3 center() const noexcept { return (min + max) * 0.5f; }
    constexpr Vec3 extents() const noexcept { return (max - min) * 0.5f; }
    constexpr Vec3 size() const noexcept { return max - min; }

    constexpr void expand(Vec3 point) noexcept {
        min = math::min(min, point);
        max = math::max(max, point);
    }

    constexpr void merge(const Aabb& other) noexcept {
        if (!other.is_valid()) {
            return;
        }
        min = math::min(min, other.min);
        max = math::max(max, other.max);
    }

    constexpr bool contains(Vec3 point) const noexcept {
        return point.x >= min.x && point.x <= max.x &&
               point.y >= min.y && point.y <= max.y &&
               point.z >= min.z && point.z <= max.z;
    }

    constexpr bool intersects(const Aabb& other) const noexcept {
        return min.x <= other.max.x && max.x >= other.min.x &&
               min.y <= other.max.y && max.y >= other.min.y &&
               min.z <= other.max.z && max.z >= other.min.z;
    }

    constexpr Aabb transformed(const Mat4& m) const noexcept {
        if (!is_valid()) {
            return empty();
        }
        const Vec3 c = center();
        const Vec3 e = extents();
        const Vec3 new_c = m.transform_point(c);
        const Vec3 new_e{
            abs_f32(m[0].x) * e.x + abs_f32(m[1].x) * e.y + abs_f32(m[2].x) * e.z,
            abs_f32(m[0].y) * e.x + abs_f32(m[1].y) * e.y + abs_f32(m[2].y) * e.z,
            abs_f32(m[0].z) * e.x + abs_f32(m[1].z) * e.y + abs_f32(m[2].z) * e.z,
        };
        return from_center_extents(new_c, new_e);
    }
};

struct Sphere {
    Vec3 center{Vec3::zero()};
    f32 radius{0.0f};

    constexpr bool contains(Vec3 point) const noexcept {
        return distance_sq(center, point) <= radius * radius;
    }

    constexpr bool intersects(const Sphere& other) const noexcept {
        const f32 r = radius + other.radius;
        return distance_sq(center, other.center) <= r * r;
    }

    constexpr bool intersects(const Aabb& box) const noexcept {
        const Vec3 closest = clamp(center, box.min, box.max);
        return distance_sq(center, closest) <= radius * radius;
    }
};

// 从列主序 VP 矩阵（Z 范围 [0, 1]）提取 6 个朝内的视锥裁剪平面
struct Frustum {
    enum PlaneIndex : usize {
        Left = 0,
        Right = 1,
        Bottom = 2,
        Top = 3,
        Near = 4,
        Far = 5,
    };

    std::array<Plane, 6> planes{};

    static inline Frustum from_view_projection_zo(const Mat4& vp) noexcept {
        const auto row = [&](usize r) -> Vec4 {
            return {vp[0][r], vp[1][r], vp[2][r], vp[3][r]};
        };
        const auto to_plane = [](Vec4 eq) -> Plane {
            return Plane{eq.xyz(), eq.w}.normalized();
        };

        const Vec4 r0 = row(0);
        const Vec4 r1 = row(1);
        const Vec4 r2 = row(2);
        const Vec4 r3 = row(3);

        Frustum f;
        f.planes[Left] = to_plane(r3 + r0);
        f.planes[Right] = to_plane(r3 - r0);
        f.planes[Bottom] = to_plane(r3 + r1);
        f.planes[Top] = to_plane(r3 - r1);
        f.planes[Near] = to_plane(r2);
        f.planes[Far] = to_plane(r3 - r2);
        return f;
    }

    constexpr bool contains_point(Vec3 point) const noexcept {
        for (const auto& p : planes) {
            if (p.signed_distance(point) < 0.0f) {
                return false;
            }
        }
        return true;
    }

    constexpr bool intersects_sphere(const Sphere& sphere) const noexcept {
        for (const auto& p : planes) {
            if (p.signed_distance(sphere.center) < -sphere.radius) {
                return false;
            }
        }
        return true;
    }

    constexpr bool intersects_aabb(const Aabb& box) const noexcept {
        if (!box.is_valid()) {
            return false;
        }
        for (const auto& p : planes) {
            const Vec3 positive{
                p.normal.x >= 0.0f ? box.max.x : box.min.x,
                p.normal.y >= 0.0f ? box.max.y : box.min.y,
                p.normal.z >= 0.0f ? box.max.z : box.min.z,
            };
            if (p.signed_distance(positive) < 0.0f) {
                return false;
            }
        }
        return true;
    }
};

constexpr std::optional<f32> intersect_ray_plane(const Ray& ray, const Plane& plane) noexcept {
    const f32 denom = dot(plane.normal, ray.direction);
    if (approx_eq(denom, 0.0f)) {
        return std::nullopt;
    }
    const f32 t = -(dot(plane.normal, ray.origin) + plane.distance) / denom;
    return t >= 0.0f ? std::optional<f32>{t} : std::nullopt;
}

inline std::optional<f32> intersect_ray_sphere(const Ray& ray, const Sphere& sphere) noexcept {
    const Vec3 oc = ray.origin - sphere.center;
    const f32 a = dot(ray.direction, ray.direction);
    const f32 half_b = dot(oc, ray.direction);
    const f32 c = dot(oc, oc) - sphere.radius * sphere.radius;
    const f32 disc = half_b * half_b - a * c;
    if (disc < 0.0f) {
        return std::nullopt;
    }
    const f32 sqrt_d = std::sqrt(disc);
    f32 t = (-half_b - sqrt_d) / a;
    if (t < 0.0f) {
        t = (-half_b + sqrt_d) / a;
    }
    return t >= 0.0f ? std::optional<f32>{t} : std::nullopt;
}

constexpr std::optional<f32> intersect_ray_aabb(const Ray& ray, const Aabb& box) noexcept {
    if (!box.is_valid()) {
        return std::nullopt;
    }
    f32 t_min = 0.0f;
    f32 t_max = std::numeric_limits<f32>::max();

    for (usize i = 0; i < 3; ++i) {
        const f32 dir = ray.direction[i];
        const f32 orig = ray.origin[i];
        if (approx_eq(dir, 0.0f)) {
            if (orig < box.min[i] || orig > box.max[i]) {
                return std::nullopt;
            }
        } else {
            const f32 inv = 1.0f / dir;
            f32 t1 = (box.min[i] - orig) * inv;
            f32 t2 = (box.max[i] - orig) * inv;
            if (t1 > t2) {
                std::swap(t1, t2);
            }
            t_min = std::max(t_min, t1);
            t_max = std::min(t_max, t2);
            if (t_min > t_max) {
                return std::nullopt;
            }
        }
    }
    return t_min >= 0.0f ? std::optional<f32>{t_min} : std::nullopt;
}

// Möller-Trumbore 射线与三角形求交算法
constexpr std::optional<f32> intersect_ray_triangle(
    const Ray& ray,
    Vec3 v0,
    Vec3 v1,
    Vec3 v2) noexcept {
    const Vec3 edge1 = v1 - v0;
    const Vec3 edge2 = v2 - v0;
    const Vec3 h = cross(ray.direction, edge2);
    const f32 det = dot(edge1, h);
    if (approx_eq(det, 0.0f)) {
        return std::nullopt;
    }
    const f32 inv_det = 1.0f / det;
    const Vec3 s = ray.origin - v0;
    const f32 u = inv_det * dot(s, h);
    if (u < 0.0f || u > 1.0f) {
        return std::nullopt;
    }
    const Vec3 q = cross(s, edge1);
    const f32 v = inv_det * dot(ray.direction, q);
    if (v < 0.0f || (u + v) > 1.0f) {
        return std::nullopt;
    }
    const f32 t = inv_det * dot(edge2, q);
    return t >= 0.0f ? std::optional<f32>{t} : std::nullopt;
}

} // namespace vx::math
