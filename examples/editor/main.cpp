import std;
import vx.core;
import vx.text;
import vx.io;
import vx.math;
import vx.ecs;
import vx.physics;
import vx.platform;
import vx.ui;
import vx.rhi;
import vx.engine;

namespace {

constexpr std::string_view kWinHierarchy = "场景层级树";
constexpr std::string_view kWinViewport = "3D 视口";
constexpr std::string_view kWinInspector = "属性检查器";
constexpr std::string_view kWinConsole = "控制台";
constexpr std::string_view kWinAssets = "资产浏览器";
constexpr std::string_view kDefaultScenePath = "/workspace/editor_scene.json";

enum class EditorState : vx::u8 {
    Edit = 0,
    Play,
    Pause,
};

struct EditorOptions {
    bool headless{false};
};

class VitaminXEditorApp final : public vx::engine::Application {
public:
    explicit VitaminXEditorApp(EditorOptions opts) : options_(opts) {}

protected:
    vx::Status on_mount_vfs(vx::io::VirtualFileSystem& vfs) override {
#if defined(VX_ENGINE_SHADER_DIR)
        if (auto st = vfs.mount("/shaders", std::make_shared<vx::io::PhysicalMount>(VX_ENGINE_SHADER_DIR, true)); !st) {
            return st;
        }
#endif
#if defined(VX_PROJECT_ROOT)
        if (auto st = vfs.mount("/workspace", std::make_shared<vx::io::PhysicalMount>(VX_PROJECT_ROOT, false)); !st) {
            return st;
        }
#else
        if (auto st = vfs.mount("/workspace", std::make_shared<vx::io::MemoryMount>()); !st) {
            return st;
        }
#endif
        return vx::ok();
    }

    vx::Status on_init() override {
        log_buffer_.attach_to_default_logger();

        if (!options_.headless) {
            ui().set_ini_filename("vitaminx_editor.ini");
        } else {
            ui().set_ini_filename({});
        }

        // 启动默认进入编辑态：暂停物理/脚本系统，启用自由编辑相机与离屏视口
        editor_state_ = EditorState::Edit;
        set_simulation_paused(true);

        desired_vp_size_ = {960, 540};
        if (auto st = renderer().ensure_viewport_target(device(), assets(), desired_vp_size_.x, desired_vp_size_.y); !st) {
            vx::log::warn("[Editor] 创建离屏视口纹理失败: {}", st.error().format());
        }

        build_default_scene();
        refresh_asset_entries();

        vx::log::CategoryLogger log{"editor"};
        log.info("VitaminX 编辑器启动完成 | 后端={} | 无头={} | 实体数={}",
                 vx::rhi::to_string(device().info().backend),
                 device().info().headless,
                 scene().world().entity_count());
        return vx::ok();
    }

