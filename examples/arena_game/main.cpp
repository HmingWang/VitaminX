import std;
import vx.core;
import vx.math;
import vx.text;
import vx.io;
import vx.ecs;
import vx.event;
import vx.physics;
import vx.audio;
import vx.platform;
import vx.ui;
import vx.rhi;
import vx.engine;

namespace {

enum class GameState : vx::u8 {
    Playing = 0,
    Victory,
    GameOver,
};

constexpr vx::u32 kTotalCrystals = 8;
constexpr vx::i32 kInitialHp = 3;
constexpr vx::f32 kArenaHalf = 6.5f;
constexpr vx::f32 kPlayerRadius = 0.45f;

struct GameOptions {
    bool autoplay{false};
};

class ArenaGameApp final : public vx::engine::Application {
public:
    explicit ArenaGameApp(GameOptions opts) : options_(opts) {}

protected:
    vx::Status on_mount_vfs(vx::io::VirtualFileSystem& vfs) override {
#if defined(VX_ENGINE_SHADER_DIR)
        const std::filesystem::path shader_dir{VX_ENGINE_SHADER_DIR};
        if (std::filesystem::exists(shader_dir)) {
            return vfs.mount("/shaders", std::make_shared<vx::io::PhysicalMount>(shader_dir, true));
        }
#endif
        (void)vfs;
        return vx::ok();
    }

    vx::Status on_init() override {
        vx::log::CategoryLogger log{"arena"};
        log.info("Crystal Arena 启动 | 后端={} | 音频={} | 自动游玩={}",
                 vx::rhi::to_string(device().info().backend),
                 vx::audio::to_string(audio().active_backend()),
                 options_.autoplay);

        // 生成程序化 3D 网格资产
        const auto floor_data = vx::engine::make_quad(kArenaHalf * 2.0f, kArenaHalf * 2.0f, {1.0f, 1.0f, 1.0f, 1.0f});
        const auto wall_data = vx::engine::make_cube(1.0f, {0.36f, 0.44f, 0.56f, 1.0f});
        const auto player_data = vx::engine::make_uv_sphere(kPlayerRadius, 24, 16, {1.0f, 1.0f, 1.0f, 1.0f});
        const auto crystal_data = vx::engine::make_pyramid(0.55f, 0.95f, {1.0f, 0.86f, 0.25f, 1.0f});
        const auto hazard_data = vx::engine::make_cube(0.85f, {0.95f, 0.26f, 0.24f, 1.0f});

        floor_mesh_ = *assets().get_or_create_mesh("arena_floor", floor_data);
        wall_mesh_ = *assets().get_or_create_mesh("arena_wall", wall_data);
        player_mesh_ = *assets().get_or_create_mesh("arena_player", player_data);
        crystal_mesh_ = *assets().get_or_create_mesh("arena_crystal", crystal_data);
        hazard_mesh_ = *assets().get_or_create_mesh("arena_hazard", hazard_data);
        floor_bounds_ = floor_data.bounds;
        wall_bounds_ = wall_data.bounds;
        player_bounds_ = player_data.bounds;
        crystal_bounds_ = crystal_data.bounds;
        hazard_bounds_ = hazard_data.bounds;

        const auto floor_img = vx::engine::make_checkerboard_image(
            128, 128, 16, {0.26f, 0.30f, 0.38f, 1.0f}, {0.14f, 0.17f, 0.23f, 1.0f});
        const auto player_img = vx::engine::make_checkerboard_image(
            64, 64, 16, {0.22f, 0.88f, 0.98f, 1.0f}, {0.14f, 0.56f, 0.86f, 1.0f});
        floor_tex_ = *assets().get_or_create_texture(
            "arena_floor_tex", floor_img.width, floor_img.height, floor_img.as_bytes());
        player_tex_ = *assets().get_or_create_texture(
            "arena_player_tex", player_img.width, player_img.height, player_img.as_bytes());

        // 合成 3D 空间音效（与外部窗口库完全解耦）
        collect_clip_ = audio().register_clip("crystal_pickup", vx::audio::make_sine_wave(880.0f, 0.14f, 48000, 0.55f));
        hit_clip_ = audio().register_clip("hazard_hit", vx::audio::make_impact_sfx(0.22f, 48000, 120.0f));
        jump_clip_ = audio().register_clip("player_jump", vx::audio::make_sine_wave(360.0f, 0.08f, 48000, 0.35f));

        // 仅在回调中收集事件，严禁在 PhysicsWorld::step 遍历内销毁实体或刚体
        collision_conn_ = scene().world().events().subscribe_scoped<vx::physics::CollisionEnterEvent>(
            [this](const vx::physics::CollisionEnterEvent& e) {
                if (!player_entity_.is_valid() || state_ != GameState::Playing) {
                    return;
                }
                const bool a_is_player = (e.entity_a == player_entity_);
                const bool b_is_player = (e.entity_b == player_entity_);
                if (!a_is_player && !b_is_player) {
                    return;
                }
                const vx::ecs::Entity other = a_is_player ? e.entity_b : e.entity_a;
                if (e.is_trigger) {
                    pending_collects_.push_back(other);
                    return;
                }
                for (const auto& h : hazards_) {
                    if (h.entity == other) {
                        pending_hit_point_ = e.contact.point;
                        pending_hit_ = true;
                        break;
                    }
                }
            });

        reset_level();
        return vx::ok();
    }

