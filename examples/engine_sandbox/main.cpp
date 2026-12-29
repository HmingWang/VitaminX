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

class SandboxApp final : public vx::engine::Application {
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
        vx::log::CategoryLogger log{"sandbox"};
        log.info("Engine Sandbox 初始化完成 | 后端={} | 无头={}",
                 vx::rhi::to_string(device().info().backend),
                 device().info().headless);

        // 生成程序化 3D 网格资产并上传至 GPU
        const auto cube_data = vx::engine::make_cube(1.1f, {0.32f, 0.72f, 0.98f, 1.0f});
        const auto pyramid_data = vx::engine::make_pyramid(0.75f, 1.0f, {0.98f, 0.68f, 0.28f, 1.0f});
        const auto sphere_data = vx::engine::make_uv_sphere(0.35f, 24, 16, {0.42f, 0.95f, 0.56f, 1.0f});
        const auto floor_data = vx::engine::make_quad(8.0f, 8.0f, {0.26f, 0.29f, 0.36f, 1.0f});

        auto cube_mesh = assets().get_or_create_mesh("cube", cube_data);
        auto pyramid_mesh = assets().get_or_create_mesh("pyramid", pyramid_data);
        auto sphere_mesh = assets().get_or_create_mesh("sphere", sphere_data);
        auto floor_mesh = assets().get_or_create_mesh("floor", floor_data);
        if (!cube_mesh || !pyramid_mesh || !sphere_mesh || !floor_mesh) {
            return vx::err(vx::ErrorCode::InternalError, "创建沙盒网格资产失败");
        }

        // 生成程序化棋盘格纹理并通过 Staging 上传至 GPU
        const auto floor_img = vx::engine::make_checkerboard_image(
            128, 128, 16, {0.34f, 0.38f, 0.46f, 1.0f}, {0.18f, 0.21f, 0.26f, 1.0f});
        const auto cube_img = vx::engine::make_checkerboard_image(
            64, 64, 16, {0.95f, 0.98f, 1.0f, 1.0f}, {0.58f, 0.72f, 0.92f, 1.0f});
        auto floor_tex = assets().get_or_create_texture(
            "floor_checker", floor_img.width, floor_img.height, floor_img.as_bytes());
        auto cube_tex = assets().get_or_create_texture(
            "cube_checker", cube_img.width, cube_img.height, cube_img.as_bytes());
        if (!floor_tex || !cube_tex) {
            return vx::err(vx::ErrorCode::InternalError, "创建沙盒纹理资产失败");
        }

        // 地面（哑光粗糙材质 + 静态盒碰撞体）
        auto floor_e = scene().spawn("floor")
                           .with_position({0.0f, -1.2f, 0.0f})
                           .with_mesh(*floor_mesh, vx::math::Color::white(), true, floor_data.bounds)
                           .with<vx::engine::RigidBodyComponent>(vx::engine::RigidBodyComponent{
                               .body_type = vx::physics::BodyType::Static,
                               .shape = vx::physics::ColliderShape::make_box({4.0f, 0.5f, 4.0f}, {0.0f, -0.5f, 0.0f}),
                               .material = {.restitution = 0.55f, .friction = 0.5f},
                           })
                           .entity();
        auto& floor_mr = scene().world().get<vx::engine::MeshRendererComponent>(floor_e);
        floor_mr.texture = *floor_tex;
        floor_mr.material = {.metallic = 0.05f, .roughness = 0.85f, .ao = 1.0f};

        // 两个从高处落下的动态物理刚体（弹性球体与立方体）
        const auto ball_e = scene().spawn("physics_ball")
                                .with_position({-2.2f, 3.2f, 0.8f})
                                .with_mesh(*sphere_mesh, {0.95f, 0.45f, 0.35f, 1.0f}, true, sphere_data.bounds)
                                .with<vx::engine::RigidBodyComponent>(vx::engine::RigidBodyComponent{
                                    .body_type = vx::physics::BodyType::Dynamic,
                                    .shape = vx::physics::ColliderShape::make_sphere(0.35f),
                                    .material = {.restitution = 0.6f, .friction = 0.35f},
                                    .mass = 1.0f,
                                })
                                .entity();
        scene().world().get<vx::engine::MeshRendererComponent>(ball_e).material = {
            .metallic = 0.4f, .roughness = 0.25f, .ao = 1.0f,
        };

