module vx.editor.app;

import std;
import vx.core;
import vx.math;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.platform;
import vx.ui;
import vx.engine;

namespace vx::editor_app {

void VitaminXEditorApp::draw_main_menu_bar(vx::ui::UiContext& ui_ctx) {
    if (!ui_ctx.begin_main_menu_bar()) return;
    ui_ctx.label("VitaminX", {1.0f, 0.56f, 0.20f, 1.0f});
    ui_ctx.same_line(0, 12);

    if (ui_ctx.begin_menu("文件")) {
        if (ui_ctx.menu_item("新建场景…", "Ctrl+N")) pending_scene_ = SceneTemplate::Basic;
        if (ui_ctx.menu_item("保存场景", "Ctrl+S")) save_scene(scene_path());
        if (ui_ctx.menu_item("加载已保存的场景")) {
            stop_play_mode();
            load_scene(scene_path());
        }
        ui_ctx.separator();
        if (ui_ctx.menu_item("保存选中为预制体 (.vxprefab.json)", {}, false, is_selected_valid())) {
            save_selected_as_prefab(selected_);
        }
        if (ui_ctx.menu_item("导出 LuaLS 智能补全 (vx_api.lua)")) {
            const std::string api_path = std::string{kEditorRootDir} + "/vx_api.lua";
            if (auto st = vx::engine::export_luals_definitions(scripts(), vfs(), api_path); st) {
                vx::log::info("[Editor] 已导出 LuaLS 智能补全定义: {} (共 {} 个 API)",
                              api_path, scripts().documented_functions().size());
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
            const std::string wav_path = std::string{kEditorAssetsDir} + "/chime.wav";
            scene().world().emplace<vx::engine::AudioSourceComponent>(selected_, vx::engine::AudioSourceComponent{
                .clip_asset = vfs().exists(wav_path) ? wav_path : std::string{"procedural:chime"},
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
        if (ui_ctx.menu_item("新建水体体积 (WaterVolume)")) {
            const auto before = scene().to_json();
            selected_ = scene().spawn("水体体积 (Water)").with_position({0.0f, 0.0f, 0.0f}).with_scale({160.0f, 1.0f, 160.0f}).entity();
            auto wdata = vx::engine::make_water_grid(1.0f, 1.0f, 32, 32, {0.85f, 0.45f, 0.90f, 1.0f});
            wdata.bounds.min.y = -1.5f;
            wdata.bounds.max.y = 1.5f;
            if (auto wm = assets().get_or_create_mesh("primitive:water_grid", wdata)) {
                scene().world().emplace<vx::engine::MeshRendererComponent>(selected_, vx::engine::MeshRendererComponent{
                    .mesh = *wm,
                    .mesh_asset = "primitive:water_grid",
                    .tint = vx::math::Color::white(),
                    .visible = true,
                    .material = {{0.08f, 0.58f, 0.68f, 0.72f}, 0.08f, 0.08f, 1.0f, 0.0f},
                });
                scene().world().emplace<vx::engine::BoundsComponent>(selected_, vx::engine::BoundsComponent{wdata.bounds});
            }
            scene().world().emplace<vx::engine::WaterVolumeComponent>(selected_, vx::engine::WaterVolumeComponent{});
            push_scene_undo("新建水体体积", before);
        }
        if (ui_ctx.menu_item("新建环境区域 (ZoneVolume)")) {
            const auto before = scene().to_json();
            selected_ = scene().spawn("环境区域 (Zone)").with_position({0.0f, 2.0f, 0.0f}).entity();
            scene().world().emplace<vx::engine::ZoneVolumeComponent>(selected_, vx::engine::ZoneVolumeComponent{});
            push_scene_undo("新建环境区域", before);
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
        if (ui_ctx.menu_item("恢复默认工作区")) {
            reset_layout_ = true;
            workspace_ = 0;
            show_viewport_ = show_hierarchy_ = show_inspector_ = show_console_ = show_assets_ = true;
            show_environment_ = show_profiler_ = false;
        }
        if (ui_ctx.menu_item("参考网格", {}, show_grid_)) show_grid_ = !show_grid_;
        if (ui_ctx.menu_item("ImGui Demo 窗口", {}, show_imgui_demo_)) show_imgui_demo_ = !show_imgui_demo_;
        ui_ctx.end_menu();
    }

    ui_ctx.same_line(0, 18);
    const auto workspace = [&](const char* label, int index) {
        if (ui_ctx.tool_button(label, workspace_ == index)) {
            workspace_ = index;
            show_viewport_ = show_hierarchy_ = true;
            show_environment_ = index == 1;
            show_inspector_ = index != 1;
            show_profiler_ = index == 2;
            show_assets_ = index != 2;
            show_console_ = index == 0;
            if (index == 4) {
                on_enter_anim_workspace();
            }
        }
        ui_ctx.same_line(0, 3);
    };
    if (ui_ctx.content_region_avail().x > 380.0f) {
        workspace("布局", 0);
        workspace("环境", 1);
        workspace("性能", 2);
        workspace("战斗 UI", 3);
        workspace("动画", 4);
    }
    const float offset = std::max(4.0f, ui_ctx.content_region_avail().x - 297.0f);
    ui_ctx.same_line(0, offset);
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

    if (ui_ctx.content_region_avail().x > 152.0f) {
        ui_ctx.same_line(0, 14);
        ui_ctx.label(std::format("{}   {:.0f} fps", is_playing ? "运行中" : (is_paused ? "暂停" : "编辑模式"),
                                 timer().fps()), {0.73f,0.75f,0.78f,1.0f});
    }
    ui_ctx.end_main_menu_bar();
}

void VitaminXEditorApp::draw_new_scene_dialog(vx::ui::UiContext& ui_ctx) {
    if (!ui_ctx.begin_modal("新建场景", 420.0f)) return;

    struct TemplateInfo {
        SceneTemplate type;
        std::string_view name;
        std::string_view description;
    };
    static constexpr std::array common{
        TemplateInfo{SceneTemplate::Basic, "基础 3D 场景", "包含主相机、点光源和带碰撞的地面。"},
        TemplateInfo{SceneTemplate::Empty, "空白场景", "从零开始，不添加相机、光源或其他实体。"},
    };
    static constexpr std::array examples{
        TemplateInfo{SceneTemplate::Showcase, "引擎功能展示", "查看材质、动画、粒子、空间音效和寻路示例。"},
        TemplateInfo{SceneTemplate::ThirdPerson, "第三人称训练场", "包含可操控角色、敌人和跟随相机。"},
        TemplateInfo{SceneTemplate::SeamlessWorld, "无缝大世界", "体验流式地形、环境区域和水下探索。"},
    };

    auto& selection = *pending_scene_;
    using TemplateList = std::span<const TemplateInfo>;
    const bool showing_examples = std::ranges::contains(examples, selection, &TemplateInfo::type);
    TemplateList choices = showing_examples ? TemplateList{examples} : TemplateList{common};
    if (ui_ctx.tool_button("通用模板", !showing_examples) && showing_examples) {
        choices = common;
        selection = choices.front().type;
    }
    ui_ctx.same_line();
    if (ui_ctx.tool_button("示例场景", showing_examples) && !showing_examples) {
        choices = examples;
        selection = choices.front().type;
    }
    if (ui_ctx.begin_child("scene_templates", {0.0f, 100.0f}, true)) {
        for (const auto& item : choices) {
            if (ui_ctx.selectable(item.name, item.type == selection)) selection = item.type;
        }
        ui_ctx.end_child();
    }
    const auto current = std::ranges::find(choices, selection, &TemplateInfo::type);
    if (current != choices.end()) ui_ctx.label_wrapped(current->description);
    ui_ctx.separator();
    if (scene().world().entity_count() != 0 || undo_stack_.can_undo() || undo_stack_.can_redo()) {
        ui_ctx.label_wrapped("创建后将替换当前场景，未保存的修改会丢失。", {1.0f, 0.75f, 0.36f, 1.0f});
    }
    ui_ctx.push_button_colors({0.20f, 0.40f, 0.64f, 1.0f}, {0.25f, 0.49f, 0.76f, 1.0f}, {0.15f, 0.33f, 0.54f, 1.0f});
    const bool create = ui_ctx.button("创建", {96.0f, 0.0f});
    ui_ctx.pop_button_colors();
    ui_ctx.same_line();
    const bool cancel = ui_ctx.button("取消", {96.0f, 0.0f}) ||
                        (window() && window()->input().is_key_pressed(vx::platform::KeyCode::Escape));
    if (create || cancel) ui_ctx.close_current_popup();
    ui_ctx.end_popup();

    if (create && !cancel) create_scene(selection);
    if (create || cancel) pending_scene_.reset();
}

void VitaminXEditorApp::draw_viewport_tools(vx::ui::UiContext& ui_ctx) {
    auto gizmo_btn = [&](const char* label, vx::engine::GizmoMode mode) {
        const bool active = (gizmo_.mode() == mode);
        if (ui_ctx.tool_button(label, active)) gizmo_.set_mode(mode);
        ui_ctx.same_line(0.0f, 4.0f);
    };
    ui_ctx.label("  物体模式", {0.86f,0.86f,0.86f,1});
    ui_ctx.same_line(0, 14);
    gizmo_btn("移动  W", vx::engine::GizmoMode::Translate);
    gizmo_btn("旋转  E", vx::engine::GizmoMode::Rotate);
    gizmo_btn("缩放  R", vx::engine::GizmoMode::Scale);
    auto& pp = renderer().post_process();
    const auto remaining = ui_ctx.content_region_avail().x;
    if (remaining > 168.0f) {
        ui_ctx.same_line(0, remaining - 155.0f);
        if (ui_ctx.tool_button("网格", show_grid_)) show_grid_ = !show_grid_;
        ui_ctx.same_line();
        if (ui_ctx.tool_button("天空", pp.enable_skybox)) pp.enable_skybox = !pp.enable_skybox;
        ui_ctx.same_line();
        if (ui_ctx.tool_button("HDR", pp.enable_hdr)) pp.enable_hdr = !pp.enable_hdr;
    } else {
        ui_ctx.label("");
    }
}

void VitaminXEditorApp::draw_hierarchy_node(vx::ui::UiContext& ui_ctx, vx::ecs::Entity e) {
    if (!scene().world().alive(e)) return;
    std::string display_name = "未命名实体";
    if (const auto* nc = scene().world().try_get<vx::engine::NameComponent>(e); nc && !nc->name.empty()) {
        display_name = nc->name;
    }
    const auto& world = scene().world();
    const auto row = ui_ctx.cursor_screen_pos();
    const std::string label = std::format("     {}###entity_{}", display_name, e.raw());

    bool has_children = false;
    const auto* h = scene().world().try_get<vx::engine::HierarchyComponent>(e);
    if (hierarchy_search_.empty() && h && !h->children.empty()) has_children = true;

    const bool opened = ui_ctx.tree_node_ex(label, !has_children, e == selected_, hierarchy_default_open_);
    // 标记与整行共享选择和拖放目标。
    const float x = row.x + 23.0f;
    const float y = row.y + std::round(config().ui_font_size * 0.5f);
    constexpr vx::math::Color orange{1.0f, 0.60f, 0.22f, 1};
    constexpr vx::math::Color blue{0.46f, 0.78f, 1.0f, 1};
    if (world.has<vx::engine::CameraComponent>(e)) {
        ui_ctx.draw_rect({x-6,y-3}, {x+1,y+3}, blue);
        ui_ctx.draw_triangle_filled({x+1,y}, {x+6,y-4}, {x+6,y+4}, blue);
    } else if (world.has<vx::engine::PointLightComponent>(e)) {
        ui_ctx.draw_circle({x,y}, 5, orange, 1.0f);
        ui_ctx.draw_circle_filled({x,y}, 2, orange);
    } else if (world.has<vx::engine::AnimatorComponent>(e)) {
        ui_ctx.draw_line({x-3,y+3}, {x+3,y-3}, blue);
        ui_ctx.draw_circle_filled({x-3,y+3}, 2.5f, blue);
        ui_ctx.draw_circle_filled({x+3,y-3}, 2.5f, blue);
    } else if (world.has<vx::engine::MeshRendererComponent>(e)) {
        ui_ctx.draw_line({x-5,y-4}, {x+5,y-4}, orange, 1.5f);
        ui_ctx.draw_line({x-5,y-4}, {x,y+5}, orange, 1.5f);
        ui_ctx.draw_line({x+5,y-4}, {x,y+5}, orange, 1.5f);
    } else {
        ui_ctx.draw_rect({x-4,y-4}, {x+4,y+4}, blue, 1.5f);
    }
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
                if (ev == ".gltf" || ev == ".glb" || ev == ".fbx") {
                    spawn_model_from_vfs(*asset_path, e);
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

void VitaminXEditorApp::draw_hierarchy_panel(vx::ui::UiContext& ui_ctx) {
    if (workspace_ == 4) {
        draw_anim_library_panel(ui_ctx);
        return;
    }
    if (!ui_ctx.begin_window(kWinHierarchy, {10.0f, 30.0f}, {260.0f, 480.0f}, &show_hierarchy_)) return;

    const float panel_width = ui_ctx.content_region_avail().x;
    ui_ctx.set_next_item_width(std::max(70.0f, panel_width - 113.0f));
    ui_ctx.text_input("搜索", hierarchy_search_);
    ui_ctx.same_line();
    ui_ctx.set_next_item_width(70.0f);
    if (ui_ctx.begin_combo("##quick_add", "+ 新建")) {
        if (ui_ctx.selectable("立方体")) {
            const auto before = scene().to_json();
            selected_ = spawn_primitive("立方体", "primitive:cube", vx::engine::TextureAssetHandle::invalid(),
                                        {0.0f, 1.2f, 0.0f}, {1.0f, 1.0f, 1.0f},
                                        {0.80f, 0.84f, 0.90f, 1.0f}, 0.1f, 0.5f, 0.0f,
                                        false, vx::physics::BodyType::Dynamic);
            push_scene_undo("新建立方体", before);
        }
        if (ui_ctx.selectable("球体")) {
            const auto before = scene().to_json();
            selected_ = spawn_primitive("球体", "primitive:sphere", vx::engine::TextureAssetHandle::invalid(),
                                        {0.0f, 1.5f, 0.0f}, {1.0f, 1.0f, 1.0f},
                                        {0.35f, 0.82f, 0.96f, 1.0f}, 0.8f, 0.25f, 0.0f,
                                        false, vx::physics::BodyType::Dynamic);
            push_scene_undo("新建球体", before);
        }
        if (ui_ctx.selectable("粒子")) {
            const auto before = scene().to_json();
            selected_ = scene().spawn("粒子发射器").with_position({0.0f, 0.6f, 0.0f}).entity();
            scene().world().emplace<vx::engine::ParticleEmitterComponent>(selected_, vx::engine::ParticleEmitterComponent{});
            push_scene_undo("新建粒子发射器", before);
        }
        ui_ctx.end_combo();
    }
    if (hierarchy_search_.empty()) {
        const bool collapse = ui_ctx.button("全部收起");
        ui_ctx.same_line();
        const bool expand = ui_ctx.button("全部展开");
        if (collapse || expand) {
            hierarchy_default_open_ = expand;
            hierarchy_reset_pending_ = true;
        }
    } else if (ui_ctx.button("清空搜索")) {
        hierarchy_search_.clear();
    }
    ui_ctx.separator();

    if (ui_ctx.begin_child("hierarchy_tree_area", {0.0f, 0.0f}, false)) {
        // 一并重置不可见的后代，后续流式加载的地块也沿用新的展开状态。
        if (hierarchy_reset_pending_) {
            ui_ctx.reset_tree_view();
            hierarchy_reset_pending_ = false;
        }
        std::vector<vx::ecs::Entity> roots;
        std::vector<vx::ecs::Entity> terrain_tiles;
        const auto filter = to_lower_copy(hierarchy_search_);
        if (const auto* tf_pool = scene().world().find_pool<vx::engine::TransformComponent>()) {
            for (vx::u32 idx : tf_pool->dense_indices()) {
                const vx::ecs::Entity e = scene().world().entity_from_index(idx);
                if (!e.is_valid()) continue;
                const auto* h = scene().world().try_get<vx::engine::HierarchyComponent>(e);
                if (!filter.empty()) {
                    const auto* name = scene().world().try_get<vx::engine::NameComponent>(e);
                    if (name && to_lower_copy(name->name).find(filter) != std::string::npos) roots.push_back(e);
                } else if (!h || !h->parent.is_valid() || !scene().world().alive(h->parent)) {
                    // 地形分组仅用于显示，不修改场景层级或流式卸载关系。
                    const auto* mesh = scene().world().try_get<vx::engine::MeshRendererComponent>(e);
                    if (mesh && mesh->mesh_asset.starts_with("terrain_tile_")) {
                        terrain_tiles.push_back(e);
                    } else {
                        roots.push_back(e);
                    }
                }
            }
        }
        for (vx::ecs::Entity root : roots) draw_hierarchy_node(ui_ctx, root);
        if (!terrain_tiles.empty() && ui_ctx.tree_node_ex(
                std::format("地图地形（{} 块）###terrain_tiles", terrain_tiles.size()),
                false, false, hierarchy_default_open_)) {
            for (vx::ecs::Entity tile : terrain_tiles) draw_hierarchy_node(ui_ctx, tile);
            ui_ctx.tree_pop();
        }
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
                if (ev == ".gltf" || ev == ".glb" || ev == ".fbx") {
                    spawn_model_from_vfs(*asset_path);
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

void VitaminXEditorApp::draw_viewport_panel(vx::ui::UiContext& ui_ctx) {
    if (!ui_ctx.begin_window_no_padding(kWinViewport, &show_viewport_)) {
        viewport_hovered_ = false;
        return;
    }
    if (editor_state_ == EditorState::Edit) {
        if (workspace_ == 4) {
            draw_anim_viewport_bar(ui_ctx);
        } else if (workspace_ != 3) {
            draw_viewport_tools(ui_ctx);
        } else {
            ui_ctx.label("  界面设计    拖动控件定位  /  点击技能格编辑  /  Ctrl+S 保存");
            ui_ctx.same_line(0,18);
            if (!catalog_.empty()) {
                ui_ctx.set_next_item_width(192.0f);
                const auto current = std::ranges::find_if(catalog_, [&](const auto& item){return item.path()==active_character_;});
                const auto label = current==catalog_.end() ? std::string{"默认角色"} : current->source.substr(current->source.rfind('/')+1);
                if (ui_ctx.begin_combo("角色",label)) {
                    if (ui_ctx.selectable("默认角色",active_character_.empty())) active_character_.clear();
                    for (const auto& role : catalog_) if (vfs().exists(role.path())) {
                        if (ui_ctx.selectable(role.source,role.path()==active_character_)) active_character_ = role.path();
                    }
                    ui_ctx.end_combo();
                }
                ui_ctx.same_line();
            }
            if (ui_ctx.button("新建战斗训练场")) create_scene(SceneTemplate::ThirdPerson);
        }
    }
    const vx::math::Vec2 avail = ui_ctx.content_region_avail();
    const vx::math::Vec2 origin = ui_ctx.cursor_screen_pos();
    const vx::f32 vw = std::max(64.0f, avail.x);
    const vx::f32 vh = std::max(64.0f, avail.y);
    // 图像和鼠标仍以逻辑坐标定位，离屏缓冲按显示器的物理像素渲染。
    vx::f32 density = 1.0f;
    if (native_viewport_ && window()) {
        const auto logical = window()->size();
        const auto fb = window()->framebuffer_size();
        if (logical.x && fb.x)
            density = std::clamp(static_cast<vx::f32>(fb.x) / static_cast<vx::f32>(logical.x), 1.0f, 3.0f);
    }
    desired_vp_size_ = {static_cast<vx::u32>(std::round(vw * density)),
                        static_cast<vx::u32>(std::round(vh * density))};

    if (renderer().has_viewport_target()) {
        ui_ctx.image(renderer().viewport_texture_id(), {vw, vh});
    } else {
        ui_ctx.label("离屏视口未就绪");
    }
    viewport_hovered_ = renderer().has_viewport_target() && ui_ctx.is_item_hovered();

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
                if (ev == ".gltf" || ev == ".glb" || ev == ".fbx") {
                    spawn_model_from_vfs(*asset_path, vx::ecs::Entity::invalid(), compute_viewport_drop_position(uv, aspect));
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

    if (editor_state_ == EditorState::Edit && workspace_ == 4) {
        draw_anim_viewport_hud(ui_ctx, origin, {vw, vh});
    } else if (editor_state_ == EditorState::Edit && workspace_ == 3) {
        const auto hero = find_first_character_entity();
        auto* unit = hero.is_valid() ? scene().world().try_get<vx::engine::CombatantComponent>(hero) : nullptr;
        if (unit) {
            const auto hud = vx::engine::render_wow_combat_hud(ui_ctx, scene(), hero, combat_state(), origin, {vw, vh},
                {.show_nameplates = false, .in_viewport = true, .selected_widget = widget_selection_});
            auto& widgets = unit->battle.widgets;
            if (ui_ctx.is_mouse_clicked(0) && viewport_hovered_) {
                widget_selection_ = hud.hovered_widget;
                drag_widget_ = widget_selection_ >= 0;
                drag_bar_ = !drag_widget_ && hud.clicked_slot >= 0;
                if (hud.clicked_slot >= 0) skill_selection_ = hud.clicked_slot;
            }
            if (!ui_ctx.is_mouse_down(0)) drag_widget_ = drag_bar_ = false;
            if (drag_widget_ && widget_selection_ >= 0 && static_cast<vx::usize>(widget_selection_) < widgets.size()) {
                auto& w = widgets[static_cast<vx::usize>(widget_selection_)];
                const auto d = ui_ctx.mouse_delta();
                w.x = std::clamp(w.x + d.x / std::max(1.0f, vw - w.width), 0.0f, 1.0f);
                w.y = std::clamp(w.y + d.y / std::max(1.0f, vh - w.height), 0.0f, 1.0f);
            }
            if (drag_bar_) {
                const auto delta = ui_ctx.mouse_delta();
                auto& cfg = unit->battle;
                cfg.bar_x = std::clamp(cfg.bar_x + delta.x / std::max(1.0f, vw-hud.bar_width), 0.0f, 1.0f);
                cfg.bottom_margin = std::clamp(cfg.bottom_margin - delta.y, 0.0f, std::min(400.0f, vh-42));
            }
        }
    } else if (editor_state_ == EditorState::Edit) {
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

        const auto* name = is_selected_valid() ? scene().world().try_get<vx::engine::NameComponent>(selected_) : nullptr;
        constexpr std::string_view view_label = "用户透视";
        const auto label_size = ui_ctx.calc_text_size(view_label);
        const float badge_width = name ? std::max(label_size.x, ui_ctx.calc_text_size(name->name).x) : label_size.x;
        const float line_step = label_size.y + 7.0f;
        const float badge_height = label_size.y + 10.0f + (name ? line_step : 0.0f);
        ui_ctx.draw_rect_filled({origin.x+5, origin.y+5}, {origin.x+17+badge_width, origin.y+5+badge_height},
                                {0.07f,0.08f,0.10f,0.70f}, 3.0f);
        ui_ctx.draw_text_at({origin.x+11, origin.y+10}, view_label, {0.95f,0.95f,0.95f,1});
        if (name) ui_ctx.draw_text_at({origin.x+11, origin.y+10+line_step}, name->name, {1.0f,0.66f,0.27f,1});
    } else {
        const bool paused = (editor_state_ == EditorState::Pause);
        const auto player_e = find_first_character_entity();
        const bool has_character = player_e.is_valid();

        if (has_character) {
            vx::engine::SeamlessWorldHudInfo world_hud{};
            if (seamless_world().is_enabled()) {
                const auto& zs = seamless_world().zone_state();
                const auto& st = seamless_world().stats();
                world_hud.enabled = true;
                world_hud.zone_name = zs.active_zone_name;
                world_hud.banner_zone_name = zs.banner_zone_name;
                world_hud.banner_alpha = std::clamp(zs.banner_timer / 1.2f, 0.0f, 1.0f);
                world_hud.loaded_tiles = st.loaded_tiles;
                world_hud.pending_tiles = st.pending_tiles;
                world_hud.screen_tint = zs.current_screen_tint;
                if (const auto* tf = scene().world().try_get<vx::engine::TransformComponent>(player_e)) {
                    world_hud.player_pos = tf->local.position;
                }
                if (const auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(player_e)) {
                    world_hud.movement_mode = cc->movement_mode;
                    world_hud.head_underwater = cc->head_underwater;
                    world_hud.breath_ratio = cc->max_breath_sec > 1e-4f
                                                 ? (cc->breath_remaining_sec / cc->max_breath_sec)
                                                 : 1.0f;
                }
            }
            const auto hud = vx::engine::render_wow_combat_hud(
                ui_ctx, scene(), player_e, combat_state(), origin, {vw, vh}, {.in_viewport = true},
                world_hud.enabled ? &world_hud : nullptr);

            // PIE 左键单击射线选中战斗目标
            if (viewport_hovered_ && ui_ctx.is_mouse_clicked(0)) {
                hud_capture_ = hud.hovered_widget >= 0 || hud.clicked_slot >= 0;
                if (hud.clicked_slot >= 0 && !paused) {
                    (void)vx::engine::try_cast_skill(scene(), player_e, static_cast<vx::usize>(hud.clicked_slot),
                                                     &combat_state(), &audio());
                }
                pie_lmb_down_pos_ = ui_ctx.mouse_pos();
            }
            if (!hud_capture_ && hud.hovered_widget < 0 && hud.hovered_slot < 0 && viewport_hovered_ && !ui_ctx.is_mouse_down(0) &&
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
                                      ? "● 运行中 (PIE) — Tab 切目标 | 1-9 技能 | Space 跳跃 | 右键转向 | 滚轮缩放"
                                      : "● 运行中 (PIE) — 点击停止自动回滚编辑态快照");
        ui_ctx.draw_rect_filled({origin.x+6,origin.y+2},
            {origin.x+18+ui_ctx.calc_text_size(hint).x,origin.y+23}, {0.04f,0.06f,0.08f,0.78f},3);
        ui_ctx.draw_text_at(
            {origin.x + 12.0f, origin.y + 6.0f},
            hint,
            paused ? vx::math::Color{1.0f, 0.82f, 0.28f, 0.96f}
                   : vx::math::Color{0.34f, 0.96f, 0.56f, 0.96f});
    }
    ui_ctx.end_window();
}

void VitaminXEditorApp::draw_motion_panel(vx::ui::UiContext& ui, vx::engine::AnimatorComponent& anim) {
    if (!anim.asset || !ui.collapsing_header("外部动画管理", true)) return;
    ui.label("从资产浏览器拖入 GLB、glTF 或 FBX");
    ui.text_input("动作路径", motion_path_);
    if (ui.begin_drag_drop_target()) {
        if (auto path = ui.accept_drag_drop_payload_string(vx::engine::kAssetDragDropPayload)) {
            motion_path_ = *path;
            motion_status_.clear();
        }
        ui.end_drag_drop_target();
    }
    ui.checkbox("原地播放（移除水平净位移）", motion_in_place_);
    if (ui.button("导入并预览")) {
        auto before = scene().to_json();
        auto result = vx::engine::attach_motion_library(vfs(), anim, {motion_path_, motion_in_place_});
        if (!result) {
            motion_status_ = result.error().format();
            vx::log::error("动作导入失败 {}", motion_status_);
        } else {
            anim.clip_index = *result;
            anim.time_sec = 0;
            anim.blending = false;
            anim.playing = true;
            anim.looping = true;
            vx::engine::advance_animator(anim, 0.0f);
            motion_status_ = "导入成功，可在下方调整播放进度";
            push_scene_undo("导入外部动画", std::move(before));
        }
    }
    if (!motion_status_.empty()) ui.label(motion_status_);
    for (const auto& ref : anim.motion_libraries) {
        if (ui.button(std::format("{}  {}", ref.in_place ? "原地" : "位移", ref.path))) {
            motion_path_ = ref.path;
            motion_in_place_ = ref.in_place;
            motion_status_.clear();
        }
    }
    if (anim.clip_index >= anim.asset->clips.size()) return;
    const auto& name = anim.asset->clips[anim.clip_index].name;
    ui.label(std::format("当前预览：{}", name));
    auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(selected_);
    if (!cc) {
        ui.label("添加角色控制器后可绑定步行");
        return;
    }
    if (ui.button("将当前动作绑定为步行")) {
        auto before = scene().to_json();
        cc->walk_clip_name = std::string{vx::engine::clip_stable_id(anim.asset->clips[anim.clip_index])};
        cc->drive_animator = true;
        vx::engine::apply_character_locomotion(anim, *cc);
        motion_status_ = "步行已绑定，已返回待机";
        push_scene_undo("绑定步行动作", std::move(before));
    }
    if (!cc->walk_clip_name.empty()) {
        const auto bound = vx::engine::find_clip_index(*anim.asset, cc->walk_clip_name);
        ui.label(std::format("步行：{}", bound ? anim.asset->clips[*bound].name : cc->walk_clip_name));
    }
}

void VitaminXEditorApp::draw_inspector_panel(vx::ui::UiContext& ui_ctx) {
    if (workspace_ == 4) {
        draw_anim_inspector_panel(ui_ctx);
        return;
    }
    if (!ui_ctx.begin_window(workspace_ == 3 ? "战斗属性###Inspector" : kWinInspector, {960.0f, 30.0f}, {310.0f, 480.0f}, &show_inspector_)) return;
    if (editor_state_ == EditorState::Edit && is_selected_valid()) {
        if (auto* anim = scene().world().try_get<vx::engine::AnimatorComponent>(selected_))
            draw_motion_panel(ui_ctx, *anim);
    }
    if (workspace_ == 3) draw_battle_inspector(ui_ctx);
    else vx::engine::ReflectInspector::draw_entity_inspector(ui_ctx, scene(), selected_, &assets(), &audio(), &vfs());
    ui_ctx.end_window();
}

void VitaminXEditorApp::draw_environment_panel(vx::ui::UiContext& ui_ctx) {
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
            const std::string demo_hdr = std::string{kEditorAssetsDir} + "/studio_sunset.hdr";
            if (auto st = renderer().load_environment_hdr(device(), vfs(), demo_hdr); !st) {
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
    if (ui_ctx.collapsing_header("环境遮蔽、抗锯齿与大世界画质", true)) {
        ui_ctx.toggle_switch("启用 SSAO 环境光遮蔽", pp.enable_ssao);
        ui_ctx.slider_float("SSAO 半径", pp.ssao_radius, 0.15f, 2.0f);
        ui_ctx.slider_float("SSAO 偏移", pp.ssao_bias, 0.005f, 0.12f);
        ui_ctx.slider_float("SSAO 强度", pp.ssao_intensity, 0.2f, 3.0f);
        ui_ctx.separator();
        constexpr std::array<std::string_view, 4> modes{"关闭", "FXAA", "TAA", "TAA + FXAA"};
        const int mode = (pp.enable_taa ? 2 : 0) | (pp.enable_fxaa ? 1 : 0);
        if (ui_ctx.begin_combo("抗锯齿", modes[mode])) {
            for (int i = 0; i < 4; ++i) {
                if (ui_ctx.selectable(modes[i], mode == i) && mode != i) {
                    pp.enable_fxaa = (i & 1) != 0;
                    pp.enable_taa = (i & 2) != 0;
                    renderer().reset_temporal_history();
                }
            }
            ui_ctx.end_combo();
        }
        ui_ctx.toggle_switch("接触阴影", pp.enable_contact_shadows);
        ui_ctx.toggle_switch("水面反射与折射", pp.enable_water_optics);
        ui_ctx.slider_float("体积雾密度", pp.fog_density, 0.0f, 0.025f);
        ui_ctx.slider_float("云量", pp.cloud_cover, 0.0f, 1.0f);
        ui_ctx.slider_float("日照周期（秒，零为固定）", pp.sun_cycle_seconds, 0.0f, 1200.0f);
        ui_ctx.toggle_switch("视口使用原生分辨率", native_viewport_);
        ui_ctx.slider_float("对焦距离（米）", pp.focus_distance, 0.5f, 150.0f);
        ui_ctx.slider_float("景深强度", pp.aperture, 0.0f, 1.0f);
        ui_ctx.slider_float("饱和度", pp.saturation, 0.0f, 2.0f);
        ui_ctx.slider_float("植被距离（米）", pp.vegetation_distance, 12.0f, 120.0f);
        ui_ctx.slider_float("植被密度", pp.vegetation_density, 0.0f, 1.0f);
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

void VitaminXEditorApp::draw_profiler_panel(vx::ui::UiContext& ui_ctx) {
    if (!ui_ctx.begin_window(kWinProfiler, {320.0f, 60.0f}, {360.0f, 280.0f}, &show_profiler_)) return;
    const auto cur_fps = static_cast<vx::f32>(timer().fps());
    ui_ctx.label(std::format("FPS: {:.1f}  |  DrawCall: {}  |  蒙皮: {}  |  粒子: {}",
                             cur_fps,
                             last_render_stats().visible_draw_calls,
                             last_render_stats().skinned_draw_calls,
                             last_render_stats().particle_count));
    ui_ctx.label(std::format("运动矢量绘制次数  {}", last_render_stats().motion_draw_calls));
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

void VitaminXEditorApp::draw_console_panel(vx::ui::UiContext& ui_ctx) {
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

void VitaminXEditorApp::draw_assets_panel(vx::ui::UiContext& ui_ctx) {
    if (workspace_ == 4) {
        draw_anim_timeline_panel(ui_ctx);
        return;
    }
    if (!ui_ctx.begin_window(workspace_ == 3 ? "动作时间线###Assets" : kWinAssets, {10.0f, 520.0f}, {1260.0f, 180.0f}, &show_assets_)) return;
    if (workspace_ == 3) {
        draw_action_tracks(ui_ctx);
        ui_ctx.end_window();
        return;
    }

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
    if (!options_.project.empty()) {
        if (ui_ctx.button("项目")) {
            asset_dir_ = "/project";
            refresh_asset_entries();
        }
        ui_ctx.same_line();
        if (ui_ctx.button("角色库")) {
            asset_dir_ = "/project/Content";
            refresh_asset_entries();
        }
        ui_ctx.same_line();
        if (ui_ctx.button("Blender 批量导入 FBX")) {
            for (const auto& name : asset_entries_) if (to_lower_copy(name).ends_with(".fbx"))
                import_queue_.push_back(asset_dir_ + "/" + name);
        }
        ui_ctx.same_line();
    }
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

    if (asset_filter_ == AssetFilter::Model) {
        constexpr const char* units[] = {"自动", "米（原尺寸）", "厘米", "毫米"};
        ui_ctx.set_next_item_width(150.0f);
        if (ui_ctx.begin_combo("模型导入单位", units[static_cast<vx::usize>(model_unit_)])) {
            for (vx::usize i = 0; i < std::size(units); ++i) {
                const auto unit = static_cast<vx::engine::ModelImportUnit>(i);
                if (ui_ctx.selectable(units[i], unit == model_unit_)) model_unit_ = unit;
            }
            ui_ctx.end_combo();
        }
    }
    if (!import_status_.empty()) ui_ctx.label_wrapped(import_status_);
    // 资产卡片网格（支持拖拽至 3D 视口 / 层级树 / 检查器）
    if (ui_ctx.begin_child("assets_grid", {0.0f, 0.0f}, false)) {
        const vx::f32 avail_w = std::max(220.0f, ui_ctx.content_region_avail().x);
        constexpr vx::f32 kCardW = 190.0f;
        constexpr vx::f32 kGap = 8.0f;
        const int cols = std::max(1, static_cast<int>((avail_w + kGap) / (kCardW + kGap)));
        const std::string search_lower = to_lower_copy(asset_search_);

        int col = 0;
        for (const auto& name : asset_entries_) {
            if (name.ends_with(".meta") || name.ends_with(".import.json")) continue;
            const auto asset = std::ranges::find_if(catalog_, [&](const auto& item) {
                return item.path() == asset_dir_ + "/" + name;
            });
            const auto display = asset == catalog_.end() ? name : asset->source.substr(asset->source.rfind('/')+1);
            if (!search_lower.empty() && to_lower_copy(display).find(search_lower) == std::string::npos) {
                continue;
            }
            const std::string full = asset_dir_ == "/" ? ("/" + name) : (asset_dir_ + "/" + name);
            const auto st = vfs().stat(full);
            if (!matches_asset_filter(name, st.is_directory, asset_filter_)) {
                continue;
            }

            if (col > 0) ui_ctx.same_line(0.0f, kGap);
            const auto [badge, badge_col] = asset_badge(name, st.is_directory);
            std::string short_label = display;
            if (short_label.size() > 17) {
                vx::usize cut = 16;
                while (cut && (static_cast<unsigned char>(display[cut]) & 0xc0) == 0x80) --cut;
                short_label = display.substr(0,cut) + "…";
            }
            const auto corner = ui_ctx.cursor_screen_pos();
            ui_ctx.push_id(full);
            ui_ctx.push_button_colors(
                {badge_col.r * 0.22f, badge_col.g * 0.22f, badge_col.b * 0.22f, 0.95f},
                {badge_col.r * 0.34f, badge_col.g * 0.34f, badge_col.b * 0.34f, 0.98f},
                {badge_col.r * 0.42f, badge_col.g * 0.42f, badge_col.b * 0.42f, 1.0f});
            (void)ui_ctx.button(asset == catalog_.end() ? std::format("[{}] {}", badge, short_label)
                                                     : "        " + short_label, {kCardW, 38.0f});
            if (asset != catalog_.end()) {
                auto [it, fresh] = thumbnails_.try_emplace(asset->guid);
                if (fresh) {
                    if (auto pixels = vfs().read_bytes("/project/Cache/" + asset->guid + ".rgb"))
                        it->second = std::move(*pixels);
                }
                if (it->second.size() == 16*16*3) {
                    for (int y=0; y<16; ++y) for (int x=0; x<16; ++x) {
                        auto* rgb = it->second.data() + (y*16+x)*3;
                        const vx::math::Vec2 pt{corner.x+3+2.0f*x,corner.y+3+2.0f*y};
                        ui_ctx.draw_rect_filled(pt,pt+vx::math::Vec2{2,2},
                            {static_cast<float>(rgb[0])/255,static_cast<float>(rgb[1])/255,static_cast<float>(rgb[2])/255,1});
                    }
                }
            }
            ui_ctx.pop_button_colors();

            if (ui_ctx.is_item_hovered()) {
                ui_ctx.set_tooltip(asset != catalog_.end() ? std::format("{}\n编号 {}\n依赖 {} 项",asset->source,asset->guid,asset->dependencies.size()) : st.is_directory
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
                    } else if (ev == ".gltf" || ev == ".glb" || ev == ".fbx") {
                        spawn_model_from_vfs(full);
                    } else if (ev == ".hdr") {
                        if (auto hdr_st = renderer().load_environment_hdr(device(), vfs(), full); !hdr_st) {
                            vx::log::error("[Editor] 加载 HDR 环境图失败: {}", hdr_st.error().format());
                        }
                    } else if (ev == ".wav") {
                        audition_audio_from_vfs(full);
                    } else if ((ev == ".lua" || ev == ".png" || ev == ".jpg" || ev == ".jpeg" || ev == ".tga" || ev == ".bmp") && is_selected_valid()) {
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

} // namespace vx::editor_app
