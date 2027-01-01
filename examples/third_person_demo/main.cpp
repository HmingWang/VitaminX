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
    const std::filesystem::path editor_cand =
        std::filesystem::path{VX_PROJECT_ROOT} / "editor/assets/bloodelffemale_hd.glb";
    if (std::filesystem::exists(editor_cand, ec)) {
        return editor_cand;
    }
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
#if defined(VX_PROJECT_ROOT)
        const std::filesystem::path cache_dir = std::filesystem::path{VX_PROJECT_ROOT} / "build/Cache/Models";
#else
        const std::filesystem::path cache_dir = std::filesystem::path{"Cache/Models"};
#endif
        std::filesystem::create_directories(cache_dir, ec);
        if (!ec) {
            if (auto st = vfs.mount("/cache", std::make_shared<vx::io::PhysicalMount>(cache_dir, false)); st) {
                cache_mounted_ = true;
            }
        }
        return vx::ok();
    }

    vx::Status on_init() override {
        vx::log::CategoryLogger log{"third_person"};
        if (cache_mounted_) {
            assets().set_model_cache_dir("/cache");
        }

        // 1. 加载骨骼模型（优先外部 glTF/GLB，支持 .vxskin 磁盘缓存；缺失时回退 13 骨骼程序化人形）
        std::shared_ptr<vx::engine::SkeletonAsset> hero_asset;
        std::string hero_asset_key = "procedural:demo_humanoid";
        if (!model_file_name_.empty()) {
            const std::string vfs_path = std::format("/models/{}", model_file_name_);
            if (vx::engine::has_gltf_skin(vfs(), vfs_path)) {
                if (auto loaded = vx::engine::load_gltf_skinned_asset_cached(
                        vfs(), vfs_path, assets().model_cache_dir())) {
                    log.info("蒙皮模型 {} | {} {:.2f} ms | 缓存 {:.2f} MiB",
                             model_file_name_,
                             loaded->disk_hit ? "磁盘命中" : "源文件导入",
                             loaded->load_ms,
                             static_cast<double>(loaded->cache_bytes) / 1048576.0);
                    hero_asset = std::make_shared<vx::engine::SkeletonAsset>(std::move(loaded->asset));
                    hero_asset_key = vfs_path;
                    loaded_external_model_ = true;
                } else {
                    log.warn("加载外部模型失败，将回退程序化人形: {}", loaded.error().format());
                }
            }
        }
        if (!hero_asset) {
            hero_asset = std::make_shared<vx::engine::SkeletonAsset>(vx::engine::make_demo_combat_humanoid());
            hero_asset_key = "procedural:demo_combat_humanoid";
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
        const auto right_pose = vx::engine::resolve_weapon_socket_pose(*hero_asset, false, false);
        const auto left_pose = vx::engine::resolve_weapon_socket_pose(*hero_asset, true, false);
        socket_bone_name_ = right_pose.bone_name;

        hero_entity_ = scene().spawn("Hero").with_position({0.0f, 0.02f, 2.0f}).entity();
        vx::engine::AnimatorComponent anim{};
        anim.asset = hero_asset;
        anim.asset_path = hero_asset_key;
        anim.metallic = 0.25f;
        anim.roughness = 0.48f;
        anim.emissive_strength = 0.12f;
        anim.foot_ik.enabled = true;
        anim.facial.auto_blink = true;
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
        scene().world().emplace<vx::engine::CombatantComponent>(hero_entity_, vx::engine::CombatantComponent{
            .faction = vx::engine::CombatFaction::Player,
            .level = 60,
            .hp = 240.0f,
            .max_hp = 240.0f,
            .resource = 100.0f,
            .max_resource = 100.0f,
            .resource_regen = 16.0f,
            .armor = 35.0f,
            .crit_chance = 0.25f,
            .crit_multiplier = 1.8f,
            .nameplate_height = 2.15f,
            .skills = vx::engine::make_default_wow_skills(),
            .allow_respawn = true,
            .respawn_delay_sec = 4.0f,
        });

        // 5.1 布置 3 个巡逻/守卫敌怪（Phase 29 战斗与 AI 闭环）
        auto spawn_enemy = [&](std::string name,
                               vx::math::Vec3 pos,
                               vx::math::Color armor_col,
                               vx::i32 level,
                               vx::f32 max_hp,
                               std::vector<vx::math::Vec3> patrol) {
            auto enemy_asset = std::make_shared<vx::engine::SkeletonAsset>(
                vx::engine::make_demo_combat_humanoid(armor_col));
            const auto e = scene().spawn(std::move(name)).with_position(pos).entity();
            vx::engine::AnimatorComponent e_anim{};
            e_anim.asset = enemy_asset;
            e_anim.asset_path = "procedural:demo_combat_humanoid";
            e_anim.metallic = 0.30f;
            e_anim.roughness = 0.45f;
            vx::engine::configure_locomotion_state_machine(
                e_anim, vx::engine::resolve_locomotion_clips(*enemy_asset), 0.20f, 3.6f);
            scene().world().emplace<vx::engine::AnimatorComponent>(e, std::move(e_anim));
            scene().world().emplace<vx::engine::BoundsComponent>(e, vx::engine::BoundsComponent{
                .local_bounds = enemy_asset->bounds,
            });
            scene().world().emplace<vx::engine::CombatantComponent>(e, vx::engine::CombatantComponent{
                .faction = vx::engine::CombatFaction::Enemy,
                .level = level,
                .hp = max_hp,
                .max_hp = max_hp,
                .resource = 100.0f,
                .max_resource = 100.0f,
                .armor = 18.0f,
                .crit_chance = 0.10f,
                .nameplate_height = 2.15f,
                .skills = vx::engine::make_default_enemy_skills(),
                .allow_respawn = true,
                .respawn_delay_sec = 6.0f,
            });
            scene().world().emplace<vx::engine::CombatEnemyAiComponent>(e, vx::engine::CombatEnemyAiComponent{
                .enabled = true,
                .aggro_radius = 8.5f,
                .leash_radius = 16.0f,
                .attack_range = 2.5f,
                .patrol_speed = 1.9f,
                .chase_speed = 4.2f,
                .attack_interval = 1.9f,
                .patrol_points = std::move(patrol),
            });
        };

        spawn_enemy("暗影哨兵", {-2.6f, 0.02f, -1.8f}, {0.72f, 0.18f, 0.24f, 1.0f}, 58, 130.0f,
                    {{-2.6f, 0.02f, -1.8f}, {-4.2f, 0.02f, -0.4f}});
        spawn_enemy("赤焰法师", {2.4f, 0.02f, -2.6f}, {0.88f, 0.36f, 0.12f, 1.0f}, 60, 110.0f,
                    {{2.4f, 0.02f, -2.6f}, {4.0f, 0.02f, -1.4f}});
        spawn_enemy("重甲卫士", {0.0f, 0.02f, -4.4f}, {0.42f, 0.22f, 0.56f, 1.0f}, 62, 180.0f,
                    {{0.0f, 0.02f, -4.4f}});
        scene().rebuild_nav_grid_from_static_bodies(0.45f);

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
            .bone_name = right_pose.bone_name,
            .local_offset = right_pose.local_offset,
            .local_euler_deg = right_pose.local_euler_deg,
            .enabled = true,
            .follow_rotation = true,
        });
        if (!left_pose.bone_name.empty() && left_pose.bone_name != right_pose.bone_name) {
            const auto offhand_e = scene().spawn("OffhandBlade")
                                       .with_scale({0.055f, 0.85f, 0.07f})
                                       .with_mesh(sword_mesh, {0.42f, 0.78f, 1.0f, 1.0f}, true, sword_data.bounds)
                                       .entity();
            scene().world().get<vx::engine::MeshRendererComponent>(offhand_e).material = {
                .metallic = 0.72f, .roughness = 0.18f, .ao = 1.0f, .emissive_strength = 1.4f,
            };
            scene().world().emplace<vx::engine::BoneSocketComponent>(offhand_e, vx::engine::BoneSocketComponent{
                .target_entity = hero_entity_,
                .target_name = "Hero",
                .bone_name = left_pose.bone_name,
                .local_offset = left_pose.local_offset,
                .local_euler_deg = left_pose.local_euler_deg,
                .enabled = true,
                .follow_rotation = true,
            });
        }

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

        // 自动演示模式：步行 -> 奔跑 -> 跳跃（三段跳）-> Tab 锁定敌人 -> 火球术 + 旋风斩
        if (options_.autoplay) {
            auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(hero_entity_);
            auto* arm = scene().world().try_get<vx::engine::SpringArmCameraComponent>(camera_entity_);
            if (cc && arm) {
                if (elapsed_ < 0.6f) {
                    cc->move_input = {0.0f, 1.0f};
                    cc->sprint_requested = false;
                } else if (elapsed_ < 1.3f) {
                    cc->move_input = {0.0f, 1.0f};
                    cc->sprint_requested = true;
                    if (!autoplay_jumped_ && elapsed_ > 0.8f) {
                        cc->jump_requested = true;
                        autoplay_jumped_ = true;
                    }
                } else if (elapsed_ < 2.7f) {
                    cc->move_input = {0.0f, 0.0f};
                    cc->sprint_requested = false;
                    if (!autoplay_targeted_) {
                        (void)vx::engine::cycle_combat_target(scene().world(), hero_entity_);
                        (void)vx::engine::try_cast_skill(scene(), hero_entity_, 1, &combat_state(), &audio());
                        autoplay_targeted_ = true;
                    }
                } else {
                    cc->move_input = {0.0f, 0.0f};
                    if (!autoplay_attacked_) {
                        (void)vx::engine::try_cast_skill(scene(), hero_entity_, 2, &combat_state(), &audio());
                        autoplay_attacked_ = true;
                    }
                }
            }
        }

        // 左键单击射线选中战斗目标（非拖拽、非 UI 捕获）
        if (!options_.autoplay && window() && !ui().wants_capture_mouse()) {
            const auto& inp = window()->input();
            if (inp.is_mouse_pressed(vx::platform::MouseButton::Left)) {
                lmb_down_pos_ = inp.mouse_position();
            }
            if (inp.is_mouse_released(vx::platform::MouseButton::Left)) {
                const vx::math::Vec2 diff = inp.mouse_position() - lmb_down_pos_;
                if (vx::math::length(diff) < 5.0f) {
                    const auto sz = window()->size();
                    if (sz.x > 0 && sz.y > 0) {
                        const vx::math::Vec2 uv{
                            inp.mouse_position().x / static_cast<vx::f32>(sz.x),
                            inp.mouse_position().y / static_cast<vx::f32>(sz.y),
                        };
                        const vx::f32 aspect = static_cast<vx::f32>(sz.x) / static_cast<vx::f32>(sz.y);
                        if (const auto* cam_tf = scene().world().try_get<vx::engine::TransformComponent>(camera_entity_);
                            const auto* cam = scene().world().try_get<vx::engine::CameraComponent>(camera_entity_)) {
                            const auto view = vx::engine::CameraComponent::view_matrix(cam_tf->world_matrix);
                            const auto proj = cam->projection_matrix(aspect, false);
                            if (auto inv_vp = (proj * view).inverse()) {
                                const vx::f32 nx = uv.x * 2.0f - 1.0f;
                                const vx::f32 ny = 1.0f - uv.y * 2.0f;
                                auto unproj = [&](vx::f32 nz) -> vx::math::Vec3 {
                                    const vx::math::Vec4 p = (*inv_vp) * vx::math::Vec4{nx, ny, nz, 1.0f};
                                    return std::abs(p.w) > 1e-6f ? p.xyz() * (1.0f / p.w) : p.xyz();
                                };
                                const vx::math::Vec3 p0 = unproj(0.0f);
                                const vx::math::Vec3 p1 = unproj(1.0f);
                                const vx::math::Ray ray{p0, vx::math::normalize_safe(p1 - p0, vx::math::Vec3::forward())};
                                (void)vx::engine::pick_combat_target_by_ray(scene(), hero_entity_, ray);
                            }
                        }
                    }
                }
            }
        }

        if (window() && window()->input().is_key_pressed(vx::platform::KeyCode::F3)) {
            show_debug_gizmos_ = !show_debug_gizmos_;
        }
        if (window() && window()->input().is_key_pressed(vx::platform::KeyCode::F4)) {
            show_debug_panel_ = !show_debug_panel_;
        }
    }

    void on_pre_render() override {
        const auto* hero_tf = scene().world().try_get<vx::engine::TransformComponent>(hero_entity_);
        const auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(hero_entity_);
        const auto* arm = scene().world().try_get<vx::engine::SpringArmCameraComponent>(camera_entity_);
        const auto* cam_tf = scene().world().try_get<vx::engine::TransformComponent>(camera_entity_);
        if (!hero_tf) return;

        auto& dbg = renderer().debug_draw();
        if (show_spring_physics_) {
            if (const auto* anim = scene().world().try_get<vx::engine::AnimatorComponent>(hero_entity_)) {
                vx::engine::draw_animator_spring_debug(*anim, hero_tf->world_matrix, dbg, true, true);
            }
        }
        if (!show_debug_gizmos_ || !cc) return;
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
        vx::engine::draw_combat_debug_gizmos(dbg, scene().world(), hero_entity_);
    }

    void on_ui(vx::ui::UiContext& ui_ctx) override {
        const vx::math::Vec2u logical_sz = window()
                                               ? window()->size()
                                               : vx::math::Vec2u{config().window_width, config().window_height};
        const vx::math::Vec2 vp_size{static_cast<vx::f32>(logical_sz.x), static_cast<vx::f32>(logical_sz.y)};
        (void)vx::engine::render_wow_combat_hud(ui_ctx, scene(), hero_entity_, combat_state(), {0.0f, 0.0f}, vp_size);

        if (!show_debug_panel_) {
            return;
        }
        if (!ui_ctx.begin_window("调试遥测 [F4]", {vp_size.x - 346.0f, 16.0f}, {330.0f, 230.0f}, &show_debug_panel_)) {
            return;
        }
        const auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(hero_entity_);
        auto* anim = scene().world().try_get<vx::engine::AnimatorComponent>(hero_entity_);
        const auto* arm = scene().world().try_get<vx::engine::SpringArmCameraComponent>(camera_entity_);

        ui_ctx.label(std::format("模型: {}", loaded_external_model_ ? model_file_name_ : "程序化战斗人形 (10动作)"));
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
        }
        if (arm) {
            ui_ctx.label(std::format("弹簧臂: {:.2f}/{:.2f} m | {}",
                                     arm->current_arm_length, arm->arm_length,
                                     arm->collision_hit ? "防穿墙回缩中" : "畅通"),
                         arm->collision_hit ? vx::math::Color{1.0f, 0.78f, 0.30f, 1.0f}
                                            : vx::math::Color{0.68f, 0.88f, 0.72f, 1.0f});
        }
        ui_ctx.label(std::format("命中: {} | 击杀: {}", combat_state().total_hits, combat_state().total_kills),
                     {1.0f, 0.84f, 0.36f, 1.0f});
        ui_ctx.toggle_switch("显示调试线框 [F3]", show_debug_gizmos_);
        ui_ctx.toggle_switch("显示物理骨链/胶囊", show_spring_physics_);
        if (anim) {
            ui_ctx.toggle_switch("启用足部贴地 IK", anim->foot_ik.enabled);
        }
        ui_ctx.toggle_switch("启用 TAA 时域抗锯齿", renderer().post_process().enable_taa);
        ui_ctx.label("战斗: Tab/点击选目标 | 1-4 技能 | Esc 取消", {0.68f, 0.74f, 0.82f, 1.0f});
        ui_ctx.label("移动: W/S/A/D/Q/E | Alt 走跑 | 右键转向", {0.68f, 0.74f, 0.82f, 1.0f});
        ui_ctx.end_window();
    }

private:
    DemoOptions options_{};
    std::string model_file_name_{};
    std::string socket_bone_name_{};
    bool loaded_external_model_{false};
    bool cache_mounted_{false};
    bool show_debug_gizmos_{true};
    bool show_spring_physics_{false};
    bool show_debug_panel_{true};
    bool autoplay_jumped_{false};
    bool autoplay_targeted_{false};
    bool autoplay_attacked_{false};
    vx::math::Vec2 lmb_down_pos_{0.0f, 0.0f};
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
