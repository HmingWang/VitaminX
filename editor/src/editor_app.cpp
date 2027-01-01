module vx.editor.app;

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

namespace vx::editor_app {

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
    case AssetFilter::Model: return lower.ends_with(".fbx") || lower.ends_with(".gltf") || lower.ends_with(".glb");
    case AssetFilter::Texture: return lower.ends_with(".dds") || lower.ends_with(".png") || lower.ends_with(".jpg") || lower.ends_with(".jpeg") || lower.ends_with(".tga") || lower.ends_with(".bmp") || lower.ends_with(".hdr");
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
    if (lower.ends_with(".fbx") || lower.ends_with(".gltf") || lower.ends_with(".glb")) return {"MODEL", {0.86f, 0.56f, 0.96f, 1.0f}};
    if (lower.ends_with(".hdr")) return {"HDR", {1.0f, 0.78f, 0.24f, 1.0f}};
    if (lower.ends_with(".dds") || lower.ends_with(".png") || lower.ends_with(".jpg") || lower.ends_with(".jpeg") || lower.ends_with(".tga") || lower.ends_with(".bmp")) return {"TEX", {0.98f, 0.62f, 0.32f, 1.0f}};
    if (lower.ends_with(".lua")) return {"LUA", {0.44f, 0.84f, 0.98f, 1.0f}};
    if (lower.ends_with(".wav")) return {"AUDIO", {0.98f, 0.48f, 0.64f, 1.0f}};
    return {"FILE", {0.66f, 0.72f, 0.80f, 1.0f}};
}

VitaminXEditorApp::VitaminXEditorApp(EditorOptions opts) : options_(std::move(opts)) {}

