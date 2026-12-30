import std;
import vx.core;
import vx.math;
import vx.text;
import vx.io;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.platform;
import vx.ui;
import vx.rhi;
import vx.engine;

namespace {

struct DemoOptions {
    bool autoplay{false};
    std::string model_path{};
};

std::filesystem::path find_default_bloodelf_glb() {
    std::error_code ec;
#if defined(VX_PROJECT_ROOT)
    const std::filesystem::path root_cand =
        std::filesystem::path{VX_PROJECT_ROOT} / "examples/editor/assets/bloodelffemale_hd.glb";
    if (std::filesystem::exists(root_cand, ec)) {
        return root_cand;
    }
#endif
    const std::filesystem::path local_cand = std::filesystem::path{"assets/bloodelffemale_hd.glb"};
    if (std::filesystem::exists(local_cand, ec)) {
        return local_cand;
    }
    return {};
}

class ThirdPersonDemoApp final : public vx::engine::Application {
public:
    explicit ThirdPersonDemoApp(DemoOptions opts) : options_(std::move(opts)) {}

protected:
    vx::Status on_mount_vfs(vx::io::VirtualFileSystem& vfs) override {
#if defined(VX_ENGINE_SHADER_DIR)
        const std::filesystem::path shader_dir{VX_ENGINE_SHADER_DIR};
        if (std::filesystem::exists(shader_dir)) {
            if (auto st = vfs.mount("/shaders", std::make_shared<vx::io::PhysicalMount>(shader_dir, true)); !st) {
                return st;
            }
        }
#endif
        const std::filesystem::path explicit_path = options_.model_path.empty()
                                                        ? find_default_bloodelf_glb()
                                                        : std::filesystem::path{options_.model_path};
        std::error_code ec;
        if (!explicit_path.empty() && std::filesystem::exists(explicit_path, ec)) {
            model_file_name_ = explicit_path.filename().string();
            if (auto st = vfs.mount("/models", std::make_shared<vx::io::PhysicalMount>(explicit_path.parent_path(), true)); !st) {
                return st;
            }
        }
        return vx::ok();
    }