        const auto crate_e = scene().spawn("physics_crate")
                                 .with_position({2.1f, 2.4f, 0.6f})
                                 .with_scale({0.6f, 0.6f, 0.6f})
                                 .with_mesh(*cube_mesh, {0.45f, 0.9f, 0.55f, 1.0f}, true, cube_data.bounds)
                                 .with<vx::engine::RigidBodyComponent>(vx::engine::RigidBodyComponent{
                                     .body_type = vx::physics::BodyType::Dynamic,
                                     .shape = vx::physics::ColliderShape::make_box({0.33f, 0.33f, 0.33f}),
                                     .material = {.restitution = 0.35f, .friction = 0.6f},
                                     .mass = 1.5f,
                                 })
                                 .entity();
        scene().world().get<vx::engine::MeshRendererComponent>(crate_e).material = {
            .metallic = 0.15f, .roughness = 0.65f, .ao = 1.0f,
        };

        // 合成确定性碰撞冲击音效（与 SDL3 完全解耦）
        impact_clip_ = audio().register_clip("impact", vx::audio::make_impact_sfx(0.18f, 48000, 175.0f));

        collision_conn_ = scene().world().events().subscribe_scoped<vx::physics::CollisionEnterEvent>(
            [this](const vx::physics::CollisionEnterEvent& e) {
                ++collision_events_;
                if (impact_clip_.is_valid()) {
                    (void)audio().play(impact_clip_, {
                        .bus = vx::audio::AudioBus::Sfx,
                        .volume = 0.65f,
                        .spatial = true,
                        .position = e.contact.point,
                        .min_distance = 1.5f,
                        .max_distance = 25.0f,
                    });
                }
            });

        // 第 1 层：中心旋转金属立方体
        const auto center_cube = scene().spawn("center_cube")
                                     .with_position({0.0f, 0.2f, 0.0f})
                                     .with_mesh(*cube_mesh, vx::math::Color::white(), true, cube_data.bounds)
                                     .with_velocity({
                                         .linear = vx::math::Vec3::zero(),
                                         .angular_euler = {0.25f, 0.85f, 0.1f},
                                     })
                                     .entity();
        auto& cube_mr = scene().world().get<vx::engine::MeshRendererComponent>(center_cube);
        cube_mr.texture = *cube_tex;
        cube_mr.material = {.metallic = 0.72f, .roughness = 0.28f, .ao = 1.0f};

        // 第 2 层：挂接在立方体下的轨道空节点
        const auto orbit_pivot = scene().spawn("orbit_pivot")
                                     .with_parent(center_cube)
                                     .with_velocity({
                                         .linear = vx::math::Vec3::zero(),
                                         .angular_euler = {0.0f, 1.4f, 0.0f},
                                     })
                                     .entity();

        // 第 3 层：公转金字塔与高光卫星球体
        const auto pyramid_e = scene().spawn("orbit_pyramid")
                                   .with_parent(orbit_pivot)
                                   .with_position({2.0f, -0.3f, 0.0f})
                                   .with_mesh(*pyramid_mesh, vx::math::Color::white(), true, pyramid_data.bounds)
                                   .entity();
        scene().world().get<vx::engine::MeshRendererComponent>(pyramid_e).material = {
            .metallic = 0.25f, .roughness = 0.45f, .ao = 1.0f,
        };

        const auto moon_e = scene().spawn("orbit_moon")
                                .with_parent(orbit_pivot)
                                .with_position({-1.8f, 0.4f, 0.0f})
                                .with_mesh(*sphere_mesh, vx::math::Color::white(), true, sphere_data.bounds)
                                .entity();
        scene().world().get<vx::engine::MeshRendererComponent>(moon_e).material = {
            .metallic = 0.9f, .roughness = 0.16f, .ao = 1.0f,
        };