    void on_update(vx::f64 dt) override {
        const auto fdt = static_cast<vx::f32>(dt);

        // 1. 维护编辑态相机覆写
        if (editor_state_ == EditorState::Edit) {
            const auto vp_sz = renderer().has_viewport_target()
                                   ? renderer().viewport_target_size()
                                   : desired_vp_size_;
            const vx::f32 aspect = vp_sz.y > 0
                                       ? static_cast<vx::f32>(vp_sz.x) / static_cast<vx::f32>(vp_sz.y)
                                       : 16.0f / 9.0f;
            renderer().set_camera_override({
                .active = true,
                .view = editor_cam_.view_matrix(),
                .proj_cull = editor_cam_.projection_matrix(aspect, false),
                .proj_draw = editor_cam_.projection_matrix(aspect, true),
                .position = editor_cam_.position,
            });
        } else {
            renderer().clear_camera_override();
        }

        // 2. 编辑态视口漫游与快捷键（仅在编辑文本框时禁用键盘快捷键，避免 Docking WantCaptureKeyboard 误拦）
        if (auto* win = window(); win && editor_state_ == EditorState::Edit) {
            const auto& input = win->input();
            const bool typing_text = ui().wants_text_input();

            // 右键漫游与中键平移在视口内按下后锁存，防止拖出视口边缘中断
            if (viewport_hovered_ && input.is_mouse_pressed(vx::platform::MouseButton::Right)) {
                rmb_navigating_ = true;
            }
            if (!input.is_mouse_down(vx::platform::MouseButton::Right)) {
                rmb_navigating_ = false;
            }
            if (viewport_hovered_ && input.is_mouse_pressed(vx::platform::MouseButton::Middle)) {
                mmb_panning_ = true;
            }
            if (!input.is_mouse_down(vx::platform::MouseButton::Middle)) {
                mmb_panning_ = false;
            }

            if (rmb_navigating_) {
                const auto md = input.mouse_delta();
                editor_cam_.rotate(md.x, md.y);
                if (!typing_text) {
                    vx::f32 fwd = 0.0f;
                    vx::f32 rgt = 0.0f;
                    vx::f32 up = 0.0f;
                    if (input.is_key_down(vx::platform::KeyCode::W) || input.is_key_down(vx::platform::KeyCode::Up)) fwd += 1.0f;
                    if (input.is_key_down(vx::platform::KeyCode::S) || input.is_key_down(vx::platform::KeyCode::Down)) fwd -= 1.0f;
                    if (input.is_key_down(vx::platform::KeyCode::D) || input.is_key_down(vx::platform::KeyCode::Right)) rgt += 1.0f;
                    if (input.is_key_down(vx::platform::KeyCode::A) || input.is_key_down(vx::platform::KeyCode::Left)) rgt -= 1.0f;
                    if (input.is_key_down(vx::platform::KeyCode::E)) up += 1.0f;
                    if (input.is_key_down(vx::platform::KeyCode::Q)) up -= 1.0f;
                    const bool boost = input.is_key_down(vx::platform::KeyCode::LeftShift) ||
                                       input.is_key_down(vx::platform::KeyCode::RightShift);
                    editor_cam_.move_local(fwd, rgt, up, fdt, boost);
                }
            } else if (!typing_text) {
                // 非漫游状态下的编辑器快捷键：W/E/R 切换 Gizmo 模式，F 聚焦，Delete 删除，方向键平移视角
                if (input.is_key_pressed(vx::platform::KeyCode::W)) gizmo_.set_mode(vx::engine::GizmoMode::Translate);
                if (input.is_key_pressed(vx::platform::KeyCode::E)) gizmo_.set_mode(vx::engine::GizmoMode::Rotate);
                if (input.is_key_pressed(vx::platform::KeyCode::R)) gizmo_.set_mode(vx::engine::GizmoMode::Scale);
                if (input.is_key_pressed(vx::platform::KeyCode::F) && is_selected_valid()) {
                    const auto& tf = scene().world().get<vx::engine::TransformComponent>(selected_);
                    editor_cam_.focus_on(tf.world_matrix.cols[3].xyz(), 5.2f);
                }
                if (input.is_key_pressed(vx::platform::KeyCode::Delete) && is_selected_valid()) {
                    delete_entity(selected_);
                }
                vx::f32 arrow_fwd = 0.0f;
                vx::f32 arrow_rgt = 0.0f;
                if (input.is_key_down(vx::platform::KeyCode::Up)) arrow_fwd += 1.0f;
                if (input.is_key_down(vx::platform::KeyCode::Down)) arrow_fwd -= 1.0f;
                if (input.is_key_down(vx::platform::KeyCode::Right)) arrow_rgt += 1.0f;
                if (input.is_key_down(vx::platform::KeyCode::Left)) arrow_rgt -= 1.0f;
                if (arrow_fwd != 0.0f || arrow_rgt != 0.0f) {
                    const bool boost = input.is_key_down(vx::platform::KeyCode::LeftShift) ||
                                       input.is_key_down(vx::platform::KeyCode::RightShift);
                    editor_cam_.move_local(arrow_fwd, arrow_rgt, 0.0f, fdt, boost);
                }
            }

            if (mmb_panning_) {
                const auto md = input.mouse_delta();
                editor_cam_.pan(md.x, md.y);
            }
            if (viewport_hovered_) {
                const auto scroll = input.scroll_delta();
                if (std::abs(scroll.y) > 0.001f) {
                    editor_cam_.zoom(scroll.y);
                }
            }
        } else {
            rmb_navigating_ = false;
            mmb_panning_ = false;
        }

        // 3. 视口调试线框（地面参考网格 + 选中实体橙色 AABB + 点光源指示框）
        auto& dbg = renderer().debug_draw();
        if (show_grid_) {
            dbg.grid(16.0f, 16, {0.26f, 0.30f, 0.36f, 0.55f});
            dbg.axes(vx::math::Transform::identity(), 1.2f);
        }
        scene().world().view<vx::engine::TransformComponent, vx::engine::PointLightComponent>().each(
            [&](vx::ecs::Entity e, const vx::engine::TransformComponent& tf, const vx::engine::PointLightComponent& pl) {
                const vx::math::Vec3 pos = tf.world_matrix.cols[3].xyz();
                const vx::math::Color col = (e == selected_)
                                                ? vx::math::Color{1.0f, 0.65f, 0.12f, 1.0f}
                                                : vx::math::Color{pl.color.r, pl.color.g, pl.color.b, 0.85f};
                dbg.aabb(vx::math::Aabb::from_center_extents(pos, {0.22f, 0.22f, 0.22f}), col);
            });

        if (is_selected_valid() && editor_state_ == EditorState::Edit) {
            const auto& tf = scene().world().get<vx::engine::TransformComponent>(selected_);
            vx::math::Aabb local_b = vx::math::Aabb::from_center_extents(vx::math::Vec3::zero(), {0.5f, 0.5f, 0.5f});
            if (const auto* bc = scene().world().try_get<vx::engine::BoundsComponent>(selected_);
                bc && bc->local_bounds.is_valid()) {
                local_b = bc->local_bounds;
            }
            dbg.aabb(local_b.transformed(tf.world_matrix), {1.0f, 0.65f, 0.10f, 0.95f});
        }
    }

    void on_ui(vx::ui::UiContext& ui_ctx) override {
        draw_main_menu_bar(ui_ctx);

        const vx::u32 dock_id = ui_ctx.dockspace_over_viewport();
        ui_ctx.setup_default_editor_docking(
            dock_id, kWinHierarchy, kWinViewport, kWinInspector, kWinConsole, kWinAssets);

        if (show_hierarchy_) {
            draw_hierarchy_panel(ui_ctx);
        }
        if (show_viewport_) {
            draw_viewport_panel(ui_ctx);
        }
        if (show_inspector_) {
            draw_inspector_panel(ui_ctx);
        }
        if (show_console_) {
            draw_console_panel(ui_ctx);
        }
        if (show_assets_) {
            draw_assets_panel(ui_ctx);
        }
        if (show_imgui_demo_) {
            ui_ctx.show_demo_window(&show_imgui_demo_);
        }
    }