    vx::Status on_init() override {
        vx::log::CategoryLogger log{"third_person"};

        // 1. 加载骨骼模型（优先外部 glTF/GLB，如 bloodelffemale_hd.glb；缺失时回退 13 骨骼程序化人形）
        std::shared_ptr<vx::engine::SkeletonAsset> hero_asset;
        std::string hero_asset_key = "procedural:demo_humanoid";
        if (!model_file_name_.empty()) {
            const std::string vfs_path = std::format("/models/{}", model_file_name_);
            if (vx::engine::has_gltf_skin(vfs(), vfs_path)) {
                if (auto loaded = vx::engine::load_gltf_skinned_asset(vfs(), vfs_path)) {
                    hero_asset = std::make_shared<vx::engine::SkeletonAsset>(std::move(*loaded));
                    hero_asset_key = vfs_path;
                    loaded_external_model_ = true;
                } else {
                    log.warn("加载外部模型失败，将回退程序化人形: {}", loaded.error().format());
                }
            }
        }
        if (!hero_asset) {
            hero_asset = std::make_shared<vx::engine::SkeletonAsset>(vx::engine::make_demo_skinned_humanoid());
            hero_asset_key = "procedural:demo_humanoid";
            loaded_external_model_ = false;
        }

        // 2. 创建场景几何与程序化 PBR 贴图
        const auto floor_data = vx::engine::make_quad(28.0f, 28.0f, vx::math::Color::white());
        const auto box_data = vx::engine::make_cube(1.0f, vx::math::Color::white());
        const auto sword_data = vx::engine::make_cube(1.0f, {0.32f, 0.92f, 1.0f, 1.0f});
        const auto guard_data = vx::engine::make_cube(1.0f, {0.95f, 0.78f, 0.30f, 1.0f});

        const auto floor_mesh = *assets().get_or_create_mesh("tp_floor", floor_data);
        const auto box_mesh = *assets().get_or_create_mesh("tp_box", box_data);
        const auto sword_mesh = *assets().get_or_create_mesh("tp_sword", sword_data);
        const auto guard_mesh = *assets().get_or_create_mesh("tp_guard", guard_data);

        const auto checker_img = vx::engine::make_checkerboard_image(
            128, 128, 16, {0.26f, 0.30f, 0.38f, 1.0f}, {0.16f, 0.19f, 0.26f, 1.0f});
        const auto normal_img = vx::engine::make_bevel_normal_image(128, 128, 16, 2.0f);
        const auto floor_tex = *assets().get_or_create_texture(
            "tp_floor_tex", checker_img.width, checker_img.height, checker_img.as_bytes());
        const auto floor_norm = *assets().get_or_create_texture(
            "tp_floor_norm", normal_img.width, normal_img.height, normal_img.as_bytes(),
            vx::rhi::Format::R8G8B8A8_Unorm);

        // 3. 合成脚步声与挥剑音效
        footstep_clip_ = audio().register_clip("tp_step", vx::audio::make_impact_sfx(0.08f, 48000, 140.0f));
        swing_clip_ = audio().register_clip("tp_swing", vx::audio::make_sine_wave(520.0f, 0.14f, 48000, 0.45f));

        // 4. 地面与防穿墙测试训练场
        auto floor_e = scene().spawn("ground")
                           .with_position({0.0f, 0.0f, 0.0f})
                           .with_mesh(floor_mesh, vx::math::Color::white(), true, floor_data.bounds)
                           .with<vx::engine::RigidBodyComponent>(vx::engine::RigidBodyComponent{
                               .body_type = vx::physics::BodyType::Static,
                               .shape = vx::physics::ColliderShape::make_box({14.0f, 0.5f, 14.0f}, {0.0f, -0.5f, 0.0f}),
                               .material = {.restitution = 0.05f, .friction = 0.7f},
                           })
                           .entity();
        auto& fmr = scene().world().get<vx::engine::MeshRendererComponent>(floor_e);
        fmr.texture = floor_tex;
        fmr.normal_texture = floor_norm;
        fmr.material = {.metallic = 0.08f, .roughness = 0.76f, .ao = 1.0f};

        auto spawn_block = [&](std::string name, vx::math::Vec3 pos, vx::math::Vec3 size, vx::math::Color col) {
            auto e = scene().spawn(std::move(name))
                         .with_position(pos)
                         .with_scale(size)
                         .with_mesh(box_mesh, col, true, box_data.bounds)
                         .with<vx::engine::RigidBodyComponent>(vx::engine::RigidBodyComponent{
                             .body_type = vx::physics::BodyType::Static,
                             .shape = vx::physics::ColliderShape::make_box({0.5f, 0.5f, 0.5f}),
                             .material = {.restitution = 0.1f, .friction = 0.5f},
                         })
                         .entity();
            scene().world().get<vx::engine::MeshRendererComponent>(e).material = {
                .metallic = 0.25f, .roughness = 0.55f, .ao = 1.0f,
            };
        };

        // 防穿墙测试墙体与台阶平台
        spawn_block("wall_north", {0.0f, 1.8f, -6.5f}, {10.0f, 3.6f, 0.8f}, {0.42f, 0.50f, 0.64f, 1.0f});
        spawn_block("wall_east", {6.5f, 1.8f, 0.0f}, {0.8f, 3.6f, 10.0f}, {0.46f, 0.48f, 0.58f, 1.0f});
        spawn_block("wall_west", {-6.5f, 1.8f, 0.0f}, {0.8f, 3.6f, 10.0f}, {0.46f, 0.48f, 0.58f, 1.0f});
        spawn_block("pillar_a", {-2.8f, 1.5f, -2.5f}, {1.2f, 3.0f, 1.2f}, {0.58f, 0.50f, 0.42f, 1.0f});
        spawn_block("pillar_b", {2.8f, 1.5f, -2.5f}, {1.2f, 3.0f, 1.2f}, {0.58f, 0.50f, 0.42f, 1.0f});
        spawn_block("step_low", {0.0f, 0.25f, -3.2f}, {3.0f, 0.5f, 1.8f}, {0.34f, 0.62f, 0.56f, 1.0f});
        spawn_block("step_high", {3.8f, 0.55f, 3.2f}, {2.8f, 1.1f, 2.8f}, {0.36f, 0.56f, 0.72f, 1.0f});

        // 5. 第三人称主角实体（AnimatorComponent + CharacterControllerComponent）
        const auto bindings = vx::engine::resolve_locomotion_clips(*hero_asset);
        socket_bone_name_ = vx::engine::resolve_socket_bone_name(*hero_asset);

        hero_entity_ = scene().spawn("Hero").with_position({0.0f, 0.02f, 2.0f}).entity();
        vx::engine::AnimatorComponent anim{};
        anim.asset = hero_asset;
        anim.asset_path = hero_asset_key;
        anim.metallic = 0.25f;
        anim.roughness = 0.48f;
        anim.emissive_strength = 0.12f;
        vx::engine::configure_locomotion_state_machine(anim, bindings, 0.20f, 3.6f);
        scene().world().emplace<vx::engine::AnimatorComponent>(hero_entity_, std::move(anim));
        scene().world().emplace<vx::engine::BoundsComponent>(hero_entity_, vx::engine::BoundsComponent{
            .local_bounds = hero_asset->bounds.is_valid()
                                ? hero_asset->bounds
                                : vx::math::Aabb::from_center_extents({0.0f, 0.9f, 0.0f}, {0.4f, 0.95f, 0.4f}),
        });

        vx::engine::CharacterControllerComponent cc{};
        cc.accept_input = !options_.autoplay;
        cc.drive_animator = true;
        cc.model_yaw_offset_deg = vx::engine::estimate_model_yaw_offset_deg(*hero_asset);
        cc.facing_yaw_rad = vx::math::kPi;
        vx::engine::apply_character_rotation(
            scene().world().get<vx::engine::TransformComponent>(hero_entity_), cc);
        scene().world().emplace<vx::engine::CharacterControllerComponent>(hero_entity_, cc);

        // 6. 右手骨骼挂点武器（程序化发光能量剑 + 护手 + 剑尖 HDR 粒子与附魔光源）
        weapon_entity_ = scene().spawn("EnergyBlade")
                             .with_scale({0.06f, 0.95f, 0.08f})
                             .with_mesh(sword_mesh, {0.35f, 0.94f, 1.0f, 1.0f}, true, sword_data.bounds)
                             .entity();
        scene().world().get<vx::engine::MeshRendererComponent>(weapon_entity_).material = {
            .metallic = 0.72f, .roughness = 0.18f, .ao = 1.0f, .emissive_strength = 1.6f,
        };
        scene().world().emplace<vx::engine::BoneSocketComponent>(weapon_entity_, vx::engine::BoneSocketComponent{
            .target_entity = hero_entity_,
            .target_name = "Hero",
            .bone_name = socket_bone_name_,
            .local_offset = {0.0f, -0.35f, 0.22f},
            .local_euler_deg = {-65.0f, 0.0f, 0.0f},
            .enabled = true,
            .follow_rotation = true,
        });

        scene().spawn("BladeGuard")
            .with_parent(weapon_entity_)
            .with_position({0.0f, -0.38f, 0.0f})
            .with_scale({4.2f, 0.08f, 1.8f})
            .with_mesh(guard_mesh, {1.0f, 0.80f, 0.30f, 1.0f}, true, guard_data.bounds);

        auto tip_vfx = scene().spawn("BladeTipVfx")
                           .with_parent(weapon_entity_)
                           .with_position({0.0f, 0.55f, 0.0f})
                           .entity();
        scene().world().emplace<vx::engine::ParticleEmitterComponent>(tip_vfx, vx::engine::ParticleEmitterComponent{
            .enabled = true,
            .emit_rate = 18.0f,
            .base_velocity = {0.0f, 0.5f, 0.0f},
            .spread = 0.25f,
            .gravity = {0.0f, 0.0f, 0.0f},
            .start_size = 0.10f,
            .end_size = 0.01f,
            .start_color = {0.25f, 0.96f, 1.0f, 1.0f},
            .end_color = {0.10f, 0.40f, 1.0f, 0.0f},
            .max_particles = 48,
        });
        scene().world().emplace<vx::engine::PointLightComponent>(tip_vfx, vx::engine::PointLightComponent{
            .color = {0.28f, 0.90f, 1.0f, 1.0f},
            .intensity = 3.2f,
            .range = 5.5f,
            .enabled = true,
        });

        // 7. 场景照明
        scene().spawn("KeyLight")
            .with_position({5.0f, 6.5f, 4.5f})
            .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                .color = {1.0f, 0.88f, 0.72f, 1.0f},
                .intensity = 12.0f,
                .range = 24.0f,
                .enabled = true,
            });
        scene().spawn("RimLight")
            .with_position({-5.5f, 4.0f, -4.5f})
            .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                .color = {0.36f, 0.78f, 1.0f, 1.0f},
                .intensity = 8.0f,
                .range = 20.0f,
                .enabled = true,
            });

        // 8. 主相机与弹簧臂防穿墙组件
        camera_entity_ = scene().spawn("ThirdPersonCamera")
                             .with_position({0.0f, 3.6f, 8.2f})
                             .with_camera({.fov_y_deg = 58.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true})
                             .entity();
        vx::engine::SpringArmCameraComponent cam_arm{
            .enabled = true,
            .target_entity = hero_entity_,
            .target_name = "Hero",
            .yaw_deg = 0.0f,
            .probe_radius = 0.25f,
            .accept_input = !options_.autoplay,
        };
        vx::engine::apply_wow_camera_preset(cam_arm);
        scene().world().emplace<vx::engine::SpringArmCameraComponent>(camera_entity_, std::move(cam_arm));

        scene().update_transforms();
        vx::engine::sync_bone_sockets(scene());
        log.info("第三人称演示启动 | 后端={} | 主管线={} | HDR管线={} | 模型={} | 骨骼数={} | 动作数={} | 挂点骨骼={}",
                 vx::rhi::to_string(device().info().backend),
                 renderer().has_pipeline(),
                 renderer().has_hdr_pipelines(),
                 loaded_external_model_ ? model_file_name_ : "procedural:demo_humanoid",
                 hero_asset->skeleton.joints.size(),
                 hero_asset->clips.size(),
                 socket_bone_name_);
        return vx::ok();
    }

    void on_update(vx::f64 dt) override {
        const vx::f32 fdt = static_cast<vx::f32>(dt);
        elapsed_ += fdt;

        // 监听角色动画关键帧事件并触发 3D 脚步/挥剑音效
        if (const auto* anim = scene().world().try_get<vx::engine::AnimatorComponent>(hero_entity_);
            anim && !anim->fired_events.empty()) {
            const auto hero_pos = scene().world().get<vx::engine::TransformComponent>(hero_entity_).local.position;
            for (const auto& ev : anim->fired_events) {
                if (ev.find("footstep") != std::string::npos || ev.find("step") != std::string::npos) {
                    (void)audio().play(footstep_clip_, {
                        .bus = vx::audio::AudioBus::Sfx, .volume = 0.4f, .spatial = true, .position = hero_pos,
                    });
                } else if (ev.find("swing") != std::string::npos || ev.find("attack") != std::string::npos) {
                    (void)audio().play(swing_clip_, {
                        .bus = vx::audio::AudioBus::Sfx, .volume = 0.65f, .spatial = true, .position = hero_pos,
                    });
                }
            }
        }

        // 自动演示模式：步行 -> 奔跑 -> 跳跃 -> 撞墙触发弹簧臂防穿墙 -> 挥剑攻击
        if (options_.autoplay) {
            auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(hero_entity_);
            auto* arm = scene().world().try_get<vx::engine::SpringArmCameraComponent>(camera_entity_);
            if (cc && arm) {
                if (elapsed_ < 0.7f) {
                    cc->move_input = {0.0f, 1.0f};
                    cc->sprint_requested = false;
                } else if (elapsed_ < 1.5f) {
                    cc->move_input = {0.0f, 1.0f};
                    cc->sprint_requested = true;
                    if (!autoplay_jumped_ && elapsed_ > 1.0f) {
                        cc->jump_requested = true;
                        autoplay_jumped_ = true;
                    }
                } else if (elapsed_ < 2.2f) {
                    cc->move_input = {0.0f, 0.0f};
                    cc->sprint_requested = false;
                    arm->add_look_delta(65.0f * fdt, -4.0f * fdt);
                } else {
                    cc->move_input = {0.0f, 0.0f};
                    if (!autoplay_attacked_) {
                        cc->attack_requested = true;
                        autoplay_attacked_ = true;
                    }
                }
            }
        }

        if (window() && window()->input().is_key_pressed(vx::platform::KeyCode::F3)) {
            show_debug_gizmos_ = !show_debug_gizmos_;
        }
    }

    void on_pre_render() override {
        if (!show_debug_gizmos_) return;
        const auto* hero_tf = scene().world().try_get<vx::engine::TransformComponent>(hero_entity_);
        const auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(hero_entity_);
        const auto* arm = scene().world().try_get<vx::engine::SpringArmCameraComponent>(camera_entity_);
        const auto* cam_tf = scene().world().try_get<vx::engine::TransformComponent>(camera_entity_);
        if (!hero_tf || !cc) return;

        auto& dbg = renderer().debug_draw();
        const vx::math::Vec3 foot = hero_tf->local.position;
        const vx::math::Vec3 cap_min = foot + vx::math::Vec3{-cc->capsule_radius, 0.0f, -cc->capsule_radius};
        const vx::math::Vec3 cap_max = foot + vx::math::Vec3{
            cc->capsule_radius, (cc->capsule_radius + cc->capsule_half_height) * 2.0f, cc->capsule_radius};
        dbg.aabb({cap_min, cap_max}, cc->grounded ? vx::math::Color{0.25f, 0.96f, 0.45f, 1.0f}
                                                  : vx::math::Color{1.0f, 0.72f, 0.25f, 1.0f});
        if (arm && cam_tf) {
            dbg.line(arm->smoothed_pivot, cam_tf->local.position,
                     arm->collision_hit ? vx::math::Color{1.0f, 0.35f, 0.28f, 1.0f}
                                        : vx::math::Color{0.32f, 0.85f, 1.0f, 1.0f});
        }
    }

    void on_ui(vx::ui::UiContext& ui_ctx) override {
        if (!ui_ctx.begin_window("第三人称角色控制 (Phase 28)", {16.0f, 16.0f}, {330.0f, 250.0f})) {
            return;
        }
        const auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(hero_entity_);
        const auto* anim = scene().world().try_get<vx::engine::AnimatorComponent>(hero_entity_);
        const auto* arm = scene().world().try_get<vx::engine::SpringArmCameraComponent>(camera_entity_);

        ui_ctx.label(std::format("模型: {}", loaded_external_model_ ? model_file_name_ : "程序化 13 骨骼人形"));
        ui_ctx.label(std::format("挂点骨骼: {}", socket_bone_name_), {0.42f, 0.90f, 1.0f, 1.0f});
        if (anim) {
            ui_ctx.label(std::format("动画状态: {} | 混合中: {}",
                                     anim->state_machine.current_state_name(),
                                     anim->blending ? "是" : "否"));
        }
        if (cc) {
            ui_ctx.label(std::format("速度: {:.2f} m/s | 接地: {} | {}",
                                     cc->horizontal_speed,
                                     cc->grounded ? "是" : "否",
                                     cc->walk_toggle ? "步行" : "奔跑"));
            ui_ctx.label(std::format("跳高: {:.2f}m (理论{:.2f}) | 腾空: {:.3f}s (理论{:.3f})",
                                     cc->last_jump_peak_height, cc->theoretical_jump_height(),
                                     cc->last_air_duration, cc->theoretical_air_time()),
                         {0.58f, 0.80f, 0.96f, 1.0f});
        }
        if (arm) {
            ui_ctx.label(std::format("弹簧臂: {:.2f}/{:.2f} m | {}",
                                     arm->current_arm_length, arm->arm_length,
                                     arm->collision_hit ? "防穿墙回缩中" : "畅通"),
                         arm->collision_hit ? vx::math::Color{1.0f, 0.78f, 0.30f, 1.0f}
                                            : vx::math::Color{0.68f, 0.88f, 0.72f, 1.0f});
        }
        ui_ctx.toggle_switch("显示调试线框 [F3]", show_debug_gizmos_);
        ui_ctx.label("WoW操控: W/S 前后 | A/D 转向 | Q/E 平移 | Alt/Z 走跑 | R/中键 自动跑",
                     {0.68f, 0.74f, 0.82f, 1.0f});
        ui_ctx.label("鼠标: 左键环绕 | 右键转向 | 双键前进 | 滚轮缩放 | Space 跳跃 | F 攻击",
                     {0.68f, 0.74f, 0.82f, 1.0f});
        ui_ctx.end_window();
    }