        // 2 盏跟随轨道节点公转的彩色点光源
        scene().spawn("warm_light")
            .with_parent(orbit_pivot)
            .with_position({2.6f, 1.2f, 1.6f})
            .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                .color = {1.0f, 0.65f, 0.35f, 1.0f},
                .intensity = 5.0f,
                .range = 10.0f,
                .enabled = true,
            });
        scene().spawn("cool_light")
            .with_parent(orbit_pivot)
            .with_position({-2.4f, 0.9f, -1.6f})
            .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                .color = {0.35f, 0.72f, 1.0f, 1.0f},
                .intensity = 5.0f,
                .range = 10.0f,
                .enabled = true,
            });
        hud_tex_ = *cube_tex;

        // 主相机：位于 +Z 俯视原点
        camera_entity_ = scene().spawn("main_camera")
                             .with_position({0.0f, 2.0f, 5.8f})
                             .with_rotation(vx::math::Quat::from_euler_xyz({vx::math::to_radians(-18.0f), 0.0f, 0.0f}))
                             .with_camera({
                                 .projection = vx::engine::ProjectionType::Perspective,
                                 .fov_y_deg = 55.0f,
                                 .near_plane = 0.1f,
                                 .far_plane = 100.0f,
                                 .flip_y_for_vulkan = true,
                                 .primary = true,
                             })
                             .with<vx::engine::AudioListenerComponent>(vx::engine::AudioListenerComponent{.primary = true})
                             .entity();

        // 收集可用 Tab 轮换检视的实体列表并默认选中中心立方体
        inspectable_entities_ = {
            center_cube,
            ball_e,
            crate_e,
            scene().find_by_name("warm_light"),
            camera_entity_,
        };
        selected_idx_ = 0;
        set_inspected_entity(center_cube);

        return vx::ok();
    }

    void on_update(vx::f64 dt) override {
        // 每帧提交参考地面网格、世界坐标轴与物理碰撞体线框（DebugDraw）
        if (show_debug_lines_) {
            auto& dbg = renderer().debug_draw();
            dbg.grid(4.5f, 9, {0.35f, 0.40f, 0.50f, 0.65f}, -1.19f);
            dbg.axes(vx::math::Transform::identity(), 1.4f);
            scene().world().view<vx::engine::TransformComponent, vx::engine::RigidBodyComponent>().each(
                [&](vx::engine::TransformComponent& tf, vx::engine::RigidBodyComponent& rb) {
                    if (rb.body_type == vx::physics::BodyType::Dynamic) {
                        dbg.aabb(rb.shape.compute_world_aabb(tf.local.position), {0.2f, 1.0f, 0.4f, 0.9f});
                    }
                });
            dbg.ray({{-2.2f, 4.0f, 0.8f}, {0.0f, -1.0f, 0.0f}}, 5.5f, {1.0f, 0.85f, 0.25f, 0.8f});
        }

        // 每帧提交左上角 2D HUD 徽标精灵（Renderer2D）
        const auto vp = window()
                            ? window()->size()
                            : vx::math::Vec2u{config().window_width, config().window_height};
        auto& r2d = renderer().renderer2d();
        r2d.begin(vx::engine::Renderer2D::screen_projection(
            static_cast<vx::f32>(vp.x), static_cast<vx::f32>(vp.y)));
        r2d.draw_sprite({
            .position = {20.0f, 20.0f},
            .size = {52.0f, 52.0f},
            .tint = {1.0f, 1.0f, 1.0f, 0.9f},
            .texture = hud_tex_,
            .layer = 1,
        });
        r2d.draw_quad({16.0f, 16.0f}, {60.0f, 60.0f}, {0.08f, 0.12f, 0.20f, 0.65f}, 0);
        r2d.end();

        auto* win = window();
        if (!win) {
            return;
        }
        const auto& input = win->input();
        if (input.is_key_pressed(vx::platform::KeyCode::Escape) && !ui().wants_capture_keyboard()) {
            request_quit();
            return;
        }
        if (input.is_key_pressed(vx::platform::KeyCode::F1)) {
            show_console_ui_ = !show_console_ui_;
        }
        if (input.is_key_pressed(vx::platform::KeyCode::F2)) {
            show_inspector_ui_ = !show_inspector_ui_;
        }
        if (input.is_key_pressed(vx::platform::KeyCode::Tab) && !inspectable_entities_.empty()) {
            selected_idx_ = (selected_idx_ + 1) % inspectable_entities_.size();
            set_inspected_entity(inspectable_entities_[selected_idx_]);
        }

        if (ui().wants_text_input()) {
            return;
        }

        auto* cam_tf = scene().world().try_get<vx::engine::TransformComponent>(camera_entity_);
        if (!cam_tf) {
            return;
        }
        const vx::f32 speed = 3.5f * static_cast<vx::f32>(dt);
        vx::math::Vec3 delta = vx::math::Vec3::zero();
        if (input.is_key_down(vx::platform::KeyCode::W) || input.is_key_down(vx::platform::KeyCode::Up)) {
            delta.z -= speed;
        }
        if (input.is_key_down(vx::platform::KeyCode::S) || input.is_key_down(vx::platform::KeyCode::Down)) {
            delta.z += speed;
        }
        if (input.is_key_down(vx::platform::KeyCode::A) || input.is_key_down(vx::platform::KeyCode::Left)) {
            delta.x -= speed;
        }
        if (input.is_key_down(vx::platform::KeyCode::D) || input.is_key_down(vx::platform::KeyCode::Right)) {
            delta.x += speed;
        }
        if (vx::math::length_sq(delta) > 0.0f) {
            cam_tf->set_position(cam_tf->local.position + delta);
        }
    }

    void on_ui(vx::ui::UiContext& ui_ctx) override {
        // 顶部主菜单栏
        if (ui_ctx.begin_main_menu_bar()) {
            if (ui_ctx.begin_menu("视图")) {
                if (ui_ctx.menu_item("引擎控制台", "F1", show_console_ui_)) {
                    show_console_ui_ = !show_console_ui_;
                }
                if (ui_ctx.menu_item("属性检查器", "F2", show_inspector_ui_)) {
                    show_inspector_ui_ = !show_inspector_ui_;
                }
                ui_ctx.separator();
                if (ui_ctx.menu_item("ImGui Demo 演示窗口", {}, show_imgui_demo_)) {
                    show_imgui_demo_ = !show_imgui_demo_;
                }
                ui_ctx.end_menu();
            }
            ui_ctx.end_main_menu_bar();
        }

        // 记录 FPS 曲线样本
        const auto cur_fps = static_cast<vx::f32>(timer().fps());
        fps_history_[fps_cursor_] = cur_fps;
        fps_cursor_ = (fps_cursor_ + 1) % fps_history_.size();

        const auto vp_w = static_cast<vx::f32>(window() ? window()->size().x : config().window_width);
        if (show_console_ui_ &&
            ui_ctx.begin_window("引擎控制台 [F1]", {std::max(20.0f, vp_w - 320.0f), 32.0f}, {304.0f, 310.0f}, &show_console_ui_)) {
            const auto& stats = last_render_stats();
            if (ui_ctx.collapsing_header("运行统计", true)) {
                ui_ctx.label(std::format("FPS: {:.1f}  |  帧数: {}", cur_fps, frame_index()));
                ui_ctx.plot_lines("FPS", fps_history_, 0.0f, 144.0f, {0.0f, 48.0f}, std::format("{:.0f} FPS", cur_fps));
                ui_ctx.label(std::format("绘制: {}  |  阴影: {}  |  三角面: {}",
                                         stats.visible_draw_calls, stats.shadow_draw_calls, stats.triangle_count));
                ui_ctx.label(std::format("刚体: {}  |  碰撞: {}  |  音频: {}",
                                         physics().body_count(), collision_events_, vx::audio::to_string(audio().active_backend())));
            }
            ui_ctx.separator();
            if (ui_ctx.slider_float("主音量", master_volume_, 0.0f, 1.0f)) {
                audio().set_bus_volume(vx::audio::AudioBus::Master, master_volume_);
            }
            ui_ctx.toggle_switch("显示调试线框", show_debug_lines_);
            ui_ctx.checkbox("显示 ImGui Demo", show_imgui_demo_);
            if (ui_ctx.button("重置物理刚体", {-1.0f, 26.0f})) {
                if (const auto ball = scene().find_by_name("physics_ball"); ball.is_valid()) {
                    if (auto* rb = scene().world().try_get<vx::engine::RigidBodyComponent>(ball);
                        rb && rb->handle.is_valid()) {
                        if (auto* body = physics().get_body(rb->handle)) {
                            body->position = {-2.2f, 3.2f, 0.8f};
                            body->linear_velocity = vx::math::Vec3::zero();
                        }
                    }
                }
                if (const auto crate = scene().find_by_name("physics_crate"); crate.is_valid()) {
                    if (auto* rb = scene().world().try_get<vx::engine::RigidBodyComponent>(crate);
                        rb && rb->handle.is_valid()) {
                        if (auto* body = physics().get_body(rb->handle)) {
                            body->position = {2.1f, 2.4f, 0.6f};
                            body->linear_velocity = vx::math::Vec3::zero();
                        }
                    }
                }
            }
            ui_ctx.end_window();
        }

        if (show_inspector_ui_) {
            vx::ecs::Entity selected = inspected_entity();
            vx::engine::ReflectInspector::draw_ui(ui_ctx, scene(), selected, inspectable_entities_, &show_inspector_ui_);
            set_inspected_entity(selected);
        }

        if (show_imgui_demo_) {
            ui_ctx.show_demo_window(&show_imgui_demo_);
        }
    }

    void on_shutdown() override {
        const auto& stats = last_render_stats();
        vx::log::CategoryLogger log{"sandbox"};
        const auto& hud = last_overlay_stats();
        log.info("沙盒结束 | 帧数={} | 可见={} | 阴影Draw={} | 刚体={} | 碰撞事件={} | 音频后端={} | HUD面板={} | HUD字符={} | 调试线={} | 三角形={}",
                 frame_index(),
                 stats.visible_draw_calls,
                 stats.shadow_draw_calls,
                 physics().body_count(),
                 collision_events_,
                 vx::audio::to_string(audio().active_backend()),
                 hud.panel_count,
                 hud.text_chars,
                 stats.debug_line_count,
                 stats.triangle_count);
    }

