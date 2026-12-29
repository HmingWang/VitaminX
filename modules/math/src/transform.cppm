// ============================================================================
// 模块分区：vx.math:transform（TRS 空间变换）
// 功能：封装平移（position）、四元数旋转（rotation）与缩放（scale），
//       提供矩阵生成、局部方向轴查询、父子层级复合、求逆以及 TRS 线性/球面插值。
// 核心接口：
//   Transform{position, rotation, scale}
//   identity(), to_mat4(), transform_point(), transform_vector()
//   forward(), right(), up(), combine(parent, child), inverse(), lerp(a, b, t)
// 用法：
//   import vx.math;
//   using namespace vx::math;
//   Transform parent{{0, 2, 0}, Quat::identity(), Vec3::one()};
//   Transform child{{1, 0, 0}, Quat::identity(), Vec3::one()};
//   Transform world = Transform::combine(parent, child);
// ============================================================================
export module vx.math:transform;

import std;
import vx.core;
import :scalar;
import :vec;
import :mat;
import :quat;

export namespace vx::math {

struct Transform {
    Vec3 position{Vec3::zero()};
    Quat rotation{Quat::identity()};
    Vec3 scale{Vec3::one()};

    static constexpr Transform identity() noexcept { return {}; }

    constexpr Mat4 to_mat4() const noexcept {
        return Mat4::translation(position) * rotation.to_mat4() * Mat4::scale(scale);
    }

    constexpr Vec3 transform_point(Vec3 p) const noexcept {
        return position + rotation.rotate(p * scale);
    }

    constexpr Vec3 transform_vector(Vec3 v) const noexcept {
        return rotation.rotate(v * scale);
    }

    constexpr Vec3 forward() const noexcept { return rotation.rotate(Vec3::forward()); }
    constexpr Vec3 right() const noexcept { return rotation.rotate(Vec3::right()); }
    constexpr Vec3 up() const noexcept { return rotation.rotate(Vec3::up()); }

    static constexpr Transform combine(const Transform& parent, const Transform& child) noexcept {
        return Transform{
            .position = parent.position + parent.rotation.rotate(child.position * parent.scale),
            .rotation = parent.rotation * child.rotation,
            .scale = parent.scale * child.scale,
        };
    }

    constexpr Transform inverse() const noexcept {
        const Quat inv_rot = rotation.inverse();
        const Vec3 inv_scale{
            approx_eq(scale.x, 0.0f) ? 0.0f : 1.0f / scale.x,
            approx_eq(scale.y, 0.0f) ? 0.0f : 1.0f / scale.y,
            approx_eq(scale.z, 0.0f) ? 0.0f : 1.0f / scale.z,
        };
        const Vec3 inv_pos = inv_rot.rotate(-position) * inv_scale;
        return Transform{inv_pos, inv_rot, inv_scale};
    }

    static inline Transform lerp(const Transform& a, const Transform& b, f32 t) noexcept {
        return Transform{
            .position = math::lerp(a.position, b.position, t),
            .rotation = slerp(a.rotation, b.rotation, t),
            .scale = math::lerp(a.scale, b.scale, t),
        };
    }
};

} // namespace vx::math