    void reset_level() {
        // 清理既有动态关卡实体（保留事件订阅与已上传 GPU 资产）
        scene().clear();
        physics().clear();
        crystals_.clear();
        hazards_.clear();
        pending_collects_.clear();
        pending_hit_ = false;
        score_ = 0;
        collected_ = 0;
        hp_ = kInitialHp;
        invuln_timer_ = 0.0f;
        elapsed_time_ = 0.0f;
        autoplay_jump_cd_ = 1.0f;
        state_ = GameState::Playing;

        // 1. 地面与四面静态围墙
        auto floor_e = scene().spawn("arena_floor")
                           .with_position({0.0f, 0.0f, 0.0f})
                           .with_mesh(floor_mesh_, vx::math::Color::white(), true, floor_bounds_)
                           .with<vx::engine::RigidBodyComponent>(vx::engine::RigidBodyComponent{
                               .body_type = vx::physics::BodyType::Static,
                               .shape = vx::physics::ColliderShape::make_box({kArenaHalf, 0.5f, kArenaHalf}, {0.0f, -0.5f, 0.0f}),
                               .material = {.restitution = 0.15f, .friction = 0.6f},
                           })
                           .entity();
        auto& floor_mr = scene().world().get<vx::engine::MeshRendererComponent>(floor_e);
        floor_mr.texture = floor_tex_;
        floor_mr.material = {.metallic = 0.08f, .roughness = 0.82f, .ao = 1.0f};

        const auto spawn_wall = [&](std::string name, vx::math::Vec3 pos, vx::math::Vec3 size) {
            auto we = scene().spawn(std::move(name))
                          .with_position(pos)
                          .with_scale(size)
                          .with_mesh(wall_mesh_, {0.42f, 0.54f, 0.72f, 1.0f}, true, wall_bounds_)
                          .with<vx::engine::RigidBodyComponent>(vx::engine::RigidBodyComponent{
                              .body_type = vx::physics::BodyType::Static,
                              .shape = vx::physics::ColliderShape::make_box({0.5f, 0.5f, 0.5f}),
                              .material = {.restitution = 0.5f, .friction = 0.3f},
                          })
                          .entity();
            scene().world().get<vx::engine::MeshRendererComponent>(we).material = {
                .metallic = 0.35f, .roughness = 0.45f, .ao = 1.0f,
            };
        };
        const vx::f32 wall_h = 1.0f;
        const vx::f32 wall_t = 0.5f;
        const vx::f32 span = kArenaHalf * 2.0f + wall_t * 2.0f;
        spawn_wall("wall_n", {0.0f, wall_h * 0.5f, -kArenaHalf - wall_t * 0.5f}, {span, wall_h, wall_t});
        spawn_wall("wall_s", {0.0f, wall_h * 0.5f,  kArenaHalf + wall_t * 0.5f}, {span, wall_h, wall_t});
        spawn_wall("wall_w", {-kArenaHalf - wall_t * 0.5f, wall_h * 0.5f, 0.0f}, {wall_t, wall_h, span});
        spawn_wall("wall_e", { kArenaHalf + wall_t * 0.5f, wall_h * 0.5f, 0.0f}, {wall_t, wall_h, span});

        // 2. 玩家动态球体
        player_entity_ = scene().spawn("player")
                             .with_position({0.0f, 0.8f, 0.0f})
                             .with_mesh(player_mesh_, vx::math::Color::white(), true, player_bounds_)
                             .with<vx::engine::RigidBodyComponent>(vx::engine::RigidBodyComponent{
                                 .body_type = vx::physics::BodyType::Dynamic,
                                 .shape = vx::physics::ColliderShape::make_sphere(kPlayerRadius),
                                 .material = {.restitution = 0.25f, .friction = 0.2f},
                                 .mass = 1.0f,
                                 .linear_damping = 0.15f,
                             })
                             .entity();
        auto& pmr = scene().world().get<vx::engine::MeshRendererComponent>(player_entity_);
        pmr.texture = player_tex_;
        pmr.material = {.metallic = 0.65f, .roughness = 0.22f, .ao = 1.0f};

        // 3. 8 枚金色能量水晶（触发器）
        for (vx::u32 i = 0; i < kTotalCrystals; ++i) {
            const vx::f32 angle = (static_cast<vx::f32>(i) / static_cast<vx::f32>(kTotalCrystals)) * vx::math::kTwoPi;
            const vx::f32 radius = (i % 2 == 0) ? 3.2f : 4.6f;
            const vx::math::Vec3 pos{std::cos(angle) * radius, 0.45f, std::sin(angle) * radius};
            auto ce = scene().spawn(std::format("crystal_{}", i))
                          .with_position(pos)
                          .with_mesh(crystal_mesh_, {1.0f, 0.88f, 0.28f, 1.0f}, true, crystal_bounds_)
                          .with_velocity({.linear = vx::math::Vec3::zero(), .angular_euler = {0.0f, 2.2f, 0.0f}})
                          .with<vx::engine::RigidBodyComponent>(vx::engine::RigidBodyComponent{
                              .body_type = vx::physics::BodyType::Static,
                              .shape = vx::physics::ColliderShape::make_sphere(0.6f),
                              .is_trigger = true,
                          })
                          .entity();
            scene().world().get<vx::engine::MeshRendererComponent>(ce).material = {
                .metallic = 0.88f, .roughness = 0.18f, .ao = 1.0f, .emissive_strength = 0.45f,
            };
            crystals_.push_back(ce);
        }

        // 4. 3 枚巡逻红色障碍立方体（运动学刚体）
        struct HazardSpec {
            vx::math::Vec3 a;
            vx::math::Vec3 b;
            vx::f32 speed;
            vx::f32 phase;
        };
        const std::array<HazardSpec, 3> specs{{
            {{-4.2f, 0.48f, -2.0f}, {4.2f, 0.48f, -2.0f}, 1.3f, 0.0f},
            {{-4.2f, 0.48f,  2.2f}, {4.2f, 0.48f,  2.2f}, 1.55f, 1.5f},
            {{ 0.0f, 0.48f, -4.5f}, {0.0f, 0.48f,  4.5f}, 1.15f, 0.8f},
        }};
        for (vx::usize i = 0; i < specs.size(); ++i) {
            auto he = scene().spawn(std::format("hazard_{}", i))
                          .with_position(specs[i].a)
                          .with_mesh(hazard_mesh_, {0.98f, 0.25f, 0.22f, 1.0f}, true, hazard_bounds_)
                          .with<vx::engine::RigidBodyComponent>(vx::engine::RigidBodyComponent{
                              .body_type = vx::physics::BodyType::Kinematic,
                              .shape = vx::physics::ColliderShape::make_box({0.425f, 0.425f, 0.425f}),
                              .material = {.restitution = 0.8f, .friction = 0.2f},
                          })
                          .entity();
            scene().world().get<vx::engine::MeshRendererComponent>(he).material = {
                .metallic = 0.4f, .roughness = 0.35f, .ao = 1.0f, .emissive_strength = 0.2f,
            };
            hazards_.push_back({he, specs[i].a, specs[i].b, specs[i].speed, specs[i].phase});
        }

        // 5. 公转动态点光源
        light_pivot_ = scene().spawn("light_pivot")
                           .with_velocity({.linear = vx::math::Vec3::zero(), .angular_euler = {0.0f, 0.6f, 0.0f}})
                           .entity();
        scene().spawn("warm_light")
            .with_parent(light_pivot_)
            .with_position({4.5f, 3.2f, 2.5f})
            .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                .color = {1.0f, 0.76f, 0.42f, 1.0f}, .intensity = 9.0f, .range = 16.0f, .enabled = true,
            });
        scene().spawn("cool_light")
            .with_parent(light_pivot_)
            .with_position({-4.5f, 3.2f, -2.5f})
            .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                .color = {0.35f, 0.75f, 1.0f, 1.0f}, .intensity = 9.0f, .range = 16.0f, .enabled = true,
            });

        // 6. 第三人称跟随主相机（挂载 3D 音频听者）
        camera_entity_ = scene().spawn("main_camera")
                             .with_position({0.0f, 6.8f, 9.2f})
                             .with_rotation(vx::math::Quat::from_euler_xyz({vx::math::to_radians(-36.0f), 0.0f, 0.0f}))
                             .with_camera({
                                 .projection = vx::engine::ProjectionType::Perspective,
                                 .fov_y_deg = 52.0f,
                                 .near_plane = 0.1f,
                                 .far_plane = 100.0f,
                                 .flip_y_for_vulkan = true,
                                 .primary = true,
                             })
                             .with<vx::engine::AudioListenerComponent>(vx::engine::AudioListenerComponent{.primary = true})
                             .entity();

        inspectable_entities_ = {player_entity_, camera_entity_, hazards_[0].entity};
        selected_idx_ = 0;
        set_inspected_entity(player_entity_);
        scene().update_transforms();
    }

    void on_update(vx::f64 dt_d) override {
        const vx::f32 dt = static_cast<vx::f32>(dt_d);

        // 处理系统与界面快捷键
        if (auto* win = window()) {
            const auto& input = win->input();
            if (input.is_key_pressed(vx::platform::KeyCode::Escape)) {
                request_quit();
                return;
            }
            if (input.is_key_pressed(vx::platform::KeyCode::R)) {
                reset_level();
                return;
            }
            if (input.is_key_pressed(vx::platform::KeyCode::F1)) {
                show_perf_ui_ = !show_perf_ui_;
            }
            if (input.is_key_pressed(vx::platform::KeyCode::F2)) {
                show_inspector_ui_ = !show_inspector_ui_;
            }
            if (input.is_key_pressed(vx::platform::KeyCode::Tab) && !inspectable_entities_.empty()) {
                selected_idx_ = (selected_idx_ + 1) % inspectable_entities_.size();
                set_inspected_entity(inspectable_entities_[selected_idx_]);
            }
        }

        // 1. 延迟处理触发器收集与危险碰撞
        for (vx::ecs::Entity ce : pending_collects_) {
            const auto it = std::find(crystals_.begin(), crystals_.end(), ce);
            if (it == crystals_.end() || !scene().world().alive(ce)) {
                continue;
            }
            const auto pos = scene().world().get<vx::engine::TransformComponent>(ce).local.position;
            crystals_.erase(it);
            (void)scene().destroy_recursive(ce);
            ++collected_;
            score_ += 100;
            if (collect_clip_.is_valid()) {
                const vx::f32 pitch = 0.85f + static_cast<vx::f32>(collected_) * 0.08f;
                (void)audio().play(collect_clip_, {
                    .bus = vx::audio::AudioBus::Sfx,
                    .volume = 0.65f,
                    .pitch = pitch,
                    .spatial = true,
                    .position = pos,
                    .min_distance = 1.5f,
                    .max_distance = 30.0f,
                });
            }
            if (crystals_.empty()) {
                state_ = GameState::Victory;
            }
        }
        pending_collects_.clear();

        if (pending_hit_) {
            pending_hit_ = false;
            if (invuln_timer_ <= 0.0f && state_ == GameState::Playing) {
                --hp_;
                invuln_timer_ = 1.0f;
                if (hit_clip_.is_valid()) {
                    (void)audio().play(hit_clip_, {
                        .bus = vx::audio::AudioBus::Sfx,
                        .volume = 0.85f,
                        .spatial = true,
                        .position = pending_hit_point_,
                        .min_distance = 1.5f,
                        .max_distance = 30.0f,
                    });
                }
                if (auto* rb = scene().world().try_get<vx::engine::RigidBodyComponent>(player_entity_);
                    rb && rb->handle.is_valid()) {
                    const auto ppos = scene().world().get<vx::engine::TransformComponent>(player_entity_).local.position;
                    const vx::math::Vec3 kb = vx::math::normalize_safe(
                        vx::math::Vec3{ppos.x - pending_hit_point_.x, 0.0f, ppos.z - pending_hit_point_.z},
                        {0.0f, 0.0f, 1.0f});
                    physics().apply_impulse(rb->handle, kb * 5.0f + vx::math::Vec3{0.0f, 3.2f, 0.0f});
                }
                if (hp_ <= 0) {
                    hp_ = 0;
                    state_ = GameState::GameOver;
                }
            }
        }

        if (state_ == GameState::Playing) {
            elapsed_time_ += dt;
        }
        if (invuln_timer_ > 0.0f) {
            invuln_timer_ = std::max(0.0f, invuln_timer_ - dt);
        }

        // 2. 更新巡逻障碍物位置
        for (const auto& h : hazards_) {
            if (!scene().world().alive(h.entity)) {
                continue;
            }
            const vx::f32 t = 0.5f + 0.5f * std::sin(elapsed_time_ * h.speed + h.phase);
            const vx::math::Vec3 pos = vx::math::lerp(h.start, h.end, t);
            scene().world().get<vx::engine::TransformComponent>(h.entity).set_position(pos);
        }

        // 3. 玩家移动、自动游玩导航与射线接地跳跃
        if (state_ == GameState::Playing && scene().world().alive(player_entity_)) {
            auto& ptf = scene().world().get<vx::engine::TransformComponent>(player_entity_);
            auto& prb = scene().world().get<vx::engine::RigidBodyComponent>(player_entity_);

            vx::math::Vec3 move_dir = vx::math::Vec3::zero();
            bool want_jump = false;

            if (options_.autoplay) {
                // 自动巡航朝向最近未收集水晶
                vx::f32 best_d2 = 1e9f;
                vx::math::Vec3 target = vx::math::Vec3::zero();
                bool has_target = false;
                for (vx::ecs::Entity ce : crystals_) {
                    if (!scene().world().alive(ce)) {
                        continue;
                    }
                    const auto cpos = scene().world().get<vx::engine::TransformComponent>(ce).local.position;
                    const vx::math::Vec3 d{cpos.x - ptf.local.position.x, 0.0f, cpos.z - ptf.local.position.z};
                    const vx::f32 d2 = vx::math::length_sq(d);
                    if (d2 < best_d2) {
                        best_d2 = d2;
                        target = d;
                        has_target = true;
                    }
                }
                if (has_target) {
                    move_dir = vx::math::normalize_safe(target, vx::math::Vec3::zero());
                }
                autoplay_jump_cd_ -= dt;
                if (autoplay_jump_cd_ <= 0.0f) {
                    want_jump = true;
                    autoplay_jump_cd_ = 1.6f;
                }
            } else if (auto* win = window()) {
                const auto& input = win->input();
                if (input.is_key_down(vx::platform::KeyCode::W) || input.is_key_down(vx::platform::KeyCode::Up)) {
                    move_dir.z -= 1.0f;
                }
                if (input.is_key_down(vx::platform::KeyCode::S) || input.is_key_down(vx::platform::KeyCode::Down)) {
                    move_dir.z += 1.0f;
                }
                if (input.is_key_down(vx::platform::KeyCode::A) || input.is_key_down(vx::platform::KeyCode::Left)) {
                    move_dir.x -= 1.0f;
                }
                if (input.is_key_down(vx::platform::KeyCode::D) || input.is_key_down(vx::platform::KeyCode::Right)) {
                    move_dir.x += 1.0f;
                }
                want_jump = input.is_key_pressed(vx::platform::KeyCode::Space);
            }

            if (auto* body = prb.handle.is_valid() ? physics().get_body(prb.handle) : nullptr) {
                const vx::f32 move_speed = options_.autoplay ? 8.5f : 6.8f;
                if (vx::math::length_sq(move_dir) > 0.0f) {
                    const vx::math::Vec3 dir = vx::math::normalize_safe(move_dir, vx::math::Vec3::zero());
                    body->linear_velocity.x = vx::math::lerp(body->linear_velocity.x, dir.x * move_speed, std::min(1.0f, dt * 10.0f));
                    body->linear_velocity.z = vx::math::lerp(body->linear_velocity.z, dir.z * move_speed, std::min(1.0f, dt * 10.0f));
                }
                if (want_jump) {
                    // 使用物理射线检测脚下地面，防止空中二段跳
                    const auto ground_hit = physics().raycast(
                        {ptf.local.position + vx::math::Vec3{0.0f, -kPlayerRadius * 0.5f, 0.0f},
                         vx::math::Vec3::down()},
                        kPlayerRadius + 0.15f);
                    if (ground_hit.has_value()) {
                        body->linear_velocity.y = 6.2f;
                        if (jump_clip_.is_valid()) {
                            (void)audio().play(jump_clip_, {
                                .bus = vx::audio::AudioBus::Sfx,
                                .volume = 0.35f,
                                .spatial = true,
                                .position = ptf.local.position,
                            });
                        }
                    }
                }
            }

            // 第三人称平滑跟随相机
            if (auto* cam_tf = scene().world().try_get<vx::engine::TransformComponent>(camera_entity_)) {
                const vx::math::Vec3 desired{
                    ptf.local.position.x * 0.45f,
                    6.8f,
                    ptf.local.position.z * 0.45f + 9.4f,
                };
                cam_tf->set_position(vx::math::lerp(cam_tf->local.position, desired, std::min(1.0f, dt * 6.0f)));
            }
        }

        // 4. 调试线框可视化（巡逻轨道与危险 AABB）
        if (show_patrol_lines_) {
            auto& dbg = renderer().debug_draw();
            for (const auto& h : hazards_) {
                dbg.line(h.start, h.end, {0.95f, 0.25f, 0.22f, 0.55f});
                if (scene().world().alive(h.entity)) {
                    const auto& htf = scene().world().get<vx::engine::TransformComponent>(h.entity);
                    const auto& hrb = scene().world().get<vx::engine::RigidBodyComponent>(h.entity);
                    dbg.aabb(hrb.shape.compute_world_aabb(htf.local.position), {1.0f, 0.32f, 0.28f, 0.75f});
                }
            }
        }
    }

    void on_ui(vx::ui::UiContext& ui_ctx) override {
        // 1. 左上角中文游戏 HUD 窗口（Dear ImGui + 动态中文字体图集）
        if (ui_ctx.begin_window("水晶竞技场", {16.0f, 16.0f}, {300.0f, 224.0f})) {
            const vx::math::Color hp_col = hp_ >= 2
                                               ? vx::math::Color{0.22f, 0.88f, 0.48f, 1.0f}
                                               : vx::math::Color{0.96f, 0.28f, 0.24f, 1.0f};
            ui_ctx.progress_bar(
                static_cast<vx::f32>(hp_) / static_cast<vx::f32>(kInitialHp),
                std::format("生命值 {}/{}", hp_, kInitialHp),
                20.0f,
                hp_col);
            ui_ctx.label(std::format("得分: {}   |   水晶: {}/{}", score_, collected_, kTotalCrystals));
            if (state_ == GameState::Victory) {
                ui_ctx.label("恭喜通关！按 [R] 重新开始", {0.38f, 0.96f, 0.52f, 1.0f});
            } else if (state_ == GameState::GameOver) {
                ui_ctx.label("挑战失败！按 [R] 重新开始", {1.0f, 0.38f, 0.32f, 1.0f});
            } else {
                ui_ctx.label("WASD 移动  |  空格 跳跃  |  R 重开", {0.62f, 0.70f, 0.80f, 1.0f});
            }
            ui_ctx.separator();
            if (ui_ctx.slider_float("音效音量", sfx_volume_, 0.0f, 1.0f)) {
                audio().set_bus_volume(vx::audio::AudioBus::Sfx, sfx_volume_);
            }
            ui_ctx.toggle_switch("显示巡逻轨迹", show_patrol_lines_);
            if (ui_ctx.button("重新开始游戏", {-1.0f, 26.0f})) {
                reset_level();
            }
            ui_ctx.end_window();
        }

        // 2. 右上角可折叠性能信息面板 [F1]
        const auto vp_w = static_cast<vx::f32>(window() ? window()->size().x : config().window_width);
        if (show_perf_ui_ &&
            ui_ctx.begin_window("性能监控 [F1]", {std::max(16.0f, vp_w - 276.0f), 16.0f}, {260.0f, 126.0f}, &show_perf_ui_)) {
            const auto& stats = last_render_stats();
            ui_ctx.label(std::format("FPS: {:.1f} | 帧数: {}", timer().fps(), frame_index()));
            ui_ctx.label(std::format("绘制: {} | 阴影: {} | 三角形: {}",
                                     stats.visible_draw_calls, stats.shadow_draw_calls, stats.triangle_count));
            ui_ctx.label(std::format("物理刚体: {} | 音频: {}",
                                     physics().body_count(), vx::audio::to_string(audio().active_backend())));
            ui_ctx.end_window();
        }

        // 3. 交互式反射检查器窗口 [F2]
        if (show_inspector_ui_) {
            vx::ecs::Entity selected = inspected_entity();
            vx::engine::ReflectInspector::draw_ui(ui_ctx, scene(), selected, inspectable_entities_, &show_inspector_ui_);
            set_inspected_entity(selected);
        }
    }

    void on_shutdown() override {
        const char* state_name = (state_ == GameState::Victory)
                                     ? "Victory"
                                     : (state_ == GameState::GameOver ? "GameOver" : "Playing");
        const auto& stats = last_render_stats();
        const auto& uist = ui().stats();
        vx::log::CategoryLogger log{"arena"};
        log.info("Arena 结束 | 状态={} | 得分={} | 水晶={}/{} | HP={} | 帧数={} | 音频={} | UI窗口={} | UI顶点={} | 三角形={}",
                 state_name,
                 score_,
                 collected_,
                 kTotalCrystals,
                 hp_,
                 frame_index(),
                 vx::audio::to_string(audio().active_backend()),
                 uist.window_count,
                 uist.vertex_count,
                 stats.triangle_count);
    }