private:
    DemoOptions options_{};
    std::string model_file_name_{};
    std::string socket_bone_name_{};
    bool loaded_external_model_{false};
    bool show_debug_gizmos_{true};
    bool autoplay_jumped_{false};
    bool autoplay_attacked_{false};
    vx::f32 elapsed_{0.0f};
    vx::ecs::Entity hero_entity_{vx::ecs::Entity::invalid()};
    vx::ecs::Entity weapon_entity_{vx::ecs::Entity::invalid()};
    vx::ecs::Entity camera_entity_{vx::ecs::Entity::invalid()};
    vx::audio::AudioClipHandle footstep_clip_{vx::audio::AudioClipHandle::invalid()};
    vx::audio::AudioClipHandle swing_clip_{vx::audio::AudioClipHandle::invalid()};
};

} // namespace

int main(int argc, char** argv) {
    DemoOptions opts{};
    vx::engine::EngineConfig cfg{};
    cfg.app_name = "VitaminX - Third Person Demo (Phase 28)";
    cfg.window_width = 1280;
    cfg.window_height = 720;
    cfg.backend = vx::engine::RendererBackend::Auto;
    cfg.fixed_time_step = 1.0 / 60.0;
    cfg.overlay.show_perf_hud = false;
    cfg.overlay.show_inspector_hud = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--null") {
            cfg.backend = vx::engine::RendererBackend::Null;
            cfg.headless = true;
            cfg.enable_audio = false;
        } else if (arg == "--headless") {
            cfg.headless = true;
        } else if (arg == "--autoplay") {
            opts.autoplay = true;
        } else if (arg.starts_with("--frames=")) {
            if (auto v = vx::text::parse_i64(arg.substr(9)); v && *v >= 0) {
                cfg.max_frames = static_cast<vx::u64>(*v);
            }
        } else if (arg.starts_with("--model=")) {
            opts.model_path = std::string{arg.substr(8)};
        }
    }

#if defined(VX_ENGINE_SHADER_DIR)
    if (cfg.backend != vx::engine::RendererBackend::Null && vx::engine::has_vulkan_backend()) {
        vx::engine::apply_default_shader_paths(cfg.renderer, "/shaders");
    }
#endif

    vx::log::default_logger().set_level(vx::log::Level::Info);
    ThirdPersonDemoApp app{std::move(opts)};
    return app.run(cfg);
}