private:
    vx::ecs::Entity camera_entity_{vx::ecs::Entity::invalid()};
    std::vector<vx::ecs::Entity> inspectable_entities_{};
    vx::usize selected_idx_{0};
    vx::engine::TextureAssetHandle hud_tex_{vx::engine::TextureAssetHandle::invalid()};
    vx::audio::AudioClipHandle impact_clip_{vx::audio::AudioClipHandle::invalid()};
    vx::event::ScopedConnection collision_conn_{};
    vx::u32 collision_events_{0};
    bool show_console_ui_{true};
    bool show_inspector_ui_{true};
    bool show_imgui_demo_{false};
    bool show_debug_lines_{true};
    vx::f32 master_volume_{0.85f};
    std::array<vx::f32, 60> fps_history_{};
    vx::usize fps_cursor_{0};
};

} // namespace

int main(int argc, char** argv) {
    vx::engine::EngineConfig cfg{};
    cfg.app_name = "VitaminX - Engine Sandbox";
    cfg.window_width = 1280;
    cfg.window_height = 720;
    cfg.backend = vx::engine::RendererBackend::Auto;
    cfg.overlay.show_perf_hud = false;
    cfg.overlay.show_inspector_hud = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--headless") {
            cfg.headless = true;
        } else if (arg == "--null") {
            cfg.headless = true;
            cfg.backend = vx::engine::RendererBackend::Null;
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
    SandboxApp app;
    return app.run(cfg);
}