private:
    struct HazardInfo {
        vx::ecs::Entity entity{vx::ecs::Entity::invalid()};
        vx::math::Vec3 start{};
        vx::math::Vec3 end{};
        vx::f32 speed{1.0f};
        vx::f32 phase{0.0f};
    };

    GameOptions options_{};
    GameState state_{GameState::Playing};
    vx::i32 score_{0};
    vx::u32 collected_{0};
    vx::i32 hp_{kInitialHp};
    vx::f32 invuln_timer_{0.0f};
    vx::f32 elapsed_time_{0.0f};
    vx::f32 autoplay_jump_cd_{1.0f};

    vx::engine::MeshHandle floor_mesh_{vx::engine::MeshHandle::invalid()};
    vx::engine::MeshHandle wall_mesh_{vx::engine::MeshHandle::invalid()};
    vx::engine::MeshHandle player_mesh_{vx::engine::MeshHandle::invalid()};
    vx::engine::MeshHandle crystal_mesh_{vx::engine::MeshHandle::invalid()};
    vx::engine::MeshHandle hazard_mesh_{vx::engine::MeshHandle::invalid()};
    vx::math::Aabb floor_bounds_{vx::math::Aabb::empty()};
    vx::math::Aabb wall_bounds_{vx::math::Aabb::empty()};
    vx::math::Aabb player_bounds_{vx::math::Aabb::empty()};
    vx::math::Aabb crystal_bounds_{vx::math::Aabb::empty()};
    vx::math::Aabb hazard_bounds_{vx::math::Aabb::empty()};
    vx::engine::TextureAssetHandle floor_tex_{vx::engine::TextureAssetHandle::invalid()};
    vx::engine::TextureAssetHandle player_tex_{vx::engine::TextureAssetHandle::invalid()};

    vx::audio::AudioClipHandle collect_clip_{vx::audio::AudioClipHandle::invalid()};
    vx::audio::AudioClipHandle hit_clip_{vx::audio::AudioClipHandle::invalid()};
    vx::audio::AudioClipHandle jump_clip_{vx::audio::AudioClipHandle::invalid()};

    vx::ecs::Entity player_entity_{vx::ecs::Entity::invalid()};
    vx::ecs::Entity camera_entity_{vx::ecs::Entity::invalid()};
    vx::ecs::Entity light_pivot_{vx::ecs::Entity::invalid()};
    std::vector<vx::ecs::Entity> crystals_{};
    std::vector<HazardInfo> hazards_{};
    std::vector<vx::ecs::Entity> inspectable_entities_{};
    vx::usize selected_idx_{0};

    std::vector<vx::ecs::Entity> pending_collects_{};
    bool pending_hit_{false};
    vx::math::Vec3 pending_hit_point_{};
    vx::event::ScopedConnection collision_conn_{};
    bool show_perf_ui_{true};
    bool show_inspector_ui_{false};
    bool show_patrol_lines_{true};
    vx::f32 sfx_volume_{0.85f};
};

} // namespace