    void on_pre_render() override {
        if (desired_vp_size_.x >= 64 && desired_vp_size_.y >= 64) {
            const auto cur = renderer().viewport_target_size();
            if (!renderer().has_viewport_target() ||
                cur.x != desired_vp_size_.x || cur.y != desired_vp_size_.y) {
                (void)renderer().ensure_viewport_target(device(), assets(), desired_vp_size_.x, desired_vp_size_.y);
            }
        }
    }

    void on_shutdown() override {
        const auto& st = last_render_stats();
        vx::log::CategoryLogger log{"editor"};
        log.info("编辑器关闭 | 帧数={} | 离屏视口={}x{} | 实体数={} | 可见绘制={} | 阴影绘制={} | UI顶点={}",
                 frame_index(),
                 renderer().viewport_target_size().x,
                 renderer().viewport_target_size().y,
                 scene().world().entity_count(),
                 st.visible_draw_calls,
                 st.shadow_draw_calls,
                 st.ui_vertex_count);
    }

private:
    bool is_selected_valid() noexcept {
        return selected_.is_valid() && scene().world().alive(selected_);
    }

    void build_default_scene() {
        scene().clear();
        physics().clear();
        selected_ = vx::ecs::Entity::invalid();

        const auto checker = make_default_checker();

        // 地面（静态物理盒）
        spawn_primitive("地板 (Floor)", "primitive:cube", checker, {0.0f, -0.5f, 0.0f}, {16.0f, 1.0f, 16.0f},
                        vx::math::Color::white(), 0.05f, 0.85f, 0.0f, true, vx::physics::BodyType::Static);

        // 中心 PBR 金属球（动态物理球）
        const auto sphere = spawn_primitive("金属球 (Sphere)", "primitive:sphere",
                                            vx::engine::TextureAssetHandle::invalid(),
                                            {-1.8f, 2.2f, 0.0f}, {1.2f, 1.2f, 1.2f},
                                            {0.26f, 0.78f, 0.98f, 1.0f}, 0.85f, 0.22f, 0.0f,
                                            true, vx::physics::BodyType::Dynamic);

        // 铜色立方体（带物理）
        spawn_primitive("铜色立方体 (Cube)", "primitive:cube",
                        vx::engine::TextureAssetHandle::invalid(),
                        {1.8f, 1.2f, -0.4f}, {1.1f, 1.1f, 1.1f},
                        {0.96f, 0.62f, 0.34f, 1.0f}, 0.72f, 0.32f, 0.0f,
                        true, vx::physics::BodyType::Dynamic);

        // 发光金字塔（静态装饰）
        spawn_primitive("琥珀金字塔 (Pyramid)", "primitive:pyramid",
                        vx::engine::TextureAssetHandle::invalid(),
                        {0.0f, 0.0f, -2.4f}, {1.4f, 1.4f, 1.4f},
                        {1.0f, 0.82f, 0.28f, 1.0f}, 0.25f, 0.4f, 0.35f,
                        false, vx::physics::BodyType::Static);

        // 暖色与冷色点光源
        scene().spawn("暖光主灯 (Key Light)")
            .with_position({3.2f, 3.6f, 2.6f})
            .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                .color = {1.0f, 0.88f, 0.70f, 1.0f},
                .intensity = 6.5f,
                .range = 14.0f,
                .enabled = true,
            });
        scene().spawn("青色轮廓灯 (Rim Light)")
            .with_position({-3.6f, 2.6f, -2.4f})
            .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                .color = {0.32f, 0.78f, 1.0f, 1.0f},
                .intensity = 5.0f,
                .range = 14.0f,
                .enabled = true,
            });

        // 场景主相机（Play 模式自动切换）
        scene().spawn("主相机 (Main Camera)")
            .with_position({0.0f, 3.2f, 7.6f})
            .with_rotation(vx::math::Quat::from_euler_xyz({vx::math::to_radians(-16.0f), 0.0f, 0.0f}))
            .with_camera({.fov_y_deg = 55.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true});

        scene().update_transforms();
        selected_ = sphere;
        set_inspected_entity(selected_);
    }

    vx::engine::TextureAssetHandle make_default_checker() {
        const auto img = vx::engine::make_checkerboard_image(
            128, 128, 16,
            {0.26f, 0.30f, 0.36f, 1.0f},
            {0.16f, 0.19f, 0.24f, 1.0f});
        if (auto res = assets().get_or_create_texture("procedural:checker", img.width, img.height, img.as_bytes())) {
            return *res;
        }
        return vx::engine::TextureAssetHandle::invalid();
    }

    vx::ecs::Entity spawn_primitive(
        std::string name,
        std::string_view mesh_key,
        vx::engine::TextureAssetHandle tex,
        vx::math::Vec3 pos,
        vx::math::Vec3 scale,
        vx::math::Color tint,
        vx::f32 metallic,
        vx::f32 roughness,
        vx::f32 emissive,
        bool add_rb,
        vx::physics::BodyType body_type,
        vx::ecs::Entity parent = vx::ecs::Entity::invalid()) {
        vx::engine::MeshData data{};
        if (mesh_key == "primitive:sphere") {
            data = vx::engine::make_uv_sphere(0.5f, 24, 16);
        } else if (mesh_key == "primitive:pyramid") {
            data = vx::engine::make_pyramid(1.0f, 1.2f);
        } else if (mesh_key == "primitive:quad") {
            data = vx::engine::make_quad(1.0f, 1.0f);
        } else {
            data = vx::engine::make_cube(1.0f);
        }
        auto mh_res = assets().get_or_create_mesh(std::string{mesh_key}, data);
        if (!mh_res) {
            return vx::ecs::Entity::invalid();
        }
        auto builder = scene().spawn(std::move(name)).with_position(pos).with_scale(scale);
        if (parent.is_valid() && scene().world().alive(parent)) {
            builder.with_parent(parent);
        }
        const vx::ecs::Entity e = builder.entity();
        scene().world().emplace<vx::engine::MeshRendererComponent>(e, vx::engine::MeshRendererComponent{
            .mesh = *mh_res,
            .texture = tex,
            .mesh_asset = std::string{mesh_key},
            .texture_asset = tex.is_valid() ? std::string{"procedural:checker"} : std::string{},
            .tint = tint,
            .visible = true,
            .material = {.metallic = metallic, .roughness = roughness, .ao = 1.0f, .emissive_strength = emissive},
        });
        scene().world().emplace<vx::engine::BoundsComponent>(e, vx::engine::BoundsComponent{
            .local_bounds = data.bounds,
        });
        if (add_rb) {
            const auto shape = (mesh_key == "primitive:sphere")
                                   ? vx::physics::ColliderShape::make_sphere(0.5f)
                                   : vx::physics::ColliderShape::make_box({0.5f, 0.5f, 0.5f});
            scene().world().emplace<vx::engine::RigidBodyComponent>(e, vx::engine::RigidBodyComponent{
                .body_type = body_type,
                .shape = shape,
                .material = {.restitution = 0.35f, .friction = 0.55f},
                .mass = (body_type == vx::physics::BodyType::Static) ? 0.0f : 1.0f,
            });
        }
        scene().update_transforms();
        return e;
    }

    void delete_entity(vx::ecs::Entity e) {
        if (!e.is_valid() || !scene().world().alive(e)) {
            return;
        }
        scene().destroy_recursive(e);
        if (selected_ == e || !is_selected_valid()) {
            selected_ = vx::ecs::Entity::invalid();
        }
        set_inspected_entity(selected_);
    }

    void save_scene(std::string_view vfs_path) {
        const auto json = scene().to_json();
        const std::string text = vx::io::dump_json(json, 2);
        if (auto st = vfs().write_text(vfs_path, text); !st) {
            vx::log::error("[Editor] 保存场景失败 ({}): {}", vfs_path, st.error().format());
        } else {
            vx::log::info("[Editor] 已保存场景: {} ({} 字节)", vfs_path, text.size());
            refresh_asset_entries();
        }
    }

    void load_scene(std::string_view vfs_path) {
        auto text_res = vfs().read_text(vfs_path);
        if (!text_res) {
            vx::log::error("[Editor] 读取场景文件失败 ({}): {}", vfs_path, text_res.error().format());
            return;
        }
        auto json_res = vx::io::parse_json(*text_res);
        if (!json_res) {
            vx::log::error("[Editor] 解析场景 JSON 失败 ({}): {}", vfs_path, json_res.error().format());
            return;
        }
        physics().clear();
        if (auto st = scene().from_json(*json_res, &assets()); !st) {
            vx::log::error("[Editor] 加载场景失败 ({}): {}", vfs_path, st.error().format());
            return;
        }
        selected_ = vx::ecs::Entity::invalid();
        set_inspected_entity(selected_);
        vx::log::info("[Editor] 已加载场景: {} (实体数={})", vfs_path, scene().world().entity_count());
    }

    void enter_play_mode() {
        if (editor_state_ == EditorState::Play) {
            return;
        }
        if (editor_state_ == EditorState::Edit) {
            play_snapshot_ = scene().to_json();
            has_play_snapshot_ = true;
            physics().clear();
            // 清除旧的刚体句柄，让 ECS 物理同步系统在首帧重建
            scene().world().view<vx::engine::RigidBodyComponent>().each(
                [](vx::engine::RigidBodyComponent& rb) {
                    rb.handle = vx::physics::BodyHandle::invalid();
                });
        }
        editor_state_ = EditorState::Play;
        set_simulation_paused(false);
        renderer().clear_camera_override();
        vx::log::info("[Editor] 进入运行模式 (Play)");
    }

    void toggle_pause_mode() {
        if (editor_state_ == EditorState::Play) {
            editor_state_ = EditorState::Pause;
            set_simulation_paused(true);
            vx::log::info("[Editor] 暂停运行 (Pause)");
        } else if (editor_state_ == EditorState::Pause) {
            editor_state_ = EditorState::Play;
            set_simulation_paused(false);
            vx::log::info("[Editor] 继续运行 (Resume)");
        }
    }

    void stop_play_mode() {
        if (editor_state_ == EditorState::Edit) {
            return;
        }
        editor_state_ = EditorState::Edit;
        set_simulation_paused(true);
        physics().clear();
        if (has_play_snapshot_) {
            (void)scene().from_json(play_snapshot_, &assets());
            has_play_snapshot_ = false;
        }
        selected_ = vx::ecs::Entity::invalid();
        set_inspected_entity(selected_);
        vx::log::info("[Editor] 停止运行并已还原编辑态场景快照");
    }

    void refresh_asset_entries() {
        asset_entries_.clear();
        if (auto list = vfs().list_dir(asset_dir_); list) {
            std::sort(list->begin(), list->end());
            asset_entries_ = std::move(*list);
        }
    }

    void draw_main_menu_bar(vx::ui::UiContext& ui_ctx) {
        if (!ui_ctx.begin_main_menu_bar()) {
            return;
        }

        if (ui_ctx.begin_menu("文件")) {
            if (ui_ctx.menu_item("新建默认场景")) {
                stop_play_mode();
                build_default_scene();
            }
            if (ui_ctx.menu_item("保存场景 (editor_scene.json)")) {
                save_scene(kDefaultScenePath);
            }
            if (ui_ctx.menu_item("加载场景 (editor_scene.json)")) {
                stop_play_mode();
                load_scene(kDefaultScenePath);
            }
            ui_ctx.separator();
            if (ui_ctx.menu_item("退出")) {
                request_quit();
            }
            ui_ctx.end_menu();
        }

        if (ui_ctx.begin_menu("实体")) {
            const vx::ecs::Entity parent = is_selected_valid() ? selected_ : vx::ecs::Entity::invalid();
            if (ui_ctx.menu_item("新建空实体")) {
                selected_ = scene().spawn("新实体").with_parent(parent).entity();
                set_inspected_entity(selected_);
            }
            if (ui_ctx.menu_item("新建立方体")) {
                selected_ = spawn_primitive("立方体", "primitive:cube", vx::engine::TextureAssetHandle::invalid(),
                                            {0.0f, 1.5f, 0.0f}, {1.0f, 1.0f, 1.0f},
                                            {0.75f, 0.80f, 0.88f, 1.0f}, 0.1f, 0.5f, 0.0f,
                                            false, vx::physics::BodyType::Dynamic, parent);
            }
            if (ui_ctx.menu_item("新建球体")) {
                selected_ = spawn_primitive("球体", "primitive:sphere", vx::engine::TextureAssetHandle::invalid(),
                                            {0.0f, 1.8f, 0.0f}, {1.0f, 1.0f, 1.0f},
                                            {0.35f, 0.82f, 0.96f, 1.0f}, 0.8f, 0.25f, 0.0f,
                                            false, vx::physics::BodyType::Dynamic, parent);
            }
            if (ui_ctx.menu_item("新建金字塔")) {
                selected_ = spawn_primitive("金字塔", "primitive:pyramid", vx::engine::TextureAssetHandle::invalid(),
                                            {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f},
                                            {0.98f, 0.78f, 0.30f, 1.0f}, 0.2f, 0.45f, 0.2f,
                                            false, vx::physics::BodyType::Static, parent);
            }
            if (ui_ctx.menu_item("新建点光源")) {
                selected_ = scene().spawn("点光源")
                                .with_position({0.0f, 3.0f, 0.0f})
                                .with_parent(parent)
                                .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                                    .color = {1.0f, 0.92f, 0.75f, 1.0f},
                                    .intensity = 4.5f,
                                    .range = 10.0f,
                                })
                                .entity();
            }
            ui_ctx.separator();
            if (ui_ctx.menu_item("删除选中实体", "Del", false, is_selected_valid())) {
                delete_entity(selected_);
            }
            ui_ctx.end_menu();
        }

        if (ui_ctx.begin_menu("视图")) {
            if (ui_ctx.menu_item("场景层级树", {}, show_hierarchy_)) show_hierarchy_ = !show_hierarchy_;
            if (ui_ctx.menu_item("3D 视口", {}, show_viewport_)) show_viewport_ = !show_viewport_;
            if (ui_ctx.menu_item("属性检查器", {}, show_inspector_)) show_inspector_ = !show_inspector_;
            if (ui_ctx.menu_item("控制台", {}, show_console_)) show_console_ = !show_console_;
            if (ui_ctx.menu_item("资产浏览器", {}, show_assets_)) show_assets_ = !show_assets_;
            ui_ctx.separator();
            if (ui_ctx.menu_item("参考网格", {}, show_grid_)) show_grid_ = !show_grid_;
            if (ui_ctx.menu_item("ImGui Demo 窗口", {}, show_imgui_demo_)) show_imgui_demo_ = !show_imgui_demo_;
            ui_ctx.end_menu();
        }

        // 顶部运行控制与 Gizmo 工具条（紧跟菜单项，节省纵向空间）
        ui_ctx.same_line(260.0f);
        const bool is_playing = (editor_state_ == EditorState::Play);
        const bool is_paused = (editor_state_ == EditorState::Pause);
        if (is_playing) {
            ui_ctx.push_button_colors({0.16f, 0.56f, 0.30f, 1.0f}, {0.20f, 0.66f, 0.36f, 1.0f}, {0.14f, 0.48f, 0.26f, 1.0f});
        }
        if (ui_ctx.button("播放")) {
            enter_play_mode();
        }
        if (is_playing) {
            ui_ctx.pop_button_colors();
        }
        ui_ctx.same_line(0.0f, 4.0f);
        if (is_paused) {
            ui_ctx.push_button_colors({0.68f, 0.48f, 0.14f, 1.0f}, {0.78f, 0.56f, 0.18f, 1.0f}, {0.58f, 0.40f, 0.12f, 1.0f});
        }
        if (ui_ctx.button("暂停")) {
            toggle_pause_mode();
        }
        if (is_paused) {
            ui_ctx.pop_button_colors();
        }
        ui_ctx.same_line(0.0f, 4.0f);
        if (ui_ctx.button("停止")) {
            stop_play_mode();
        }

        ui_ctx.same_line(0.0f, 18.0f);
        auto gizmo_btn = [&](const char* label, vx::engine::GizmoMode mode) {
            const bool active = (gizmo_.mode() == mode);
            if (active) {
                ui_ctx.push_button_colors({0.20f, 0.50f, 0.80f, 1.0f}, {0.26f, 0.60f, 0.90f, 1.0f}, {0.16f, 0.42f, 0.70f, 1.0f});
            }
            if (ui_ctx.button(label)) {
                gizmo_.set_mode(mode);
            }
            if (active) {
                ui_ctx.pop_button_colors();
            }
            ui_ctx.same_line(0.0f, 4.0f);
        };
        gizmo_btn("移动[W]", vx::engine::GizmoMode::Translate);
        gizmo_btn("旋转[E]", vx::engine::GizmoMode::Rotate);
        gizmo_btn("缩放[R]", vx::engine::GizmoMode::Scale);

        ui_ctx.same_line(0.0f, 12.0f);
        const char* mode_tag = is_playing ? "运行中" : (is_paused ? "已暂停" : "编辑态");
        ui_ctx.label(std::format("{} | {:.0f} FPS | 实体 {}", mode_tag, timer().fps(), scene().world().entity_count()),
                     {0.62f, 0.72f, 0.84f, 1.0f});

        ui_ctx.end_main_menu_bar();
    }

    void draw_hierarchy_node(vx::ui::UiContext& ui_ctx, vx::ecs::Entity e) {
        if (!scene().world().alive(e)) {
            return;
        }
        std::string label = "未命名实体";
        if (const auto* nc = scene().world().try_get<vx::engine::NameComponent>(e); nc && !nc->name.empty()) {
            label = nc->name;
        }
        label += std::format("##{}", e.raw());

        bool has_children = false;
        const auto* h = scene().world().try_get<vx::engine::HierarchyComponent>(e);
        if (h && !h->children.empty()) {
            has_children = true;
        }

        const bool opened = ui_ctx.tree_node_ex(label, !has_children, e == selected_, true);
        if (ui_ctx.is_item_clicked(0)) {
            selected_ = e;
            set_inspected_entity(selected_);
        }
        if (opened && has_children) {
            // 拷贝列表以防止绘制期间结构修改导致迭代器失效
            const auto children = h->children;
            for (vx::ecs::Entity c : children) {
                draw_hierarchy_node(ui_ctx, c);
            }
            ui_ctx.tree_pop();
        }
    }

    void draw_hierarchy_panel(vx::ui::UiContext& ui_ctx) {
        if (!ui_ctx.begin_window(kWinHierarchy, {10.0f, 30.0f}, {260.0f, 480.0f}, &show_hierarchy_)) {
            return;
        }

        if (ui_ctx.button("+ 立方体")) {
            selected_ = spawn_primitive("立方体", "primitive:cube", vx::engine::TextureAssetHandle::invalid(),
                                        {0.0f, 1.2f, 0.0f}, {1.0f, 1.0f, 1.0f},
                                        {0.80f, 0.84f, 0.90f, 1.0f}, 0.1f, 0.5f, 0.0f,
                                        false, vx::physics::BodyType::Dynamic);
        }
        ui_ctx.same_line();
        if (ui_ctx.button("+ 球体")) {
            selected_ = spawn_primitive("球体", "primitive:sphere", vx::engine::TextureAssetHandle::invalid(),
                                        {0.0f, 1.5f, 0.0f}, {1.0f, 1.0f, 1.0f},
                                        {0.35f, 0.82f, 0.96f, 1.0f}, 0.8f, 0.25f, 0.0f,
                                        false, vx::physics::BodyType::Dynamic);
        }
        ui_ctx.same_line();
        if (ui_ctx.button("+ 灯")) {
            selected_ = scene().spawn("点光源")
                            .with_position({0.0f, 3.0f, 0.0f})
                            .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                                .color = {1.0f, 0.90f, 0.72f, 1.0f},
                                .intensity = 4.5f,
                                .range = 10.0f,
                            })
                            .entity();
        }
        ui_ctx.separator();

        // 收集所有根节点（无有效父实体）
        std::vector<vx::ecs::Entity> roots;
        if (const auto* tf_pool = scene().world().find_pool<vx::engine::TransformComponent>()) {
            for (vx::u32 idx : tf_pool->dense_indices()) {
                const vx::ecs::Entity e = scene().world().entity_from_index(idx);
                if (!e.is_valid()) {
                    continue;
                }
                const auto* h = scene().world().try_get<vx::engine::HierarchyComponent>(e);
                if (!h || !h->parent.is_valid() || !scene().world().alive(h->parent)) {
                    roots.push_back(e);
                }
            }
        }
        for (vx::ecs::Entity root : roots) {
            draw_hierarchy_node(ui_ctx, root);
        }

        if (ui_ctx.begin_popup_context_window("hierarchy_ctx")) {
            if (ui_ctx.menu_item("新建空实体")) {
                selected_ = scene().spawn("新实体").entity();
            }
            if (ui_ctx.menu_item("新建子立方体", {}, false, is_selected_valid())) {
                selected_ = spawn_primitive("子立方体", "primitive:cube", vx::engine::TextureAssetHandle::invalid(),
                                            {0.0f, 1.4f, 0.0f}, {0.6f, 0.6f, 0.6f},
                                            {0.45f, 0.92f, 0.62f, 1.0f}, 0.2f, 0.4f, 0.0f,
                                            false, vx::physics::BodyType::Dynamic, selected_);
            }
            if (ui_ctx.menu_item("解除父级", {}, false, is_selected_valid())) {
                scene().detach_parent(selected_);
            }
            if (ui_ctx.menu_item("删除选中", "Del", false, is_selected_valid())) {
                delete_entity(selected_);
            }
            ui_ctx.end_popup();
        }

        ui_ctx.end_window();
    }

    void draw_viewport_panel(vx::ui::UiContext& ui_ctx) {
        if (!ui_ctx.begin_window_no_padding(kWinViewport, &show_viewport_)) {
            viewport_hovered_ = false;
            return;
        }

        const vx::math::Vec2 avail = ui_ctx.content_region_avail();
        const vx::math::Vec2 origin = ui_ctx.cursor_screen_pos();
        const vx::f32 vw = std::max(64.0f, avail.x);
        const vx::f32 vh = std::max(64.0f, avail.y);
        desired_vp_size_ = {static_cast<vx::u32>(vw), static_cast<vx::u32>(vh)};

        if (renderer().has_viewport_target()) {
            ui_ctx.image(renderer().viewport_texture_id(), {vw, vh});
        } else {
            ui_ctx.label("离屏视口未就绪（Null 或未初始化着色器）");
        }

        viewport_hovered_ = ui_ctx.is_window_hovered();

        // 编辑态叠加 3D Gizmo 并处理左键射线拾取
        if (editor_state_ == EditorState::Edit) {
            const vx::f32 aspect = vw / vh;
            const auto view = editor_cam_.view_matrix();
            const auto proj_vk = editor_cam_.projection_matrix(aspect, true);

            const bool gizmo_changed = gizmo_.draw_and_interact(
                ui_ctx, scene(), selected_, editor_cam_.position, view, proj_vk, origin, {vw, vh});
            if (gizmo_changed) {
                scene().update_transforms();
            }

            if (viewport_hovered_ && !gizmo_.is_using() && !gizmo_.is_hovered() && ui_ctx.is_mouse_clicked(0)) {
                const vx::math::Vec2 mp = ui_ctx.mouse_pos();
                const vx::math::Vec2 uv{(mp.x - origin.x) / vw, (mp.y - origin.y) / vh};
                if (uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f) {
                    const auto ray = editor_cam_.screen_point_to_ray(uv, aspect);
                    if (const auto hit = vx::engine::pick_entity_by_ray(scene(), ray)) {
                        selected_ = hit->entity;
                    } else {
                        selected_ = vx::ecs::Entity::invalid();
                    }
                    set_inspected_entity(selected_);
                }
            }

            // 视口左上角操作提示
            ui_ctx.draw_text_at(
                {origin.x + 10.0f, origin.y + 8.0f},
                "右键+WASD/QE 漫游 | 中键平移 | 滚轮缩放 | 左键拾取 | W/E/R 变换 | F 聚焦",
                {0.88f, 0.92f, 0.98f, 0.85f});
        }

        ui_ctx.end_window();
    }

    void draw_inspector_panel(vx::ui::UiContext& ui_ctx) {
        if (!ui_ctx.begin_window(kWinInspector, {960.0f, 30.0f}, {310.0f, 480.0f}, &show_inspector_)) {
            return;
        }
        vx::engine::ReflectInspector::draw_entity_inspector(ui_ctx, scene(), selected_, &assets());
        ui_ctx.end_window();
    }

    void draw_console_panel(vx::ui::UiContext& ui_ctx) {
        if (!ui_ctx.begin_window(kWinConsole, {10.0f, 520.0f}, {1260.0f, 180.0f}, &show_console_)) {
            return;
        }
        if (ui_ctx.button("清空")) {
            log_buffer_.clear();
        }
        ui_ctx.same_line();
        ui_ctx.checkbox("Info", console_show_info_);
        ui_ctx.same_line();
        ui_ctx.checkbox("Warn", console_show_warn_);
        ui_ctx.same_line();
        ui_ctx.checkbox("Error", console_show_error_);
        ui_ctx.same_line();
        ui_ctx.set_next_item_width(220.0f);
        ui_ctx.text_input("筛选", console_filter_);
        ui_ctx.separator();

        if (ui_ctx.begin_child("console_scroll", {0.0f, 0.0f}, false)) {
            const auto recs = log_buffer_.records();
            for (const auto& rec : recs) {
                if (rec.level == vx::log::Level::Info && !console_show_info_) continue;
                if (rec.level == vx::log::Level::Warn && !console_show_warn_) continue;
                if ((rec.level == vx::log::Level::Error || rec.level == vx::log::Level::Fatal) && !console_show_error_) continue;
                if (rec.level == vx::log::Level::Trace || rec.level == vx::log::Level::Debug) continue;
                if (!console_filter_.empty() &&
                    rec.message.find(console_filter_) == std::string::npos &&
                    rec.category.find(console_filter_) == std::string::npos) {
                    continue;
                }
                vx::math::Color col{0.84f, 0.89f, 0.96f, 1.0f};
                if (rec.level == vx::log::Level::Warn) col = {0.98f, 0.82f, 0.28f, 1.0f};
                else if (rec.level >= vx::log::Level::Error) col = {1.0f, 0.36f, 0.34f, 1.0f};
                ui_ctx.label(std::format("[{}] [{}] {}", vx::log::level_name(rec.level), rec.category, rec.message), col);
            }
            ui_ctx.end_child();
        }
        ui_ctx.end_window();
    }

    void draw_assets_panel(vx::ui::UiContext& ui_ctx) {
        if (!ui_ctx.begin_window(kWinAssets, {10.0f, 520.0f}, {1260.0f, 180.0f}, &show_assets_)) {
            return;
        }
        if (ui_ctx.button("刷新")) {
            refresh_asset_entries();
        }
        ui_ctx.same_line();
        if (asset_dir_ != "/workspace") {
            if (ui_ctx.button("上级目录")) {
                const auto pos = asset_dir_.rfind('/');
                asset_dir_ = (pos == 0 || pos == std::string::npos) ? "/workspace" : asset_dir_.substr(0, pos);
                refresh_asset_entries();
            }
            ui_ctx.same_line();
        }
        ui_ctx.label(std::format("目录: {}", asset_dir_), {0.62f, 0.72f, 0.84f, 1.0f});
        ui_ctx.separator();

        if (ui_ctx.begin_child("assets_scroll", {0.0f, 0.0f}, false)) {
            for (const auto& name : asset_entries_) {
                const std::string full = asset_dir_ == "/" ? ("/" + name) : (asset_dir_ + "/" + name);
                const auto st = vfs().stat(full);
                const std::string line = st.is_directory
                                             ? std::format("[目录] {}", name)
                                             : std::format("[文件] {} ({} B)", name, st.size);
                if (ui_ctx.selectable(line, false)) {
                    if (st.is_directory) {
                        asset_dir_ = full;
                        refresh_asset_entries();
                        break;
                    } else if (full.ends_with(".json")) {
                        stop_play_mode();
                        load_scene(full);
                    }
                }
            }
            ui_ctx.end_child();
        }
        ui_ctx.end_window();
    }

    EditorOptions options_{};
    EditorState editor_state_{EditorState::Edit};
    vx::engine::EditorCamera editor_cam_{};
    vx::engine::TransformGizmo gizmo_{};
    vx::engine::EditorLogBuffer log_buffer_{512};

    vx::ecs::Entity selected_{vx::ecs::Entity::invalid()};
    vx::math::Vec2u desired_vp_size_{960, 540};
    bool viewport_hovered_{false};
    bool rmb_navigating_{false};
    bool mmb_panning_{false};

    vx::io::JsonValue play_snapshot_{vx::io::JsonValue::object()};
    bool has_play_snapshot_{false};

    bool show_hierarchy_{true};
    bool show_viewport_{true};
    bool show_inspector_{true};
    bool show_console_{true};
    bool show_assets_{true};
    bool show_grid_{true};
    bool show_imgui_demo_{false};

    bool console_show_info_{true};
    bool console_show_warn_{true};
    bool console_show_error_{true};
    std::string console_filter_{};

    std::string asset_dir_{"/workspace"};
    std::vector<std::string> asset_entries_{};
};

} // namespace

