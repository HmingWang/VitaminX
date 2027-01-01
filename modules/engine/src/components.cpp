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

SurfaceShadingModel classify_character_shading_model(
    std::string_view material_name,
    f32 metallic_factor) noexcept {
    if (material_name.empty()) {
        return SurfaceShadingModel::Standard;
    }
    std::string lower;
    lower.reserve(material_name.size());
    for (char c : material_name) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    auto has_any = [&](std::initializer_list<std::string_view> tokens) noexcept {
        for (const auto tok : tokens) {
            if (lower.find(tok) != std::string::npos) {
                return true;
            }
        }
        return false;
    };

    // 1. 头发 / 眉毛 / 睫毛（排除发带、发卡等配饰）
    if (has_any({"hair", "eyebrow", "eyelash", "ponytail", "bangs", "fur"}) &&
        !has_any({"ribbon", "band", "pin", "clip", "ornament", "jewel"})) {
        return SurfaceShadingModel::Hair;
    }

    // 2. 眼球 / 虹膜 / 巩膜 / 角膜（排除眼影、眼线、眼镜）
    if (has_any({"eye", "iris", "sclera", "cornea"}) &&
        !has_any({"eyebrow", "eyelash", "eyeshadow", "eyeliner", "eyepatch", "glass"})) {
        return SurfaceShadingModel::Eye;
    }

    // 3. 皮肤（显式 skin/face，或低金属度的人体部位材质且排除服装/护甲/指甲/口腔/牙齿）
    const bool excluded_non_skin = has_any({
        "cloth", "skirt", "belt", "pant", "trouser", "short", "boot", "shoe",
        "sock", "stocking", "armor", "suit", "top", "shirt", "coat", "dress",
        "glove", "jewelry", "jewel", "nail", "mouth", "teeth", "tooth",
        "tongue", "cavity", "gum", "lash", "brow", "hair", "eye", "tear",
        "weapon", "sword", "metal", "iron", "steel", "gold", "wood", "stone",
    });
    if (!excluded_non_skin) {
        if (has_any({"skin", "face", "complexion"})) {
            return SurfaceShadingModel::Skin;
        }
        if (metallic_factor < 0.5f &&
            has_any({"head", "body", "arm", "leg", "torso", "limb", "neck", "hand"})) {
            return SurfaceShadingModel::Skin;
        }
    }

    // 4. 织物 / 丝绒 / 披风 / 长裙（低金属度且排除护甲/金属/皮革/鞋靴/发带/口腔等）
    const bool excluded_non_cloth = has_any({
        "metal", "armor", "iron", "steel", "gold", "leather", "boot", "shoe",
        "nail", "teeth", "tooth", "mouth", "tongue", "hair", "eye", "ribbon",
        "jewel", "weapon", "sword", "wood", "stone",
    });
    if (!excluded_non_cloth && metallic_factor < 0.35f &&
        has_any({"cloth", "fabric", "velvet", "silk", "skirt", "dress", "cape",
                 "coat", "robe", "tunic", "scarf", "shirt", "pants", "trouser",
                 "stocking", "sweater", "jacket", "cloak"})) {
        return SurfaceShadingModel::Cloth;
    }

    return SurfaceShadingModel::Standard;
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
        .property("enabled", &BoneSocketComponent::enabled)
        .property("follow_rotation", &BoneSocketComponent::follow_rotation);

    registry.register_type<CharacterControllerComponent>("vx::engine::CharacterControllerComponent")
        .property("enabled", &CharacterControllerComponent::enabled)
        .property("accept_input", &CharacterControllerComponent::accept_input)
        .property("capsule_radius", &CharacterControllerComponent::capsule_radius)
        .property("capsule_half_height", &CharacterControllerComponent::capsule_half_height)
        .property("max_slope_cos", &CharacterControllerComponent::max_slope_cos)
        .property("walk_speed", &CharacterControllerComponent::walk_speed)
        .property("run_speed", &CharacterControllerComponent::run_speed)
        .property("backward_speed", &CharacterControllerComponent::backward_speed)
        .property("strafe_speed", &CharacterControllerComponent::strafe_speed)
        .property("acceleration", &CharacterControllerComponent::acceleration)
        .property("deceleration", &CharacterControllerComponent::deceleration)
        .property("air_control", &CharacterControllerComponent::air_control)
        .property("jump_speed", &CharacterControllerComponent::jump_speed)
        .property("gravity_scale", &CharacterControllerComponent::gravity_scale)
        .property("coyote_time_sec", &CharacterControllerComponent::coyote_time_sec)
        .property("jump_buffer_sec", &CharacterControllerComponent::jump_buffer_sec)
        .property("turn_speed_rad", &CharacterControllerComponent::turn_speed_rad)
        .property("key_turn_speed_deg", &CharacterControllerComponent::key_turn_speed_deg)
        .property("model_yaw_offset_deg", &CharacterControllerComponent::model_yaw_offset_deg)
        .property("walk_threshold", &CharacterControllerComponent::walk_threshold)
        .property("run_threshold", &CharacterControllerComponent::run_threshold)
        .property("default_run", &CharacterControllerComponent::default_run)
        .property("walk_toggle", &CharacterControllerComponent::walk_toggle)
        .property("lock_air_momentum", &CharacterControllerComponent::lock_air_momentum)
        .property("drive_animator", &CharacterControllerComponent::drive_animator)
        .property("camera_relative_movement", &CharacterControllerComponent::camera_relative_movement)
        .property("idle_clip_name", &CharacterControllerComponent::idle_clip_name)
        .property("walk_clip_name", &CharacterControllerComponent::walk_clip_name)
        .property("run_clip_name", &CharacterControllerComponent::run_clip_name)
        .property("backward_clip_name", &CharacterControllerComponent::backward_clip_name)
        .property("swim_idle_clip_name", &CharacterControllerComponent::swim_idle_clip_name)
        .property("swim_clip_name", &CharacterControllerComponent::swim_clip_name)
        .property("swim_back_clip_name", &CharacterControllerComponent::swim_back_clip_name)
        .property("swim_left_clip_name", &CharacterControllerComponent::swim_left_clip_name)
        .property("swim_right_clip_name", &CharacterControllerComponent::swim_right_clip_name)
        .property("jump_clip_name", &CharacterControllerComponent::jump_clip_name)
        .property("jump_start_clip_name", &CharacterControllerComponent::jump_start_clip_name)
        .property("jump_end_clip_name", &CharacterControllerComponent::jump_end_clip_name)
        .property("attack_clip_name", &CharacterControllerComponent::attack_clip_name)
        .property("cast_clip_name", &CharacterControllerComponent::cast_clip_name)
        .property("hit_clip_name", &CharacterControllerComponent::hit_clip_name)
        .property("death_clip_name", &CharacterControllerComponent::death_clip_name)
        .property("step_height", &CharacterControllerComponent::step_height)
        .property("swim_speed", &CharacterControllerComponent::swim_speed)
        .property("swim_backward_speed", &CharacterControllerComponent::swim_backward_speed)
        .property("swim_enter_depth", &CharacterControllerComponent::swim_enter_depth)
        .property("swim_exit_depth", &CharacterControllerComponent::swim_exit_depth)
        .property("fly_speed", &CharacterControllerComponent::fly_speed)
        .property("fly_vertical_speed", &CharacterControllerComponent::fly_vertical_speed)
        .property("can_fly", &CharacterControllerComponent::can_fly)
        .property("max_breath_sec", &CharacterControllerComponent::max_breath_sec)
        .property("breath_remaining_sec", &CharacterControllerComponent::breath_remaining_sec);

    registry.register_type<MeshColliderComponent>("vx::engine::MeshColliderComponent")
        .property("enabled", &MeshColliderComponent::enabled)
        .property("mesh_asset", &MeshColliderComponent::mesh_asset);

    registry.register_type<WaterVolumeComponent>("vx::engine::WaterVolumeComponent")
        .property("enabled", &WaterVolumeComponent::enabled)
        .property("is_ocean", &WaterVolumeComponent::is_ocean)
        .property("half_extents", &WaterVolumeComponent::half_extents)
        .property("surface_y", &WaterVolumeComponent::surface_y)
        .property("floor_y", &WaterVolumeComponent::floor_y)
        .property("buoyancy", &WaterVolumeComponent::buoyancy)
        .property("wave_amplitude", &WaterVolumeComponent::wave_amplitude)
        .property("wave_speed", &WaterVolumeComponent::wave_speed)
        .property("shallow_color", &WaterVolumeComponent::shallow_color)
        .property("deep_color", &WaterVolumeComponent::deep_color)
        .property("zone_name", &WaterVolumeComponent::zone_name);

    registry.register_type<ZoneVolumeComponent>("vx::engine::ZoneVolumeComponent")
        .property("enabled", &ZoneVolumeComponent::enabled)
        .property("zone_name", &ZoneVolumeComponent::zone_name)
        .property("priority", &ZoneVolumeComponent::priority)
        .property("half_extents", &ZoneVolumeComponent::half_extents)
        .property("blend_distance", &ZoneVolumeComponent::blend_distance)
        .property("is_indoor", &ZoneVolumeComponent::is_indoor)
        .property("is_cave", &ZoneVolumeComponent::is_cave)
        .property("is_underwater", &ZoneVolumeComponent::is_underwater)
        .property("is_high_altitude", &ZoneVolumeComponent::is_high_altitude)
        .property("sky_zenith", &ZoneVolumeComponent::sky_zenith)
        .property("sky_horizon", &ZoneVolumeComponent::sky_horizon)
        .property("sky_ground", &ZoneVolumeComponent::sky_ground)
        .property("dir_light_color", &ZoneVolumeComponent::dir_light_color)
        .property("dir_light_intensity", &ZoneVolumeComponent::dir_light_intensity)
        .property("ambient_strength", &ZoneVolumeComponent::ambient_strength)
        .property("env_intensity", &ZoneVolumeComponent::env_intensity)
        .property("exposure", &ZoneVolumeComponent::exposure)
        .property("screen_tint", &ZoneVolumeComponent::screen_tint);

    registry.register_type<SpringArmCameraComponent>("vx::engine::SpringArmCameraComponent")
        .property("enabled", &SpringArmCameraComponent::enabled)
        .property("wow_camera_mode", &SpringArmCameraComponent::wow_camera_mode)
        .property("auto_follow_behind", &SpringArmCameraComponent::auto_follow_behind)
        .property("auto_follow_speed", &SpringArmCameraComponent::auto_follow_speed)
        .property("zoom_smooth_speed", &SpringArmCameraComponent::zoom_smooth_speed)
        .property("target_name", &SpringArmCameraComponent::target_name)
        .property("target_offset", &SpringArmCameraComponent::target_offset)
        .property("shoulder_offset", &SpringArmCameraComponent::shoulder_offset)
        .property("yaw_deg", &SpringArmCameraComponent::yaw_deg)
        .property("pitch_deg", &SpringArmCameraComponent::pitch_deg)
        .property("min_pitch_deg", &SpringArmCameraComponent::min_pitch_deg)
        .property("max_pitch_deg", &SpringArmCameraComponent::max_pitch_deg)
        .property("arm_length", &SpringArmCameraComponent::arm_length)
        .property("min_arm_length", &SpringArmCameraComponent::min_arm_length)
        .property("max_arm_length", &SpringArmCameraComponent::max_arm_length)
        .property("probe_radius", &SpringArmCameraComponent::probe_radius)
        .property("follow_stiffness", &SpringArmCameraComponent::follow_stiffness)
        .property("retract_speed", &SpringArmCameraComponent::retract_speed)
        .property("recover_speed", &SpringArmCameraComponent::recover_speed)
        .property("mouse_sensitivity", &SpringArmCameraComponent::mouse_sensitivity)
        .property("gamepad_look_speed_deg", &SpringArmCameraComponent::gamepad_look_speed_deg)
        .property("zoom_sensitivity", &SpringArmCameraComponent::zoom_sensitivity)
        .property("accept_input", &SpringArmCameraComponent::accept_input)
        .property("sync_target_reference_yaw", &SpringArmCameraComponent::sync_target_reference_yaw)
        .property("preview_in_editor", &SpringArmCameraComponent::preview_in_editor);

    registry.register_type<NavAgentComponent>("vx::engine::NavAgentComponent")
        .property("enabled", &NavAgentComponent::enabled)
        .property("move_speed", &NavAgentComponent::move_speed)
        .property("arrival_radius", &NavAgentComponent::arrival_radius)
        .property("loop_patrol", &NavAgentComponent::loop_patrol)
        .property("target_position", &NavAgentComponent::target_position);

    registry.register_type<CombatantComponent>("vx::engine::CombatantComponent")
        .property("level", &CombatantComponent::level)
        .property("hp", &CombatantComponent::hp)
        .property("max_hp", &CombatantComponent::max_hp)
        .property("resource", &CombatantComponent::resource)
        .property("max_resource", &CombatantComponent::max_resource)
        .property("resource_regen", &CombatantComponent::resource_regen)
        .property("armor", &CombatantComponent::armor)
        .property("crit_chance", &CombatantComponent::crit_chance)
        .property("crit_multiplier", &CombatantComponent::crit_multiplier)
        .property("gcd_duration", &CombatantComponent::gcd_duration)
        .property("nameplate_height", &CombatantComponent::nameplate_height)
        .property("allow_respawn", &CombatantComponent::allow_respawn)
        .property("respawn_delay_sec", &CombatantComponent::respawn_delay_sec);

    registry.register_type<CombatEnemyAiComponent>("vx::engine::CombatEnemyAiComponent")
        .property("enabled", &CombatEnemyAiComponent::enabled)
        .property("aggro_radius", &CombatEnemyAiComponent::aggro_radius)
        .property("leash_radius", &CombatEnemyAiComponent::leash_radius)
        .property("attack_range", &CombatEnemyAiComponent::attack_range)
        .property("patrol_speed", &CombatEnemyAiComponent::patrol_speed)
        .property("chase_speed", &CombatEnemyAiComponent::chase_speed)
        .property("attack_interval", &CombatEnemyAiComponent::attack_interval);
}

} // namespace vx::engine
