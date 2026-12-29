// ============================================================================
// 模块分区：vx.physics:narrowphase（窄相碰撞检测与形状射线求交）
// 功能：实现球体（Sphere）、轴对齐盒（Box）与 Y 轴胶囊（Capsule）全部 6 组
//       对称碰撞检测（统一约定法线从 A 指向 B），以及精确形状射线检测与表面法线计算。
// 核心接口：
//   ContactManifold{normal, point, penetration}
//   RaycastHit{body, entity, distance, point, normal}
//   collide_sphere_sphere, collide_box_box, collide_sphere_box
//   collide_capsule_sphere, collide_capsule_capsule, collide_capsule_box
//   collide_shapes(a, pos_a, b, pos_b)
//   raycast_shape(ray, max_distance, shape, world_pos)
// 用法：
//   import vx.physics;
//   auto hit = vx::physics::collide_shapes(shape_a, pos_a, shape_b, pos_b);
//   if (hit) { /* hit->normal 从 A 指向 B，深度 hit->penetration */ }
// ============================================================================
export module vx.physics:narrowphase;

import std;
import vx.core;
import vx.math;
import vx.ecs;
import :shapes;

export namespace vx::physics {

// 接触流形：normal 始终为单位向量且方向从 A 指向 B
struct ContactManifold {
    math::Vec3 normal{math::Vec3::up()};
    math::Vec3 point{math::Vec3::zero()};
    f32 penetration{0.0f};
};

// 射线检测命中结果
struct RaycastHit {
    BodyHandle body{BodyHandle::invalid()};
    ecs::Entity entity{ecs::Entity::invalid()};
    f32 distance{0.0f};
    math::Vec3 point{math::Vec3::zero()};
    math::Vec3 normal{math::Vec3::up()};
};

// 6 组对称窄相检测
std::optional<ContactManifold> collide_sphere_sphere(
    const ColliderShape& a, math::Vec3 pos_a,
    const ColliderShape& b, math::Vec3 pos_b) noexcept;

std::optional<ContactManifold> collide_box_box(
    const ColliderShape& a, math::Vec3 pos_a,
    const ColliderShape& b, math::Vec3 pos_b) noexcept;

std::optional<ContactManifold> collide_sphere_box(
    const ColliderShape& sphere, math::Vec3 pos_sphere,
    const ColliderShape& box, math::Vec3 pos_box) noexcept;

std::optional<ContactManifold> collide_capsule_sphere(
    const ColliderShape& capsule, math::Vec3 pos_capsule,
    const ColliderShape& sphere, math::Vec3 pos_sphere) noexcept;

std::optional<ContactManifold> collide_capsule_capsule(
    const ColliderShape& a, math::Vec3 pos_a,
    const ColliderShape& b, math::Vec3 pos_b) noexcept;

std::optional<ContactManifold> collide_capsule_box(
    const ColliderShape& capsule, math::Vec3 pos_capsule,
    const ColliderShape& box, math::Vec3 pos_box) noexcept;

// 统一窄相分派入口（自动保持法线从 A 指向 B）
std::optional<ContactManifold> collide_shapes(
    const ColliderShape& a, math::Vec3 pos_a,
    const ColliderShape& b, math::Vec3 pos_b) noexcept;

// 精确形状射线求交（返回命中距离、交点与外法线）
std::optional<RaycastHit> raycast_shape(
    const math::Ray& ray,
    f32 max_distance,
    const ColliderShape& shape,
    math::Vec3 world_pos) noexcept;

} // namespace vx::physics