int main(int argc, char** argv) {
    vx::engine::EngineConfig cfg{};
    cfg.app_name = "VitaminX - Crystal Arena";
    cfg.window_width = 1280;
    cfg.window_height = 720;
    cfg.backend = vx::engine::RendererBackend::Auto;
    cfg.overlay.show_perf_hud = false;
    cfg.overlay.show_inspector_hud = false;

    GameOptions opts{};
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--headless") {
            cfg.headless = true;
        } else if (arg == "--null") {
            cfg.headless = true;
            cfg.backend = vx::engine::RendererBackend::Null;
        } else if (arg == "--autoplay") {
            opts.autoplay = true;
        } else if (arg.starts_with("--frames=")) {
            if (auto parsed = vx::text::parse_u64(arg.substr(9)); parsed) {
                cfg.max_frames = *parsed;
            }
        }
    }

#if defined(VX_ENGINE_SHADER_DIR)
    if (cfg.backend != vx::engine::RendererBackend::Null && vx::engine::has_vulkan_backend()) {
        cfg.renderer.vertex_shader_path = "/shaders/mesh3d.vert.spv";
        cfg.renderer.fragment_shader_path = "/shaders/mesh3d.frag.spv";
        cfg.renderer.skinned_vertex_shader_path = "/shaders/skinned_mesh3d.vert.spv";
        cfg.renderer.shadow_vertex_shader_path = "/shaders/shadow_depth.vert.spv";
        cfg.renderer.debug_vertex_shader_path = "/shaders/debug_line.vert.spv";
        cfg.renderer.debug_fragment_shader_path = "/shaders/debug_line.frag.spv";
        cfg.renderer.sprite_vertex_shader_path = "/shaders/sprite2d.vert.spv";
        cfg.renderer.sprite_fragment_shader_path = "/shaders/sprite2d.frag.spv";
        cfg.renderer.ui_vertex_shader_path = "/shaders/imgui.vert.spv";
        cfg.renderer.ui_fragment_shader_path = "/shaders/imgui.frag.spv";
        cfg.renderer.skybox_vertex_shader_path = "/shaders/skybox.vert.spv";
        cfg.renderer.skybox_fragment_shader_path = "/shaders/skybox.frag.spv";
        cfg.renderer.fullscreen_vertex_shader_path = "/shaders/fullscreen.vert.spv";
        cfg.renderer.post_bright_fragment_shader_path = "/shaders/post_bright.frag.spv";
        cfg.renderer.post_blur_fragment_shader_path = "/shaders/post_blur.frag.spv";
        cfg.renderer.post_ssao_fragment_shader_path = "/shaders/post_ssao.frag.spv";
        cfg.renderer.post_ssao_blur_fragment_shader_path = "/shaders/post_ssao_blur.frag.spv";
        cfg.renderer.post_tonemap_fragment_shader_path = "/shaders/post_tonemap.frag.spv";
        cfg.renderer.post_fxaa_fragment_shader_path = "/shaders/post_fxaa.frag.spv";
        cfg.renderer.particle_vertex_shader_path = "/shaders/particle.vert.spv";
        cfg.renderer.particle_fragment_shader_path = "/shaders/particle.frag.spv";
    }
#endif

    vx::log::default_logger().set_level(vx::log::Level::Info);
    ArenaGameApp app{opts};
    return app.run(cfg);
}