vx::Status VitaminXEditorApp::on_mount_vfs(vx::io::VirtualFileSystem& vfs) {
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

vx::Status VitaminXEditorApp::on_init() {
    log_buffer_.attach_to_default_logger();
    assets().set_model_cache_dir(options_.project.empty() ? "/workspace/build/Cache/Models" : "/project/Cache/Models");
    if (!options_.project.empty()) {
        if (auto st = open_project(); !st) return st;
        if (!options_.source.empty()) {
            auto model = register_model(options_.source);
            if (!model) return std::unexpected(model.error());
            if (!convert_character(options_, *model))
                return vx::err(vx::ErrorCode::InvalidArgument, "转换失败，请检查 Blender 路径与模型");
            active_character_ = model->path();
        }
    }
    if (options_.disable_hdr) renderer().post_process().enable_hdr = false;
    // 编辑、播放和暂停共用固定采样位置，保留时域历史混合和 FXAA。
    renderer().post_process().enable_temporal_jitter = false;
    // 编辑时镜头距离变化较大，默认保持全景清晰，按需在环境面板开启景深。
    renderer().post_process().aperture = 0.0f;
    ui().apply_editor_theme();
    if (!options_.capture_ui.empty()) {
        using enum vx::rhi::TextureUsage;
        auto color = device().create_texture({
            .width = config().window_width, .height = config().window_height,
            .format = device().swapchain_format(),
            .usage = vx::Flags<vx::rhi::TextureUsage>{ColorAttachment} | Sampled | TransferSrc,
            .debug_name = "editor_capture_color"});
        if (!color) return std::unexpected(color.error());
        auto depth = device().create_texture({
            .width = config().window_width, .height = config().window_height,
            .format = device().swapchain_depth_format(),
            .usage = vx::Flags<vx::rhi::TextureUsage>{DepthStencilAttachment},
            .debug_name = "editor_capture_depth"});
        if (!depth) {
            device().destroy_texture(*color);
            return std::unexpected(depth.error());
        }
        ui_color_ = *color;
        ui_depth_ = *depth;
        renderer().set_overlay_target(ui_color_, ui_depth_);
    }
    // 保留旧版布局文件，新工作区独立记忆停靠位置。
    ui().set_ini_filename(options_.headless ? std::string_view{} : std::string_view{"vitaminx_studio.ini"});

    editor_state_ = EditorState::Edit;
    set_simulation_paused(true);

    desired_vp_size_ = {960, 540};
    if (auto st = renderer().ensure_viewport_target(device(), assets(), desired_vp_size_.x, desired_vp_size_.y); !st) {
        vx::log::warn("[Editor] 创建离屏视口纹理失败: {}", st.error().format());
    }

    if (!options_.project.empty()) asset_dir_ = "/project/Content";
    else if (vfs().stat(kEditorAssetsDir).is_directory) {
        asset_dir_ = std::string{kEditorAssetsDir};
    } else if (vfs().stat(kEditorRootDir).is_directory) {
        asset_dir_ = std::string{kEditorRootDir};
    } else {
        asset_dir_ = "/workspace";
    }

    if (!options_.character.empty()) {
        const auto record = std::ranges::find(catalog_,options_.character,&ProjectAsset::guid);
        if (record == catalog_.end()) return vx::err(vx::ErrorCode::NotFound,"角色编号不存在");
        active_character_ = record->path();
    }
    if (options_.battle_workspace) {
        workspace_ = 3;
        show_console_ = false;
        create_scene(SceneTemplate::ThirdPerson);
        if (!active_character_.empty()) {
            const auto hero = find_first_character_entity();
            auto* anim = hero.is_valid() ? scene().world().try_get<vx::engine::AnimatorComponent>(hero) : nullptr;
            if (!anim || !anim->asset || anim->asset_path!=active_character_)
                return vx::err(vx::ErrorCode::InvalidArgument,"无法加载指定角色");
            if (options_.save_project_scene) {
                save_scene(scene_path());
                save_selected_as_prefab(hero);
            }
        }
    } else if (options_.anim_workspace) {
        if (!options_.project.empty() && vfs().exists(scene_path())) {
            load_scene(scene_path());
        } else {
            create_scene(SceneTemplate::ThirdPerson);
        }
        workspace_ = 4;
        show_viewport_ = show_hierarchy_ = show_inspector_ = show_assets_ = true;
        show_environment_ = show_profiler_ = show_console_ = false;
        on_enter_anim_workspace();
    } else if (!options_.project.empty() && vfs().exists(scene_path())) {
        load_scene(scene_path());
        const auto hero = find_first_character_entity();
        auto* anim = hero.is_valid() ? scene().world().try_get<vx::engine::AnimatorComponent>(hero) : nullptr;
        if (anim && anim->asset_path.starts_with("/project/Content/")) {
            if (!anim->asset) return vx::err(vx::ErrorCode::NotFound,"场景角色资源缺失");
            active_character_ = anim->asset_path;
            workspace_ = 3;
            show_console_ = false;
            editor_cam_.yaw_deg = 180;
            editor_cam_.pitch_deg = -3;
            editor_cam_.focus_on(scene().world().get<vx::engine::TransformComponent>(hero).world_matrix[3].xyz()
                                 +vx::math::Vec3{0,0.85f,0},2.70f);
        }
    } else {
        create_scene(SceneTemplate::Showcase);
    }
    refresh_asset_entries();
    if (options_.package_scene && !pack_editor_project_pak())
        return vx::err(vx::ErrorCode::InvalidArgument,"项目打包失败");
    if (options_.start_playing) enter_play_mode();

    vx::log::CategoryLogger log{"editor"};
    log.info("VitaminX 编辑器启动完成 | 后端={} | 音频={} | HDR管线={} | 实体数={}",
             vx::rhi::to_string(device().info().backend),
             vx::audio::to_string(audio().active_backend()),
             renderer().has_hdr_pipelines(),
             scene().world().entity_count());
    return vx::ok();
}

void VitaminXEditorApp::on_update(vx::f64 dt) {
    if (editor_state_ == EditorState::Edit) {
        poll_anim_batch_import();
    }
    if (editor_state_ == EditorState::Edit && (converter_.valid() || !import_queue_.empty())) process_imports();
    if (options_.verify_character && editor_state_==EditorState::Play) {
        const auto hero = find_first_character_entity();
        auto* actor = hero.is_valid() ? scene().world().try_get<vx::engine::CombatantComponent>(hero) : nullptr;
        auto* anim = actor ? scene().world().try_get<vx::engine::AnimatorComponent>(hero) : nullptr;
        if (anim && anim->asset && anim->asset_path.starts_with("/project/Content/")) {
            auto& keys = actor->action.input;
            if (frame_index()==1) keys.pressed[static_cast<vx::usize>(vx::engine::BattleMove::Swap)] = true;
            if (frame_index()==4) keys.pressed[static_cast<vx::usize>(vx::engine::BattleMove::Light)] = true;
            if (!action_verified_ && actor->greatsword() && anim->clip_index<anim->asset->clips.size() &&
                anim->asset->clips[anim->clip_index].name == "Attack" && anim->time_sec>0 &&
                anim->gpu_mesh.vertex_buffer.is_valid()) {
                action_verified_ = true;
                vx::log::info("角色试玩验证通过，已切换巨剑并播放攻击，资源 {}，辅助骨骼 {}",
                              anim->asset_path,anim->springs.size());
            }
        }
    }
    const auto fdt = static_cast<vx::f32>(dt);

    // 编辑态下也持续预览骨骼摆动、状态机混合、骨骼挂点与粒子火花，所见即所得
    if (editor_state_ == EditorState::Edit) {
        scene().world().view<vx::engine::TransformComponent, vx::engine::AnimatorComponent>().each(
            [this, fdt](vx::ecs::Entity e, const vx::engine::TransformComponent& tf, vx::engine::AnimatorComponent& anim) {
                vx::engine::advance_animator(anim, fdt);
                bool grounded = true;
                if (const auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(e)) {
                    grounded = cc->grounded;
                }
                vx::engine::apply_character_ik(anim, tf, &physics(), fdt, e, grounded);
            });
        scene().world().view<vx::engine::AnimatorComponent>().each([this, fdt](vx::ecs::Entity e, vx::engine::AnimatorComponent& anim) {
            if (!scene().world().has<vx::engine::TransformComponent>(e)) {
                vx::engine::advance_animator(anim, fdt);
            }
        });
        // 拖动时间线时仅覆盖当前帧蒙皮姿态，不修改动画播放状态和存档。
        if (workspace_ == 3 && preview_pose_) {
            const auto hero = find_first_character_entity();
            auto* actor = hero.is_valid() ? scene().world().try_get<vx::engine::CombatantComponent>(hero) : nullptr;
            auto* anim = actor ? scene().world().try_get<vx::engine::AnimatorComponent>(hero) : nullptr;
            if (anim && anim->asset) {
                const auto& w = actor->battle.weapons[edit_greatsword_ ? 1 : 0];
                const auto& name = w.clips[static_cast<vx::usize>(preview_hit_)];
                const auto& clips = anim->asset->clips;
                std::optional<vx::usize> found_idx = name.empty() ? std::nullopt : vx::engine::find_clip_index(*anim->asset, name);
                if (!found_idx) {
                    const auto* state = anim->state_machine.find_state("Attack");
                    if (state && state->clip_index < clips.size()) found_idx = state->clip_index;
                }
                if (found_idx) {
                    const auto& clip = clips[*found_idx];
                    const float t = std::clamp(preview_frame_ / w.duration, 0.0f, 1.0f);
                    vx::engine::evaluate_animation_ex(anim->asset->skeleton, clip, t * clip.duration,
                                                       anim->bone_palette, &anim->global_bone_poses);
                }
            }
        }
        if (workspace_ == 4) {
            update_anim_workspace(fdt);
        }
        vx::engine::sync_bone_sockets(scene());
        scene().world().view<vx::engine::TransformComponent, vx::engine::ParticleEmitterComponent>().each(
            [fdt](const vx::engine::TransformComponent& tf, vx::engine::ParticleEmitterComponent& em) {
                vx::engine::update_particle_emitter(em, tf.world_matrix.cols[3].xyz(), fdt);
            });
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
        set_gameplay_mouse_allowed(!(hud_capture_ && lmb_down) && (viewport_hovered_ || pie_mouse_dragging_));
    } else {
        pie_mouse_dragging_ = false;
        set_gameplay_mouse_allowed(false);
    }

    // 编辑文本或选择场景模板时，避免快捷键误操作当前场景。
    if (auto* win = window(); win && editor_state_ == EditorState::Edit && !pending_scene_) {
        const auto& input = win->input();
        const bool typing_text = ui().wants_text_input();
        const bool ctrl_down = input.is_key_down(vx::platform::KeyCode::LeftCtrl) ||
                               input.is_key_down(vx::platform::KeyCode::RightCtrl);

        if (!typing_text && ctrl_down) {
            if (input.is_key_pressed(vx::platform::KeyCode::N)) {
                pending_scene_ = SceneTemplate::Basic;
            } else if (input.is_key_pressed(vx::platform::KeyCode::Z)) {
                perform_undo();
            } else if (input.is_key_pressed(vx::platform::KeyCode::Y)) {
                perform_redo();
            } else if (input.is_key_pressed(vx::platform::KeyCode::S)) {
                save_scene(scene_path());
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
            auto& active_cam = (workspace_ == 4) ? anim_cam_ : editor_cam_;
            active_cam.rotate(md.x, md.y);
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
                active_cam.move_local(fwd, rgt, up, fdt, boost);
            }
        } else if (!typing_text && !ctrl_down) {
            if (workspace_ == 4) {
                if (input.is_key_pressed(vx::platform::KeyCode::F)) {
                    focus_anim_camera(resolve_anim_target_entity(), anim_cam_.yaw_deg, anim_cam_.pitch_deg);
                }
            } else {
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
        }

        if (mmb_panning_) {
            const auto md = input.mouse_delta();
            if (workspace_ == 4) anim_cam_.pan(md.x, md.y);
            else editor_cam_.pan(md.x, md.y);
        }
        if (viewport_hovered_) {
            const auto scroll = input.scroll_delta();
            if (std::abs(scroll.y) > 0.001f) {
                if (workspace_ == 4) anim_cam_.zoom(scroll.y);
                else editor_cam_.zoom(scroll.y);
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
    if (workspace_ == 4 && editor_state_ == EditorState::Edit) {
        draw_anim_skeleton_debug(dbg);
    } else if (show_skeleton_ && editor_state_ == EditorState::Edit) {
        const auto hero = find_first_character_entity();
        const auto* anim = hero.is_valid() ? scene().world().try_get<vx::engine::AnimatorComponent>(hero) : nullptr;
        if (anim && anim->asset) {
            const auto& tf = scene().world().get<vx::engine::TransformComponent>(hero);
            const auto point = [&](vx::usize i) {return (tf.world_matrix * anim->global_bone_poses[i])[3].xyz();};
            const auto& bones = anim->asset->skeleton.joints;
            for (vx::usize i=0;i<bones.size() && i<anim->global_bone_poses.size();++i) {
                const auto parent = static_cast<vx::usize>(bones[i].parent_index);
                if (parent<bones.size() && parent<anim->global_bone_poses.size()) {
                    dbg.line(point(parent),point(i),bones[i].name.ends_with("_Phy") ?
                        vx::math::Color{1,0.56f,0.14f,1}:vx::math::Color{0.2f,1,0.85f,1});
                }
            }
        }
    }
    scene().world().view<vx::engine::TransformComponent, vx::engine::AnimatorComponent>().each(
        [&](vx::ecs::Entity e, const vx::engine::TransformComponent& tf, const vx::engine::AnimatorComponent& anim) {
            const bool force_anim_phys = (workspace_ == 4 && editor_state_ == EditorState::Edit && anim_show_springs_ && e == resolve_anim_target_entity());
            vx::engine::draw_animator_spring_debug(
                anim, tf.world_matrix, dbg, show_spring_physics_ || force_anim_phys, show_spring_physics_ || force_anim_phys);
        });
    if (show_grid_ && workspace_ != 3 && workspace_ != 4 && editor_state_ == EditorState::Edit) {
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
    // 试玩时隐藏角色胶囊，避免遮住蒙皮。
    if (editor_state_ == EditorState::Edit && workspace_ != 3 && workspace_ != 4) scene().world().view<vx::engine::TransformComponent, vx::engine::CharacterControllerComponent>().each(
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
                if (workspace_ == 3 || workspace_ == 4) return;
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
    if (workspace_ != 3 && workspace_ != 4 && is_selected_valid() && editor_state_ == EditorState::Edit) {
        const auto& tf = scene().world().get<vx::engine::TransformComponent>(selected_);
        vx::math::Aabb local_b = vx::math::Aabb::from_center_extents(vx::math::Vec3::zero(), {0.5f, 0.5f, 0.5f});
        if (const auto* bc = scene().world().try_get<vx::engine::BoundsComponent>(selected_);
            bc && bc->local_bounds.is_valid()) {
            local_b = bc->local_bounds;
        }
        dbg.aabb(local_b.transformed(tf.world_matrix), {1.0f, 0.65f, 0.10f, 0.95f});
    }
}

void VitaminXEditorApp::on_ui(vx::ui::UiContext& ui_ctx) {
    draw_main_menu_bar(ui_ctx);
    if (pending_scene_) draw_new_scene_dialog(ui_ctx);

    const vx::u32 dock_id = ui_ctx.dockspace_over_viewport();
    ui_ctx.setup_default_editor_docking(
        dock_id, kWinHierarchy, kWinViewport, kWinInspector, kWinAssets, kWinConsole,
        kWinEnvironment, kWinProfiler, std::exchange(reset_layout_, false));

    if (show_hierarchy_) draw_hierarchy_panel(ui_ctx);
    if (show_viewport_) draw_viewport_panel(ui_ctx);
    if (show_inspector_) draw_inspector_panel(ui_ctx);
    if (show_environment_) draw_environment_panel(ui_ctx);
    if (show_profiler_) draw_profiler_panel(ui_ctx);
    if (show_console_) draw_console_panel(ui_ctx);
    if (show_assets_) draw_assets_panel(ui_ctx);
    if (show_imgui_demo_) ui_ctx.show_demo_window(&show_imgui_demo_);
}

void VitaminXEditorApp::on_pre_render() {
    if (desired_vp_size_.x >= 64 && desired_vp_size_.y >= 64) {
        const auto cur = renderer().viewport_target_size();
        if (!renderer().has_viewport_target() ||
            cur.x != desired_vp_size_.x || cur.y != desired_vp_size_.y) {
            (void)renderer().ensure_viewport_target(device(), assets(), desired_vp_size_.x, desired_vp_size_.y);
        }
    }

    // 输入、新建场景和视口尺寸都已确定，本帧绘制与拾取使用同一台编辑相机。
    if (editor_state_ == EditorState::Edit) {
        const auto vp_sz = renderer().has_viewport_target()
                               ? renderer().viewport_target_size()
                               : desired_vp_size_;
        const vx::f32 aspect = vp_sz.y > 0
                                   ? static_cast<vx::f32>(vp_sz.x) / static_cast<vx::f32>(vp_sz.y)
                                   : 16.0f / 9.0f;
        if (workspace_ == 4 && !anim_cam_initialized_) {
            focus_anim_camera(resolve_anim_target_entity());
            anim_cam_initialized_ = true;
        }
        const auto& active_cam = (workspace_ == 4) ? anim_cam_ : editor_cam_;
        renderer().set_camera_override({
            .active = true,
            .view = active_cam.view_matrix(),
            .proj_cull = active_cam.projection_matrix(aspect, false),
            .proj_draw = active_cam.projection_matrix(aspect, true),
            .position = active_cam.position,
            .fov_y_deg = active_cam.fov_y_deg,
            .near_plane = active_cam.near_plane,
        });
    } else {
        renderer().clear_camera_override();
    }
}

void VitaminXEditorApp::on_shutdown() {
    cancel_anim_batch_import();
    const auto& st = last_render_stats();
    vx::log::CategoryLogger log{"editor"};
    if (ui_color_.is_valid()) {
        if (auto pixels = device().read_rgba8(ui_color_)) {
            auto png = vx::engine::encode_png({config().window_width, config().window_height, std::move(*pixels)});
            if (png) {
                std::ofstream file(options_.capture_ui, std::ios::binary);
                file.write(reinterpret_cast<const char*>(png->data()), static_cast<std::streamsize>(png->size()));
                file.close();
                captured_ = file.good();
            }
        }
        if (!captured_) log.error("编辑器截图失败：{}", options_.capture_ui);
        renderer().set_overlay_target({}, {});
        device().destroy_texture(ui_depth_);
        device().destroy_texture(ui_color_);
    }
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

bool VitaminXEditorApp::is_selected_valid() noexcept {
    return selected_.is_valid() && scene().world().alive(selected_);
}

void VitaminXEditorApp::cleanup_animator_gpu_meshes() {
    device().wait_idle();
    scene().world().view<vx::engine::AnimatorComponent>().each([this](vx::engine::AnimatorComponent& a) {
        vx::engine::destroy_gpu_skinned_mesh(device(), a.gpu_mesh);
    });
}

void VitaminXEditorApp::set_unique_primary_camera(vx::ecs::Entity cam_e) {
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

vx::ecs::Entity VitaminXEditorApp::find_first_character_entity() {
    vx::ecs::Entity found = vx::ecs::Entity::invalid();
    scene().world().view<vx::engine::CharacterControllerComponent>().each(
        [&](vx::ecs::Entity e, const vx::engine::CharacterControllerComponent&) {
            if (!found.is_valid()) found = e;
        });
    return found;
}

std::string VitaminXEditorApp::entity_label_name(vx::ecs::Entity e) {
    if (!e.is_valid() || !scene().world().alive(e)) return {};
    if (const auto* nc = scene().world().try_get<vx::engine::NameComponent>(e); nc && !nc->name.empty()) {
        return nc->name;
    }
    return std::format("实体 #{}", e.index());
}

void VitaminXEditorApp::push_scene_undo(std::string label, vx::io::JsonValue before_json) {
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

void VitaminXEditorApp::perform_undo() {
    cancel_anim_batch_import();
    if (undo_stack_.undo()) {
        vx::log::info("[Editor] 已撤销");
    }
}

void VitaminXEditorApp::perform_redo() {
    cancel_anim_batch_import();
    if (undo_stack_.redo()) {
        vx::log::info("[Editor] 已重做");
    }
}

void VitaminXEditorApp::delete_entity_with_undo(vx::ecs::Entity e) {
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

void VitaminXEditorApp::reparent_with_undo(vx::ecs::Entity child, vx::ecs::Entity new_parent) {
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

void VitaminXEditorApp::enter_play_mode() {
    if (editor_state_ == EditorState::Play) return;
    cancel_anim_batch_import();
    if (editor_state_ == EditorState::Edit) {
        if (preview_voice_.is_valid()) {
            (void)audio().stop(preview_voice_);
            preview_voice_ = vx::audio::VoiceHandle::invalid();
        }
        (void)play_snapshot_.capture(scene(), selected_, &renderer().post_process());
        // 编辑时可以任意预览剪辑，试玩时恢复控制器的待机和移动状态。
        scene().world().view<vx::engine::AnimatorComponent>().each(
            [this](vx::ecs::Entity e, vx::engine::AnimatorComponent& anim) {
                if (anim.motion_libraries.empty()) return;
                const auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(e);
                if (cc && cc->drive_animator) vx::engine::apply_character_locomotion(anim, *cc);
            });
        script_events().clear();
        physics().clear();
        scene().world().view<vx::engine::RigidBodyComponent>().each(
            [](vx::engine::RigidBodyComponent& rb) { rb.handle = vx::physics::BodyHandle::invalid(); });
        scene().world().view<vx::engine::MeshColliderComponent>().each(
            [](vx::engine::MeshColliderComponent& mc) {
                mc.handle = vx::physics::MeshColliderHandle::invalid();
                mc.dirty = true;
            });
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

void VitaminXEditorApp::toggle_pause_mode() {
    if (editor_state_ == EditorState::Play) {
        editor_state_ = EditorState::Pause;
        set_simulation_paused(true);
    } else if (editor_state_ == EditorState::Pause) {
        editor_state_ = EditorState::Play;
        set_simulation_paused(false);
    }
}

void VitaminXEditorApp::stop_play_mode() {
    if (editor_state_ == EditorState::Edit) return;
    cancel_anim_batch_import();
    editor_state_ = EditorState::Edit;
    set_simulation_paused(true);
    audio().stop_all();
    script_events().clear();
    combat_state().clear();
    preview_voice_ = vx::audio::VoiceHandle::invalid();
    const bool was_seamless = seamless_world().is_enabled();
    const auto saved_sw_cfg = seamless_world().config();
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
    if (was_seamless) {
        // 清理 JSON 快照恢复出的无 BVH 流式地形实体，再由 SeamlessWorldManager 重新同步预热
        std::vector<vx::ecs::Entity> stale_tiles;
        scene().world().view<vx::engine::MeshColliderComponent>().each(
            [&](vx::ecs::Entity e, const vx::engine::MeshColliderComponent& mc) {
                if (mc.mesh_asset.starts_with("terrain_tile_")) {
                    stale_tiles.push_back(e);
                }
            });
        for (const auto e : stale_tiles) {
            (void)scene().destroy_recursive(e);
        }
        seamless_world().reset(scene(), &assets(), &physics());
        seamless_world().configure(saved_sw_cfg);
        vx::math::Vec3 focus_pos = vx::engine::WowLandmarkLayout::kHeroSpawn;
        if (const auto hero_e = find_first_character_entity(); hero_e.is_valid()) {
            if (const auto* tf = scene().world().try_get<vx::engine::TransformComponent>(hero_e)) {
                focus_pos = tf->local.position;
            }
        }
        seamless_world().preload_tiles_sync(scene(), assets(), &physics(), focus_pos);
    }
    scene().update_transforms();
    scene().world().view<vx::engine::TransformComponent, vx::engine::MeshColliderComponent>().each(
        [this](vx::ecs::Entity e, vx::engine::TransformComponent& tf, vx::engine::MeshColliderComponent& mc) {
            mc.handle = vx::physics::MeshColliderHandle::invalid();
            mc.dirty = true;
            if (mc.enabled && mc.bvh && !mc.bvh->empty()) {
                const vx::math::Mat4 wm = tf.dirty ? tf.local.to_mat4() : tf.world_matrix;
                mc.handle = physics().add_static_mesh(mc.bvh, wm, mc.layer_mask, e);
                mc.dirty = false;
            }
        });
    set_inspected_entity(selected_);
    vx::log::info("[Editor] 停止运行并完整回滚编辑态快照（含选中项与后处理参数）");
}

} // namespace vx::editor_app