int main(int argc, char** argv) {
    vx::engine::EngineConfig cfg{};
    cfg.app_name = "VitaminX - Visual Editor";
    cfg.window_width = 1280;
    cfg.window_height = 720;
    cfg.backend = vx::engine::RendererBackend::Auto;
    cfg.overlay.show_perf_hud = false;
    cfg.overlay.show_inspector_hud = false;

    EditorOptions opts{};
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--headless") {
            cfg.headless = true;
            opts.headless = true;
        } else if (arg == "--null") {
            cfg.headless = true;
            opts.headless = true;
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
        cfg.renderer.shadow_vertex_shader_path = "/shaders/shadow_depth.vert.spv";
        cfg.renderer.debug_vertex_shader_path = "/shaders/debug_line.vert.spv";
        cfg.renderer.debug_fragment_shader_path = "/shaders/debug_line.frag.spv";
        cfg.renderer.sprite_vertex_shader_path = "/shaders/sprite2d.vert.spv";
        cfg.renderer.sprite_fragment_shader_path = "/shaders/sprite2d.frag.spv";
        cfg.renderer.ui_vertex_shader_path = "/shaders/imgui.vert.spv";
        cfg.renderer.ui_fragment_shader_path = "/shaders/imgui.frag.spv";
    }
#endif

    vx::log::default_logger().set_level(vx::log::Level::Info);
    VitaminXEditorApp app{opts};
    return app.run(cfg);
}
