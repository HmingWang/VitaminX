// ============================================================================
// 模块分区：vx.physics:shapes（碰撞形状与刚体状态）
// 功能：定义强类型刚体句柄、Sphere/Box/Capsule（Y 轴胶囊）碰撞体工厂与世界
//       AABB 计算，以及刚体类型、弹性/摩擦材质与完整物理状态结构体。
// 核心接口：
//   BodyHandleTag, BodyHandle（vx::Handle<BodyHandleTag>）
//   ShapeType（Sphere/Box/Capsule）, ColliderShape（make_*/compute_world_aabb）
//   BodyType（Static/Kinematic/Dynamic）, PhysicsMaterial, BodyState
// 用法：
//   import vx.physics;
//   auto box = vx::physics::ColliderShape::make_box({1.0f, 0.5f, 1.0f});
//   auto bounds = box.compute_world_aabb({0.0f, 1.0f, 0.0f});
// ============================================================================
export module vx.physics:shapes;

import std;
import vx.core;
import vx.math;
import vx.ecs;

export namespace vx::physics {

// 强类型刚体句柄
struct BodyHandleTag {};
using BodyHandle = Handle<BodyHandleTag>;

// 碰撞形状类型
enum class ShapeType : u8 {
    Sphere = 0,
    Box,
    Capsule,
};

// 碰撞体形状描述（Capsule 沿本地 +Y 轴对齐，两端半球中心距为 2 * half_height）
struct ColliderShape {
    ShapeType type{ShapeType::Sphere};
    math::Vec3 center_offset{math::Vec3::zero()};
    math::Vec3 half_extents{0.5f, 0.5f, 0.5f};
    f32 radius{0.5f};
    f32 half_height{0.5f};

    static constexpr ColliderShape make_sphere(f32 r, math::Vec3 offset = math::Vec3::zero()) noexcept {
        ColliderShape s{};
        s.type = ShapeType::Sphere;
        s.center_offset = offset;
        s.radius = r > 0.001f ? r : 0.001f;
        return s;
    }

    static constexpr ColliderShape make_box(math::Vec3 half_ext, math::Vec3 offset = math::Vec3::zero()) noexcept {
        ColliderShape s{};
        s.type = ShapeType::Box;
        s.center_offset = offset;
        s.half_extents = {
            half_ext.x > 0.001f ? half_ext.x : 0.001f,
            half_ext.y > 0.001f ? half_ext.y : 0.001f,
            half_ext.z > 0.001f ? half_ext.z : 0.001f,
        };
        return s;
    }

    static constexpr ColliderShape make_capsule(
        f32 r,
        f32 half_h,
        math::Vec3 offset = math::Vec3::zero()) noexcept {
        ColliderShape s{};
        s.type = ShapeType::Capsule;
        s.center_offset = offset;
        s.radius = r > 0.001f ? r : 0.001f;
        s.half_height = half_h >= 0.0f ? half_h : 0.0f;
        return s;
    }

    // 计算当前形状在世界坐标下的轴对齐包围盒（AABB）
    constexpr math::Aabb compute_world_aabb(
        math::Vec3 world_pos,
        math::Vec3 world_scale = math::Vec3::one()) const noexcept {
        const math::Vec3 abs_scale{
            math::abs_f32(world_scale.x),
            math::abs_f32(world_scale.y),
            math::abs_f32(world_scale.z),
        };
        const math::Vec3 center = world_pos + center_offset * abs_scale;
        switch (type) {
        case ShapeType::Sphere: {
            const f32 max_s = std::max({abs_scale.x, abs_scale.y, abs_scale.z});
            const f32 r = radius * max_s;
            return math::Aabb::from_center_extents(center, {r, r, r});
        }
        case ShapeType::Box:
            return math::Aabb::from_center_extents(center, half_extents * abs_scale);
        case ShapeType::Capsule: {
            const f32 r = radius * std::max(abs_scale.x, abs_scale.z);
            const f32 hy = half_height * abs_scale.y + r;
            return math::Aabb::from_center_extents(center, {r, hy, r});
        }
        }
        return math::Aabb::from_center_extents(center, {radius, radius, radius});
    }
};

// 刚体运动类型
enum class BodyType : u8 {
    Static = 0,
    Kinematic,
    Dynamic,
};

// 物理材质参数
struct PhysicsMaterial {
    f32 restitution{0.2f}; // 弹性恢复系数 [0, 1]
    f32 friction{0.5f};    // 摩擦系数 [0, +∞)
};

// 刚体完整状态
struct BodyState {
    BodyType type{BodyType::Dynamic};
    ColliderShape shape{ColliderShape::make_sphere(0.5f)};
    PhysicsMaterial material{};
    math::Vec3 position{math::Vec3::zero()};
    math::Vec3 linear_velocity{math::Vec3::zero()};
    math::Vec3 force_accum{math::Vec3::zero()};
    f32 mass{1.0f};
    f32 inv_mass{1.0f};
    f32 linear_damping{0.02f};
    f32 gravity_scale{1.0f};
    u32 layer_mask{0xFFFFFFFFu};
    bool is_trigger{false};
    ecs::Entity user_entity{ecs::Entity::invalid()};

    void set_mass(f32 new_mass) noexcept {
        mass = new_mass > 0.0f ? new_mass : 0.0f;
        sync_inv_mass();
    }

    void sync_inv_mass() noexcept {
        inv_mass = (type == BodyType::Dynamic && mass > 0.0f) ? (1.0f / mass) : 0.0f;
    }
};

} // namespace vx::physics
