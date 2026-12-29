module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.reflect;
import vx.ecs;

namespace vx::engine {

math::Mat4 CameraComponent::projection_matrix(f32 aspect, bool apply_vulkan_y_flip) const noexcept {
    const f32 safe_aspect = aspect > math::kEpsilon ? aspect : 1.0f;
    math::Mat4 proj = math::Mat4::identity();
    if (projection == ProjectionType::Perspective) {
        proj = math::Mat4::perspective_rh_zo(
            math::to_radians(fov_y_deg), safe_aspect, near_plane, far_plane);
    } else {
        const f32 half_h = ortho_size;
        const f32 half_w = ortho_size * safe_aspect;
        proj = math::Mat4::ortho_rh_zo(
            -half_w, half_w, -half_h, half_h, near_plane, far_plane);
    }
    // Vulkan 裁剪空间 Y 轴向下，按需翻转投影矩阵 Y 分量
    if (apply_vulkan_y_flip && flip_y_for_vulkan) {
        proj[1].y = -proj[1].y;
    }
    return proj;
}

math::Mat4 CameraComponent::view_matrix(const math::Mat4& world_matrix) noexcept {
    if (auto inv = world_matrix.inverse(); inv.has_value()) {
        return *inv;
    }
    return math::Mat4::identity();
}

void register_builtin_components(reflect::TypeRegistry& registry) {
    registry.register_type<NameComponent>("vx::engine::NameComponent")
        .property("name", &NameComponent::name);

    registry.register_type<CameraComponent>("vx::engine::CameraComponent")
        .property("fov_y_deg", &CameraComponent::fov_y_deg)
        .property("ortho_size", &CameraComponent::ortho_size)
        .property("near_plane", &CameraComponent::near_plane)
        .property("far_plane", &CameraComponent::far_plane)
        .property("flip_y_for_vulkan", &CameraComponent::flip_y_for_vulkan)
        .property("primary", &CameraComponent::primary);

    registry.register_type<MeshRendererComponent>("vx::engine::MeshRendererComponent")
        .property("visible", &MeshRendererComponent::visible);

    registry.register_type<PointLightComponent>("vx::engine::PointLightComponent")
        .property("intensity", &PointLightComponent::intensity)
        .property("range", &PointLightComponent::range)
        .property("enabled", &PointLightComponent::enabled);

    registry.register_type<RigidBodyComponent>("vx::engine::RigidBodyComponent")
        .property("mass", &RigidBodyComponent::mass)
        .property("linear_damping", &RigidBodyComponent::linear_damping)
        .property("gravity_scale", &RigidBodyComponent::gravity_scale)
        .property("is_trigger", &RigidBodyComponent::is_trigger);

    registry.register_type<VelocityComponent>("vx::engine::VelocityComponent")
        .property("linear", &VelocityComponent::linear)
        .property("angular_euler", &VelocityComponent::angular_euler);
}

} // namespace vx::engine
