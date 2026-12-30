import std;
import vx.core;
import vx.text;
import vx.io;
import vx.math;
import vx.ecs;
import vx.physics;
import vx.audio;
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
constexpr std::string_view kWinEnvironment = "环境与后处理";
constexpr std::string_view kWinProfiler = "性能剖析";
constexpr std::string_view kDefaultScenePath = "/workspace/editor_scene.json";
constexpr std::string_view kEditorRootDir = "/workspace/examples/editor";
constexpr std::string_view kEditorAssetsDir = "/workspace/examples/editor/assets";
constexpr std::string_view kHierarchyPayload = "VX_HIERARCHY_ENTITY";

enum class EditorState : vx::u8 {
    Edit = 0,
    Play,
    Pause,
};

enum class AssetFilter : vx::u8 {
    All = 0,
    Scene,
    Prefab,
    Model,
    Texture,
    Script,
    Audio,
};

struct EditorOptions {
    bool headless{false};
    std::filesystem::path exe_dir{};
};

std::string to_lower_copy(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string sanitize_filename(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (std::isalnum(uc) || c == '_' || c == '-') {
            out.push_back(static_cast<char>(std::tolower(uc)));
        } else if (c == ' ' && !out.empty() && out.back() != '_') {
            out.push_back('_');
        }
    }
    if (out.empty()) {
        out = "prefab";
    }
    return out;
}

std::string_view file_extension_lower(std::string_view name, std::string& storage) {
    const auto dot = name.rfind('.');
    if (dot == std::string_view::npos) {
        storage.clear();
        return {};
    }
    storage = to_lower_copy(name.substr(dot));
    return storage;
}

bool is_prefab_file(std::string_view name) {
    return to_lower_copy(name).ends_with(".vxprefab.json");
}

bool matches_asset_filter(std::string_view name, bool is_dir, AssetFilter filter) {
    if (filter == AssetFilter::All) return true;
    if (is_dir) return true;
    const std::string lower = to_lower_copy(name);
    switch (filter) {
    case AssetFilter::Prefab: return lower.ends_with(".vxprefab.json");
    case AssetFilter::Scene: return lower.ends_with(".json") && !lower.ends_with(".vxprefab.json");
    case AssetFilter::Model: return lower.ends_with(".gltf") || lower.ends_with(".glb");
    case AssetFilter::Texture: return lower.ends_with(".png") || lower.ends_with(".tga") || lower.ends_with(".bmp") || lower.ends_with(".hdr");
    case AssetFilter::Script: return lower.ends_with(".lua");
    case AssetFilter::Audio: return lower.ends_with(".wav");
    case AssetFilter::All: return true;
    }
    return true;
}

