module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.reflect;
import vx.ecs;
import vx.audio;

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

    registry.register_type<TransformComponent>("vx::engine::TransformComponent")
        .property<math::Vec3>(
            "position",
            [](const TransformComponent& tf) { return tf.local.position; },
            [](TransformComponent& tf, const math::Vec3& v) { tf.set_position(v); })
        .property<math::Vec3>(
            "scale",
            [](const TransformComponent& tf) { return tf.local.scale; },
            [](TransformComponent& tf, const math::Vec3& v) { tf.set_scale(v); });

    registry.register_type<CameraComponent>("vx::engine::CameraComponent")
        .property("fov_y_deg", &CameraComponent::fov_y_deg)
        .property("ortho_size", &CameraComponent::ortho_size)
        .property("near_plane", &CameraComponent::near_plane)
        .property("far_plane", &CameraComponent::far_plane)
        .property("flip_y_for_vulkan", &CameraComponent::flip_y_for_vulkan)
        .property("primary", &CameraComponent::primary);

    registry.register_type<MeshRendererComponent>("vx::engine::MeshRendererComponent")
        .property("visible", &MeshRendererComponent::visible)
        .property("tint", &MeshRendererComponent::tint)
        .property<f32>(
            "metallic",
            [](const MeshRendererComponent& mr) { return mr.material.metallic; },
            [](MeshRendererComponent& mr, const f32& v) { mr.material.metallic = v; })
        .property<f32>(
            "roughness",
            [](const MeshRendererComponent& mr) { return mr.material.roughness; },
            [](MeshRendererComponent& mr, const f32& v) { mr.material.roughness = v; })
        .property<f32>(
            "ao",
            [](const MeshRendererComponent& mr) { return mr.material.ao; },
            [](MeshRendererComponent& mr, const f32& v) { mr.material.ao = v; })
        .property<f32>(
            "emissive_strength",
            [](const MeshRendererComponent& mr) { return mr.material.emissive_strength; },
            [](MeshRendererComponent& mr, const f32& v) { mr.material.emissive_strength = v; })
        .property("normal_scale", &MeshRendererComponent::normal_scale);

    registry.register_type<PointLightComponent>("vx::engine::PointLightComponent")
        .property("color", &PointLightComponent::color)
        .property("intensity", &PointLightComponent::intensity)
        .property("range", &PointLightComponent::range)
        .property("enabled", &PointLightComponent::enabled);

    registry.register_type<RigidBodyComponent>("vx::engine::RigidBodyComponent")
        .property("mass", &RigidBodyComponent::mass)
        .property("linear_damping", &RigidBodyComponent::linear_damping)
        .property("gravity_scale", &RigidBodyComponent::gravity_scale)
        .property("is_trigger", &RigidBodyComponent::is_trigger);

    registry.register_type<AudioListenerComponent>("vx::engine::AudioListenerComponent")
        .property("primary", &AudioListenerComponent::primary);

    registry.register_type<AudioSourceComponent>("vx::engine::AudioSourceComponent")
        .property("clip_asset", &AudioSourceComponent::clip_asset)
        .property("volume", &AudioSourceComponent::volume)
        .property("pitch", &AudioSourceComponent::pitch)
        .property("looping", &AudioSourceComponent::looping)
        .property("spatial", &AudioSourceComponent::spatial)
        .property("play_on_start", &AudioSourceComponent::play_on_start)
        .property("min_distance", &AudioSourceComponent::min_distance)
        .property("max_distance", &AudioSourceComponent::max_distance);

    registry.register_type<VelocityComponent>("vx::engine::VelocityComponent")
        .property("linear", &VelocityComponent::linear)
        .property("angular_euler", &VelocityComponent::angular_euler);

    registry.register_type<ParticleEmitterComponent>("vx::engine::ParticleEmitterComponent")
        .property("enabled", &ParticleEmitterComponent::enabled)
        .property("emit_rate", &ParticleEmitterComponent::emit_rate)
        .property("spread", &ParticleEmitterComponent::spread)
        .property("start_size", &ParticleEmitterComponent::start_size)
        .property("end_size", &ParticleEmitterComponent::end_size)
        .property("base_velocity", &ParticleEmitterComponent::base_velocity)
        .property("gravity", &ParticleEmitterComponent::gravity)
        .property("start_color", &ParticleEmitterComponent::start_color)
        .property("end_color", &ParticleEmitterComponent::end_color);

    registry.register_type<ScriptComponent>("vx::engine::ScriptComponent")
        .property("script_path", &ScriptComponent::script_path)
        .property("enabled", &ScriptComponent::enabled);

    registry.register_type<BoneSocketComponent>("vx::engine::BoneSocketComponent")
        .property("target_name", &BoneSocketComponent::target_name)
        .property("bone_name", &BoneSocketComponent::bone_name)
        .property("local_offset", &BoneSocketComponent::local_offset)
        .property("local_euler_deg", &BoneSocketComponent::local_euler_deg)
        .property("enabled", &BoneSocketComponent::enabled);

    registry.register_type<NavAgentComponent>("vx::engine::NavAgentComponent")
        .property("enabled", &NavAgentComponent::enabled)
        .property("move_speed", &NavAgentComponent::move_speed)
        .property("arrival_radius", &NavAgentComponent::arrival_radius)
        .property("loop_patrol", &NavAgentComponent::loop_patrol)
        .property("target_position", &NavAgentComponent::target_position);
}

} // namespace vx::engine