std::pair<std::string_view, vx::math::Color> asset_badge(std::string_view name, bool is_dir) {
    if (is_dir) return {"DIR", {0.92f, 0.78f, 0.34f, 1.0f}};
    const std::string lower = to_lower_copy(name);
    if (lower.ends_with(".vxprefab.json")) return {"PREFAB", {0.36f, 0.88f, 0.64f, 1.0f}};
    if (lower.ends_with(".json")) return {"SCENE", {0.42f, 0.76f, 1.0f, 1.0f}};
    if (lower.ends_with(".gltf") || lower.ends_with(".glb")) return {"MODEL", {0.86f, 0.56f, 0.96f, 1.0f}};
    if (lower.ends_with(".hdr")) return {"HDR", {1.0f, 0.78f, 0.24f, 1.0f}};
    if (lower.ends_with(".png") || lower.ends_with(".tga") || lower.ends_with(".bmp")) return {"TEX", {0.98f, 0.62f, 0.32f, 1.0f}};
    if (lower.ends_with(".lua")) return {"LUA", {0.44f, 0.84f, 0.98f, 1.0f}};
    if (lower.ends_with(".wav")) return {"AUDIO", {0.98f, 0.48f, 0.64f, 1.0f}};
    return {"FILE", {0.66f, 0.72f, 0.80f, 1.0f}};
}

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
        ui().set_ini_filename(options_.headless ? std::string_view{} : std::string_view{"vitaminx_editor.ini"});

        editor_state_ = EditorState::Edit;
        set_simulation_paused(true);

        desired_vp_size_ = {960, 540};
        if (auto st = renderer().ensure_viewport_target(device(), assets(), desired_vp_size_.x, desired_vp_size_.y); !st) {
            vx::log::warn("[Editor] 创建离屏视口纹理失败: {}", st.error().format());
        }

        if (vfs().stat(kEditorAssetsDir).is_directory) {
            asset_dir_ = std::string{kEditorAssetsDir};
        } else if (vfs().stat(kEditorRootDir).is_directory) {
            asset_dir_ = std::string{kEditorRootDir};
        } else {
            asset_dir_ = "/workspace";
        }

        build_default_scene();
        refresh_asset_entries();

        vx::log::CategoryLogger log{"editor"};
        log.info("VitaminX 编辑器启动完成 | 后端={} | 音频={} | HDR管线={} | 实体数={}",
                 vx::rhi::to_string(device().info().backend),
                 vx::audio::to_string(audio().active_backend()),
                 renderer().has_hdr_pipelines(),
                 scene().world().entity_count());
        return vx::ok();
    }

    void on_update(vx::f64 dt) override {
        const auto fdt = static_cast<vx::f32>(dt);

        // 编辑态下也持续预览骨骼摆动、状态机混合、骨骼挂点与粒子火花，所见即所得
        if (editor_state_ == EditorState::Edit) {
            scene().world().view<vx::engine::AnimatorComponent>().each([fdt](vx::engine::AnimatorComponent& anim) {
                vx::engine::advance_animator(anim, fdt);
            });
            vx::engine::sync_bone_sockets(scene());
            scene().world().view<vx::engine::TransformComponent, vx::engine::ParticleEmitterComponent>().each(
                [fdt](const vx::engine::TransformComponent& tf, vx::engine::ParticleEmitterComponent& em) {
                    vx::engine::update_particle_emitter(em, tf.world_matrix.cols[3].xyz(), fdt);
                });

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
                .fov_y_deg = editor_cam_.fov_y_deg,
                .near_plane = editor_cam_.near_plane,
            });
        } else {
            renderer().clear_camera_override();
        }

        // PIE 运行态允许在视口内按住左/右键操控 WoW 弹簧臂相机与角色转向
        if (auto* win = window(); win && editor_state_ == EditorState::Play) {
            const auto& input = win->input();
            const bool lmb_down = input.is_mouse_down(vx::platform::MouseButton::Left);
            const bool rmb_down = input.is_mouse_down(vx::platform::MouseButton::Right);
            const bool any_pressed = input.is_mouse_pressed(vx::platform::MouseButton::Left) ||
                                     input.is_mouse_pressed(vx::platform::MouseButton::Right);
            if (viewport_hovered_ && any_pressed) {
                pie_mouse_dragging_ = true;
            }
            if (!lmb_down && !rmb_down) {
                pie_mouse_dragging_ = false;
            }
            set_gameplay_mouse_allowed(viewport_hovered_ || pie_mouse_dragging_);
        } else {
            pie_mouse_dragging_ = false;
            set_gameplay_mouse_allowed(false);
        }

        // 输入处理：仅在 editing text 时拦截键盘快捷键，避免 Docking WantCaptureKeyboard 误吞
        if (auto* win = window(); win && editor_state_ == EditorState::Edit) {
            const auto& input = win->input();
            const bool typing_text = ui().wants_text_input();
            const bool ctrl_down = input.is_key_down(vx::platform::KeyCode::LeftCtrl) ||
                                   input.is_key_down(vx::platform::KeyCode::RightCtrl);

            if (!typing_text && ctrl_down) {
                if (input.is_key_pressed(vx::platform::KeyCode::Z)) {
                    perform_undo();
                } else if (input.is_key_pressed(vx::platform::KeyCode::Y)) {
                    perform_redo();
                } else if (input.is_key_pressed(vx::platform::KeyCode::S)) {
                    save_scene(kDefaultScenePath);
                }
            }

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
                    vx::f32 fwd = 0.0f, rgt = 0.0f, up = 0.0f;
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
            } else if (!typing_text && !ctrl_down) {
                if (input.is_key_pressed(vx::platform::KeyCode::W)) gizmo_.set_mode(vx::engine::GizmoMode::Translate);
                if (input.is_key_pressed(vx::platform::KeyCode::E)) gizmo_.set_mode(vx::engine::GizmoMode::Rotate);
                if (input.is_key_pressed(vx::platform::KeyCode::R)) gizmo_.set_mode(vx::engine::GizmoMode::Scale);
                if (input.is_key_pressed(vx::platform::KeyCode::F) && is_selected_valid()) {
                    const auto& tf = scene().world().get<vx::engine::TransformComponent>(selected_);
                    editor_cam_.focus_on(tf.world_matrix.cols[3].xyz(), 5.2f);
                }
                if (input.is_key_pressed(vx::platform::KeyCode::Delete) && is_selected_valid()) {
                    delete_entity_with_undo(selected_);
                }
                vx::f32 af = 0.0f, ar = 0.0f;
                if (input.is_key_down(vx::platform::KeyCode::Up)) af += 1.0f;
                if (input.is_key_down(vx::platform::KeyCode::Down)) af -= 1.0f;
                if (input.is_key_down(vx::platform::KeyCode::Right)) ar += 1.0f;
                if (input.is_key_down(vx::platform::KeyCode::Left)) ar -= 1.0f;
                if (af != 0.0f || ar != 0.0f) {
                    const bool boost = input.is_key_down(vx::platform::KeyCode::LeftShift) ||
                                       input.is_key_down(vx::platform::KeyCode::RightShift);
                    editor_cam_.move_local(af, ar, 0.0f, fdt, boost);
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

        // 记录 FPS 折线样本
        fps_history_[fps_cursor_] = static_cast<vx::f32>(timer().fps());
        fps_cursor_ = (fps_cursor_ + 1) % fps_history_.size();

        // 视口调试线框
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
        scene().world().view<vx::engine::TransformComponent, vx::engine::AudioSourceComponent>().each(
            [&](vx::ecs::Entity e, const vx::engine::TransformComponent& tf, const vx::engine::AudioSourceComponent&) {
                const vx::math::Vec3 pos = tf.world_matrix.cols[3].xyz();
                const vx::math::Color col = (e == selected_)
                                                ? vx::math::Color{1.0f, 0.65f, 0.12f, 1.0f}
                                                : vx::math::Color{0.98f, 0.48f, 0.64f, 0.90f};
                dbg.aabb(vx::math::Aabb::from_center_extents(pos, {0.20f, 0.20f, 0.20f}), col);
            });
        // 可视化第三人称角色控制器胶囊包围盒
        scene().world().view<vx::engine::TransformComponent, vx::engine::CharacterControllerComponent>().each(
            [&](vx::ecs::Entity, const vx::engine::TransformComponent& tf, const vx::engine::CharacterControllerComponent& cc) {
                const vx::math::Vec3 center =
                    tf.world_matrix.cols[3].xyz() + vx::math::Vec3{0.0f, cc.capsule_center_offset_y(), 0.0f};
                const vx::f32 half_y = cc.capsule_half_height + cc.capsule_radius;
                dbg.aabb(
                    vx::math::Aabb::from_center_extents(center, {cc.capsule_radius, half_y, cc.capsule_radius}),
                    cc.grounded ? vx::math::Color{0.24f, 0.96f, 0.48f, 0.90f}
                                : vx::math::Color{1.0f, 0.78f, 0.22f, 0.90f});
            });
        // 编辑态实时预览弹簧臂相机并绘制枢轴与连线
        if (editor_state_ == EditorState::Edit) {
            bool any_arm_updated = false;
            scene().world().view<vx::engine::TransformComponent, vx::engine::SpringArmCameraComponent>().each(
                [&](vx::ecs::Entity, vx::engine::TransformComponent& cam_tf, vx::engine::SpringArmCameraComponent& arm) {
                    if (!arm.enabled) return;
                    if (arm.preview_in_editor) {
                        if (vx::engine::preview_spring_arm_camera(scene().world(), cam_tf, arm)) {
                            any_arm_updated = true;
                        }
                    }
                    const vx::ecs::Entity target = vx::engine::resolve_spring_arm_target(scene().world(), arm);
                    if (!target.is_valid()) return;
                    const auto* target_tf = scene().world().try_get<vx::engine::TransformComponent>(target);
                    if (!target_tf) return;
                    const vx::math::Vec3 pivot = target_tf->world_matrix.cols[3].xyz() + arm.target_offset;
                    const vx::math::Vec3 cam_pos = cam_tf.world_matrix.cols[3].xyz();
                    dbg.line(pivot, cam_pos, {0.22f, 0.88f, 1.0f, 0.92f});
                    dbg.aabb(vx::math::Aabb::from_center_extents(pivot, {0.10f, 0.10f, 0.10f}),
                             {0.22f, 0.88f, 1.0f, 0.92f});
                });
            if (any_arm_updated) {
                scene().update_transforms();
            }
        }
        // 可视化 AI 寻路 A* 航点路径
        scene().world().view<vx::engine::NavAgentComponent>().each(
            [&](const vx::engine::NavAgentComponent& nav) {
                if (nav.path.waypoints.size() >= 2) {
                    for (vx::usize i = 1; i < nav.path.waypoints.size(); ++i) {
                        const auto a = nav.path.waypoints[i - 1];
                        const auto b = nav.path.waypoints[i];
                        dbg.line({a.x, a.y + 0.12f, a.z}, {b.x, b.y + 0.12f, b.z}, {0.18f, 0.94f, 0.78f, 0.95f});
                    }
                    const auto tgt = nav.target_position;
                    dbg.aabb(vx::math::Aabb::from_center_extents({tgt.x, tgt.y + 0.2f, tgt.z}, {0.2f, 0.2f, 0.2f}),
                             {0.18f, 0.94f, 0.78f, 0.95f});
                }
            });
        // PIE 模式下绘制锁定目标脚下光圈
        if (editor_state_ != EditorState::Edit) {
            const auto player_e = find_first_character_entity();
            if (player_e.is_valid()) {
                vx::engine::draw_combat_debug_gizmos(dbg, scene().world(), player_e);
            }
        }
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

        if (show_hierarchy_) draw_hierarchy_panel(ui_ctx);
        if (show_viewport_) draw_viewport_panel(ui_ctx);
        if (show_inspector_) draw_inspector_panel(ui_ctx);
        if (show_environment_) draw_environment_panel(ui_ctx);
        if (show_profiler_) draw_profiler_panel(ui_ctx);
        if (show_console_) draw_console_panel(ui_ctx);
        if (show_assets_) draw_assets_panel(ui_ctx);
        if (show_imgui_demo_) ui_ctx.show_demo_window(&show_imgui_demo_);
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
        log.info("编辑器关闭 | 帧数={} | 音频={} | 离屏视口={}x{} | 蒙皮={} | 粒子={} | Pass数={} | UI顶点={}",
                 frame_index(),
                 vx::audio::to_string(audio().active_backend()),
                 renderer().viewport_target_size().x,
                 renderer().viewport_target_size().y,
                 st.skinned_draw_calls,
                 st.particle_count,
                 st.executed_passes.size(),
                 st.ui_vertex_count);
    }

private:
    bool is_selected_valid() noexcept {
        return selected_.is_valid() && scene().world().alive(selected_);
    }

    void cleanup_animator_gpu_meshes() {
        device().wait_idle();
        scene().world().view<vx::engine::AnimatorComponent>().each([this](vx::engine::AnimatorComponent& a) {
            vx::engine::destroy_gpu_skinned_mesh(device(), a.gpu_mesh);
        });
    }

    vx::engine::TextureAssetHandle make_default_checker() {
        const auto img = vx::engine::make_checkerboard_image(
            128, 128, 16,
            {0.28f, 0.32f, 0.38f, 1.0f},
            {0.16f, 0.19f, 0.24f, 1.0f});
        if (auto res = assets().get_or_create_texture("procedural:checker", img.width, img.height, img.as_bytes())) {
            return *res;
        }
        return vx::engine::TextureAssetHandle::invalid();
    }

    vx::engine::TextureAssetHandle make_floor_normal() {
        const auto img = vx::engine::make_bevel_normal_image(128, 128, 16, 2.2f);
        if (auto res = assets().get_or_create_texture(
                "procedural:bevel_normal", img.width, img.height, img.as_bytes(), vx::rhi::Format::R8G8B8A8_Unorm)) {
            return *res;
        }
        return vx::engine::TextureAssetHandle::invalid();
    }

    void build_default_scene() {
        cleanup_animator_gpu_meshes();
        audio().stop_all();
        scene().clear();
        physics().clear();
        undo_stack_.clear();
        play_snapshot_.clear();
        selected_ = vx::ecs::Entity::invalid();

        const auto checker = make_default_checker();
        const auto bevel_norm = make_floor_normal();

        // 1. 程序化法线贴图地板（Static）
        const auto floor_e = spawn_primitive(
            "法线地砖 (Floor)", "primitive:cube", checker,
            {0.0f, -0.5f, 0.0f}, {16.0f, 1.0f, 16.0f},
            vx::math::Color::white(), 0.08f, 0.72f, 0.0f, true, vx::physics::BodyType::Static);
        if (auto* mr = scene().world().try_get<vx::engine::MeshRendererComponent>(floor_e)) {
            mr->normal_texture = bevel_norm;
            mr->normal_texture_asset = "procedural:bevel_normal";
            mr->normal_scale = 1.0f;
        }

        // 2. 高金属度球体（反射天空 IBL）
        const auto sphere = spawn_primitive(
            "金属球 (Sphere)", "primitive:sphere",
            vx::engine::TextureAssetHandle::invalid(),
            {-1.8f, 2.2f, 0.0f}, {1.2f, 1.2f, 1.2f},
            {0.32f, 0.80f, 1.00f, 1.0f}, 0.92f, 0.16f, 0.0f,
            true, vx::physics::BodyType::Dynamic);

        // 3. 铜色立方体（附带示例 Lua 热更脚本）
        const auto cube = spawn_primitive(
            "铜色立方体 (Cube)", "primitive:cube",
            vx::engine::TextureAssetHandle::invalid(),
            {1.8f, 1.2f, -0.4f}, {1.1f, 1.1f, 1.1f},
            {0.96f, 0.62f, 0.34f, 1.0f}, 0.78f, 0.26f, 0.0f,
            true, vx::physics::BodyType::Dynamic);
        scene().world().emplace<vx::engine::ScriptComponent>(cube, vx::engine::ScriptComponent{
            .script_path = "/workspace/examples/editor/demo_pulse.lua",
            .enabled = false,
        });

        // 4. 发光琥珀金字塔（触发 HDR Bloom）
        spawn_primitive(
            "琥珀金字塔 (Pyramid)", "primitive:pyramid",
            vx::engine::TextureAssetHandle::invalid(),
            {0.0f, 0.0f, -2.6f}, {1.4f, 1.4f, 1.4f},
            {1.0f, 0.80f, 0.28f, 1.0f}, 0.25f, 0.35f, 1.35f,
            false, vx::physics::BodyType::Static);

        // 5. 骨骼蒙皮动画灯塔（配置双状态机：Idle Sway <-> Alert Wave 0.35s 交叉融合）
        auto beacon_asset = std::make_shared<vx::engine::SkeletonAsset>(vx::engine::make_demo_skinned_beacon());
        const auto beacon_e = scene().spawn("骨骼灯塔 (Skinned)").with_position({-3.6f, 0.0f, -2.0f}).entity();
        vx::engine::AnimatorComponent anim{};
        anim.asset = std::move(beacon_asset);
        anim.asset_path = "procedural:demo_beacon";
        anim.emissive_strength = 0.55f;
        anim.state_machine.add_state({"Idle", 0, 1.0f, true});
        anim.state_machine.add_state({"Alert", 1, 1.25f, true});
        anim.state_machine.add_transition({"Idle", "Alert", "alert", true, false, 0.35f});
        anim.state_machine.add_transition({"Alert", "Idle", "alert", false, false, 0.35f});
        anim.state_machine.set_bool("alert", false);
        vx::engine::advance_animator(anim, 0.0f);
        scene().world().emplace<vx::engine::AnimatorComponent>(beacon_e, std::move(anim));
        scene().world().emplace<vx::engine::BoundsComponent>(beacon_e, vx::engine::BoundsComponent{
            .local_bounds = vx::math::Aabb::from_center_extents({0.0f, 1.25f, 0.0f}, {0.4f, 1.3f, 0.4f}),
        });

        // 5b. 骨骼挂点水晶（随灯塔顶部 Crown 骨骼实时摆动）
        const auto socket_e = spawn_primitive(
            "挂点水晶 (Socket)", "primitive:pyramid",
            vx::engine::TextureAssetHandle::invalid(),
            {-3.6f, 2.5f, -2.0f}, {0.36f, 0.36f, 0.36f},
            {0.25f, 0.96f, 0.98f, 1.0f}, 0.6f, 0.15f, 1.8f,
            false, vx::physics::BodyType::Static);
        scene().world().emplace<vx::engine::BoneSocketComponent>(socket_e, vx::engine::BoneSocketComponent{
            .target_entity = beacon_e,
            .target_name = "骨骼灯塔 (Skinned)",
            .bone_name = "Crown",
            .local_offset = {0.0f, 0.72f, 0.0f},
            .enabled = true,
        });

        // 5c. AI A* 寻路哨兵（在 Play 模式下沿避障路径循环巡逻）
        const auto agent_e = spawn_primitive(
            "AI 寻路哨兵 (NavAgent)", "primitive:sphere",
            vx::engine::TextureAssetHandle::invalid(),
            {-5.0f, 0.45f, 4.5f}, {0.75f, 0.75f, 0.75f},
            {0.18f, 0.92f, 0.56f, 1.0f}, 0.35f, 0.30f, 0.65f,
            false, vx::physics::BodyType::Kinematic);
        scene().rebuild_nav_grid_from_static_bodies(0.45f);
        vx::engine::NavAgentComponent nav{};
        nav.enabled = true;
        nav.move_speed = 2.6f;
        nav.arrival_radius = 0.45f;
        nav.loop_patrol = true;
        nav.start_position = {-5.0f, 0.45f, 4.5f};
        nav.has_start_saved = true;
        nav.target_position = {5.0f, 0.45f, -4.5f};
        nav.path = scene().nav_grid().find_path_world(nav.start_position, nav.target_position, true);
        nav.repath_requested = false;
        scene().world().emplace<vx::engine::NavAgentComponent>(agent_e, std::move(nav));

        // 6. HDR 发光火焰粒子发射器
        const auto fire_e = scene().spawn("火焰粒子 (Particles)").with_position({3.3f, 0.4f, -1.8f}).entity();
        scene().world().emplace<vx::engine::ParticleEmitterComponent>(fire_e, vx::engine::ParticleEmitterComponent{});

        // 7. 空间音效信标（可在 Inspector 试听，或在 Play 模式自动发声）
        const auto audio_e = scene().spawn("空间音效信标 (Audio)").with_position({0.0f, 1.4f, -1.2f}).entity();
        const std::string default_wav = "/workspace/examples/editor/assets/chime.wav";
        const std::string clip_key = vfs().exists(default_wav) ? default_wav : std::string{"procedural:chime"};
        scene().world().emplace<vx::engine::AudioSourceComponent>(audio_e, vx::engine::AudioSourceComponent{
            .clip_asset = clip_key,
            .volume = 0.65f,
            .spatial = true,
            .play_on_start = false,
            .min_distance = 1.5f,
            .max_distance = 22.0f,
        });

        // 8. 双点光源 + 主相机
        scene().spawn("暖光主灯 (Key Light)")
            .with_position({3.2f, 3.6f, 2.6f})
            .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                .color = {1.0f, 0.88f, 0.70f, 1.0f},
                .intensity = 7.0f,
                .range = 14.0f,
                .enabled = true,
            });
        scene().spawn("青色轮廓灯 (Rim Light)")
            .with_position({-3.6f, 2.8f, -2.4f})
            .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                .color = {0.32f, 0.78f, 1.0f, 1.0f},
                .intensity = 5.5f,
                .range = 14.0f,
                .enabled = true,
            });
        scene().spawn("主相机 (Main Camera)")
            .with_position({0.0f, 3.4f, 8.2f})
            .with_rotation(vx::math::Quat::from_euler_xyz({vx::math::to_radians(-16.0f), 0.0f, 0.0f}))
            .with_camera({.fov_y_deg = 55.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true});

        scene().update_transforms();
        selected_ = sphere;
        set_inspected_entity(selected_);
    }

    void build_third_person_scene() {
        scene().clear();
        physics().clear();
        selected_ = vx::ecs::Entity::invalid();

        const auto checker = make_default_checker();
        const auto bevel_norm = make_floor_normal();

        // 1. 地面与防穿墙测试墙体
        const auto floor_e = spawn_primitive(
            "训练场地板 (Floor)", "primitive:cube", checker,
            {0.0f, -0.5f, 0.0f}, {22.0f, 1.0f, 22.0f},
            vx::math::Color::white(), 0.08f, 0.72f, 0.0f, true, vx::physics::BodyType::Static);
        if (auto* mr = scene().world().try_get<vx::engine::MeshRendererComponent>(floor_e)) {
            mr->normal_texture = bevel_norm;
            mr->normal_texture_asset = "procedural:bevel_normal";
        }
        spawn_primitive(
            "北侧防穿墙高墙 (Wall N)", "primitive:cube", vx::engine::TextureAssetHandle::invalid(),
            {0.0f, 1.8f, -5.8f}, {10.0f, 3.6f, 0.8f},
            {0.44f, 0.52f, 0.66f, 1.0f}, 0.2f, 0.55f, 0.0f, false, vx::physics::BodyType::Static);
        spawn_primitive(
            "台阶平台 (Platform)", "primitive:cube", vx::engine::TextureAssetHandle::invalid(),
            {3.2f, 0.35f, -1.8f}, {2.8f, 0.7f, 2.4f},
            {0.34f, 0.62f, 0.56f, 1.0f}, 0.2f, 0.52f, 0.0f, false, vx::physics::BodyType::Static);

        // 2. 第三人称主角（优先 bloodelffemale_hd.glb，否则回退 procedural:demo_humanoid）
        std::shared_ptr<vx::engine::SkeletonAsset> hero_asset;
        std::string hero_key = "procedural:demo_humanoid";
        constexpr std::string_view kGlbPath = "/workspace/examples/editor/assets/bloodelffemale_hd.glb";
        if (vfs().exists(kGlbPath) && vx::engine::has_gltf_skin(vfs(), kGlbPath)) {
            if (auto loaded = vx::engine::load_gltf_skinned_asset(vfs(), kGlbPath)) {
                hero_asset = std::make_shared<vx::engine::SkeletonAsset>(std::move(*loaded));
                hero_key = std::string{kGlbPath};
            }
        }
        if (!hero_asset) {
            hero_asset = std::make_shared<vx::engine::SkeletonAsset>(vx::engine::make_demo_combat_humanoid());
            hero_key = "procedural:demo_combat_humanoid";
        }
        const auto bindings = vx::engine::resolve_locomotion_clips(*hero_asset);
        const std::string socket_bone = vx::engine::resolve_socket_bone_name(*hero_asset);

        const auto hero_e = scene().spawn("第三人称主角 (Hero)").with_position({0.0f, 0.02f, 1.6f}).entity();
        vx::engine::AnimatorComponent anim{};
        anim.asset = hero_asset;
        anim.asset_path = hero_key;
        vx::engine::configure_locomotion_state_machine(anim, bindings, 0.20f, 3.6f);
        scene().world().emplace<vx::engine::AnimatorComponent>(hero_e, std::move(anim));
        scene().world().emplace<vx::engine::BoundsComponent>(hero_e, vx::engine::BoundsComponent{
            .local_bounds = hero_asset->bounds.is_valid()
                                ? hero_asset->bounds
                                : vx::math::Aabb::from_center_extents({0.0f, 0.9f, 0.0f}, {0.4f, 0.95f, 0.4f}),
        });
        vx::engine::CharacterControllerComponent hero_cc{};
        hero_cc.model_yaw_offset_deg = vx::engine::estimate_model_yaw_offset_deg(*hero_asset);
        hero_cc.facing_yaw_rad = vx::math::kPi;
        vx::engine::apply_character_rotation(
            scene().world().get<vx::engine::TransformComponent>(hero_e), hero_cc);
        scene().world().emplace<vx::engine::CharacterControllerComponent>(hero_e, std::move(hero_cc));
        scene().world().emplace<vx::engine::CombatantComponent>(hero_e, vx::engine::CombatantComponent{
            .faction = vx::engine::CombatFaction::Player,
            .level = 60,
            .hp = 240.0f,
            .max_hp = 240.0f,
            .resource = 100.0f,
            .max_resource = 100.0f,
            .resource_regen = 16.0f,
            .armor = 35.0f,
            .crit_chance = 0.25f,
            .skills = vx::engine::make_default_wow_skills(),
            .allow_respawn = true,
            .respawn_delay_sec = 4.0f,
        });

        // 2.1 添加 2 个巡逻敌对怪物（Phase 29 战斗与 AI 闭环）
        auto add_demo_enemy = [&](std::string ename, vx::math::Vec3 epos, vx::math::Color ecol, std::vector<vx::math::Vec3> patrol) {
            auto e_asset = std::make_shared<vx::engine::SkeletonAsset>(vx::engine::make_demo_combat_humanoid(ecol));
            const auto ee = scene().spawn(std::move(ename)).with_position(epos).entity();
            vx::engine::AnimatorComponent ea{};
            ea.asset = e_asset;
            ea.asset_path = "procedural:demo_combat_humanoid";
            vx::engine::configure_locomotion_state_machine(ea, vx::engine::resolve_locomotion_clips(*e_asset), 0.20f, 3.6f);
            scene().world().emplace<vx::engine::AnimatorComponent>(ee, std::move(ea));
            scene().world().emplace<vx::engine::BoundsComponent>(ee, vx::engine::BoundsComponent{.local_bounds = e_asset->bounds});
            scene().world().emplace<vx::engine::CombatantComponent>(ee, vx::engine::CombatantComponent{
                .faction = vx::engine::CombatFaction::Enemy,
                .level = 58,
                .hp = 120.0f,
                .max_hp = 120.0f,
                .armor = 15.0f,
                .nameplate_height = 2.15f,
                .skills = vx::engine::make_default_enemy_skills(),
                .allow_respawn = true,
                .respawn_delay_sec = 6.0f,
            });
            scene().world().emplace<vx::engine::CombatEnemyAiComponent>(ee, vx::engine::CombatEnemyAiComponent{
                .enabled = true,
                .aggro_radius = 8.0f,
                .leash_radius = 16.0f,
                .attack_range = 2.5f,
                .patrol_points = std::move(patrol),
            });
        };
        add_demo_enemy("暗影哨兵 (Enemy)", {-2.4f, 0.02f, -2.0f}, {0.72f, 0.18f, 0.24f, 1.0f},
                       {{-2.4f, 0.02f, -2.0f}, {-4.2f, 0.02f, -0.5f}});
        add_demo_enemy("赤焰法师 (Enemy)", {2.2f, 0.02f, -3.2f}, {0.88f, 0.36f, 0.12f, 1.0f},
                       {{2.2f, 0.02f, -3.2f}, {3.8f, 0.02f, -1.6f}});
        scene().rebuild_nav_grid_from_static_bodies(0.45f);

        // 3. 右手骨骼挂点武器 + 剑尖 HDR 粒子
        const auto weapon_e = spawn_primitive(
            "挂点能量剑 (EnergyBlade)", "primitive:cube", vx::engine::TextureAssetHandle::invalid(),
            {0.0f, 1.2f, 1.6f}, {0.06f, 0.95f, 0.08f},
            {0.32f, 0.92f, 1.0f, 1.0f}, 0.72f, 0.18f, 1.6f, false, vx::physics::BodyType::Static);
        scene().world().remove<vx::engine::RigidBodyComponent>(weapon_e);
        scene().world().emplace<vx::engine::BoneSocketComponent>(weapon_e, vx::engine::BoneSocketComponent{
            .target_entity = hero_e,
            .target_name = "第三人称主角 (Hero)",
            .bone_name = socket_bone,
            .local_offset = {0.0f, -0.35f, 0.22f},
            .local_euler_deg = {-65.0f, 0.0f, 0.0f},
            .enabled = true,
            .follow_rotation = true,
        });
        const auto tip_e = scene().spawn("剑尖粒子 (BladeTipVfx)")
                               .with_parent(weapon_e)
                               .with_position({0.0f, 0.55f, 0.0f})
                               .entity();
        scene().world().emplace<vx::engine::ParticleEmitterComponent>(tip_e, vx::engine::ParticleEmitterComponent{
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

        // 4. 照明与第三人称弹簧臂主相机
        scene().spawn("暖光主灯 (Key Light)")
            .with_position({4.8f, 6.2f, 4.2f})
            .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                .color = {1.0f, 0.88f, 0.72f, 1.0f}, .intensity = 11.0f, .range = 22.0f, .enabled = true,
            });
        scene().spawn("青色轮廓灯 (Rim Light)")
            .with_position({-4.8f, 3.8f, -3.8f})
            .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                .color = {0.36f, 0.78f, 1.0f, 1.0f}, .intensity = 7.5f, .range = 18.0f, .enabled = true,
            });
        const auto cam_e = scene().spawn("弹簧臂主相机 (SpringArm Camera)")
                               .with_position({0.0f, 3.6f, 8.0f})
                               .with_camera({.fov_y_deg = 58.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true})
                               .entity();
        vx::engine::SpringArmCameraComponent demo_arm{
            .target_entity = hero_e,
            .target_name = "第三人称主角 (Hero)",
            .yaw_deg = 0.0f,
            .probe_radius = 0.25f,
            .preview_in_editor = true,
        };
        vx::engine::apply_wow_camera_preset(demo_arm);
        (void)vx::engine::preview_spring_arm_camera(
            scene().world(),
            scene().world().get<vx::engine::TransformComponent>(cam_e),
            demo_arm);
        scene().world().emplace<vx::engine::SpringArmCameraComponent>(cam_e, std::move(demo_arm));

        scene().update_transforms();
        vx::engine::sync_bone_sockets(scene());
        selected_ = hero_e;
        set_inspected_entity(selected_);
        vx::log::info("[Editor] 已创建第三人称演示场景 (Phase 28)，点击 Play 即可在 PIE 视口内操控角色（挂点骨骼={}）", socket_bone);
    }

    void set_unique_primary_camera(vx::ecs::Entity cam_e) {
        if (!cam_e.is_valid() || !scene().world().alive(cam_e)) return;
        if (!scene().world().has<vx::engine::CameraComponent>(cam_e)) {
            scene().world().emplace<vx::engine::CameraComponent>(cam_e, vx::engine::CameraComponent{
                .fov_y_deg = 58.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true,
            });
        }
        scene().world().view<vx::engine::CameraComponent>().each(
            [cam_e](vx::ecs::Entity e, vx::engine::CameraComponent& c) {
                c.primary = (e == cam_e);
            });
    }

    vx::ecs::Entity find_first_character_entity() {
        vx::ecs::Entity found = vx::ecs::Entity::invalid();
        scene().world().view<vx::engine::CharacterControllerComponent>().each(
            [&](vx::ecs::Entity e, const vx::engine::CharacterControllerComponent&) {
                if (!found.is_valid()) found = e;
            });
        return found;
    }

    std::string entity_label_name(vx::ecs::Entity e) {
        if (!e.is_valid() || !scene().world().alive(e)) return {};
        if (const auto* nc = scene().world().try_get<vx::engine::NameComponent>(e); nc && !nc->name.empty()) {
            return nc->name;
        }
        return std::format("实体 #{}", e.index());
    }

    void spawn_combat_enemy(vx::math::Vec3 pos) {
        const auto before = scene().to_json();
        auto enemy_asset = std::make_shared<vx::engine::SkeletonAsset>(
            vx::engine::make_demo_combat_humanoid({0.78f, 0.20f, 0.22f, 1.0f}));
        const auto enemy_e = scene().spawn("敌对怪物 (Enemy)").with_position(pos).entity();

        vx::engine::AnimatorComponent anim{};
        anim.asset = enemy_asset;
        anim.asset_path = "procedural:demo_combat_humanoid";
        vx::engine::configure_locomotion_state_machine(
            anim, vx::engine::resolve_locomotion_clips(*enemy_asset), 0.20f, 3.6f);
        scene().world().emplace<vx::engine::AnimatorComponent>(enemy_e, std::move(anim));
        scene().world().emplace<vx::engine::BoundsComponent>(enemy_e, vx::engine::BoundsComponent{
            .local_bounds = enemy_asset->bounds,
        });
        scene().world().emplace<vx::engine::CombatantComponent>(enemy_e, vx::engine::CombatantComponent{
            .faction = vx::engine::CombatFaction::Enemy,
            .level = 58,
            .hp = 120.0f,
            .max_hp = 120.0f,
            .armor = 15.0f,
            .nameplate_height = 2.15f,
            .skills = vx::engine::make_default_enemy_skills(),
            .allow_respawn = true,
            .respawn_delay_sec = 6.0f,
        });
        scene().world().emplace<vx::engine::CombatEnemyAiComponent>(enemy_e, vx::engine::CombatEnemyAiComponent{
            .enabled = true,
            .aggro_radius = 8.5f,
            .leash_radius = 16.0f,
            .attack_range = 2.5f,
            .patrol_points = {pos, {pos.x + 2.5f, pos.y, pos.z}},
        });
        scene().update_transforms();
        selected_ = enemy_e;
        set_inspected_entity(selected_);
        push_scene_undo("新建敌对怪物", before);
        vx::log::info("[Editor] 已在当前场景添加敌对怪物（AI + 战斗闭环）");
    }

    void spawn_third_person_character(vx::math::Vec3 pos) {
        const auto before = scene().to_json();
        auto hero_asset = std::make_shared<vx::engine::SkeletonAsset>(vx::engine::make_demo_skinned_humanoid());
        const auto hero_e = scene().spawn("第三人称角色 (Hero)").with_position(pos).entity();

        vx::engine::AnimatorComponent anim{};
        anim.asset = hero_asset;
        anim.asset_path = "procedural:demo_humanoid";
        vx::engine::CharacterControllerComponent cc{};
        cc.model_yaw_offset_deg = vx::engine::estimate_model_yaw_offset_deg(*hero_asset);
        (void)vx::engine::fit_capsule_to_bounds(cc, hero_asset->bounds, vx::math::Vec3::one());
        vx::engine::apply_character_locomotion(anim, cc);
        vx::engine::apply_character_rotation(
            scene().world().get<vx::engine::TransformComponent>(hero_e), cc);

        scene().world().emplace<vx::engine::AnimatorComponent>(hero_e, std::move(anim));
        scene().world().emplace<vx::engine::BoundsComponent>(hero_e, vx::engine::BoundsComponent{
            .local_bounds = hero_asset->bounds.is_valid()
                                ? hero_asset->bounds
                                : vx::math::Aabb::from_center_extents({0.0f, 0.9f, 0.0f}, {0.4f, 0.95f, 0.4f}),
        });
        scene().world().emplace<vx::engine::CharacterControllerComponent>(hero_e, std::move(cc));

        scene().update_transforms();
        selected_ = hero_e;
        set_inspected_entity(selected_);
        push_scene_undo("新建第三人称角色", before);
        vx::log::info("[Editor] 已在当前场景添加第三人称角色（procedural:demo_humanoid）");
    }

    void spawn_spring_arm_camera(vx::ecs::Entity target = vx::ecs::Entity::invalid()) {
        const auto before = scene().to_json();
        if (!target.is_valid() || !scene().world().alive(target)) {
            target = find_first_character_entity();
        }
        const auto cam_e = scene().spawn("弹簧臂主相机 (SpringArm Camera)")
                               .with_position({0.0f, 2.8f, 6.0f})
                               .with_camera({.fov_y_deg = 58.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true})
                               .entity();
        set_unique_primary_camera(cam_e);

        vx::engine::SpringArmCameraComponent arm{
            .target_entity = target,
            .target_name = entity_label_name(target),
            .yaw_deg = 0.0f,
            .probe_radius = 0.25f,
            .preview_in_editor = true,
        };
        vx::engine::apply_wow_camera_preset(arm);
        auto& cam_tf = scene().world().get<vx::engine::TransformComponent>(cam_e);
        (void)vx::engine::preview_spring_arm_camera(scene().world(), cam_tf, arm);
        scene().world().emplace<vx::engine::SpringArmCameraComponent>(cam_e, std::move(arm));

        scene().update_transforms();
        selected_ = cam_e;
        set_inspected_entity(selected_);
        push_scene_undo("新建第三人称弹簧臂相机", before);
        vx::log::info("[Editor] 已创建第三人称弹簧臂相机，跟随目标={}",
                      target.is_valid() ? entity_label_name(target) : "(未绑定)");
    }

    void setup_entity_as_third_person_hero(vx::ecs::Entity e) {
        if (!e.is_valid() || !scene().world().alive(e)) return;
        const auto before = scene().to_json();
        auto& world = scene().world();

        // 1. 补齐/保留 CharacterControllerComponent 并按包围盒拟合胶囊体
        if (!world.has<vx::engine::CharacterControllerComponent>(e)) {
            world.emplace<vx::engine::CharacterControllerComponent>(e, vx::engine::CharacterControllerComponent{});
        }
        auto& cc = world.get<vx::engine::CharacterControllerComponent>(e);
        vx::math::Vec3 scale = vx::math::Vec3::one();
        if (const auto* tf = world.try_get<vx::engine::TransformComponent>(e)) {
            scale = tf->local.scale;
        }
        if (const auto* bc = world.try_get<vx::engine::BoundsComponent>(e); bc && bc->local_bounds.is_valid()) {
            (void)vx::engine::fit_capsule_to_bounds(cc, bc->local_bounds, scale);
        } else if (const auto* anim = world.try_get<vx::engine::AnimatorComponent>(e);
                   anim && anim->asset && anim->asset->bounds.is_valid()) {
            (void)vx::engine::fit_capsule_to_bounds(cc, anim->asset->bounds, scale);
        }
        if (auto* anim = world.try_get<vx::engine::AnimatorComponent>(e); anim && anim->asset) {
            cc.model_yaw_offset_deg = vx::engine::estimate_model_yaw_offset_deg(*anim->asset);
            vx::engine::apply_character_locomotion(*anim, cc);
        }

        // 2. 绑定已有弹簧臂相机，否则自动新建唯一主弹簧臂相机
        const std::string hero_name = entity_label_name(e);
        vx::ecs::Entity arm_cam = vx::ecs::Entity::invalid();
        world.view<vx::engine::SpringArmCameraComponent>().each(
            [&](vx::ecs::Entity ce, vx::engine::SpringArmCameraComponent&) {
                if (!arm_cam.is_valid()) arm_cam = ce;
            });
        vx::math::Vec3 arm_fwd = vx::math::Vec3::forward();
        if (arm_cam.is_valid()) {
            auto& arm = world.get<vx::engine::SpringArmCameraComponent>(arm_cam);
            arm.target_entity = e;
            arm.target_name = hero_name;
            set_unique_primary_camera(arm_cam);
            if (auto* cam_tf = world.try_get<vx::engine::TransformComponent>(arm_cam)) {
                (void)vx::engine::preview_spring_arm_camera(world, *cam_tf, arm);
            }
            arm_fwd = arm.forward();
        } else {
            arm_cam = scene().spawn("弹簧臂主相机 (SpringArm Camera)")
                          .with_position({0.0f, 2.8f, 6.0f})
                          .with_camera({.fov_y_deg = 58.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true})
                          .entity();
            set_unique_primary_camera(arm_cam);
            vx::engine::SpringArmCameraComponent arm{
                .target_entity = e,
                .target_name = hero_name,
                .yaw_deg = 0.0f,
                .probe_radius = 0.25f,
                .preview_in_editor = true,
            };
            vx::engine::apply_wow_camera_preset(arm);
            auto& cam_tf = world.get<vx::engine::TransformComponent>(arm_cam);
            (void)vx::engine::preview_spring_arm_camera(world, cam_tf, arm);
            arm_fwd = arm.forward();
            world.emplace<vx::engine::SpringArmCameraComponent>(arm_cam, std::move(arm));
        }

        // 对齐角色初始面向至弹簧臂相机正前方（背对过肩镜头）并应用模型偏航修正
        cc.facing_yaw_rad = std::atan2(arm_fwd.x, arm_fwd.z);
        if (auto* hero_tf = world.try_get<vx::engine::TransformComponent>(e)) {
            vx::engine::apply_character_rotation(*hero_tf, cc);
        }

        scene().update_transforms();
        selected_ = e;
        set_inspected_entity(selected_);
        push_scene_undo("配置第三人称主角", before);
        vx::log::info("[Editor] 已将 '{}' 配置为第三人称主角并绑定弹簧臂主相机", hero_name);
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
        if (mesh_key == "primitive:sphere") data = vx::engine::make_uv_sphere(0.5f, 24, 16);
        else if (mesh_key == "primitive:pyramid") data = vx::engine::make_pyramid(1.0f, 1.2f);
        else if (mesh_key == "primitive:quad") data = vx::engine::make_quad(1.0f, 1.0f);
        else data = vx::engine::make_cube(1.0f);

        auto mh_res = assets().get_or_create_mesh(std::string{mesh_key}, data);
        if (!mh_res) return vx::ecs::Entity::invalid();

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
        scene().world().emplace<vx::engine::BoundsComponent>(e, vx::engine::BoundsComponent{.local_bounds = data.bounds});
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

    void push_scene_undo(std::string label, vx::io::JsonValue before_json) {
        const vx::io::JsonValue after_json = scene().to_json();
        undo_stack_.push(vx::engine::UndoAction{
            .label = std::move(label),
            .undo = [this, before = std::move(before_json)]() {
                cleanup_animator_gpu_meshes();
                physics().clear();
                (void)scene().from_json(before, &assets(), &audio(), &vfs());
                selected_ = vx::ecs::Entity::invalid();
                set_inspected_entity(selected_);
            },
            .redo = [this, after = after_json]() {
                cleanup_animator_gpu_meshes();
                physics().clear();
                (void)scene().from_json(after, &assets(), &audio(), &vfs());
                selected_ = vx::ecs::Entity::invalid();
                set_inspected_entity(selected_);
            },
        });
    }

    void perform_undo() {
        if (undo_stack_.undo()) {
            vx::log::info("[Editor] 已撤销");
        }
    }

    void perform_redo() {
        if (undo_stack_.redo()) {
            vx::log::info("[Editor] 已重做");
        }
    }

    void delete_entity_with_undo(vx::ecs::Entity e) {
        if (!e.is_valid() || !scene().world().alive(e)) return;
        const auto before = scene().to_json();
        cleanup_animator_gpu_meshes();
        scene().destroy_recursive(e);
        if (selected_ == e || !is_selected_valid()) {
            selected_ = vx::ecs::Entity::invalid();
        }
        set_inspected_entity(selected_);
        push_scene_undo("删除实体", before);
    }

    void reparent_with_undo(vx::ecs::Entity child, vx::ecs::Entity new_parent) {
        if (!child.is_valid() || !scene().world().alive(child)) return;
        const auto before = scene().to_json();
        if (new_parent.is_valid()) {
            if (auto st = scene().set_parent(child, new_parent); !st) {
                vx::log::warn("[Editor] 层级绑定失败: {}", st.error().format());
                return;
            }
        } else {
            scene().detach_parent(child);
        }
        scene().update_transforms();
        push_scene_undo("修改父子层级", before);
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
        cleanup_animator_gpu_meshes();
        audio().stop_all();
        physics().clear();
        if (auto st = scene().from_json(*json_res, &assets(), &audio(), &vfs()); !st) {
            vx::log::error("[Editor] 加载场景失败 ({}): {}", vfs_path, st.error().format());
            return;
        }
        selected_ = vx::ecs::Entity::invalid();
        set_inspected_entity(selected_);
        undo_stack_.clear();
        vx::log::info("[Editor] 已加载场景: {} (实体数={})", vfs_path, scene().world().entity_count());
    }

    void save_selected_as_prefab(vx::ecs::Entity entity) {
        if (!entity.is_valid() || !scene().world().alive(entity)) return;
        auto prefab_res = scene().export_prefab(entity);
        if (!prefab_res) {
            vx::log::error("[Editor] 导出预制体失败: {}", prefab_res.error().format());
            return;
        }
        std::string base_name = "prefab";
        if (const auto* nc = scene().world().try_get<vx::engine::NameComponent>(entity); nc && !nc->name.empty()) {
            base_name = sanitize_filename(nc->name);
        }
        const std::string out_dir = vfs().stat(kEditorAssetsDir).is_directory
                                        ? std::string{kEditorAssetsDir}
                                        : std::string{"/workspace"};
        const std::string out_path = out_dir + "/" + base_name + ".vxprefab.json";
        const std::string text = vx::io::dump_json(*prefab_res, 2);
        if (auto st = vfs().write_text(out_path, text); !st) {
            vx::log::error("[Editor] 保存预制体失败 ({}): {}", out_path, st.error().format());
        } else {
            vx::log::info("[Editor] 已导出预制体: {} ({} 字节)", out_path, text.size());
            refresh_asset_entries();
        }
    }

    void instantiate_prefab_from_vfs(
        std::string_view vfs_path,
        vx::ecs::Entity parent = vx::ecs::Entity::invalid(),
        std::optional<vx::math::Vec3> pos_override = std::nullopt) {
        auto text_res = vfs().read_text(vfs_path);
        if (!text_res) {
            vx::log::error("[Editor] 读取预制体失败 ({}): {}", vfs_path, text_res.error().format());
            return;
        }
        auto json_res = vx::io::parse_json(*text_res);
        if (!json_res) {
            vx::log::error("[Editor] 解析预制体 JSON 失败 ({}): {}", vfs_path, json_res.error().format());
            return;
        }
        const auto before = scene().to_json();
        auto root_res = scene().instantiate_prefab(*json_res, &assets(), &audio(), &vfs(), parent, pos_override);
        if (!root_res) {
            vx::log::error("[Editor] 实例化预制体失败 ({}): {}", vfs_path, root_res.error().format());
            return;
        }
        selected_ = *root_res;
        set_inspected_entity(selected_);
        push_scene_undo("实例化预制体", before);
        vx::log::info("[Editor] 已实例化预制体: {}", vfs_path);
    }

    void spawn_gltf_from_vfs(
        std::string_view vfs_path,
        vx::ecs::Entity parent = vx::ecs::Entity::invalid(),
        vx::math::Vec3 pos = {0.0f, 0.0f, 0.0f}) {
        std::string base_name{vfs_path};
        if (const auto slash = base_name.rfind('/'); slash != std::string::npos) {
            base_name = base_name.substr(slash + 1);
        }

        // 若模型包含 skins 骨骼定义，则以完整骨骼蒙皮动画角色实体导入（默认播放 Stand/Idle）
        if (vx::engine::has_gltf_skin(vfs(), vfs_path)) {
            std::shared_ptr<vx::engine::SkeletonAsset> skel_asset;
            const std::string sk_key{vfs_path};
            if (auto it = skinned_asset_cache_.find(sk_key); it != skinned_asset_cache_.end()) {
                skel_asset = it->second;
            } else {
                auto loaded_sk = vx::engine::load_gltf_skinned_asset(vfs(), vfs_path);
                if (!loaded_sk) {
                    vx::log::error("[Editor] 加载 glTF 骨骼动画失败 ({}): {}", vfs_path, loaded_sk.error().format());
                    return;
                }
                skel_asset = std::make_shared<vx::engine::SkeletonAsset>(std::move(*loaded_sk));
                skinned_asset_cache_.emplace(sk_key, skel_asset);
            }

            const auto before = scene().to_json();
            const vx::f32 auto_yaw_offset = vx::engine::estimate_model_yaw_offset_deg(*skel_asset);
            auto root_builder = scene().spawn(base_name).with_position(pos);
            if (std::abs(auto_yaw_offset) > 1e-3f) {
                root_builder.with_rotation(vx::math::Quat::from_axis_angle(
                    vx::math::Vec3::up(), vx::math::to_radians(auto_yaw_offset)));
            }
            if (parent.is_valid() && scene().world().alive(parent)) {
                root_builder.with_parent(parent);
            }
            const vx::ecs::Entity e = root_builder.entity();

            vx::engine::AnimatorComponent anim{};
            anim.asset = skel_asset;
            anim.asset_path = sk_key;
            anim.clip_index = skel_asset->default_clip_index;
            anim.playing = true;
            anim.looping = true;
            anim.speed = 1.0f;
            vx::engine::advance_animator(anim, 0.0f);
            scene().world().emplace<vx::engine::AnimatorComponent>(e, std::move(anim));
            if (skel_asset->bounds.is_valid()) {
                scene().world().emplace<vx::engine::BoundsComponent>(
                    e, vx::engine::BoundsComponent{.local_bounds = skel_asset->bounds});
            }

            scene().update_transforms();
            selected_ = e;
            set_inspected_entity(selected_);
            push_scene_undo("导入 glTF 骨骼动画角色", before);
            vx::log::info("[Editor] 已导入骨骼动画角色: {} | 骨骼={} | 动作={} | 子网格={} | 顶点={} | 默认动作={} | 自动朝向修正={:.0f}°",
                          base_name,
                          skel_asset->skeleton.joints.size(),
                          skel_asset->clips.size(),
                          skel_asset->submeshes.size(),
                          skel_asset->vertices.size(),
                          skel_asset->clips.empty() ? "(无)" : skel_asset->clips[skel_asset->default_clip_index].name,
                          auto_yaw_offset);
            return;
        }

        auto gltf_res = assets().load_gltf_scene(vfs_path);
        if (!gltf_res || gltf_res->parts.empty()) {
            vx::log::error("[Editor] 加载 glTF 模型失败 ({}): {}",
                           vfs_path, gltf_res ? "模型无有效子网格" : gltf_res.error().format());
            return;
        }
        const auto& gltf = *gltf_res;
        const auto before = scene().to_json();

        auto attach_part = [&](vx::ecs::Entity target, const vx::engine::LoadedGltfPart& part) {
            scene().world().emplace<vx::engine::MeshRendererComponent>(target, vx::engine::MeshRendererComponent{
                .mesh = part.mesh,
                .texture = part.albedo_texture,
                .normal_texture = part.normal_texture,
                .mesh_asset = part.mesh_key,
                .texture_asset = part.albedo_key,
                .normal_texture_asset = part.normal_key,
                .tint = part.base_color,
                .visible = true,
                .material = {
                    .metallic = part.metallic,
                    .roughness = std::clamp(part.roughness, 0.04f, 1.0f),
                    .ao = 1.0f,
                    .emissive_strength = part.emissive_strength,
                },
            });
            if (part.bounds.is_valid()) {
                scene().world().emplace<vx::engine::BoundsComponent>(
                    target, vx::engine::BoundsComponent{.local_bounds = part.bounds});
            }
        };

        auto root_builder = scene().spawn(base_name).with_position(pos);
        if (parent.is_valid() && scene().world().alive(parent)) {
            root_builder.with_parent(parent);
        }
        const vx::ecs::Entity root_e = root_builder.entity();

        if (gltf.parts.size() == 1) {
            attach_part(root_e, gltf.parts[0]);
        } else {
            if (gltf.bounds.is_valid()) {
                scene().world().emplace<vx::engine::BoundsComponent>(
                    root_e, vx::engine::BoundsComponent{.local_bounds = gltf.bounds});
            }
            for (const auto& part : gltf.parts) {
                const vx::ecs::Entity child_e = scene().spawn(part.name).with_parent(root_e).entity();
                attach_part(child_e, part);
            }
        }

        scene().update_transforms();
        selected_ = root_e;
        set_inspected_entity(selected_);
        push_scene_undo("导入 glTF 模型", before);
        vx::log::info("[Editor] 已导入 glTF 模型: {} | 子部件={} | 贴图={} | 顶点数={} | 三角形={}",
                      base_name, gltf.parts.size(), gltf.texture_count,
                      gltf.total_vertices, gltf.total_triangles);
    }

    void audition_audio_from_vfs(std::string_view vfs_path) {
        if (!audio().is_initialized()) return;
        const auto clip = vx::engine::resolve_audio_clip(audio(), &vfs(), vfs_path);
        if (!clip.is_valid()) {
            vx::log::warn("[Editor] 无法加载音频试听: {}", vfs_path);
            return;
        }
        if (preview_voice_.is_valid()) {
            (void)audio().stop(preview_voice_);
        }
        preview_voice_ = audio().play(clip, {.volume = 0.8f, .spatial = false});
        vx::log::info("[Editor] 正在试听音频: {} (后端={})", vfs_path, vx::audio::to_string(audio().active_backend()));
    }

    void apply_asset_to_entity(std::string_view vfs_path, vx::ecs::Entity target) {
        if (!target.is_valid() || !scene().world().alive(target)) return;
        std::string ext;
        const auto ext_v = file_extension_lower(vfs_path, ext);
        const auto before = scene().to_json();
        bool changed = false;

        if (ext_v == ".png" || ext_v == ".tga" || ext_v == ".bmp") {
            if (auto* mr = scene().world().try_get<vx::engine::MeshRendererComponent>(target)) {
                if (auto th = assets().load_texture(vfs_path)) {
                    mr->texture = *th;
                    mr->texture_asset = std::string{vfs_path};
                    changed = true;
                }
            }
        } else if (ext_v == ".lua") {
            if (auto* sc = scene().world().try_get<vx::engine::ScriptComponent>(target)) {
                sc->script_path = std::string{vfs_path};
                sc->loaded_hash = 0;
                sc->enabled = true;
            } else {
                scene().world().emplace<vx::engine::ScriptComponent>(target, vx::engine::ScriptComponent{
                    .script_path = std::string{vfs_path},
                    .enabled = true,
                });
            }
            changed = true;
        } else if (ext_v == ".wav") {
            const auto clip = vx::engine::resolve_audio_clip(audio(), &vfs(), vfs_path);
            if (auto* as = scene().world().try_get<vx::engine::AudioSourceComponent>(target)) {
                as->clip_asset = std::string{vfs_path};
                as->clip = clip;
            } else {
                scene().world().emplace<vx::engine::AudioSourceComponent>(target, vx::engine::AudioSourceComponent{
                    .clip = clip,
                    .clip_asset = std::string{vfs_path},
                    .volume = 0.7f,
                    .spatial = true,
                });
            }
            changed = true;
        }

        if (changed) {
            selected_ = target;
            set_inspected_entity(selected_);
            push_scene_undo("绑定资产", before);
        }
    }

    vx::math::Vec3 compute_viewport_drop_position(vx::math::Vec2 uv, vx::f32 aspect) const {
        const auto ray = editor_cam_.screen_point_to_ray(uv, aspect);
        if (std::abs(ray.direction.y) > 0.001f) {
            const vx::f32 t = -ray.origin.y / ray.direction.y;
            if (t > 0.2f && t < 60.0f) {
                return ray.at(t);
            }
        }
        return editor_cam_.position + ray.direction * 6.0f;
    }

    void enter_play_mode() {
        if (editor_state_ == EditorState::Play) return;
        if (editor_state_ == EditorState::Edit) {
            if (preview_voice_.is_valid()) {
                (void)audio().stop(preview_voice_);
                preview_voice_ = vx::audio::VoiceHandle::invalid();
            }
            (void)play_snapshot_.capture(scene(), selected_, &renderer().post_process());
            script_events().clear();
            physics().clear();
            scene().world().view<vx::engine::RigidBodyComponent>().each(
                [](vx::engine::RigidBodyComponent& rb) { rb.handle = vx::physics::BodyHandle::invalid(); });
            scene().world().view<vx::engine::AudioSourceComponent>().each(
                [](vx::engine::AudioSourceComponent& as) {
                    as.started = false;
                    as.active_voice = vx::audio::VoiceHandle::invalid();
                });
            scene().world().view<vx::engine::ScriptComponent>().each(
                [](vx::engine::ScriptComponent& sc) { sc.loaded_hash = 0; });
        }
        editor_state_ = EditorState::Play;
        set_simulation_paused(false);
        renderer().clear_camera_override();
        vx::log::info("[Editor] 进入运行模式 (PIE 快照已记录)");
    }

    void toggle_pause_mode() {
        if (editor_state_ == EditorState::Play) {
            editor_state_ = EditorState::Pause;
            set_simulation_paused(true);
        } else if (editor_state_ == EditorState::Pause) {
            editor_state_ = EditorState::Play;
            set_simulation_paused(false);
        }
    }

    void stop_play_mode() {
        if (editor_state_ == EditorState::Edit) return;
        editor_state_ = EditorState::Edit;
        set_simulation_paused(true);
        audio().stop_all();
        script_events().clear();
        combat_state().clear();
        preview_voice_ = vx::audio::VoiceHandle::invalid();
        cleanup_animator_gpu_meshes();
        physics().clear();
        if (play_snapshot_.active()) {
            if (auto restored = play_snapshot_.restore(scene(), &assets(), &audio(), &vfs(), &renderer().post_process())) {
                selected_ = *restored;
            } else {
                vx::log::error("[Editor] 还原 PIE 快照失败: {}", restored.error().format());
                selected_ = vx::ecs::Entity::invalid();
            }
        }
        set_inspected_entity(selected_);
        vx::log::info("[Editor] 停止运行并完整回滚编辑态快照（含选中项与后处理参数）");
    }

    void refresh_asset_entries() {
        asset_entries_.clear();
        if (auto list = vfs().list_dir(asset_dir_); list) {
            std::sort(list->begin(), list->end());
            asset_entries_ = std::move(*list);
        }
    }

    vx::engine::ProjectPackageConfig build_editor_package_config(
        std::string_view stage_scene_vfs_path,
        std::string_view project_name) {
        const std::string active_hdr{renderer().active_hdr_path()};
        std::string pak_hdr{};
        if (active_hdr.starts_with(kEditorAssetsDir)) {
            pak_hdr = "/assets" + active_hdr.substr(kEditorAssetsDir.size());
        } else if (!active_hdr.empty()) {
            pak_hdr = active_hdr;
        }

        vx::engine::ProjectPackageConfig cfg{
            .project_name = std::string{project_name},
            .version = "0.1.0",
            .entry_scene = "scenes/main.json",
            .compress = true,
            .include_manifest = true,
            .launch = {
                .window_title = std::string{project_name},
                .window_width = config().window_width,
                .window_height = config().window_height,
                .fullscreen = false,
                .vsync = config().vsync,
                .resizable = true,
                .enable_physics = config().enable_physics,
                .enable_audio = config().enable_audio,
                .fixed_time_step = config().fixed_time_step,
                .environment_hdr = std::move(pak_hdr),
            },
            .directory_mappings = {},
            .file_mappings = {
                {std::string{stage_scene_vfs_path}, "scenes/main.json"},
                {"/workspace/examples/editor/demo_pulse.lua", "scripts/demo_pulse.lua"},
                {"/workspace/examples/editor/vx_api.lua", "scripts/vx_api.lua"},
            },
        };
        if (vfs().stat(kEditorAssetsDir).is_directory) {
            cfg.directory_mappings.push_back({std::string{kEditorAssetsDir}, "assets"});
        }
        if (vfs().stat("/shaders").is_directory) {
            cfg.directory_mappings.push_back({"/shaders", "shaders"});
        }
        return cfg;
    }

    std::string build_rewritten_scene_json() {
        vx::io::JsonValue scene_json = scene().to_json();
        const std::array<vx::engine::PathRewriteRule, 2> rules = {{
            {std::string{kEditorAssetsDir} + "/", "/assets/"},
            {std::string{kEditorRootDir} + "/", "/scripts/"},
        }};
        const vx::usize rewritten = vx::engine::rewrite_scene_asset_paths(scene_json, rules);
        if (rewritten > 0) {
            vx::log::info("[Editor] 打包场景路径已重写为归档相对路径: {} 处", rewritten);
        }
        return vx::io::dump_json(scene_json, 2);
    }

    void pack_editor_project_pak() {
        constexpr std::string_view kStageMount = "/__vx_pack_stage";
        constexpr std::string_view kOutPak = "/workspace/build/dist/editor_game.vxpak";

        auto stage_mem = std::make_shared<vx::io::MemoryMount>();
        if (auto st = vfs().mount(kStageMount, stage_mem, 100); !st) {
            vx::log::error("[Editor] 创建临时打包挂载点失败: {}", st.error().format());
            return;
        }
        vx::ScopeExit unmount_guard{[this, kStageMount] {
            (void)vfs().unmount(kStageMount);
        }};

        (void)vfs().write_text("/__vx_pack_stage/main.json", build_rewritten_scene_json());
        auto cfg = build_editor_package_config("/__vx_pack_stage/main.json", "VitaminXEditorGame");

        auto report_res = vx::engine::package_project_to_vfs(vfs(), vfs(), kOutPak, cfg);
        if (!report_res) {
            vx::log::error("[Editor] 打包资产归档失败: {}", report_res.error().format());
            return;
        }

        auto raw_pak = vfs().read_bytes(kOutPak);
        if (raw_pak) {
            auto mount_res = vx::io::PakMount::open_bytes(std::move(*raw_pak));
            if (!mount_res || !(*mount_res)->verify_all()) {
                vx::log::error("[Editor] 打包后的 .vxpak 完整性校验失败");
                return;
            }
        }

        const auto& st = report_res->pak_stats;
        vx::log::info("[Editor] 打包成功: {} | 条目={} | 原始={} B | 压缩后={} B | 体积比={:.1f}%",
                      kOutPak,
                      st.entry_count,
                      st.total_uncompressed_bytes,
                      st.total_compressed_bytes,
                      st.compression_ratio() * 100.0);
        for (const auto& w : report_res->warnings) {
            vx::log::warn("[Editor] 打包提示: {}", w);
        }
    }

    void export_standalone_game() {
        constexpr std::string_view kStageMount = "/__vx_release_stage";
#if defined(_WIN32)
        const std::string player_name = "vx_player.exe";
#else
        const std::string player_name = "vx_player";
#endif
        const std::filesystem::path player_exe = options_.exe_dir / player_name;
        std::error_code ec;
        if (!std::filesystem::exists(player_exe, ec) || ec) {
            vx::log::error("[Editor] 未找到同级独立播放器 {}，请先构建 vx_player 目标", player_exe.string());
            return;
        }

        auto stage_mem = std::make_shared<vx::io::MemoryMount>();
        if (auto st = vfs().mount(kStageMount, stage_mem, 100); !st) {
            vx::log::error("[Editor] 创建临时发布挂载点失败: {}", st.error().format());
            return;
        }
        vx::ScopeExit unmount_guard{[this, kStageMount] {
            (void)vfs().unmount(kStageMount);
        }};

        (void)vfs().write_text("/__vx_release_stage/main.json", build_rewritten_scene_json());
        auto pkg_cfg = build_editor_package_config("/__vx_release_stage/main.json", "VitaminXGame");

#if defined(VX_PROJECT_ROOT)
        const std::filesystem::path out_dir = std::filesystem::path{VX_PROJECT_ROOT} / "build" / "dist" / "VitaminXGame";
#else
        const std::filesystem::path out_dir = options_.exe_dir / "dist" / "VitaminXGame";
#endif

        auto rel_res = vx::engine::export_standalone_release(vfs(), {
            .output_dir = out_dir,
            .executable_name = "VitaminXGame",
            .pak_filename = "game.vxpak",
            .player_executable = player_exe,
            .package = std::move(pkg_cfg),
            .verify_after_pack = true,
        });
        if (!rel_res) {
            vx::log::error("[Editor] 导出独立游戏失败: {}", rel_res.error().format());
            return;
        }

        const auto& st = rel_res->package_report.pak_stats;
        vx::log::info("[Editor] 独立游戏导出成功: {}", rel_res->output_dir.string());
        vx::log::info("  运行文件: {} | 资源包: {} ({} 条目, {:.1f}%)",
                      rel_res->executable_path.filename().string(),
                      rel_res->pak_path.filename().string(),
                      st.entry_count,
                      st.compression_ratio() * 100.0);
    }

    void draw_main_menu_bar(vx::ui::UiContext& ui_ctx) {
        if (!ui_ctx.begin_main_menu_bar()) return;

        if (ui_ctx.begin_menu("文件")) {
            if (ui_ctx.menu_item("新建默认场景")) {
                stop_play_mode();
                build_default_scene();
            }
            if (ui_ctx.menu_item("新建第三人称演示场景 (Phase 28)")) {
                stop_play_mode();
                build_third_person_scene();
            }
            if (ui_ctx.menu_item("保存场景", "Ctrl+S")) save_scene(kDefaultScenePath);
            if (ui_ctx.menu_item("加载场景 (editor_scene.json)")) {
                stop_play_mode();
                load_scene(kDefaultScenePath);
            }
            ui_ctx.separator();
            if (ui_ctx.menu_item("保存选中为预制体 (.vxprefab.json)", {}, false, is_selected_valid())) {
                save_selected_as_prefab(selected_);
            }
            if (ui_ctx.menu_item("导出 LuaLS 智能补全 (vx_api.lua)")) {
                constexpr std::string_view kApiPath = "/workspace/examples/editor/vx_api.lua";
                if (auto st = vx::engine::export_luals_definitions(scripts(), vfs(), kApiPath); st) {
                    vx::log::info("[Editor] 已导出 LuaLS 智能补全定义: {} (共 {} 个 API)",
                                  kApiPath, scripts().documented_functions().size());
                    refresh_asset_entries();
                } else {
                    vx::log::error("[Editor] 导出 LuaLS 定义失败: {}", st.error().format());
                }
            }
            if (ui_ctx.menu_item("打包发布资产包 (.vxpak)")) {
                pack_editor_project_pak();
            }
            if (ui_ctx.menu_item("一键导出独立游戏 (dist/VitaminXGame)")) {
                export_standalone_game();
            }
            ui_ctx.separator();
            if (ui_ctx.menu_item("退出")) request_quit();
            ui_ctx.end_menu();
        }

        if (ui_ctx.begin_menu("编辑")) {
            if (ui_ctx.menu_item("撤销", "Ctrl+Z", false, undo_stack_.can_undo())) perform_undo();
            if (ui_ctx.menu_item("重做", "Ctrl+Y", false, undo_stack_.can_redo())) perform_redo();
            ui_ctx.end_menu();
        }

        if (ui_ctx.begin_menu("实体")) {
            const vx::ecs::Entity parent = is_selected_valid() ? selected_ : vx::ecs::Entity::invalid();
            if (ui_ctx.menu_item("新建立方体")) {
                const auto before = scene().to_json();
                selected_ = spawn_primitive("立方体", "primitive:cube", vx::engine::TextureAssetHandle::invalid(),
                                            {0.0f, 1.5f, 0.0f}, {1.0f, 1.0f, 1.0f},
                                            {0.75f, 0.80f, 0.88f, 1.0f}, 0.1f, 0.5f, 0.0f,
                                            false, vx::physics::BodyType::Dynamic, parent);
                push_scene_undo("新建立方体", before);
            }
            if (ui_ctx.menu_item("新建球体")) {
                const auto before = scene().to_json();
                selected_ = spawn_primitive("球体", "primitive:sphere", vx::engine::TextureAssetHandle::invalid(),
                                            {0.0f, 1.8f, 0.0f}, {1.0f, 1.0f, 1.0f},
                                            {0.35f, 0.82f, 0.96f, 1.0f}, 0.8f, 0.25f, 0.0f,
                                            false, vx::physics::BodyType::Dynamic, parent);
                push_scene_undo("新建球体", before);
            }
            if (ui_ctx.menu_item("新建粒子发射器")) {
                const auto before = scene().to_json();
                selected_ = scene().spawn("粒子发射器").with_position({0.0f, 0.6f, 0.0f}).entity();
                scene().world().emplace<vx::engine::ParticleEmitterComponent>(selected_, vx::engine::ParticleEmitterComponent{});
                push_scene_undo("新建粒子发射器", before);
            }
            if (ui_ctx.menu_item("新建音源实体 (AudioSource)")) {
                const auto before = scene().to_json();
                selected_ = scene().spawn("音源实体").with_position({0.0f, 1.2f, 0.0f}).entity();
                scene().world().emplace<vx::engine::AudioSourceComponent>(selected_, vx::engine::AudioSourceComponent{
                    .clip_asset = vfs().exists("/workspace/examples/editor/assets/chime.wav")
                                      ? std::string{"/workspace/examples/editor/assets/chime.wav"}
                                      : std::string{"procedural:chime"},
                    .volume = 0.7f,
                    .spatial = true,
                    .play_on_start = false,
                });
                push_scene_undo("新建音源实体", before);
            }
            if (ui_ctx.menu_item("新建点光源")) {
                const auto before = scene().to_json();
                selected_ = scene().spawn("点光源")
                                .with_position({0.0f, 3.0f, 0.0f})
                                .with_parent(parent)
                                .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
                                    .color = {1.0f, 0.92f, 0.75f, 1.0f},
                                    .intensity = 5.0f,
                                    .range = 10.0f,
                                })
                                .entity();
                push_scene_undo("新建点光源", before);
            }
            ui_ctx.separator();
            if (ui_ctx.menu_item("新建第三人称角色 (人形)")) {
                spawn_third_person_character({0.0f, 0.02f, 1.5f});
            }
            if (ui_ctx.menu_item("新建敌对怪物 (AI + 战斗)")) {
                spawn_combat_enemy({0.0f, 0.02f, -2.5f});
            }
            if (ui_ctx.menu_item("新建第三人称弹簧臂相机")) {
                spawn_spring_arm_camera(is_selected_valid() ? selected_ : vx::ecs::Entity::invalid());
            }
            if (ui_ctx.menu_item("将选中实体配置为第三人称主角", {}, false, is_selected_valid())) {
                setup_entity_as_third_person_hero(selected_);
            }
            ui_ctx.separator();
            if (ui_ctx.menu_item("保存选中为预制体", {}, false, is_selected_valid())) {
                save_selected_as_prefab(selected_);
            }
            if (ui_ctx.menu_item("删除选中实体", "Del", false, is_selected_valid())) {
                delete_entity_with_undo(selected_);
            }
            ui_ctx.end_menu();
        }

        if (ui_ctx.begin_menu("视图")) {
            if (ui_ctx.menu_item("场景层级树", {}, show_hierarchy_)) show_hierarchy_ = !show_hierarchy_;
            if (ui_ctx.menu_item("3D 视口", {}, show_viewport_)) show_viewport_ = !show_viewport_;
            if (ui_ctx.menu_item("属性检查器", {}, show_inspector_)) show_inspector_ = !show_inspector_;
            if (ui_ctx.menu_item("环境与后处理", {}, show_environment_)) show_environment_ = !show_environment_;
            if (ui_ctx.menu_item("性能剖析", {}, show_profiler_)) show_profiler_ = !show_profiler_;
            if (ui_ctx.menu_item("控制台", {}, show_console_)) show_console_ = !show_console_;
            if (ui_ctx.menu_item("资产浏览器", {}, show_assets_)) show_assets_ = !show_assets_;
            ui_ctx.separator();
            if (ui_ctx.menu_item("参考网格", {}, show_grid_)) show_grid_ = !show_grid_;
            if (ui_ctx.menu_item("ImGui Demo 窗口", {}, show_imgui_demo_)) show_imgui_demo_ = !show_imgui_demo_;
            ui_ctx.end_menu();
        }

        ui_ctx.same_line(290.0f);
        const bool is_playing = (editor_state_ == EditorState::Play);
        const bool is_paused = (editor_state_ == EditorState::Pause);
        if (is_playing) ui_ctx.push_button_colors({0.16f, 0.56f, 0.30f, 1.0f}, {0.20f, 0.66f, 0.36f, 1.0f}, {0.14f, 0.48f, 0.26f, 1.0f});
        if (ui_ctx.button("播放")) enter_play_mode();
        if (is_playing) ui_ctx.pop_button_colors();
        ui_ctx.same_line(0.0f, 4.0f);
        if (is_paused) ui_ctx.push_button_colors({0.68f, 0.48f, 0.14f, 1.0f}, {0.78f, 0.56f, 0.18f, 1.0f}, {0.58f, 0.40f, 0.12f, 1.0f});
        if (ui_ctx.button("暂停")) toggle_pause_mode();
        if (is_paused) ui_ctx.pop_button_colors();
        ui_ctx.same_line(0.0f, 4.0f);
        if (ui_ctx.button("停止")) stop_play_mode();

        ui_ctx.same_line(0.0f, 16.0f);
        auto gizmo_btn = [&](const char* label, vx::engine::GizmoMode mode) {
            const bool active = (gizmo_.mode() == mode);
            if (active) ui_ctx.push_button_colors({0.20f, 0.50f, 0.80f, 1.0f}, {0.26f, 0.60f, 0.90f, 1.0f}, {0.16f, 0.42f, 0.70f, 1.0f});
            if (ui_ctx.button(label)) gizmo_.set_mode(mode);
            if (active) ui_ctx.pop_button_colors();
            ui_ctx.same_line(0.0f, 4.0f);
        };
        gizmo_btn("移动[W]", vx::engine::GizmoMode::Translate);
        gizmo_btn("旋转[E]", vx::engine::GizmoMode::Rotate);
        gizmo_btn("缩放[R]", vx::engine::GizmoMode::Scale);

        ui_ctx.same_line(0.0f, 12.0f);
        const char* mode_tag = is_playing ? "运行中" : (is_paused ? "已暂停" : "编辑态");
        ui_ctx.label(std::format("{} | {:.0f} FPS | 音频:{} | HDR:{} | Undo:{}",
                                 mode_tag,
                                 timer().fps(),
                                 vx::audio::to_string(audio().active_backend()),
                                 renderer().has_hdr_pipelines() && renderer().post_process().enable_hdr ? "开" : "关",
                                 undo_stack_.undo_count()),
                     {0.62f, 0.72f, 0.84f, 1.0f});
        ui_ctx.end_main_menu_bar();
    }

    void draw_hierarchy_node(vx::ui::UiContext& ui_ctx, vx::ecs::Entity e) {
        if (!scene().world().alive(e)) return;
        std::string display_name = "未命名实体";
        if (const auto* nc = scene().world().try_get<vx::engine::NameComponent>(e); nc && !nc->name.empty()) {
            display_name = nc->name;
        }
        const std::string label = std::format("{}##{}", display_name, e.raw());

        bool has_children = false;
        const auto* h = scene().world().try_get<vx::engine::HierarchyComponent>(e);
        if (h && !h->children.empty()) has_children = true;

        const bool opened = ui_ctx.tree_node_ex(label, !has_children, e == selected_, true);
        if (ui_ctx.is_item_clicked(0)) {
            selected_ = e;
            set_inspected_entity(selected_);
        }
        if (ui_ctx.begin_popup_context_item(std::format("hier_item_{}", e.raw()))) {
            selected_ = e;
            set_inspected_entity(selected_);
            if (ui_ctx.menu_item("设为第三人称主角 (控制器+相机)")) {
                setup_entity_as_third_person_hero(e);
            }
            if (ui_ctx.menu_item("新建弹簧臂相机跟随此实体")) {
                spawn_spring_arm_camera(e);
            }
            ui_ctx.separator();
            if (ui_ctx.menu_item("保存为预制体 (.vxprefab.json)")) {
                save_selected_as_prefab(e);
            }
            if (ui_ctx.menu_item("解除父级", {}, false, h && h->parent.is_valid())) {
                reparent_with_undo(e, vx::ecs::Entity::invalid());
            }
            ui_ctx.separator();
            if (ui_ctx.menu_item("删除实体", "Del")) {
                delete_entity_with_undo(e);
            }
            ui_ctx.end_popup();
        }
        // 拖放源：拖动实体节点
        if (ui_ctx.begin_drag_drop_source()) {
            ui_ctx.set_drag_drop_payload_u64(kHierarchyPayload, e.raw());
            ui_ctx.label(display_name);
            ui_ctx.end_drag_drop_source();
        }
        // 拖放目标：接收子节点重挂或预制体/glTF/资产绑定
        if (ui_ctx.begin_drag_drop_target()) {
            if (auto dragged_raw = ui_ctx.accept_drag_drop_payload_u64(kHierarchyPayload)) {
                const vx::ecs::Entity dragged = vx::ecs::Entity::from_raw(*dragged_raw);
                if (dragged != e) {
                    reparent_with_undo(dragged, e);
                }
            }
            if (auto asset_path = ui_ctx.accept_drag_drop_payload_string(vx::engine::kAssetDragDropPayload)) {
                if (is_prefab_file(*asset_path)) {
                    instantiate_prefab_from_vfs(*asset_path, e);
                } else {
                    std::string ext;
                    const auto ev = file_extension_lower(*asset_path, ext);
                    if (ev == ".gltf" || ev == ".glb") {
                        spawn_gltf_from_vfs(*asset_path, e);
                    } else {
                        apply_asset_to_entity(*asset_path, e);
                    }
                }
            }
            ui_ctx.end_drag_drop_target();
        }

        if (opened && has_children) {
            const auto children = h->children;
            for (vx::ecs::Entity c : children) draw_hierarchy_node(ui_ctx, c);
            ui_ctx.tree_pop();
        }
    }

    void draw_hierarchy_panel(vx::ui::UiContext& ui_ctx) {
        if (!ui_ctx.begin_window(kWinHierarchy, {10.0f, 30.0f}, {260.0f, 480.0f}, &show_hierarchy_)) return;

        if (ui_ctx.button("+ 立方体")) {
            const auto before = scene().to_json();
            selected_ = spawn_primitive("立方体", "primitive:cube", vx::engine::TextureAssetHandle::invalid(),
                                        {0.0f, 1.2f, 0.0f}, {1.0f, 1.0f, 1.0f},
                                        {0.80f, 0.84f, 0.90f, 1.0f}, 0.1f, 0.5f, 0.0f,
                                        false, vx::physics::BodyType::Dynamic);
            push_scene_undo("新建立方体", before);
        }
        ui_ctx.same_line();
        if (ui_ctx.button("+ 球体")) {
            const auto before = scene().to_json();
            selected_ = spawn_primitive("球体", "primitive:sphere", vx::engine::TextureAssetHandle::invalid(),
                                        {0.0f, 1.5f, 0.0f}, {1.0f, 1.0f, 1.0f},
                                        {0.35f, 0.82f, 0.96f, 1.0f}, 0.8f, 0.25f, 0.0f,
                                        false, vx::physics::BodyType::Dynamic);
            push_scene_undo("新建球体", before);
        }
        ui_ctx.same_line();
        if (ui_ctx.button("+ 粒子")) {
            const auto before = scene().to_json();
            selected_ = scene().spawn("粒子发射器").with_position({0.0f, 0.6f, 0.0f}).entity();
            scene().world().emplace<vx::engine::ParticleEmitterComponent>(selected_, vx::engine::ParticleEmitterComponent{});
            push_scene_undo("新建粒子发射器", before);
        }
        ui_ctx.separator();

        if (ui_ctx.begin_child("hierarchy_tree_area", {0.0f, 0.0f}, false)) {
            std::vector<vx::ecs::Entity> roots;
            if (const auto* tf_pool = scene().world().find_pool<vx::engine::TransformComponent>()) {
                for (vx::u32 idx : tf_pool->dense_indices()) {
                    const vx::ecs::Entity e = scene().world().entity_from_index(idx);
                    if (!e.is_valid()) continue;
                    const auto* h = scene().world().try_get<vx::engine::HierarchyComponent>(e);
                    if (!h || !h->parent.is_valid() || !scene().world().alive(h->parent)) {
                        roots.push_back(e);
                    }
                }
            }
            for (vx::ecs::Entity root : roots) draw_hierarchy_node(ui_ctx, root);
            ui_ctx.end_child();
        }
        // 拖放至空白区解除父子关系或实例化根预制体
        if (ui_ctx.begin_drag_drop_target()) {
            if (auto dragged_raw = ui_ctx.accept_drag_drop_payload_u64(kHierarchyPayload)) {
                reparent_with_undo(vx::ecs::Entity::from_raw(*dragged_raw), vx::ecs::Entity::invalid());
            }
            if (auto asset_path = ui_ctx.accept_drag_drop_payload_string(vx::engine::kAssetDragDropPayload)) {
                if (is_prefab_file(*asset_path)) {
                    instantiate_prefab_from_vfs(*asset_path);
                } else {
                    std::string ext;
                    const auto ev = file_extension_lower(*asset_path, ext);
                    if (ev == ".gltf" || ev == ".glb") {
                        spawn_gltf_from_vfs(*asset_path);
                    }
                }
            }
            ui_ctx.end_drag_drop_target();
        }

        if (ui_ctx.begin_popup_context_window("hierarchy_ctx")) {
            if (ui_ctx.menu_item("保存选中为预制体", {}, false, is_selected_valid())) {
                save_selected_as_prefab(selected_);
            }
            if (ui_ctx.menu_item("解除父级", {}, false, is_selected_valid())) {
                reparent_with_undo(selected_, vx::ecs::Entity::invalid());
            }
            if (ui_ctx.menu_item("删除选中", "Del", false, is_selected_valid())) {
                delete_entity_with_undo(selected_);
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
            ui_ctx.label("离屏视口未就绪");
        }
        viewport_hovered_ = ui_ctx.is_window_hovered();

        // 视口拖放目标：接收资产浏览器拖入的 Prefab / glTF / 贴图 / Lua / WAV
        if (ui_ctx.begin_drag_drop_target()) {
            if (auto asset_path = ui_ctx.accept_drag_drop_payload_string(vx::engine::kAssetDragDropPayload)) {
                const vx::f32 aspect = vw / vh;
                const vx::math::Vec2 mp = ui_ctx.mouse_pos();
                const vx::math::Vec2 uv{
                    std::clamp((mp.x - origin.x) / vw, 0.0f, 1.0f),
                    std::clamp((mp.y - origin.y) / vh, 0.0f, 1.0f),
                };
                if (is_prefab_file(*asset_path)) {
                    const auto drop_pos = compute_viewport_drop_position(uv, aspect);
                    instantiate_prefab_from_vfs(*asset_path, vx::ecs::Entity::invalid(), drop_pos);
                } else {
                    std::string ext;
                    const auto ev = file_extension_lower(*asset_path, ext);
                    if (ev == ".gltf" || ev == ".glb") {
                        spawn_gltf_from_vfs(*asset_path, vx::ecs::Entity::invalid(), compute_viewport_drop_position(uv, aspect));
                    } else if (ev == ".hdr") {
                        if (auto st = renderer().load_environment_hdr(device(), vfs(), *asset_path); !st) {
                            vx::log::error("[Editor] 加载 HDR 环境图失败: {}", st.error().format());
                        }
                    } else if (ev == ".json") {
                        stop_play_mode();
                        load_scene(*asset_path);
                    } else {
                        const auto ray = editor_cam_.screen_point_to_ray(uv, aspect);
                        const auto hit = vx::engine::pick_entity_by_ray(scene(), ray);
                        const vx::ecs::Entity target = hit ? hit->entity : selected_;
                        apply_asset_to_entity(*asset_path, target);
                    }
                }
            }
            ui_ctx.end_drag_drop_target();
        }

        if (editor_state_ == EditorState::Edit) {
            const vx::f32 aspect = vw / vh;
            const auto view = editor_cam_.view_matrix();
            const auto proj_vk = editor_cam_.projection_matrix(aspect, true);

            const bool was_using = gizmo_.is_using();
            if (gizmo_.draw_and_interact(ui_ctx, scene(), selected_, editor_cam_.position, view, proj_vk, origin, {vw, vh})) {
                scene().update_transforms();
                gizmo_dirty_ = true;
            }
            if (!was_using && gizmo_.is_using() && is_selected_valid()) {
                gizmo_before_tf_ = scene().world().get<vx::engine::TransformComponent>(selected_).local;
                gizmo_entity_ = selected_;
                gizmo_dirty_ = false;
            }
            if (was_using && !gizmo_.is_using() && gizmo_dirty_ && gizmo_entity_.is_valid() && scene().world().alive(gizmo_entity_)) {
                const auto after_tf = scene().world().get<vx::engine::TransformComponent>(gizmo_entity_).local;
                const auto before_tf = gizmo_before_tf_;
                const auto target = gizmo_entity_;
                undo_stack_.push(vx::engine::UndoAction{
                    .label = "变换实体",
                    .undo = [this, target, before_tf]() {
                        if (auto* tf = scene().world().try_get<vx::engine::TransformComponent>(target)) {
                            tf->local = before_tf;
                            tf->dirty = true;
                            scene().update_transforms();
                        }
                    },
                    .redo = [this, target, after_tf]() {
                        if (auto* tf = scene().world().try_get<vx::engine::TransformComponent>(target)) {
                            tf->local = after_tf;
                            tf->dirty = true;
                            scene().update_transforms();
                        }
                    },
                });
                gizmo_dirty_ = false;
            }

            if (viewport_hovered_ && !gizmo_.is_using() && !gizmo_.is_hovered() && ui_ctx.is_mouse_clicked(0)) {
                const vx::math::Vec2 mp = ui_ctx.mouse_pos();
                const vx::math::Vec2 uv{(mp.x - origin.x) / vw, (mp.y - origin.y) / vh};
                if (uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f) {
                    const auto ray = editor_cam_.screen_point_to_ray(uv, aspect);
                    if (const auto hit = vx::engine::pick_entity_by_ray(scene(), ray)) selected_ = hit->entity;
                    else selected_ = vx::ecs::Entity::invalid();
                    set_inspected_entity(selected_);
                }
            }

            ui_ctx.draw_text_at(
                {origin.x + 10.0f, origin.y + 8.0f},
                "右键+WASD/QE 漫游 | 滚轮缩放 | 左键拾取 | W/E/R Gizmo | 支持拖入预制体/贴图/脚本/音频",
                {0.92f, 0.95f, 1.0f, 0.88f});
        } else {
            const bool paused = (editor_state_ == EditorState::Pause);
            const auto player_e = find_first_character_entity();
            const bool has_character = player_e.is_valid();

            if (has_character) {
                (void)vx::engine::render_wow_combat_hud(
                    ui_ctx, scene(), player_e, combat_state(), origin, {vw, vh});

                // PIE 左键单击射线选中战斗目标
                if (viewport_hovered_ && ui_ctx.is_mouse_clicked(0)) {
                    pie_lmb_down_pos_ = ui_ctx.mouse_pos();
                }
                if (viewport_hovered_ && !ui_ctx.is_mouse_down(0) &&
                    window() && window()->input().is_mouse_released(vx::platform::MouseButton::Left)) {
                    const vx::math::Vec2 diff = ui_ctx.mouse_pos() - pie_lmb_down_pos_;
                    if (vx::math::length(diff) < 5.0f && vw > 1.0f && vh > 1.0f) {
                        const vx::math::Vec2 uv{
                            (ui_ctx.mouse_pos().x - origin.x) / vw,
                            (ui_ctx.mouse_pos().y - origin.y) / vh,
                        };
                        if (uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f) {
                            const vx::f32 aspect = vw / vh;
                            if (const auto vp_mat = vx::engine::compute_primary_camera_view_proj(scene(), aspect)) {
                                if (auto inv_vp = vp_mat->inverse()) {
                                    const vx::f32 nx = uv.x * 2.0f - 1.0f;
                                    const vx::f32 ny = 1.0f - uv.y * 2.0f;
                                    auto unproj = [&](vx::f32 nz) -> vx::math::Vec3 {
                                        const vx::math::Vec4 p = (*inv_vp) * vx::math::Vec4{nx, ny, nz, 1.0f};
                                        return std::abs(p.w) > 1e-6f ? p.xyz() * (1.0f / p.w) : p.xyz();
                                    };
                                    const vx::math::Vec3 p0 = unproj(0.0f);
                                    const vx::math::Vec3 p1 = unproj(1.0f);
                                    const vx::math::Ray ray{p0, vx::math::normalize_safe(p1 - p0, vx::math::Vec3::forward())};
                                    (void)vx::engine::pick_combat_target_by_ray(scene(), player_e, ray);
                                }
                            }
                        }
                    }
                }
            }

            const char* hint = paused
                                   ? "● 已暂停 (PIE) — 点击停止自动回滚编辑态快照"
                                   : (has_character
                                          ? "● 运行中 (PIE) — Tab 切目标 | 1-4 技能 | Space 跳跃 | 右键转向 | 滚轮缩放"
                                          : "● 运行中 (PIE) — 点击停止自动回滚编辑态快照");
            ui_ctx.draw_text_at(
                {origin.x + 12.0f, origin.y + 6.0f},
                hint,
                paused ? vx::math::Color{1.0f, 0.82f, 0.28f, 0.96f}
                       : vx::math::Color{0.34f, 0.96f, 0.56f, 0.96f});
        }
        ui_ctx.end_window();
    }

    void draw_inspector_panel(vx::ui::UiContext& ui_ctx) {
        if (!ui_ctx.begin_window(kWinInspector, {960.0f, 30.0f}, {310.0f, 480.0f}, &show_inspector_)) return;
        vx::engine::ReflectInspector::draw_entity_inspector(ui_ctx, scene(), selected_, &assets(), &audio(), &vfs());
        ui_ctx.end_window();
    }

    void draw_environment_panel(vx::ui::UiContext& ui_ctx) {
        if (!ui_ctx.begin_window(kWinEnvironment, {640.0f, 60.0f}, {320.0f, 480.0f}, &show_environment_)) return;
        auto& cfg = renderer().mutable_config();
        auto& pp = renderer().post_process();

        if (ui_ctx.collapsing_header("HDR 与真实 IBL", true)) {
            ui_ctx.toggle_switch("启用 HDR 管线", pp.enable_hdr);
            ui_ctx.slider_float("曝光度", pp.exposure, 0.2f, 3.0f);
            ui_ctx.slider_float("IBL 环境强度", pp.env_intensity, 0.0f, 2.0f);
            const std::string_view hdr_src = renderer().active_hdr_path();
            ui_ctx.label(std::format("当前环境: {}", hdr_src.empty() ? "程序化天空 IBL" : hdr_src),
                         {0.62f, 0.78f, 0.92f, 1.0f});
            if (ui_ctx.begin_drag_drop_target()) {
                if (auto path = ui_ctx.accept_drag_drop_payload_string(vx::engine::kAssetDragDropPayload)) {
                    if (to_lower_copy(*path).ends_with(".hdr")) {
                        if (auto st = renderer().load_environment_hdr(device(), vfs(), *path); !st) {
                            vx::log::error("[Editor] 加载 HDR 环境图失败: {}", st.error().format());
                        }
                    }
                }
                ui_ctx.end_drag_drop_target();
            }
            if (ui_ctx.button("加载示例 HDR")) {
                constexpr std::string_view kDemoHdr = "/workspace/examples/editor/assets/studio_sunset.hdr";
                if (auto st = renderer().load_environment_hdr(device(), vfs(), kDemoHdr); !st) {
                    vx::log::error("[Editor] 加载示例 HDR 失败: {}", st.error().format());
                }
            }
            ui_ctx.same_line();
            if (ui_ctx.button("重烘焙程序化天空")) {
                pp.use_hdr_skybox = false;
                (void)renderer().rebuild_procedural_ibl(device());
            }
        }
        if (ui_ctx.collapsing_header("CSM 级联阴影", true)) {
            ui_ctx.toggle_switch("启用 3 级联阴影", cfg.enable_shadows);
            ui_ctx.slider_float("最大阴影距离", cfg.shadow_max_distance, 15.0f, 120.0f);
            ui_ctx.toggle_switch("级联调试着色 (绿/黄/红)", pp.visualize_csm_cascades);
        }
        if (ui_ctx.collapsing_header("SSAO 与 FXAA 抗锯齿", true)) {
            ui_ctx.toggle_switch("启用 SSAO 环境光遮蔽", pp.enable_ssao);
            ui_ctx.slider_float("SSAO 半径", pp.ssao_radius, 0.15f, 2.0f);
            ui_ctx.slider_float("SSAO 偏移", pp.ssao_bias, 0.005f, 0.12f);
            ui_ctx.slider_float("SSAO 强度", pp.ssao_intensity, 0.2f, 3.0f);
            ui_ctx.separator();
            ui_ctx.toggle_switch("启用 FXAA 3.11 抗锯齿", pp.enable_fxaa);
            ui_ctx.slider_float("亚像素平滑", pp.fxaa_subpix_quality, 0.0f, 1.0f);
        }
        if (ui_ctx.collapsing_header("Bloom 辉光", true)) {
            ui_ctx.toggle_switch("启用 Bloom", pp.enable_bloom);
            ui_ctx.slider_float("亮度阈值", pp.bloom_threshold, 0.2f, 3.0f);
            ui_ctx.slider_float("辉光强度", pp.bloom_intensity, 0.0f, 1.5f);
        }
        if (ui_ctx.collapsing_header("天空盒与太阳光", true)) {
            ui_ctx.toggle_switch("显示天空盒", pp.enable_skybox);
            ui_ctx.toggle_switch("使用 HDR 全景背景", pp.use_hdr_skybox);
            ui_ctx.drag_float3("太阳方向", cfg.light_direction, 0.02f, -1.0f, 1.0f);
            ui_ctx.slider_float("太阳强度", cfg.dir_light_intensity, 0.0f, 8.0f);
            ui_ctx.color_edit3("天顶颜色", pp.sky_zenith);
            ui_ctx.color_edit3("地平线颜色", pp.sky_horizon);
            ui_ctx.color_edit3("地面颜色", pp.sky_ground);
        }
        ui_ctx.end_window();
    }

    void draw_profiler_panel(vx::ui::UiContext& ui_ctx) {
        if (!ui_ctx.begin_window(kWinProfiler, {320.0f, 60.0f}, {360.0f, 280.0f}, &show_profiler_)) return;
        const auto cur_fps = static_cast<vx::f32>(timer().fps());
        ui_ctx.label(std::format("FPS: {:.1f}  |  DrawCall: {}  |  蒙皮: {}  |  粒子: {}",
                                 cur_fps,
                                 last_render_stats().visible_draw_calls,
                                 last_render_stats().skinned_draw_calls,
                                 last_render_stats().particle_count));
        ui_ctx.plot_lines("FPS", fps_history_, 0.0f, 144.0f, {0.0f, 52.0f}, std::format("{:.0f} FPS", cur_fps));
        ui_ctx.separator();

        const auto entries = vx::time::Profiler::global().snapshot();
        for (const auto& e : entries) {
            const double avg_ms = e.average().milliseconds();
            ui_ctx.progress_bar(
                static_cast<vx::f32>(avg_ms / 16.67),
                std::format("{}  {:.2f} ms ({}次)", e.name, avg_ms, e.call_count),
                18.0f);
        }
        if (ui_ctx.button("重置采样")) {
            vx::time::Profiler::global().reset();
        }
        ui_ctx.end_window();
    }

    void draw_console_panel(vx::ui::UiContext& ui_ctx) {
        if (!ui_ctx.begin_window(kWinConsole, {10.0f, 520.0f}, {1260.0f, 180.0f}, &show_console_)) return;
        if (ui_ctx.button("清空")) log_buffer_.clear();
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
            for (const auto& rec : log_buffer_.records()) {
                if (rec.level == vx::log::Level::Info && !console_show_info_) continue;
                if (rec.level == vx::log::Level::Warn && !console_show_warn_) continue;
                if ((rec.level == vx::log::Level::Error || rec.level == vx::log::Level::Fatal) && !console_show_error_) continue;
                if (rec.level == vx::log::Level::Trace || rec.level == vx::log::Level::Debug) continue;
                if (!console_filter_.empty() &&
                    rec.message.find(console_filter_) == std::string::npos &&
                    rec.category.find(console_filter_) == std::string::npos) continue;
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
        if (!ui_ctx.begin_window(kWinAssets, {10.0f, 520.0f}, {1260.0f, 180.0f}, &show_assets_)) return;

        // 顶部导航工具栏
        if (ui_ctx.button("刷新")) refresh_asset_entries();
        ui_ctx.same_line();
        if (ui_ctx.button("示例资产")) {
            asset_dir_ = vfs().stat(kEditorAssetsDir).is_directory
                             ? std::string{kEditorAssetsDir}
                             : std::string{kEditorRootDir};
            refresh_asset_entries();
        }
        ui_ctx.same_line();
        if (ui_ctx.button("根目录")) {
            asset_dir_ = "/workspace";
            refresh_asset_entries();
        }
        ui_ctx.same_line();
        if (is_selected_valid()) {
            if (ui_ctx.button("保存选中为预制体")) {
                save_selected_as_prefab(selected_);
            }
            ui_ctx.same_line();
        }
        if (preview_voice_.is_valid() && audio().is_playing(preview_voice_)) {
            if (ui_ctx.button("■ 停止试听")) {
                (void)audio().stop(preview_voice_);
                preview_voice_ = vx::audio::VoiceHandle::invalid();
            }
            ui_ctx.same_line();
        }

        // 面包屑路径导航
        ui_ctx.label("路径:", {0.62f, 0.72f, 0.84f, 1.0f});
        std::string accum;
        vx::usize pos = 1;
        while (pos <= asset_dir_.size()) {
            const auto next = asset_dir_.find('/', pos);
            const std::string seg = asset_dir_.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
            if (!seg.empty()) {
                accum += "/" + seg;
                ui_ctx.same_line(0.0f, 3.0f);
                const std::string target_dir = accum;
                ui_ctx.push_id(target_dir);
                if (ui_ctx.button(seg)) {
                    asset_dir_ = target_dir;
                    refresh_asset_entries();
                    ui_ctx.pop_id();
                    break;
                }
                ui_ctx.pop_id();
                if (next != std::string::npos) {
                    ui_ctx.same_line(0.0f, 2.0f);
                    ui_ctx.label(">", {0.50f, 0.58f, 0.68f, 1.0f});
                }
            }
            if (next == std::string::npos) break;
            pos = next + 1;
        }

        // 第二行：类型筛选与搜索
        auto filter_btn = [&](const char* label, AssetFilter f) {
            const bool active = (asset_filter_ == f);
            if (active) ui_ctx.push_button_colors({0.20f, 0.50f, 0.80f, 1.0f}, {0.26f, 0.60f, 0.90f, 1.0f}, {0.16f, 0.42f, 0.70f, 1.0f});
            if (ui_ctx.button(label)) asset_filter_ = f;
            if (active) ui_ctx.pop_button_colors();
            ui_ctx.same_line(0.0f, 4.0f);
        };
        filter_btn("全部", AssetFilter::All);
        filter_btn("预制体", AssetFilter::Prefab);
        filter_btn("场景", AssetFilter::Scene);
        filter_btn("模型", AssetFilter::Model);
        filter_btn("贴图", AssetFilter::Texture);
        filter_btn("脚本", AssetFilter::Script);
        filter_btn("音频", AssetFilter::Audio);
        ui_ctx.set_next_item_width(180.0f);
        ui_ctx.text_input("搜索", asset_search_);
        ui_ctx.same_line(0.0f, 12.0f);
        ui_ctx.label(std::format("音频后端: {}", vx::audio::to_string(audio().active_backend())),
                     {0.62f, 0.78f, 0.92f, 1.0f});
        ui_ctx.separator();

        // 资产卡片网格（支持拖拽至 3D 视口 / 层级树 / 检查器）
        if (ui_ctx.begin_child("assets_grid", {0.0f, 0.0f}, false)) {
            const vx::f32 avail_w = std::max(220.0f, ui_ctx.content_region_avail().x);
            constexpr vx::f32 kCardW = 190.0f;
            constexpr vx::f32 kGap = 8.0f;
            const int cols = std::max(1, static_cast<int>((avail_w + kGap) / (kCardW + kGap)));
            const std::string search_lower = to_lower_copy(asset_search_);

            int col = 0;
            for (const auto& name : asset_entries_) {
                if (!search_lower.empty() && to_lower_copy(name).find(search_lower) == std::string::npos) {
                    continue;
                }
                const std::string full = asset_dir_ == "/" ? ("/" + name) : (asset_dir_ + "/" + name);
                const auto st = vfs().stat(full);
                if (!matches_asset_filter(name, st.is_directory, asset_filter_)) {
                    continue;
                }

                if (col > 0) ui_ctx.same_line(0.0f, kGap);
                const auto [badge, badge_col] = asset_badge(name, st.is_directory);
                std::string short_label = name.size() > 16 ? (name.substr(0, 15) + "…") : name;
                ui_ctx.push_id(full);
                ui_ctx.push_button_colors(
                    {badge_col.r * 0.22f, badge_col.g * 0.22f, badge_col.b * 0.22f, 0.95f},
                    {badge_col.r * 0.34f, badge_col.g * 0.34f, badge_col.b * 0.34f, 0.98f},
                    {badge_col.r * 0.42f, badge_col.g * 0.42f, badge_col.b * 0.42f, 1.0f});
                (void)ui_ctx.button(std::format("[{}] {}", badge, short_label), {kCardW, 38.0f});
                ui_ctx.pop_button_colors();

                if (ui_ctx.is_item_hovered()) {
                    ui_ctx.set_tooltip(st.is_directory
                                           ? std::format("目录: {}\n双击打开", full)
                                           : std::format("文件: {}\n大小: {} 字节\n双击打开/试听/实例化，或拖入视口/检查器", full, st.size));
                }
                if (ui_ctx.begin_drag_drop_source()) {
                    ui_ctx.set_drag_drop_payload_string(vx::engine::kAssetDragDropPayload, full);
                    ui_ctx.label(std::format("[{}] {}", badge, name), badge_col);
                    ui_ctx.end_drag_drop_source();
                }
                if (ui_ctx.is_item_double_clicked(0)) {
                    if (st.is_directory) {
                        asset_dir_ = full;
                        refresh_asset_entries();
                        ui_ctx.pop_id();
                        break;
                    } else if (is_prefab_file(name)) {
                        instantiate_prefab_from_vfs(full);
                    } else {
                        std::string ext;
                        const auto ev = file_extension_lower(name, ext);
                        if (ev == ".json") {
                            stop_play_mode();
                            load_scene(full);
                        } else if (ev == ".gltf" || ev == ".glb") {
                            spawn_gltf_from_vfs(full);
                        } else if (ev == ".hdr") {
                            if (auto hdr_st = renderer().load_environment_hdr(device(), vfs(), full); !hdr_st) {
                                vx::log::error("[Editor] 加载 HDR 环境图失败: {}", hdr_st.error().format());
                            }
                        } else if (ev == ".wav") {
                            audition_audio_from_vfs(full);
                        } else if ((ev == ".lua" || ev == ".png" || ev == ".tga" || ev == ".bmp") && is_selected_valid()) {
                            apply_asset_to_entity(full, selected_);
                        }
                    }
                }
                ui_ctx.pop_id();
                col = (col + 1) % cols;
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
    vx::engine::UndoStack undo_stack_{128};
    vx::engine::PlaySessionSnapshot play_snapshot_{};
    std::unordered_map<std::string, std::shared_ptr<vx::engine::SkeletonAsset>> skinned_asset_cache_{};

    vx::ecs::Entity selected_{vx::ecs::Entity::invalid()};
    vx::ecs::Entity gizmo_entity_{vx::ecs::Entity::invalid()};
    vx::math::Transform gizmo_before_tf_{vx::math::Transform::identity()};
    bool gizmo_dirty_{false};
    vx::audio::VoiceHandle preview_voice_{vx::audio::VoiceHandle::invalid()};

    vx::math::Vec2u desired_vp_size_{960, 540};
    bool viewport_hovered_{false};
    bool rmb_navigating_{false};
    bool mmb_panning_{false};
    bool pie_mouse_dragging_{false};
    vx::math::Vec2 pie_lmb_down_pos_{0.0f, 0.0f};

    std::array<vx::f32, 60> fps_history_{};
    vx::usize fps_cursor_{0};

    bool show_hierarchy_{true};
    bool show_viewport_{true};
    bool show_inspector_{true};
    bool show_environment_{false};
    bool show_profiler_{false};
    bool show_console_{true};
    bool show_assets_{true};
    bool show_grid_{true};
    bool show_imgui_demo_{false};

    bool console_show_info_{true};
    bool console_show_warn_{true};
    bool console_show_error_{true};
    std::string console_filter_{};

    std::string asset_dir_{"/workspace/examples/editor"};
    AssetFilter asset_filter_{AssetFilter::All};
    std::string asset_search_{};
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
    if (argc > 0 && argv[0]) {
        std::error_code ec;
        const auto abs_exe = std::filesystem::weakly_canonical(std::filesystem::path{argv[0]}, ec);
        opts.exe_dir = (!ec && abs_exe.has_parent_path())
                           ? abs_exe.parent_path()
                           : std::filesystem::path{argv[0]}.parent_path();
    }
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
        vx::engine::apply_default_shader_paths(cfg.renderer, "/shaders");
    }
#endif

    vx::log::default_logger().set_level(vx::log::Level::Info);
    VitaminXEditorApp app{opts};
    return app.run(cfg);
}
