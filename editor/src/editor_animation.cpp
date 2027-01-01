// ============================================================================
// 独立动画编辑器工作区（Phase 32.1）
// 功能：提供与「布局」「战斗 UI」并列的独立动画编辑环境：
//   - 独立角色预览窗口与视角预设/转台/骨骼可视化
//   - 动画资源库、2D 骨架缩略图、悬停实时预览与批量导入
//   - 播放/暂停/逐帧/循环/倍速走带控制
//   - 骨骼层级树、人形骨骼映射检视与手动校正（含重新重定向）
//   - 动画时间轴（Dope Sheet）、关键帧查看与动画事件可视化编辑
// ============================================================================
module vx.editor.app;

import std;
import vx.core;
import vx.io;
import vx.math;
import vx.ecs;
import vx.platform;
import vx.ui;
import vx.engine;

namespace vx::editor_app {
namespace {

constexpr std::array<std::string_view, 19> kLocomotionBindLabels{{
    "待机 (Idle)",
    "步行 (Walk)",
    "奔跑 (Run)",
    "后退 (Backward)",
    "跳跃 (Jump)",
    "起跳 (JumpStart)",
    "落地 (JumpEnd)",
    "游泳待机 (SwimIdle)",
    "游泳 (Swim)",
    "攻击 (Attack)",
    "施法 (Cast)",
    "受击 (Hit)",
    "死亡 (Death)",
    "向后游泳", "向左游泳", "向右游泳",
    "冲刺 (Sprint)",
    "左平移 (StrafeLeft)",
    "右平移 (StrafeRight)",
}};

std::string* locomotion_slot_ptr(vx::engine::CharacterControllerComponent& cc, int slot) noexcept {
    switch (slot) {
    case 0: return &cc.idle_clip_name;
    case 1: return &cc.walk_clip_name;
    case 2: return &cc.run_clip_name;
    case 3: return &cc.backward_clip_name;
    case 4: return &cc.jump_clip_name;
    case 5: return &cc.jump_start_clip_name;
    case 6: return &cc.jump_end_clip_name;
    case 7: return &cc.swim_idle_clip_name;
    case 8: return &cc.swim_clip_name;
    case 9: return &cc.attack_clip_name;
    case 10: return &cc.cast_clip_name;
    case 11: return &cc.hit_clip_name;
    case 12: return &cc.death_clip_name;
    case 13: return &cc.swim_back_clip_name;
    case 14: return &cc.swim_left_clip_name;
    case 15: return &cc.swim_right_clip_name;
    case 16: return &cc.sprint_clip_name;
    case 17: return &cc.strafe_left_clip_name;
    case 18: return &cc.strafe_right_clip_name;
    default: return nullptr;
    }
}

bool is_motion_file(std::string_view name) {
    const std::string lower = to_lower_copy(name);
    return lower.ends_with(".fbx") || lower.ends_with(".glb") || lower.ends_with(".gltf");
}

vx::usize count_clip_keyframes(const vx::engine::AnimationClip& clip) noexcept {
    vx::usize total = 0;
    for (const auto& ch : clip.channels) {
        total += ch.pos_times.size() + ch.rot_times.size() + ch.scale_times.size();
    }
    return total;
}

void collect_unique_keyframe_times(const vx::engine::AnimationClip& clip, std::vector<vx::f32>& out_times) {
    out_times.clear();
    for (const auto& ch : clip.channels) {
        out_times.insert(out_times.end(), ch.pos_times.begin(), ch.pos_times.end());
        out_times.insert(out_times.end(), ch.rot_times.begin(), ch.rot_times.end());
        out_times.insert(out_times.end(), ch.scale_times.begin(), ch.scale_times.end());
    }
    if (out_times.empty()) return;
    std::sort(out_times.begin(), out_times.end());
    std::vector<vx::f32> unique;
    unique.reserve(out_times.size());
    for (vx::f32 t : out_times) {
        if (unique.empty() || std::abs(t - unique.back()) > 1e-4f) {
            unique.push_back(t);
        }
    }
    out_times.swap(unique);
}

void ensure_unique_skeleton_asset(vx::engine::AnimatorComponent& anim) {
    if (anim.asset && anim.asset.use_count() > 1) {
        anim.asset = vx::engine::clone_animation_asset(anim.asset);
    }
}

std::string sanitize_clip_name(std::string_view raw) {
    std::string out{raw};
    while (!out.empty() && std::isspace(static_cast<unsigned char>(out.front()))) out.erase(out.begin());
    while (!out.empty() && std::isspace(static_cast<unsigned char>(out.back()))) out.pop_back();
    return out;
}

std::string joint_display_name(const vx::engine::Skeleton& sk, vx::usize idx) {
    if (idx >= sk.joints.size()) return "(无效骨骼)";
    return sk.joints[idx].name.empty() ? std::format("骨骼_{}", idx) : sk.joints[idx].name;
}

std::vector<vx::math::Color> build_humanoid_joint_mask(
    const vx::engine::AnimatorComponent& anim,
    std::vector<bool>& out_is_humanoid) {
    const auto& sk = anim.asset->skeleton;
    out_is_humanoid.assign(sk.joints.size(), false);
    std::vector<vx::math::Color> colors(sk.joints.size(), {0.22f, 0.90f, 0.85f, 0.95f});
    const auto mapping = vx::engine::inspect_humanoid_mapping(sk, anim.humanoid_bone_overrides);
    for (const auto& entry : mapping) {
        if (entry.joint_index >= 0 && static_cast<vx::usize>(entry.joint_index) < sk.joints.size()) {
            const auto idx = static_cast<vx::usize>(entry.joint_index);
            out_is_humanoid[idx] = true;
            colors[idx] = entry.overridden
                              ? vx::math::Color{1.0f, 0.86f, 0.22f, 1.0f}
                              : vx::math::Color{0.34f, 0.96f, 0.48f, 1.0f};
        }
    }
    for (vx::usize i = 0; i < sk.joints.size(); ++i) {
        if (sk.joints[i].name.ends_with("_Phy")) {
            colors[i] = {1.0f, 0.56f, 0.14f, 0.95f};
        }
    }
    return colors;
}

void draw_joint_tree_recursive(
    vx::ui::UiContext& ui,
    const vx::engine::Skeleton& sk,
    const std::vector<std::vector<vx::usize>>& children,
    const std::vector<bool>& is_humanoid,
    const std::string& filter_lower,
    vx::usize idx,
    vx::i32& selected_joint) {
    if (idx >= sk.joints.size()) return;
    const std::string name = joint_display_name(sk, idx);
    const bool matches = filter_lower.empty() || to_lower_copy(name).find(filter_lower) != std::string::npos;
    if (!filter_lower.empty() && !matches) {
        for (vx::usize c : children[idx]) {
            draw_joint_tree_recursive(ui, sk, children, is_humanoid, filter_lower, c, selected_joint);
        }
        return;
    }

    const bool is_leaf = children[idx].empty() || !filter_lower.empty();
    const bool is_sel = (selected_joint == static_cast<vx::i32>(idx));
    const std::string tag = (idx < is_humanoid.size() && is_humanoid[idx])
                                ? "[H] "
                                : (sk.joints[idx].name.ends_with("_Phy") ? "[P] " : "");
    const std::string label = std::format("{}{}##joint_{}", tag, name, idx);
    const bool open = ui.tree_node_ex(label, is_leaf, is_sel, idx < 6);
    if (ui.is_item_clicked(0)) {
        selected_joint = static_cast<vx::i32>(idx);
    }
    if (open && !is_leaf) {
        for (vx::usize c : children[idx]) {
            draw_joint_tree_recursive(ui, sk, children, is_humanoid, filter_lower, c, selected_joint);
        }
        ui.tree_pop();
    }
}

} // namespace

vx::ecs::Entity VitaminXEditorApp::resolve_anim_target_entity() {
    auto has_anim = [this](vx::ecs::Entity e) {
        return e.is_valid() && scene().world().alive(e) &&
               scene().world().has<vx::engine::AnimatorComponent>(e);
    };
    if (has_anim(anim_target_entity_)) return anim_target_entity_;
    if (has_anim(selected_)) {
        anim_target_entity_ = selected_;
        return anim_target_entity_;
    }
    const auto hero = find_first_character_entity();
    if (has_anim(hero)) {
        anim_target_entity_ = hero;
        return anim_target_entity_;
    }
    vx::ecs::Entity fallback = vx::ecs::Entity::invalid();
    scene().world().view<vx::engine::AnimatorComponent>().each(
        [&](vx::ecs::Entity e, const vx::engine::AnimatorComponent&) {
            if (!fallback.is_valid()) fallback = e;
        });
    anim_target_entity_ = fallback;
    return anim_target_entity_;
}

void VitaminXEditorApp::focus_anim_camera(vx::ecs::Entity target, vx::f32 yaw_deg, vx::f32 pitch_deg) {
    vx::math::Vec3 center{0.0f, 0.95f, 0.0f};
    vx::f32 distance = 3.2f;
    if (target.is_valid() && scene().world().alive(target)) {
        if (const auto* tf = scene().world().try_get<vx::engine::TransformComponent>(target)) {
            vx::math::Aabb local_b{{ -0.4f, 0.0f, -0.4f }, { 0.4f, 1.8f, 0.4f }};
            if (const auto* bc = scene().world().try_get<vx::engine::BoundsComponent>(target);
                bc && bc->local_bounds.is_valid()) {
                local_b = bc->local_bounds;
            } else if (const auto* anim = scene().world().try_get<vx::engine::AnimatorComponent>(target);
                       anim && anim->asset && anim->asset->bounds.is_valid()) {
                local_b = anim->asset->bounds;
            }
            const auto wb = local_b.transformed(tf->world_matrix);
            if (wb.is_valid()) {
                center = wb.center();
                const auto size = wb.max - wb.min;
                const vx::f32 max_dim = std::max({size.x, size.y, size.z, 0.8f});
                distance = std::clamp(max_dim * 1.9f, 1.4f, 12.0f);
            } else {
                center = tf->world_matrix.cols[3].xyz() + vx::math::Vec3{0.0f, 0.9f, 0.0f};
            }
        }
    }
    anim_cam_.yaw_deg = yaw_deg;
    anim_cam_.pitch_deg = pitch_deg;
    anim_cam_.fov_y_deg = 45.0f;
    anim_cam_.focus_on(center, distance);
    anim_cam_initialized_ = true;
}

void VitaminXEditorApp::on_enter_anim_workspace() {
    refresh_anim_library_files();
    const auto target = resolve_anim_target_entity();
    if (target.is_valid()) {
        selected_ = target;
        set_inspected_entity(target);
        focus_anim_camera(target, 180.0f, -6.0f);
    }
    anim_hover_clip_.reset();
    anim_prev_hover_clip_.reset();
    anim_hover_elapsed_ = 0.0f;
    anim_clip_rename_source_idx_ = std::numeric_limits<vx::usize>::max();
}

void VitaminXEditorApp::refresh_anim_library_files() {
    anim_library_files_.clear();
    anim_batch_selected_.clear();
    if (auto list = vfs().list_dir(anim_library_dir_); list) {
        std::sort(list->begin(), list->end());
        for (const auto& entry : *list) {
            if (!is_motion_file(entry)) continue;
            anim_library_files_.push_back(entry);
            anim_batch_selected_.push_back(false);
        }
    }
}

void VitaminXEditorApp::cancel_anim_batch_import() {
    if (!anim_batch_import_.is_active()) return;
    anim_batch_import_.cancel();
    anim_batch_import_.wait_and_reset();
    anim_batch_target_ = vx::ecs::Entity::invalid();
    anim_batch_asset_path_.clear();
}

void VitaminXEditorApp::poll_anim_batch_import() {
    if (!anim_batch_import_.is_active() || !anim_batch_import_.is_finished()) return;

    auto* anim = (editor_state_ == EditorState::Edit &&
                  anim_batch_target_.is_valid() &&
                  scene().world().alive(anim_batch_target_))
                     ? scene().world().try_get<vx::engine::AnimatorComponent>(anim_batch_target_)
                     : nullptr;
    if (!anim || !anim->asset) {
        anim_batch_import_.wait_and_reset();
        anim_batch_target_ = vx::ecs::Entity::invalid();
        anim_batch_asset_path_.clear();
        anim_batch_status_ = "导入目标已失效，已丢弃本次批量导入结果";
        return;
    }

    if (anim->asset_path != anim_batch_asset_path_ || !anim_batch_import_.is_compatible_with(*anim)) {
        anim_batch_import_.wait_and_reset();
        anim_batch_target_ = vx::ecs::Entity::invalid();
        anim_batch_asset_path_.clear();
        anim_batch_status_ = "目标角色骨架或映射已变更，已放弃提交本次批量导入结果";
        return;
    }

    vx::io::JsonValue before_json{};
    const bool has_pending_success = anim_batch_import_.succeeded_count() > 0;
    if (has_pending_success) {
        before_json = scene().to_json();
    }

    auto summary = anim_batch_import_.commit_to(*anim);
    anim_batch_target_ = vx::ecs::Entity::invalid();
    anim_batch_asset_path_.clear();
    if (summary.target_mismatch) {
        anim_batch_status_ = "目标角色骨架或映射已变更，已放弃提交本次批量导入结果";
        return;
    }
    anim_batch_failures_ = std::move(summary.failures);

    if (summary.succeeded > 0) {
        if (summary.first_clip_index && *summary.first_clip_index < anim->asset->clips.size()) {
            anim->clip_index = *summary.first_clip_index;
            anim->time_sec = 0.0f;
            anim->blending = false;
            anim->playing = true;
            anim->looping = true;
            vx::engine::advance_animator(*anim, 0.0f);
        }
        anim_thumb_cache_.asset_ptr = nullptr;
        push_scene_undo("异步批量导入动画", std::move(before_json));
    }

    if (summary.cancelled > 0) {
        anim_batch_status_ = std::format("已取消：成功 {} 个，失败 {} 个，取消 {} 个",
                                         summary.succeeded, summary.failed, summary.cancelled);
    } else if (summary.failed == 0) {
        anim_batch_status_ = std::format("已异步导入 {} 个动画文件", summary.succeeded);
    } else {
        anim_batch_status_ = std::format("导入完成：成功 {} 个，失败 {} 个（详见下方失败明细）",
                                         summary.succeeded, summary.failed);
    }
}

void VitaminXEditorApp::batch_import_anim_files(vx::ecs::Entity target, const std::vector<std::string>& paths) {
    if (paths.empty()) return;
    if (anim_batch_import_.is_active()) {
        anim_batch_status_ = "当前已有异步导入任务正在进行，请等待完成或先取消";
        return;
    }
    auto* anim = (target.is_valid() && scene().world().alive(target))
                     ? scene().world().try_get<vx::engine::AnimatorComponent>(target)
                     : nullptr;
    if (!anim || !anim->asset) {
        anim_batch_status_ = "请先选择一个带有骨骼动画组件的角色实体";
        return;
    }

    anim_batch_failures_.clear();
    anim_batch_target_ = target;
    anim_batch_asset_path_ = anim->asset_path;

    std::vector<vx::engine::MotionLibraryRef> requests;
    requests.reserve(paths.size());
    for (const auto& path : paths) {
        requests.push_back({path, anim_batch_in_place_});
    }
    anim_batch_import_.start(
        jobs(), vfs(),
        anim->asset->skeleton,
        anim->humanoid_bone_overrides,
        std::move(requests),
        anim->motion_libraries);
    anim_batch_status_ = std::format("正在异步导入 {} 个动作文件…", paths.size());
}

void VitaminXEditorApp::update_anim_workspace(vx::f32 fdt) {
    if (anim_event_flash_timer_ > 0.0f) {
        anim_event_flash_timer_ = std::max(0.0f, anim_event_flash_timer_ - fdt);
    }

    const auto target = resolve_anim_target_entity();
    auto* anim = target.is_valid() ? scene().world().try_get<vx::engine::AnimatorComponent>(target) : nullptr;
    if (!anim || !anim->asset) return;

    if (!anim->last_event_name.empty() && !anim->fired_events.empty()) {
        anim_event_flash_name_ = anim->fired_events.back();
        anim_event_flash_timer_ = 1.1f;
    }

    // 独立转台旋转预览相机（绕目标中心公转）
    if (anim_turntable_ && !rmb_navigating_ && !mmb_panning_) {
        vx::math::Vec3 center{0.0f, 0.95f, 0.0f};
        if (const auto* tf = scene().world().try_get<vx::engine::TransformComponent>(target)) {
            center = tf->world_matrix.cols[3].xyz() + vx::math::Vec3{0.0f, 0.9f, 0.0f};
            if (const auto* bc = scene().world().try_get<vx::engine::BoundsComponent>(target);
                bc && bc->local_bounds.is_valid()) {
                center = bc->local_bounds.transformed(tf->world_matrix).center();
            }
        }
        const vx::f32 dist = std::max(0.8f, vx::math::length(anim_cam_.position - center));
        anim_cam_.yaw_deg += anim_turntable_speed_deg_ * fdt;
        while (anim_cam_.yaw_deg > 180.0f) anim_cam_.yaw_deg -= 360.0f;
        anim_cam_.focus_on(center, dist);
    }

    // 快捷走带控制：Space 播放/暂停，左右方向键逐帧步进
    if (auto* win = window(); win && !ui().wants_text_input() && !pending_scene_) {
        const auto& input = win->input();
        const bool ctrl_down = input.is_key_down(vx::platform::KeyCode::LeftCtrl) ||
                               input.is_key_down(vx::platform::KeyCode::RightCtrl);
        if (!ctrl_down && !anim->asset->clips.empty()) {
            const auto& clip = anim->asset->clips[std::min(anim->clip_index, anim->asset->clips.size() - 1u)];
            const vx::f32 dur = std::max(clip.duration, 1e-4f);
            const vx::f32 frame_step = 1.0f / std::max(1.0f, anim_timeline_fps_);
            if (input.is_key_pressed(vx::platform::KeyCode::Space)) {
                anim->playing = !anim->playing;
            }
            if (input.is_key_pressed(vx::platform::KeyCode::Left)) {
                anim->playing = false;
                anim->time_sec = std::clamp(anim->time_sec - frame_step, 0.0f, dur);
                vx::engine::evaluate_animation_ex(anim->asset->skeleton, clip, anim->time_sec,
                                                   anim->bone_palette, &anim->global_bone_poses);
            }
            if (input.is_key_pressed(vx::platform::KeyCode::Right)) {
                anim->playing = false;
                anim->time_sec = std::clamp(anim->time_sec + frame_step, 0.0f, dur);
                vx::engine::evaluate_animation_ex(anim->asset->skeleton, clip, anim->time_sec,
                                                   anim->bone_palette, &anim->global_bone_poses);
            }
        }
    }

    // 悬停实时预览或 Blend Space 实时预览：仅覆盖当前帧骨骼姿态，不破坏角色状态机
    if (anim_hover_preview_ && anim_hover_clip_ && *anim_hover_clip_ < anim->asset->clips.size()) {
        if (anim_prev_hover_clip_ != anim_hover_clip_) {
            anim_hover_elapsed_ = 0.0f;
            anim_prev_hover_clip_ = anim_hover_clip_;
        } else {
            anim_hover_elapsed_ += fdt;
        }
        const auto& clip = anim->asset->clips[*anim_hover_clip_];
        const vx::f32 dur = std::max(clip.duration, 1e-4f);
        const vx::f32 t = std::fmod(anim_hover_elapsed_, dur);
        vx::engine::evaluate_animation_ex(anim->asset->skeleton, clip, t,
                                           anim->bone_palette, &anim->global_bone_poses, true);
    } else if (anim_sm_live_test_ && !anim->state_machine.states.empty()) {
        anim_prev_hover_clip_.reset();
        anim->state_machine.active = true;
        vx::engine::advance_animator(*anim, fdt);
    } else if (anim_blend_preview_active_ &&
               anim_selected_blend_space_ >= 0 &&
               static_cast<vx::usize>(anim_selected_blend_space_) < anim->blend_spaces.size()) {
        anim_prev_hover_clip_.reset();
        const auto& bs = anim->blend_spaces[static_cast<vx::usize>(anim_selected_blend_space_)];
        vx::engine::evaluate_blend_space_step(*anim, bs, anim_blend_preview_pos_, fdt);
    } else {
        anim_prev_hover_clip_.reset();
    }
}

void VitaminXEditorApp::draw_anim_skeleton_debug(vx::engine::DebugDraw& dbg) {
    if (anim_show_grid_) {
        dbg.grid(10.0f, 20, {0.26f, 0.30f, 0.36f, 0.55f});
        dbg.axes(vx::math::Transform::identity(), 0.6f);
    }
    if (!anim_show_skeleton_) return;

    const auto target = resolve_anim_target_entity();
    const auto* anim = target.is_valid() ? scene().world().try_get<vx::engine::AnimatorComponent>(target) : nullptr;
    if (!anim || !anim->asset) return;
    const auto* tf = scene().world().try_get<vx::engine::TransformComponent>(target);
    if (!tf) return;

    const auto& sk = anim->asset->skeleton;
    const vx::usize n = std::min(sk.joints.size(), anim->global_bone_poses.size());
    std::vector<bool> is_humanoid;
    const auto colors = build_humanoid_joint_mask(*anim, is_humanoid);
    std::vector<vx::f32> layer_mask_w;
    if (anim_inspector_tab_ == 5 && anim_highlight_layer_mask_ &&
        anim_selected_layer_ >= 0 && static_cast<vx::usize>(anim_selected_layer_) < anim->layers.size()) {
        const auto& lyr = anim->layers[static_cast<vx::usize>(anim_selected_layer_)];
        layer_mask_w = vx::engine::resolve_bone_mask_weights(sk, lyr.mask, anim->humanoid_bone_overrides);
    }

    auto world_pt = [&](vx::usize i) {
        return (tf->world_matrix * anim->global_bone_poses[i])[3].xyz();
    };

    for (vx::usize i = 0; i < n; ++i) {
        const vx::i32 p = sk.joints[i].parent_index;
        if (p < 0 || static_cast<vx::usize>(p) >= n) continue;
        const auto pu = static_cast<vx::usize>(p);
        const bool sel = (anim_selected_joint_ == static_cast<vx::i32>(i));
        if (anim_highlight_humanoid_only_ && !is_humanoid[i] && !is_humanoid[pu] && !sel) {
            continue;
        }
        vx::math::Color col = sel ? vx::math::Color{1.0f, 0.28f, 0.22f, 1.0f} : colors[i];
        if (!sel && !layer_mask_w.empty() && i < layer_mask_w.size()) {
            col = (layer_mask_w[i] > 0.01f)
                      ? vx::math::Color{0.18f, 0.94f, 0.96f, 1.0f}
                      : vx::math::Color{0.28f, 0.30f, 0.34f, 0.55f};
        }
        dbg.line(world_pt(pu), world_pt(i), col);
        if (anim_show_joint_dots_) {
            const vx::f32 half = sel ? 0.028f : (is_humanoid[i] ? 0.015f : 0.010f);
            dbg.aabb(vx::math::Aabb::from_center_extents(world_pt(i), {half, half, half}), col);
        }
    }

    if (anim_selected_joint_ >= 0 && static_cast<vx::usize>(anim_selected_joint_) < n) {
        const auto idx = static_cast<vx::usize>(anim_selected_joint_);
        const vx::math::Mat4 jm = tf->world_matrix * anim->global_bone_poses[idx];
        const vx::math::Vec3 o = jm[3].xyz();
        const vx::f32 len = 0.18f;
        dbg.line(o, o + vx::math::normalize_safe(jm[0].xyz(), vx::math::Vec3::right()) * len, {1.0f, 0.2f, 0.2f, 1.0f});
        dbg.line(o, o + vx::math::normalize_safe(jm[1].xyz(), vx::math::Vec3::up()) * len, {0.2f, 1.0f, 0.2f, 1.0f});
        dbg.line(o, o + vx::math::normalize_safe(jm[2].xyz(), {0.0f, 0.0f, 1.0f}) * len, {0.2f, 0.5f, 1.0f, 1.0f});
    }
}

void VitaminXEditorApp::draw_anim_viewport_bar(vx::ui::UiContext& ui_ctx) {
    ui_ctx.label("  动画预览", {0.96f, 0.72f, 0.30f, 1.0f});
    ui_ctx.same_line(0.0f, 10.0f);

    const auto current_target = resolve_anim_target_entity();
    std::string target_label = current_target.is_valid() ? entity_label_name(current_target) : "(无角色)";
    ui_ctx.set_next_item_width(150.0f);
    if (ui_ctx.begin_combo("##anim_target", target_label)) {
        scene().world().view<vx::engine::AnimatorComponent>().each(
            [&](vx::ecs::Entity e, const vx::engine::AnimatorComponent&) {
                const bool sel = (e == current_target);
                if (ui_ctx.selectable(std::format("{}##at_{}", entity_label_name(e), e.raw()), sel)) {
                    anim_target_entity_ = e;
                    selected_ = e;
                    set_inspected_entity(e);
                    anim_selected_joint_ = -1;
                    anim_selected_event_ = -1;
                    anim_thumb_cache_.asset_ptr = nullptr;
                    focus_anim_camera(e, anim_cam_.yaw_deg, anim_cam_.pitch_deg);
                }
            });
        ui_ctx.end_combo();
    }
    ui_ctx.same_line(0.0f, 4.0f);
    if (!current_target.is_valid()) {
        if (ui_ctx.button("+ 演示角色")) {
            spawn_third_person_character({0.0f, 0.02f, 0.0f});
            anim_target_entity_ = selected_;
            focus_anim_camera(selected_);
        }
        ui_ctx.same_line(0.0f, 6.0f);
    }

    auto view_btn = [&](const char* label, vx::f32 yaw, vx::f32 pitch) {
        if (ui_ctx.button(label)) focus_anim_camera(current_target, yaw, pitch);
        ui_ctx.same_line(0.0f, 2.0f);
    };
    view_btn("正", 180.0f, -4.0f);
    view_btn("背", 0.0f, -4.0f);
    view_btn("左", 90.0f, -4.0f);
    view_btn("右", -90.0f, -4.0f);
    if (ui_ctx.button("聚焦")) focus_anim_camera(current_target, anim_cam_.yaw_deg, anim_cam_.pitch_deg);

    const vx::f32 rem = ui_ctx.content_region_avail().x;
    if (rem > 210.0f) {
        ui_ctx.same_line(0.0f, std::max(4.0f, rem - 208.0f));
        if (ui_ctx.tool_button("转台", anim_turntable_)) anim_turntable_ = !anim_turntable_;
        ui_ctx.same_line(0.0f, 3.0f);
        if (ui_ctx.tool_button("骨骼", anim_show_skeleton_)) anim_show_skeleton_ = !anim_show_skeleton_;
        ui_ctx.same_line(0.0f, 3.0f);
        if (ui_ctx.tool_button("物理", anim_show_springs_)) anim_show_springs_ = !anim_show_springs_;
        ui_ctx.same_line(0.0f, 3.0f);
        if (ui_ctx.tool_button("网格", anim_show_grid_)) anim_show_grid_ = !anim_show_grid_;
    } else {
        ui_ctx.label("");
    }
}

void VitaminXEditorApp::draw_anim_viewport_hud(
    vx::ui::UiContext& ui_ctx,
    vx::math::Vec2 origin,
    vx::math::Vec2 size) {
    (void)size;
    const auto target = resolve_anim_target_entity();
    const auto* anim = target.is_valid() ? scene().world().try_get<vx::engine::AnimatorComponent>(target) : nullptr;
    if (!anim || !anim->asset) {
        ui_ctx.draw_text_at({origin.x + 12.0f, origin.y + 10.0f}, "暂无可预览的骨骼动画实体", {1.0f, 0.72f, 0.36f, 1.0f});
        return;
    }

    const vx::usize clip_idx = anim_hover_clip_.value_or(anim->clip_index);
    const std::string clip_name = (clip_idx < anim->asset->clips.size())
                                      ? anim->asset->clips[clip_idx].name
                                      : "(无剪辑)";
    const bool bs_hud = anim_blend_preview_active_ &&
                        anim_selected_blend_space_ >= 0 &&
                        static_cast<vx::usize>(anim_selected_blend_space_) < anim->blend_spaces.size();
    std::string line1 = anim_hover_clip_
                            ? std::format("悬停预览：{}", clip_name)
                            : std::format("{}  |  {}", entity_label_name(target), clip_name);
    if (bs_hud && !anim_hover_clip_) {
        const auto& bs = anim->blend_spaces[static_cast<vx::usize>(anim_selected_blend_space_)];
        std::string w_txt;
        for (vx::usize i = 0; i < std::min<vx::usize>(2, anim->last_blend_weights.size()); ++i) {
            const auto& bw = anim->last_blend_weights[i];
            if (bw.clip_index < anim->asset->clips.size()) {
                if (!w_txt.empty()) w_txt += " + ";
                w_txt += std::format("{} {:.0f}%", anim->asset->clips[bw.clip_index].name, bw.weight * 100.0f);
            }
        }
        line1 = bs.type == vx::engine::BlendSpaceType::Blend2D
                    ? std::format("Blend2D [{}] ({:.2f}, {:.2f})  {}", bs.name,
                                  anim_blend_preview_pos_.x, anim_blend_preview_pos_.y, w_txt)
                    : std::format("Blend1D [{}] ({:.2f})  {}", bs.name,
                                  anim_blend_preview_pos_.x, w_txt);
    }
    const std::string line2 = std::format("骨骼 {}  |  动作 {}  |  {:.2f}x  |  Space 播放/暂停  ←/→ 逐帧  右键旋转视角",
                                          anim->asset->skeleton.joints.size(),
                                          anim->asset->clips.size(),
                                          anim->speed);
    const vx::f32 w = std::max(ui_ctx.calc_text_size(line1).x, ui_ctx.calc_text_size(line2).x) + 20.0f;
    ui_ctx.draw_rect_filled({origin.x + 8.0f, origin.y + 8.0f}, {origin.x + 8.0f + w, origin.y + 50.0f},
                            {0.06f, 0.08f, 0.11f, 0.78f}, 4.0f);
    ui_ctx.draw_text_at({origin.x + 16.0f, origin.y + 12.0f}, line1,
                        anim_hover_clip_ ? vx::math::Color{0.34f, 0.90f, 1.0f, 1.0f}
                                         : vx::math::Color{0.96f, 0.96f, 0.98f, 1.0f});
    ui_ctx.draw_text_at({origin.x + 16.0f, origin.y + 30.0f}, line2, {0.72f, 0.78f, 0.86f, 1.0f});

    if (anim_event_flash_timer_ > 0.0f && !anim_event_flash_name_.empty()) {
        const std::string ev_txt = std::format("事件触发: {}", anim_event_flash_name_);
        const vx::f32 ew = ui_ctx.calc_text_size(ev_txt).x + 20.0f;
        ui_ctx.draw_rect_filled({origin.x + 8.0f, origin.y + 56.0f}, {origin.x + 8.0f + ew, origin.y + 78.0f},
                                {0.42f, 0.24f, 0.05f, 0.88f}, 4.0f);
        ui_ctx.draw_text_at({origin.x + 16.0f, origin.y + 60.0f}, ev_txt, {1.0f, 0.82f, 0.30f, 1.0f});
    }
}

void VitaminXEditorApp::draw_anim_library_panel(vx::ui::UiContext& ui_ctx) {
    anim_hover_clip_.reset();
    if (!ui_ctx.begin_window("动画资源库###Hierarchy", {10.0f, 30.0f}, {280.0f, 480.0f}, &show_hierarchy_)) return;

    const auto target = resolve_anim_target_entity();
    auto* anim = target.is_valid() ? scene().world().try_get<vx::engine::AnimatorComponent>(target) : nullptr;
    if (!anim || !anim->asset) {
        ui_ctx.label_wrapped("请先在场景中创建或选择一个带 AnimatorComponent 的角色。");
        if (ui_ctx.button("创建第三人称演示角色")) {
            spawn_third_person_character({0.0f, 0.02f, 0.0f});
            anim_target_entity_ = selected_;
            focus_anim_camera(selected_);
        }
        ui_ctx.end_window();
        return;
    }

    auto& asset = *anim->asset;
    // 更新 2D 骨架缩略图缓存
    if (anim_thumb_cache_.asset_ptr != anim->asset.get() || anim_thumb_cache_.clip_count != asset.clips.size()) {
        anim_thumb_cache_.asset_ptr = anim->asset.get();
        anim_thumb_cache_.clip_count = asset.clips.size();
        anim_thumb_cache_.clip_segments.assign(asset.clips.size(), {});
        anim_thumb_cache_.clip_highlight.assign(asset.clips.size(), {});
        const auto mapping = vx::engine::inspect_humanoid_mapping(asset.skeleton, anim->humanoid_bone_overrides);
        std::vector<bool> is_hum(asset.skeleton.joints.size(), false);
        for (const auto& m : mapping) {
            if (m.joint_index >= 0 && static_cast<vx::usize>(m.joint_index) < is_hum.size()) {
                is_hum[static_cast<vx::usize>(m.joint_index)] = true;
            }
        }
        std::array<vx::math::Mat4, vx::engine::kMaxSkinJoints> pal{}, gposes{};
        const vx::f32 yaw = vx::math::to_radians(25.0f);
        const vx::f32 cy = std::cos(yaw), sy = std::sin(yaw);
        for (vx::usize ci = 0; ci < asset.clips.size(); ++ci) {
            const auto& clip = asset.clips[ci];
            const vx::f32 sample_t = clip.duration > 1e-4f ? clip.duration * 0.35f : 0.0f;
            vx::engine::evaluate_animation_ex(asset.skeleton, clip, sample_t, pal, &gposes);
            const vx::usize n = std::min(asset.skeleton.joints.size(), gposes.size());
            vx::f32 min_x = 1e9f, max_x = -1e9f, min_y = 1e9f, max_y = -1e9f;
            std::vector<vx::math::Vec2> proj(n, {0.0f, 0.0f});
            for (vx::usize i = 0; i < n; ++i) {
                const vx::math::Vec3 p = gposes[i][3].xyz();
                const vx::f32 rx = p.x * cy + p.z * sy;
                proj[i] = {rx, -p.y};
                min_x = std::min(min_x, rx);
                max_x = std::max(max_x, rx);
                min_y = std::min(min_y, -p.y);
                max_y = std::max(max_y, -p.y);
            }
            const vx::f32 span = std::max({max_x - min_x, max_y - min_y, 0.1f});
            const vx::f32 cx = 0.5f * (min_x + max_x);
            const vx::f32 cy2 = 0.5f * (min_y + max_y);
            auto& segs = anim_thumb_cache_.clip_segments[ci];
            auto& hi = anim_thumb_cache_.clip_highlight[ci];
            constexpr vx::usize kMaxThumbSegments = 24;
            // 优先绘制人形主干骨骼，避免高骨数角色导致单帧顶点过多
            for (vx::usize pass = 0; pass < 2 && segs.size() < kMaxThumbSegments; ++pass) {
                for (vx::usize i = 0; i < n && segs.size() < kMaxThumbSegments; ++i) {
                    const vx::i32 p = asset.skeleton.joints[i].parent_index;
                    if (p < 0 || static_cast<vx::usize>(p) >= n) continue;
                    const bool hum = is_hum[i];
                    if ((pass == 0 && !hum) || (pass == 1 && hum)) continue;
                    const auto pu = static_cast<vx::usize>(p);
                    const vx::math::Vec2 a{0.5f + (proj[pu].x - cx) / span * 0.80f, 0.5f + (proj[pu].y - cy2) / span * 0.80f};
                    const vx::math::Vec2 b{0.5f + (proj[i].x - cx) / span * 0.80f, 0.5f + (proj[i].y - cy2) / span * 0.80f};
                    segs.emplace_back(a, b);
                    hi.push_back(hum);
                }
            }
        }
    }

    if (ui_ctx.collapsing_header(std::format("已载入动作 ({})", asset.clips.size()), true)) {
        ui_ctx.checkbox("悬停实时预览", anim_hover_preview_);
        ui_ctx.set_next_item_width(-1.0f);
        ui_ctx.text_input("筛选动作", anim_clip_search_);
        const std::string filter = to_lower_copy(anim_clip_search_);

        const vx::f32 clip_list_h = 210.0f;
        const vx::f32 clip_win_top = ui_ctx.cursor_screen_pos().y;
        const vx::f32 clip_win_bottom = clip_win_top + clip_list_h;
        if (ui_ctx.begin_child("anim_clip_cards", {0.0f, clip_list_h}, true)) {
            constexpr vx::f32 kThumbSize = 40.0f;
            constexpr vx::f32 kCardH = kThumbSize + 6.0f;
            for (vx::usize i = 0; i < asset.clips.size(); ++i) {
                const auto& clip = asset.clips[i];
                if (!filter.empty() && to_lower_copy(clip.name).find(filter) == std::string::npos) continue;
                const bool active = (i == anim->clip_index);
                const auto row_pos = ui_ctx.cursor_screen_pos();
                const bool visible = (row_pos.y + kCardH >= clip_win_top - 4.0f &&
                                      row_pos.y <= clip_win_bottom + 4.0f);
                const vx::f32 row_w = std::max(140.0f, ui_ctx.content_region_avail().x);
                ui_ctx.push_id(static_cast<vx::i32>(i));
                if (active) {
                    ui_ctx.push_button_colors({0.18f, 0.40f, 0.62f, 0.96f},
                                              {0.22f, 0.48f, 0.72f, 0.98f},
                                              {0.15f, 0.34f, 0.54f, 1.0f});
                } else {
                    ui_ctx.push_button_colors({0.14f, 0.16f, 0.19f, 0.95f},
                                              {0.22f, 0.25f, 0.30f, 0.98f},
                                              {0.18f, 0.21f, 0.26f, 1.0f});
                }
                const bool clicked = ui_ctx.button(std::format("##clip_card_{}", i), {row_w, kCardH});
                ui_ctx.pop_button_colors();
                const bool hovered = visible && ui_ctx.is_item_hovered();
                if (hovered && anim_hover_preview_) {
                    anim_hover_clip_ = i;
                }
                if (clicked) {
                    anim->clip_index = i;
                    anim->time_sec = 0.0f;
                    anim->blending = false;
                    anim->playing = true;
                    anim_selected_event_ = -1;
                    anim_clip_rename_source_idx_ = std::numeric_limits<vx::usize>::max();
                    vx::engine::advance_animator(*anim, 0.0f);
                }

                // 仅绘制当前滚动区域内可见卡片的缩略图与文本，避免超长列表超出 ImGui 16 位顶点索引上限
                if (visible) {
                    const vx::math::Vec2 tb_min{row_pos.x + 4.0f, row_pos.y + 3.0f};
                    const vx::math::Vec2 tb_max{tb_min.x + kThumbSize, tb_min.y + kThumbSize};
                    ui_ctx.draw_rect_filled(tb_min, tb_max, {0.07f, 0.08f, 0.10f, 1.0f}, 3.0f);
                    if (i < anim_thumb_cache_.clip_segments.size()) {
                        const auto& segs = anim_thumb_cache_.clip_segments[i];
                        const auto& hi = anim_thumb_cache_.clip_highlight[i];
                        for (vx::usize s = 0; s < segs.size(); ++s) {
                            const vx::math::Vec2 p0{tb_min.x + segs[s].first.x * kThumbSize, tb_min.y + segs[s].first.y * kThumbSize};
                            const vx::math::Vec2 p1{tb_min.x + segs[s].second.x * kThumbSize, tb_min.y + segs[s].second.y * kThumbSize};
                            ui_ctx.draw_line(p0, p1,
                                             (s < hi.size() && hi[s]) ? vx::math::Color{0.34f, 0.94f, 0.62f, 0.95f}
                                                                      : vx::math::Color{0.42f, 0.62f, 0.78f, 0.75f},
                                             1.2f);
                        }
                    }
                    if (active) {
                        ui_ctx.draw_rect(row_pos, {row_pos.x + row_w, row_pos.y + kCardH},
                                         {0.42f, 0.78f, 1.0f, 0.95f}, 2.0f, 1.5f);
                    }
                    ui_ctx.draw_text_at({tb_max.x + 8.0f, row_pos.y + 5.0f}, clip.name,
                                        active ? vx::math::Color{1.0f, 0.88f, 0.56f, 1.0f}
                                               : vx::math::Color{0.92f, 0.94f, 0.97f, 1.0f});
                    const vx::i32 frames = static_cast<vx::i32>(std::round(clip.duration * anim_timeline_fps_));
                    ui_ctx.draw_text_at({tb_max.x + 8.0f, row_pos.y + 24.0f},
                                        std::format("{:.2f}s · {}帧 · {}轨 · {}事件",
                                                    clip.duration, frames, clip.channels.size(), clip.events.size()),
                                        {0.62f, 0.69f, 0.78f, 1.0f});
                }
                ui_ctx.pop_id();
            }
            ui_ctx.end_child();
        }
    }

    if (auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(target)) {
        if (ui_ctx.collapsing_header("绑定至角色控制器", false)) {
            bool use_bs = cc->use_blend_space;
            if (ui_ctx.checkbox("使用 Blend Space 驱动地面移动", use_bs)) {
                auto before = scene().to_json();
                cc->use_blend_space = use_bs;
                cc->drive_animator = true;
                vx::engine::apply_character_locomotion(*anim, *cc);
                anim_batch_status_ = use_bs ? "已切换为 Blend Space 连续混合模式" : "已切换为经典状态机模式";
                push_scene_undo("切换 Blend Space 模式", before);
            }
            anim_bind_slot_ = std::clamp(anim_bind_slot_, 0, static_cast<int>(kLocomotionBindLabels.size() - 1));
            if (ui_ctx.begin_combo("目标槽位", kLocomotionBindLabels[static_cast<vx::usize>(anim_bind_slot_)])) {
                for (int i = 0; i < static_cast<int>(kLocomotionBindLabels.size()); ++i) {
                    if (ui_ctx.selectable(kLocomotionBindLabels[static_cast<vx::usize>(i)], i == anim_bind_slot_)) {
                        anim_bind_slot_ = i;
                    }
                }
                ui_ctx.end_combo();
            }
            if (ui_ctx.button("将当前动作绑定到该槽位") && anim->clip_index < asset.clips.size()) {
                if (std::string* dst = locomotion_slot_ptr(*cc, anim_bind_slot_)) {
                    auto before = scene().to_json();
                    *dst = vx::engine::clip_stable_id(asset.clips[anim->clip_index]);
                    cc->drive_animator = true;
                    vx::engine::apply_character_locomotion(*anim, *cc);
                    anim_batch_status_ = std::format("已将「{}」绑定为 {}",
                                                     asset.clips[anim->clip_index].name,
                                                     kLocomotionBindLabels[static_cast<vx::usize>(anim_bind_slot_)]);
                    push_scene_undo("绑定角色动作槽位", before);
                }
            }
        }
    }

    if (ui_ctx.collapsing_header("外部动画库与批量导入", true)) {
        ui_ctx.text_input("目录", anim_library_dir_);
        if (ui_ctx.begin_drag_drop_target()) {
            if (auto path = ui_ctx.accept_drag_drop_payload_string(vx::engine::kAssetDragDropPayload)) {
                const auto st = vfs().stat(*path);
                if (st.is_directory) {
                    anim_library_dir_ = *path;
                    refresh_anim_library_files();
                } else if (is_motion_file(*path)) {
                    batch_import_anim_files(target, {*path});
                }
            }
            ui_ctx.end_drag_drop_target();
        }
        if (ui_ctx.button("刷新")) refresh_anim_library_files();
        ui_ctx.same_line();
        if (ui_ctx.button("默认目录")) {
            anim_library_dir_ = "/workspace/editor/assets/animations";
            refresh_anim_library_files();
        }
        ui_ctx.checkbox("原地播放（移除水平净位移）", anim_batch_in_place_);

        if (anim_batch_selected_.size() != anim_library_files_.size()) {
            anim_batch_selected_.assign(anim_library_files_.size(), false);
        }
        if (ui_ctx.button("全选")) std::fill(anim_batch_selected_.begin(), anim_batch_selected_.end(), true);
        ui_ctx.same_line();
        if (ui_ctx.button("清空")) std::fill(anim_batch_selected_.begin(), anim_batch_selected_.end(), false);
        vx::usize sel_count = 0;
        for (bool b : anim_batch_selected_) sel_count += b ? 1 : 0;
        ui_ctx.same_line();
        if (ui_ctx.button(std::format("批量导入({})", sel_count)) && sel_count > 0) {
            std::vector<std::string> batch;
            for (vx::usize i = 0; i < anim_library_files_.size(); ++i) {
                if (anim_batch_selected_[i]) batch.push_back(anim_library_dir_ + "/" + anim_library_files_[i]);
            }
            batch_import_anim_files(target, batch);
        }
        if (ui_ctx.button("全部导入") && !anim_library_files_.empty()) {
            std::vector<std::string> all_paths;
            all_paths.reserve(anim_library_files_.size());
            for (const auto& f : anim_library_files_) all_paths.push_back(anim_library_dir_ + "/" + f);
            batch_import_anim_files(target, all_paths);
        }
        if (!anim_batch_status_.empty()) {
            ui_ctx.label_wrapped(anim_batch_status_, {0.68f, 0.88f, 0.72f, 1.0f});
        }
        if (anim_batch_import_.is_active()) {
            const vx::usize done = anim_batch_import_.completed_count();
            const vx::usize total = anim_batch_import_.total_count();
            const vx::f32 pct = anim_batch_import_.progress();
            ui_ctx.progress_bar(pct, std::format("导入中 {}/{} ({:.0f}%)", done, total, pct * 100.0f));
            const std::string cur = anim_batch_import_.current_item_path();
            if (!cur.empty()) {
                const auto slash = cur.rfind('/');
                const std::string_view fname = (slash == std::string::npos) ? std::string_view{cur} : std::string_view{cur}.substr(slash + 1);
                ui_ctx.label(std::format("当前: {}", fname), {0.72f, 0.82f, 0.94f, 1.0f});
            }
            const bool cancelling = anim_batch_import_.is_cancel_requested();
            if (ui_ctx.button(cancelling ? "正在取消…" : "取消导入") && !cancelling) {
                anim_batch_import_.cancel();
            }
        }
        if (!anim_batch_failures_.empty()) {
            if (ui_ctx.collapsing_header(std::format("失败明细 ({})", anim_batch_failures_.size()), true)) {
                for (const auto& fail : anim_batch_failures_) {
                    const auto slash = fail.path.rfind('/');
                    const std::string_view fname = (slash == std::string::npos)
                                                       ? std::string_view{fail.path}
                                                       : std::string_view{fail.path}.substr(slash + 1);
                    ui_ctx.label_wrapped(std::format("{} — {}", fname, fail.error_message),
                                         {1.0f, 0.45f, 0.40f, 1.0f});
                }
                if (ui_ctx.button("清空失败记录")) {
                    anim_batch_failures_.clear();
                }
            }
        }
        if (ui_ctx.begin_child("anim_library_files", {0.0f, 0.0f}, true)) {
            if (anim_library_files_.empty()) {
                ui_ctx.label_wrapped("目录下未找到 .fbx / .glb / .gltf 动作文件", {0.68f, 0.72f, 0.78f, 1.0f});
            }
            for (vx::usize i = 0; i < anim_library_files_.size(); ++i) {
                const auto& fname = anim_library_files_[i];
                const std::string full = anim_library_dir_ + "/" + fname;
                const bool imported = std::ranges::any_of(anim->motion_libraries,
                    [&](const auto& ref) { return ref.path == full; });
                bool checked = anim_batch_selected_[i];
                ui_ctx.push_id(static_cast<vx::i32>(10000 + i));
                if (ui_ctx.checkbox(imported ? std::format("{} [已导入]", fname) : fname, checked)) {
                    anim_batch_selected_[i] = checked;
                }
                ui_ctx.same_line();
                if (ui_ctx.button("导入")) {
                    batch_import_anim_files(target, {full});
                }
                ui_ctx.pop_id();
            }
            ui_ctx.end_child();
        }
    }

    ui_ctx.end_window();
}

void VitaminXEditorApp::draw_anim_inspector_panel(vx::ui::UiContext& ui_ctx) {
    if (!ui_ctx.begin_window("动画检查器###Inspector", {960.0f, 30.0f}, {320.0f, 480.0f}, &show_inspector_)) return;

    const auto target = resolve_anim_target_entity();
    auto* anim = target.is_valid() ? scene().world().try_get<vx::engine::AnimatorComponent>(target) : nullptr;
    if (!anim || !anim->asset) {
        ui_ctx.label("请先选择带有骨骼动画组件的角色实体");
        ui_ctx.end_window();
        return;
    }

    auto tab_btn = [&](const char* label, int tab, bool same_line_after) {
        if (ui_ctx.tool_button(label, anim_inspector_tab_ == tab)) {
            anim_inspector_tab_ = tab;
            if (tab == 4) anim_bottom_mode_ = 1;
        }
        if (same_line_after) ui_ctx.same_line(0.0f, 4.0f);
    };
    tab_btn("骨骼树", 0, true);
    tab_btn("骨骼映射", 1, true);
    tab_btn("剪辑与事件", 2, false);
    tab_btn("混合空间", 3, true);
    tab_btn("状态机", 4, true);
    tab_btn("分层", 5, false);
    ui_ctx.separator();

    auto& sk = anim->asset->skeleton;
    if (anim_inspector_tab_ == 0) {
        std::vector<bool> is_hum;
        (void)build_humanoid_joint_mask(*anim, is_hum);
        vx::usize hum_count = 0;
        for (bool b : is_hum) hum_count += b ? 1 : 0;
        ui_ctx.label(std::format("骨骼 {}  |  人形映射 {}  |  弹簧 {}", sk.joints.size(), hum_count, anim->springs.size()));
        ui_ctx.checkbox("显示骨架", anim_show_skeleton_);
        ui_ctx.same_line();
        ui_ctx.checkbox("节点", anim_show_joint_dots_);
        ui_ctx.same_line();
        ui_ctx.checkbox("仅人形骨", anim_highlight_humanoid_only_);
        ui_ctx.checkbox("显示弹簧/胶囊", anim_show_springs_);
        ui_ctx.set_next_item_width(-1.0f);
        ui_ctx.text_input("搜索骨骼", anim_bone_search_);

        std::vector<std::vector<vx::usize>> children(sk.joints.size());
        std::vector<vx::usize> roots;
        for (vx::usize i = 0; i < sk.joints.size(); ++i) {
            const vx::i32 p = sk.joints[i].parent_index;
            if (p >= 0 && static_cast<vx::usize>(p) < sk.joints.size()) {
                children[static_cast<vx::usize>(p)].push_back(i);
            } else {
                roots.push_back(i);
            }
        }
        const std::string filter = to_lower_copy(anim_bone_search_);
        if (ui_ctx.begin_child("anim_joint_tree", {0.0f, 220.0f}, true)) {
            for (vx::usize r : roots) {
                draw_joint_tree_recursive(ui_ctx, sk, children, is_hum, filter, r, anim_selected_joint_);
            }
            ui_ctx.end_child();
        }
        if (anim_selected_joint_ >= 0 && static_cast<vx::usize>(anim_selected_joint_) < sk.joints.size()) {
            const auto idx = static_cast<vx::usize>(anim_selected_joint_);
            const auto& j = sk.joints[idx];
            ui_ctx.heading(joint_display_name(sk, idx));
            ui_ctx.label(std::format("索引 #{}  |  父骨骼: {}", idx,
                                     j.parent_index >= 0 ? joint_display_name(sk, static_cast<vx::usize>(j.parent_index)) : "(根)"));
            const auto rest_e = j.rest_local.rotation.to_euler_xyz();
            ui_ctx.label(std::format("静息位置: ({:.3f}, {:.3f}, {:.3f})", j.rest_local.position.x, j.rest_local.position.y, j.rest_local.position.z));
            ui_ctx.label(std::format("静息旋转: ({:.1f}, {:.1f}, {:.1f})°",
                                     vx::math::to_degrees(rest_e.x), vx::math::to_degrees(rest_e.y), vx::math::to_degrees(rest_e.z)));
            if (anim->clip_index < anim->asset->clips.size()) {
                const auto& clip = anim->asset->clips[anim->clip_index];
                for (const auto& ch : clip.channels) {
                    if (ch.joint_index != static_cast<vx::u32>(idx)) continue;
                    const auto cur = vx::engine::sample_channel_local_transform(j, ch, anim->time_sec);
                    const auto ce = cur.rotation.to_euler_xyz();
                    ui_ctx.label(std::format("当前位置: ({:.3f}, {:.3f}, {:.3f})", cur.position.x, cur.position.y, cur.position.z));
                    ui_ctx.label(std::format("当前旋转: ({:.1f}, {:.1f}, {:.1f})°",
                                             vx::math::to_degrees(ce.x), vx::math::to_degrees(ce.y), vx::math::to_degrees(ce.z)));
                    break;
                }
            }
            if (const auto* tf = scene().world().try_get<vx::engine::TransformComponent>(target);
                tf && idx < anim->global_bone_poses.size()) {
                const auto wp = (tf->world_matrix * anim->global_bone_poses[idx])[3].xyz();
                ui_ctx.label(std::format("世界坐标: ({:.3f}, {:.3f}, {:.3f})", wp.x, wp.y, wp.z));
            }
        }
    } else if (anim_inspector_tab_ == 1) {
        const auto mapping = vx::engine::inspect_humanoid_mapping(sk, anim->humanoid_bone_overrides);
        vx::usize req_ok = 0, req_total = 0, mapped_count = 0, override_count = 0;
        for (const auto& m : mapping) {
            if (m.required) {
                ++req_total;
                if (m.joint_index >= 0) ++req_ok;
            }
            if (m.joint_index >= 0) ++mapped_count;
            if (m.overridden) ++override_count;
        }
        ui_ctx.label(std::format("必选 {}/{}  |  总映射 {}/{}  |  手动校正 {}",
                                 req_ok, req_total, mapped_count, mapping.size(), override_count),
                     req_ok == req_total ? vx::math::Color{0.34f, 0.96f, 0.48f, 1.0f}
                                         : vx::math::Color{1.0f, 0.42f, 0.36f, 1.0f});
        if (ui_ctx.button("应用映射并重新重定向")) {
            auto before = scene().to_json();
            auto res = vx::engine::reapply_motion_libraries(vfs(), *anim);
            if (!res) {
                anim_batch_status_ = res.error().format();
            } else {
                anim_thumb_cache_.asset_ptr = nullptr;
                anim_batch_status_ = std::format("已按当前映射重新重定向 {} 个动作片段", *res);
                push_scene_undo("应用骨骼映射校正", before);
            }
        }
        ui_ctx.same_line();
        if (ui_ctx.button("全部恢复自动") && !anim->humanoid_bone_overrides.empty()) {
            auto before = scene().to_json();
            anim->humanoid_bone_overrides.clear();
            anim_thumb_cache_.asset_ptr = nullptr;
            push_scene_undo("恢复自动骨骼映射", before);
        }
        if (!anim_batch_status_.empty()) {
            ui_ctx.label_wrapped(anim_batch_status_, {0.72f, 0.86f, 0.96f, 1.0f});
        }
        ui_ctx.separator();

        if (ui_ctx.begin_child("humanoid_map_list", {0.0f, 0.0f}, true)) {
            for (vx::usize i = 0; i < mapping.size(); ++i) {
                const auto& m = mapping[i];
                const vx::math::Color state_col = m.overridden
                                                      ? vx::math::Color{1.0f, 0.82f, 0.28f, 1.0f}
                                                      : (m.joint_index >= 0
                                                             ? vx::math::Color{0.34f, 0.94f, 0.56f, 1.0f}
                                                             : vx::math::Color{1.0f, 0.38f, 0.34f, 1.0f});
                ui_ctx.push_id(static_cast<vx::i32>(20000 + i));
                ui_ctx.label(std::format("{} {}", m.required ? "[必]" : "[选]", m.label_zh), state_col);
                if (ui_ctx.is_item_clicked(0) && m.joint_index >= 0) {
                    anim_selected_joint_ = m.joint_index;
                }
                ui_ctx.same_line(98.0f);
                const std::string auto_name = m.auto_joint_index >= 0
                                                  ? joint_display_name(sk, static_cast<vx::usize>(m.auto_joint_index))
                                                  : "未识别";
                const std::string preview = m.overridden
                                                ? joint_display_name(sk, static_cast<vx::usize>(m.joint_index))
                                                : std::format("自动 ({})", auto_name);
                ui_ctx.set_next_item_width(-1.0f);
                if (ui_ctx.begin_combo("##bone_ov", preview)) {
                    if (ui_ctx.selectable(std::format("自动 ({})", auto_name), !m.overridden)) {
                        auto before = scene().to_json();
                        anim->humanoid_bone_overrides.erase(std::string{m.key});
                        anim_thumb_cache_.asset_ptr = nullptr;
                        push_scene_undo("清除骨骼映射覆写", before);
                    }
                    for (vx::usize j = 0; j < sk.joints.size(); ++j) {
                        const std::string jn = joint_display_name(sk, j);
                        const bool is_cur = (m.overridden && m.joint_index == static_cast<vx::i32>(j));
                        if (ui_ctx.selectable(std::format("{}##j{}", jn, j), is_cur)) {
                            auto before = scene().to_json();
                            anim->humanoid_bone_overrides[std::string{m.key}] = jn;
                            anim_selected_joint_ = static_cast<vx::i32>(j);
                            anim_thumb_cache_.asset_ptr = nullptr;
                            push_scene_undo("修改骨骼映射校正", before);
                        }
                    }
                    ui_ctx.end_combo();
                }
                ui_ctx.pop_id();
            }
            ui_ctx.end_child();
        }
    } else if (anim_inspector_tab_ == 2) {
        if (anim->asset->clips.empty()) {
            ui_ctx.label("当前资产没有动画剪辑");
            ui_ctx.end_window();
            return;
        }
        anim->clip_index = std::min(anim->clip_index, anim->asset->clips.size() - 1u);
        if (anim_clip_rename_source_idx_ != anim->clip_index) {
            anim_clip_rename_buf_ = anim->asset->clips[anim->clip_index].name;
            anim_clip_rename_source_idx_ = anim->clip_index;
        }
        const auto& cur_clip = anim->asset->clips[anim->clip_index];
        ui_ctx.label(std::format("时长: {:.3f}s  |  通道: {}  |  关键帧: {}",
                                 cur_clip.duration, cur_clip.channels.size(), count_clip_keyframes(cur_clip)));
        ui_ctx.text_input("剪辑名称", anim_clip_rename_buf_);
        if (ui_ctx.button("应用重命名")) {
            const std::string clean = sanitize_clip_name(anim_clip_rename_buf_);
            if (!clean.empty() && clean != cur_clip.name) {
                auto before = scene().to_json();
                const std::string old_name = cur_clip.name;
                const std::string stable_id{vx::engine::clip_stable_id(cur_clip)};
                if (vx::engine::rename_animator_clip(*anim, anim->clip_index, clean)) {
                    if (auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(target)) {
                        for (int s = 0; s < static_cast<int>(kLocomotionBindLabels.size()); ++s) {
                            if (std::string* dst = locomotion_slot_ptr(*cc, s)) {
                                if (*dst == old_name || *dst == stable_id) *dst = stable_id;
                            }
                        }
                        if (cc->drive_animator) vx::engine::apply_character_locomotion(*anim, *cc);
                    }
                    if (auto* unit = scene().world().try_get<vx::engine::CombatantComponent>(target)) {
                        for (auto& weapon : unit->battle.weapons) {
                            for (auto& slot_name : weapon.clips) {
                                if (slot_name == old_name || slot_name == stable_id) slot_name = stable_id;
                            }
                        }
                    }
                    anim_clip_rename_source_idx_ = std::numeric_limits<vx::usize>::max();
                    push_scene_undo("重命名动画剪辑", before);
                }
            }
        }
        ui_ctx.same_line();
        if (ui_ctx.button("删除剪辑") && anim->asset->clips.size() > 1) {
            auto before = scene().to_json();
            const std::string del_name = anim->asset->clips[anim->clip_index].name;
            const std::string del_id{vx::engine::clip_stable_id(anim->asset->clips[anim->clip_index])};
            if (vx::engine::delete_animator_clip(*anim, anim->clip_index)) {
                if (auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(target)) {
                    for (int s = 0; s < static_cast<int>(kLocomotionBindLabels.size()); ++s) {
                        if (std::string* dst = locomotion_slot_ptr(*cc, s)) {
                            if (*dst == del_name || *dst == del_id) dst->clear();
                        }
                    }
                    if (cc->drive_animator) vx::engine::apply_character_locomotion(*anim, *cc);
                }
                if (auto* unit = scene().world().try_get<vx::engine::CombatantComponent>(target)) {
                    for (auto& weapon : unit->battle.weapons) {
                        for (auto& slot_name : weapon.clips) {
                            if (slot_name == del_name || slot_name == del_id) slot_name.clear();
                        }
                    }
                }
                anim_selected_event_ = -1;
                anim_clip_rename_source_idx_ = std::numeric_limits<vx::usize>::max();
                anim_thumb_cache_.asset_ptr = nullptr;
                push_scene_undo("删除动画剪辑", before);
            }
        }
        if (!anim->deleted_clip_ids.empty()) {
            if (ui_ctx.button(std::format("恢复已删除剪辑 ({})", anim->deleted_clip_ids.size()))) {
                auto before = scene().to_json();
                std::shared_ptr<vx::engine::SkeletonAsset> base_asset;
                if (anim->asset_path == "procedural:demo_beacon") {
                    base_asset = std::make_shared<vx::engine::SkeletonAsset>(vx::engine::make_demo_skinned_beacon());
                } else if (anim->asset_path == "procedural:demo_humanoid") {
                    base_asset = std::make_shared<vx::engine::SkeletonAsset>(vx::engine::make_demo_skinned_humanoid());
                } else if (anim->asset_path == "procedural:demo_combat_humanoid") {
                    base_asset = std::make_shared<vx::engine::SkeletonAsset>(vx::engine::make_demo_combat_humanoid());
                } else if (anim->asset_path.starts_with('/')) {
                    if (auto loaded = vx::engine::load_gltf_skinned_asset_cached_readonly(
                            vfs(), anim->asset_path, assets().model_cache_dir())) {
                        base_asset = std::make_shared<vx::engine::SkeletonAsset>(std::move(loaded->asset));
                    }
                }
                if (base_asset) {
                    auto result = vx::engine::restore_deleted_clips(vfs(), *anim, std::move(*base_asset));
                    if (!result) {
                        anim_batch_status_ = "恢复失败，已保留当前动画。" + result.error().format();
                    } else {
                        if (auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(target);
                            cc && cc->drive_animator) vx::engine::apply_character_locomotion(*anim, *cc);
                        vx::engine::advance_animator(*anim, 0.0f);
                        anim_selected_event_ = -1;
                        anim_clip_rename_source_idx_ = std::numeric_limits<vx::usize>::max();
                        anim_thumb_cache_.asset_ptr = nullptr;
                        anim_batch_status_ = "已恢复全部被删除的剪辑";
                        push_scene_undo("恢复已删除剪辑", before);
                    }
                } else {
                    anim_batch_status_ = "无法重新读取原始资产以恢复已删除剪辑";
                }
            }
        }

        ui_ctx.separator();
        ui_ctx.heading("动画事件");
        const auto& clip_ro = anim->asset->clips[anim->clip_index];
        const vx::f32 max_t = std::max(clip_ro.duration, 0.01f);
        anim_new_event_time_ = std::clamp(anim_new_event_time_, 0.0f, max_t);
        ui_ctx.text_input("事件名", anim_new_event_name_);
        ui_ctx.slider_float("触发时间", anim_new_event_time_, 0.0f, max_t, "%.3f s");
        if (ui_ctx.button("设为当前帧")) anim_new_event_time_ = std::clamp(anim->time_sec, 0.0f, max_t);
        ui_ctx.same_line();
        if (ui_ctx.button("+ 添加事件")) {
            const std::string ev_name = sanitize_clip_name(anim_new_event_name_);
            if (!ev_name.empty()) {
                auto before = scene().to_json();
                ensure_unique_skeleton_asset(*anim);
                vx::engine::ensure_clip_ids(anim->asset->clips);
                auto& clip = anim->asset->clips[anim->clip_index];
                clip.events.push_back({std::clamp(anim_new_event_time_, 0.0f, std::max(clip.duration, 0.0f)), ev_name});
                vx::engine::sort_animation_events(clip.events);
                anim->clip_event_overrides[std::string{vx::engine::clip_stable_id(clip)}] = clip.events;
                push_scene_undo("添加动画事件", before);
            }
        }

        if (ui_ctx.begin_child("anim_event_list", {0.0f, 0.0f}, true)) {
            if (anim->asset->clips[anim->clip_index].events.empty()) {
                ui_ctx.label("当前剪辑暂无事件", {0.66f, 0.72f, 0.78f, 1.0f});
            }
            const vx::usize ev_count = anim->asset->clips[anim->clip_index].events.size();
            for (vx::usize i = 0; i < ev_count; ++i) {
                const auto ev_copy = anim->asset->clips[anim->clip_index].events[i];
                ui_ctx.push_id(static_cast<vx::i32>(30000 + i));
                const bool sel = (anim_selected_event_ == static_cast<vx::i32>(i));
                if (ui_ctx.selectable(std::format("{:.3f}s  {}##ev{}", ev_copy.time_sec, ev_copy.name, i), sel)) {
                    anim_selected_event_ = static_cast<vx::i32>(i);
                    anim->playing = false;
                    anim->time_sec = ev_copy.time_sec;
                    vx::engine::evaluate_animation_ex(sk, anim->asset->clips[anim->clip_index], anim->time_sec,
                                                       anim->bone_palette, &anim->global_bone_poses);
                }
                if (sel) {
                    std::string edit_name = ev_copy.name;
                    vx::f32 edit_time = ev_copy.time_sec;
                    if (ui_ctx.text_input("名称", edit_name)) {
                        ensure_unique_skeleton_asset(*anim);
                        vx::engine::ensure_clip_ids(anim->asset->clips);
                        auto& clip = anim->asset->clips[anim->clip_index];
                        clip.events[i].name = edit_name;
                        anim->clip_event_overrides[std::string{vx::engine::clip_stable_id(clip)}] = clip.events;
                    }
                    if (ui_ctx.drag_float("时间(s)", edit_time, 0.005f, 0.0f, std::max(clip_ro.duration, 0.01f), "%.3f")) {
                        ensure_unique_skeleton_asset(*anim);
                        vx::engine::ensure_clip_ids(anim->asset->clips);
                        auto& clip = anim->asset->clips[anim->clip_index];
                        clip.events[i].time_sec = std::clamp(edit_time, 0.0f, std::max(clip.duration, 0.0f));
                        vx::engine::sort_animation_events(clip.events);
                        anim->clip_event_overrides[std::string{vx::engine::clip_stable_id(clip)}] = clip.events;
                    }
                    if (ui_ctx.button("删除该事件")) {
                        auto before = scene().to_json();
                        ensure_unique_skeleton_asset(*anim);
                        vx::engine::ensure_clip_ids(anim->asset->clips);
                        auto& clip = anim->asset->clips[anim->clip_index];
                        clip.events.erase(clip.events.begin() + static_cast<std::ptrdiff_t>(i));
                        anim->clip_event_overrides[std::string{vx::engine::clip_stable_id(clip)}] = clip.events;
                        anim_selected_event_ = -1;
                        push_scene_undo("删除动画事件", before);
                        ui_ctx.pop_id();
                        break;
                    }
                }
                ui_ctx.pop_id();
            }
            ui_ctx.end_child();
        }
    } else if (anim_inspector_tab_ == 4) {
        draw_anim_state_machine_inspector(ui_ctx, target, *anim);
    } else if (anim_inspector_tab_ == 5) {
        draw_anim_layers_inspector(ui_ctx, target, *anim);
    } else {
        // 选项卡 3：Blend Space 1D / 2D 可视化编辑与实时预览
        if (ui_ctx.button("+ 1D")) {
            auto before = scene().to_json();
            vx::engine::BlendSpace bs{};
            bs.name = std::format("Blend1D_{}", anim->blend_spaces.size() + 1);
            bs.type = vx::engine::BlendSpaceType::Blend1D;
            bs.param_x = "speed";
            bs.min_bounds = {0.0f, 0.0f};
            bs.max_bounds = {10.0f, 0.0f};
            if (!anim->asset->clips.empty()) {
                bs.samples.push_back({std::string{vx::engine::clip_stable_id(anim->asset->clips[0])}, {0.0f, 0.0f}, 1.0f, false});
            }
            anim->blend_spaces.push_back(std::move(bs));
            anim_selected_blend_space_ = static_cast<int>(anim->blend_spaces.size()) - 1;
            anim_blend_selected_sample_ = -1;
            push_scene_undo("新建 1D Blend Space", before);
        }
        ui_ctx.same_line(0.0f, 4.0f);
        if (ui_ctx.button("+ 2D")) {
            auto before = scene().to_json();
            vx::engine::BlendSpace bs{};
            bs.name = std::format("Blend2D_{}", anim->blend_spaces.size() + 1);
            bs.type = vx::engine::BlendSpaceType::Blend2D;
            bs.param_x = "move_x";
            bs.param_y = "move_y";
            bs.min_bounds = {-7.0f, -5.0f};
            bs.max_bounds = {7.0f, 10.0f};
            if (!anim->asset->clips.empty()) {
                bs.samples.push_back({std::string{vx::engine::clip_stable_id(anim->asset->clips[0])}, {0.0f, 0.0f}, 1.0f, false});
            }
            anim->blend_spaces.push_back(std::move(bs));
            anim_selected_blend_space_ = static_cast<int>(anim->blend_spaces.size()) - 1;
            anim_blend_selected_sample_ = -1;
            push_scene_undo("新建 2D Blend Space", before);
        }
        ui_ctx.same_line(0.0f, 4.0f);
        if (ui_ctx.button("自动生成") && !anim->asset->clips.empty()) {
            auto before = scene().to_json();
            vx::engine::CharacterControllerComponent tmp_cc{};
            const auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(target);
            const auto& use_cc = cc ? *cc : tmp_cc;
            const auto binds = vx::engine::resolve_locomotion_clips(*anim->asset, use_cc);
            auto bs = vx::engine::build_locomotion_blend_space(*anim->asset, binds, use_cc);
            int target_idx = -1;
            for (vx::usize i = 0; i < anim->blend_spaces.size(); ++i) {
                if (anim->blend_spaces[i].name == bs.name) {
                    anim->blend_spaces[i] = std::move(bs);
                    target_idx = static_cast<int>(i);
                    break;
                }
            }
            if (target_idx < 0) {
                target_idx = static_cast<int>(anim->blend_spaces.size());
                anim->blend_spaces.push_back(std::move(bs));
            }
            anim_selected_blend_space_ = target_idx;
            anim_blend_selected_sample_ = -1;
            anim_batch_status_ = "已自动生成 Locomotion Blend Space";
            push_scene_undo("自动生成 Blend Space", before);
        }

        if (anim->blend_spaces.empty()) {
            ui_ctx.label_wrapped("尚未创建 Blend Space，点击上方「自动生成」或「+ 1D / + 2D」。", {0.70f, 0.76f, 0.84f, 1.0f});
            ui_ctx.end_window();
            return;
        }

        anim_selected_blend_space_ = std::clamp(anim_selected_blend_space_, 0, static_cast<int>(anim->blend_spaces.size()) - 1);
        auto& bs = anim->blend_spaces[static_cast<vx::usize>(anim_selected_blend_space_)];

        ui_ctx.set_next_item_width(-64.0f);
        if (ui_ctx.begin_combo("##bs_select", std::format("{} ({})", bs.name, bs.type == vx::engine::BlendSpaceType::Blend2D ? "2D" : "1D"))) {
            for (vx::usize i = 0; i < anim->blend_spaces.size(); ++i) {
                const auto& item = anim->blend_spaces[i];
                if (ui_ctx.selectable(std::format("{} ({})##bs{}", item.name, item.type == vx::engine::BlendSpaceType::Blend2D ? "2D" : "1D", i),
                                      static_cast<int>(i) == anim_selected_blend_space_)) {
                    anim_selected_blend_space_ = static_cast<int>(i);
                    anim_blend_selected_sample_ = -1;
                }
            }
            ui_ctx.end_combo();
        }
        ui_ctx.same_line();
        if (ui_ctx.button("删除")) {
            auto before = scene().to_json();
            anim->blend_spaces.erase(anim->blend_spaces.begin() + anim_selected_blend_space_);
            anim_selected_blend_space_ = std::max(0, anim_selected_blend_space_ - 1);
            anim_blend_selected_sample_ = -1;
            if (anim->blend_spaces.empty()) anim_blend_preview_active_ = false;
            push_scene_undo("删除 Blend Space", before);
            ui_ctx.end_window();
            return;
        }

        ui_ctx.checkbox("启用实时预览", anim_blend_preview_active_);
        ui_ctx.same_line();
        ui_ctx.checkbox("步态相位同步", bs.phase_sync);
        ui_ctx.text_input("名称##bs_name", bs.name);
        ui_ctx.text_input("参数 X", bs.param_x);
        if (bs.type == vx::engine::BlendSpaceType::Blend2D) {
            ui_ctx.text_input("参数 Y", bs.param_y);
        }

        // 保证预览坐标处于边界内
        const vx::f32 min_x = bs.min_bounds.x;
        const vx::f32 max_x = std::max(min_x + 0.1f, bs.max_bounds.x);
        const vx::f32 min_y = bs.min_bounds.y;
        const vx::f32 max_y = std::max(min_y + 0.1f, bs.max_bounds.y);
        anim_blend_preview_pos_.x = std::clamp(anim_blend_preview_pos_.x, min_x, max_x);
        anim_blend_preview_pos_.y = std::clamp(anim_blend_preview_pos_.y, min_y, max_y);

        // 交互式 1D / 2D 混合画布
        const vx::math::Vec2 canvas_pos = ui_ctx.cursor_screen_pos();
        const vx::f32 canvas_w = std::max(160.0f, ui_ctx.content_region_avail().x - 8.0f);
        const vx::f32 canvas_h = (bs.type == vx::engine::BlendSpaceType::Blend2D) ? 170.0f : 58.0f;
        const vx::math::Vec2 mouse = ui_ctx.mouse_pos();
        ui_ctx.push_button_colors({0.08f, 0.10f, 0.13f, 1.0f}, {0.09f, 0.11f, 0.14f, 1.0f}, {0.10f, 0.12f, 0.16f, 1.0f});
        ui_ctx.button("##bs_canvas", {canvas_w, canvas_h});
        ui_ctx.pop_button_colors();
        if (ui_ctx.is_item_hovered() && ui_ctx.is_mouse_clicked(0)) {
            anim_blend_dragging_ = true;
            anim_blend_preview_active_ = true;
        }
        if (!ui_ctx.is_mouse_down(0)) anim_blend_dragging_ = false;
        if (anim_blend_dragging_) {
            const vx::f32 fx = std::clamp((mouse.x - canvas_pos.x - 12.0f) / std::max(1.0f, canvas_w - 24.0f), 0.0f, 1.0f);
            anim_blend_preview_pos_.x = min_x + fx * (max_x - min_x);
            if (bs.type == vx::engine::BlendSpaceType::Blend2D) {
                const vx::f32 fy = 1.0f - std::clamp((mouse.y - canvas_pos.y - 12.0f) / std::max(1.0f, canvas_h - 24.0f), 0.0f, 1.0f);
                anim_blend_preview_pos_.y = min_y + fy * (max_y - min_y);
            }
        }

        const auto live_weights = vx::engine::compute_blend_space_weights(*anim->asset, bs, anim_blend_preview_pos_);
        auto weight_for_sample = [&](vx::usize si) -> vx::f32 {
            for (const auto& lw : live_weights) {
                if (lw.sample_index == si) return lw.weight;
            }
            return 0.0f;
        };
        auto to_canvas = [&](vx::math::Vec2 p) -> vx::math::Vec2 {
            const vx::f32 fx = (p.x - min_x) / std::max(1e-4f, max_x - min_x);
            if (bs.type == vx::engine::BlendSpaceType::Blend1D) {
                return {canvas_pos.x + 12.0f + fx * (canvas_w - 24.0f), canvas_pos.y + canvas_h * 0.5f};
            }
            const vx::f32 fy = (p.y - min_y) / std::max(1e-4f, max_y - min_y);
            return {canvas_pos.x + 12.0f + fx * (canvas_w - 24.0f),
                    canvas_pos.y + 12.0f + (1.0f - fy) * (canvas_h - 24.0f)};
        };

        if (bs.type == vx::engine::BlendSpaceType::Blend1D) {
            ui_ctx.draw_line({canvas_pos.x + 12.0f, canvas_pos.y + canvas_h * 0.5f},
                             {canvas_pos.x + canvas_w - 12.0f, canvas_pos.y + canvas_h * 0.5f},
                             {0.42f, 0.50f, 0.62f, 1.0f}, 2.0f);
        } else {
            const auto origin_pt = to_canvas({0.0f, 0.0f});
            ui_ctx.draw_line({canvas_pos.x + 12.0f, origin_pt.y}, {canvas_pos.x + canvas_w - 12.0f, origin_pt.y},
                             {0.28f, 0.34f, 0.44f, 0.9f}, 1.0f);
            ui_ctx.draw_line({origin_pt.x, canvas_pos.y + 12.0f}, {origin_pt.x, canvas_pos.y + canvas_h - 12.0f},
                             {0.28f, 0.34f, 0.44f, 0.9f}, 1.0f);
        }
        for (vx::usize i = 0; i < bs.samples.size(); ++i) {
            const auto& s = bs.samples[i];
            const auto pt = to_canvas(s.position);
            const vx::f32 w = weight_for_sample(i);
            const vx::math::Color col = (w > 0.01f)
                                            ? vx::math::Color{0.28f + 0.72f * w, 0.88f, 0.48f * (1.0f - 0.5f * w), 1.0f}
                                            : vx::math::Color{0.52f, 0.62f, 0.74f, 0.9f};
            ui_ctx.draw_circle_filled(pt, 4.0f + 4.0f * w, col, 10);
            const auto ci = vx::engine::find_clip_index(*anim->asset, s.clip_id);
            const std::string lbl = ci ? anim->asset->clips[*ci].name : s.clip_id;
            ui_ctx.draw_text_at({pt.x + 6.0f, pt.y - 14.0f}, lbl, col);
        }
        const auto cur_pt = to_canvas(anim_blend_preview_pos_);
        ui_ctx.draw_line({cur_pt.x - 7.0f, cur_pt.y}, {cur_pt.x + 7.0f, cur_pt.y}, {1.0f, 0.58f, 0.16f, 1.0f}, 2.0f);
        ui_ctx.draw_line({cur_pt.x, cur_pt.y - 7.0f}, {cur_pt.x, cur_pt.y + 7.0f}, {1.0f, 0.58f, 0.16f, 1.0f}, 2.0f);

        ui_ctx.label(std::format("坐标 ({:.2f}, {:.2f})  |  相位 {:.2f}",
                                 anim_blend_preview_pos_.x, anim_blend_preview_pos_.y, anim->blend_phase));
        for (const auto& lw : live_weights) {
            if (lw.clip_index >= anim->asset->clips.size()) continue;
            ui_ctx.progress_bar(lw.weight,
                                std::format("{}  {:.0f}%", anim->asset->clips[lw.clip_index].name, lw.weight * 100.0f),
                                15.0f);
        }

        ui_ctx.separator();
        if (ui_ctx.button("+ 添加当前剪辑采样点") && anim->clip_index < anim->asset->clips.size()) {
            auto before = scene().to_json();
            bs.samples.push_back({
                std::string{vx::engine::clip_stable_id(anim->asset->clips[anim->clip_index])},
                anim_blend_preview_pos_,
                1.0f,
                true,
            });
            anim_blend_selected_sample_ = static_cast<int>(bs.samples.size()) - 1;
            push_scene_undo("添加 Blend Space 采样点", before);
        }

        if (ui_ctx.begin_child("bs_sample_list", {0.0f, 0.0f}, true)) {
            for (vx::usize i = 0; i < bs.samples.size(); ++i) {
                auto& s = bs.samples[i];
                const auto ci = vx::engine::find_clip_index(*anim->asset, s.clip_id);
                const std::string cname = ci ? anim->asset->clips[*ci].name : s.clip_id;
                ui_ctx.push_id(static_cast<vx::i32>(50000 + i));
                const bool sel = (anim_blend_selected_sample_ == static_cast<int>(i));
                if (ui_ctx.selectable(std::format("{}  ({:.2f}, {:.2f})##bss{}", cname, s.position.x, s.position.y, i), sel)) {
                    anim_blend_selected_sample_ = static_cast<int>(i);
                }
                if (sel) {
                    ui_ctx.drag_float("X##bss_x", s.position.x, 0.1f, -30.0f, 30.0f, "%.2f");
                    if (bs.type == vx::engine::BlendSpaceType::Blend2D) {
                        ui_ctx.drag_float("Y##bss_y", s.position.y, 0.1f, -30.0f, 30.0f, "%.2f");
                    }
                    ui_ctx.drag_float("速率##bss_sp", s.speed_scale, 0.05f, 0.1f, 3.0f, "%.2f");
                    ui_ctx.checkbox("参与相位同步", s.sync_phase);
                    if (ui_ctx.button("删除采样点")) {
                        auto before = scene().to_json();
                        bs.samples.erase(bs.samples.begin() + static_cast<std::ptrdiff_t>(i));
                        anim_blend_selected_sample_ = -1;
                        push_scene_undo("删除 Blend Space 采样点", before);
                        ui_ctx.pop_id();
                        break;
                    }
                }
                ui_ctx.pop_id();
            }
            ui_ctx.end_child();
        }
    }

    ui_ctx.end_window();
}

void VitaminXEditorApp::draw_anim_state_machine_inspector(
    vx::ui::UiContext& ui_ctx,
    vx::ecs::Entity target,
    vx::engine::AnimatorComponent& anim) {
    auto& sm = anim.state_machine;
    auto compare_label = [](vx::engine::TransitionCompare c) -> const char* {
        switch (c) {
        case vx::engine::TransitionCompare::FloatGreater: return "Float >";
        case vx::engine::TransitionCompare::FloatLess: return "Float <";
        case vx::engine::TransitionCompare::FloatGreaterEqual: return "Float >=";
        case vx::engine::TransitionCompare::FloatLessEqual: return "Float <=";
        case vx::engine::TransitionCompare::OnClipFinished: return "剪辑播放完毕";
        case vx::engine::TransitionCompare::BoolOrTrigger:
        default: return "Bool / Trigger";
        }
    };

    if (ui_ctx.button("打开节点图")) anim_bottom_mode_ = 1;
    ui_ctx.same_line(0.0f, 4.0f);
    if (ui_ctx.tool_button(anim_sm_live_test_ ? "停止试跑" : "实时试跑", anim_sm_live_test_)) {
        anim_sm_live_test_ = !anim_sm_live_test_;
        if (anim_sm_live_test_ && !sm.states.empty()) sm.active = true;
    }
    ui_ctx.same_line(0.0f, 4.0f);
    if (ui_ctx.button("自动排布")) {
        auto before = scene().to_json();
        sm.auto_layout_editor_nodes();
        push_scene_undo("自动排布状态机节点", before);
    }
    ui_ctx.checkbox("启用状态机", sm.active);
    ui_ctx.same_line();
    ui_ctx.label(std::format("状态 {} / 转移 {}", sm.states.size(), sm.transitions.size()));

    if (ui_ctx.button("+ 状态")) {
        auto before = scene().to_json();
        vx::engine::AnimationState st{};
        st.name = std::format("State_{}", sm.states.size() + 1);
        if (anim.asset && !anim.asset->clips.empty()) {
            st.clip_index = std::min(anim.clip_index, anim.asset->clips.size() - 1u);
            st.clip_id = std::string{vx::engine::clip_stable_id(anim.asset->clips[st.clip_index])};
        } else {
            st.clip_index = 0u;
        }
        st.editor_pos = {60.0f + static_cast<vx::f32>(sm.states.size() % 4) * 190.0f,
                         50.0f + static_cast<vx::f32>(sm.states.size() / 4) * 110.0f};
        st.has_editor_pos = true;
        sm.add_state(std::move(st));
        anim_sm_selected_state_ = static_cast<int>(sm.states.size()) - 1;
        anim_sm_selected_transition_ = -1;
        push_scene_undo("添加状态机节点", before);
    }
    ui_ctx.same_line(0.0f, 4.0f);
    if (ui_ctx.button("从角色模板生成") && anim.asset) {
        auto before = scene().to_json();
        vx::engine::CharacterControllerComponent tmp_cc{};
        const auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(target);
        vx::engine::apply_character_locomotion(anim, cc ? *cc : tmp_cc);
        sm.auto_layout_editor_nodes();
        anim_sm_selected_state_ = sm.states.empty() ? -1 : 0;
        anim_sm_selected_transition_ = -1;
        push_scene_undo("生成角色状态机模板", before);
    }

    ui_ctx.separator();

    // 选中状态编辑
    if (anim_sm_selected_state_ >= 0 && static_cast<vx::usize>(anim_sm_selected_state_) < sm.states.size()) {
        const auto si = static_cast<vx::usize>(anim_sm_selected_state_);
        auto& st = sm.states[si];
        ui_ctx.heading(std::format("状态节点: {}", st.name));
        std::string edit_name = st.name;
        if (ui_ctx.text_input("状态名称", edit_name) && edit_name != st.name) {
            auto before = scene().to_json();
            if (sm.rename_state(si, edit_name)) {
                push_scene_undo("重命名状态机节点", before);
            }
        }
        bool use_bs = (st.blend_space_index >= 0);
        if (ui_ctx.checkbox("使用 Blend Space", use_bs)) {
            st.blend_space_index = (use_bs && !anim.blend_spaces.empty()) ? 0 : -1;
        }
        if (use_bs && !anim.blend_spaces.empty()) {
            const int cur_bs = std::clamp(st.blend_space_index, 0, static_cast<int>(anim.blend_spaces.size()) - 1);
            st.blend_space_index = cur_bs;
            if (ui_ctx.begin_combo("混合空间", anim.blend_spaces[static_cast<vx::usize>(cur_bs)].name)) {
                for (vx::usize bi = 0; bi < anim.blend_spaces.size(); ++bi) {
                    if (ui_ctx.selectable(anim.blend_spaces[bi].name, static_cast<int>(bi) == cur_bs)) {
                        st.blend_space_index = static_cast<int>(bi);
                    }
                }
                ui_ctx.end_combo();
            }
        } else if (anim.asset && !anim.asset->clips.empty()) {
            const vx::usize cur_ci = vx::engine::resolve_state_clip_index(*anim.asset, st);
            if (ui_ctx.begin_combo("绑定剪辑", anim.asset->clips[cur_ci].name)) {
                for (vx::usize ci = 0; ci < anim.asset->clips.size(); ++ci) {
                    if (ui_ctx.selectable(std::format("{}##smc{}", anim.asset->clips[ci].name, ci), ci == cur_ci)) {
                        st.clip_index = ci;
                        st.clip_id = std::string{vx::engine::clip_stable_id(anim.asset->clips[ci])};
                    }
                }
                ui_ctx.end_combo();
            }
        }
        ui_ctx.drag_float("播放速率##sm_sp", st.speed, 0.05f, 0.05f, 4.0f, "%.2f");
        ui_ctx.checkbox("循环播放##sm_lp", st.looping);
        ui_ctx.same_line();
        ui_ctx.checkbox("Root Motion", st.root_motion);
        if (ui_ctx.button("设为当前状态")) {
            sm.current_state = si;
            anim.speed = st.speed;
            anim.looping = st.looping;
            anim.root_motion_enabled = st.root_motion;
            anim.has_prev_root_pos_ = false;
            const vx::usize target_clip = anim.asset ? vx::engine::resolve_state_clip_index(*anim.asset, st) : st.clip_index;
            st.clip_index = target_clip;
            anim.crossfade_to(target_clip, 0.12f);
        }
        ui_ctx.same_line(0.0f, 4.0f);
        if (ui_ctx.button("删除状态")) {
            auto before = scene().to_json();
            sm.remove_state(si);
            anim_sm_selected_state_ = -1;
            anim_sm_selected_transition_ = -1;
            push_scene_undo("删除状态机节点", before);
        }
    } else if (anim_sm_selected_transition_ >= 0 &&
               static_cast<vx::usize>(anim_sm_selected_transition_) < sm.transitions.size()) {
        const auto ti = static_cast<vx::usize>(anim_sm_selected_transition_);
        auto& tr = sm.transitions[ti];
        ui_ctx.heading(std::format("转移: {} -> {}", tr.from_state.empty() ? "*" : tr.from_state, tr.to_state));
        ui_ctx.text_input("起点(支持*)", tr.from_state);
        ui_ctx.text_input("终点", tr.to_state);
        if (ui_ctx.begin_combo("条件类型", compare_label(tr.compare))) {
            for (int ci = 0; ci <= static_cast<int>(vx::engine::TransitionCompare::OnClipFinished); ++ci) {
                const auto cmp = static_cast<vx::engine::TransitionCompare>(ci);
                if (ui_ctx.selectable(compare_label(cmp), cmp == tr.compare)) {
                    tr.compare = cmp;
                }
            }
            ui_ctx.end_combo();
        }
        if (tr.compare != vx::engine::TransitionCompare::OnClipFinished) {
            ui_ctx.text_input("参数名", tr.condition_param);
            if (tr.compare == vx::engine::TransitionCompare::BoolOrTrigger) {
                ui_ctx.checkbox("Trigger 一次性", tr.is_trigger);
                if (!tr.is_trigger) {
                    ui_ctx.same_line();
                    ui_ctx.checkbox("期望为真", tr.expected_value);
                }
            } else {
                ui_ctx.drag_float("阈值", tr.threshold, 0.05f, -50.0f, 50.0f, "%.2f");
            }
        }
        ui_ctx.drag_float("混合时长(s)", tr.blend_duration, 0.01f, 0.0f, 2.0f, "%.2f");
        ui_ctx.checkbox("启用退出时间", tr.has_exit_time);
        if (tr.has_exit_time) {
            ui_ctx.slider_float("退出进度", tr.exit_time_normalized, 0.0f, 1.0f, "%.2f");
        }
        ui_ctx.slider_int("打断优先级", tr.priority, -10, 100);
        ui_ctx.checkbox("允许打断当前混合", tr.can_interrupt);

        if (ui_ctx.collapsing_header(std::format("额外 AND 条件 ({})", tr.extra_conditions.size()), true)) {
            if (ui_ctx.button("+ 添加条件")) {
                tr.extra_conditions.push_back({"grounded", vx::engine::TransitionCompare::BoolOrTrigger, true, false, 0.0f});
            }
            for (vx::usize ei = 0; ei < tr.extra_conditions.size(); ++ei) {
                auto& ec = tr.extra_conditions[ei];
                ui_ctx.push_id(static_cast<vx::i32>(62000 + ei));
                ui_ctx.text_input("参数##ecp", ec.param);
                if (ui_ctx.begin_combo("比较##ecc", compare_label(ec.compare))) {
                    for (int ci = 0; ci <= static_cast<int>(vx::engine::TransitionCompare::OnClipFinished); ++ci) {
                        const auto cmp = static_cast<vx::engine::TransitionCompare>(ci);
                        if (ui_ctx.selectable(compare_label(cmp), cmp == ec.compare)) ec.compare = cmp;
                    }
                    ui_ctx.end_combo();
                }
                if (ec.compare == vx::engine::TransitionCompare::BoolOrTrigger) {
                    ui_ctx.checkbox("Trigger##ect", ec.is_trigger);
                    if (!ec.is_trigger) {
                        ui_ctx.same_line();
                        ui_ctx.checkbox("为真##ece", ec.expected_value);
                    }
                } else if (ec.compare != vx::engine::TransitionCompare::OnClipFinished) {
                    ui_ctx.drag_float("阈值##ecth", ec.threshold, 0.05f, -50.0f, 50.0f, "%.2f");
                }
                if (ui_ctx.button("移除")) {
                    tr.extra_conditions.erase(tr.extra_conditions.begin() + static_cast<std::ptrdiff_t>(ei));
                    ui_ctx.pop_id();
                    break;
                }
                ui_ctx.pop_id();
            }
        }
        if (ui_ctx.button("删除该转移")) {
            auto before = scene().to_json();
            sm.transitions.erase(sm.transitions.begin() + static_cast<std::ptrdiff_t>(ti));
            anim_sm_selected_transition_ = -1;
            push_scene_undo("删除状态机转移", before);
        }
    } else {
        ui_ctx.label_wrapped("在底部「状态机图」中点击节点或连线进行编辑；从节点右侧圆点拖拽到其他节点即可连线。",
                             {0.70f, 0.76f, 0.84f, 1.0f});
    }

    ui_ctx.separator();
    if (ui_ctx.collapsing_header("状态机参数调试台", true)) {
        ui_ctx.set_next_item_width(120.0f);
        ui_ctx.text_input("##new_sm_param", anim_sm_new_param_name_);
        ui_ctx.same_line(0.0f, 3.0f);
        const char* types[] = {"Bool", "Float", "Trig"};
        ui_ctx.set_next_item_width(60.0f);
        if (ui_ctx.begin_combo("##new_sm_type", types[std::clamp(anim_sm_new_param_type_, 0, 2)])) {
            for (int ti = 0; ti < 3; ++ti) {
                if (ui_ctx.selectable(types[ti], anim_sm_new_param_type_ == ti)) anim_sm_new_param_type_ = ti;
            }
            ui_ctx.end_combo();
        }
        ui_ctx.same_line(0.0f, 3.0f);
        if (ui_ctx.button("+ 添加") && !anim_sm_new_param_name_.empty()) {
            if (anim_sm_new_param_type_ == 0) sm.set_bool(anim_sm_new_param_name_, false);
            else if (anim_sm_new_param_type_ == 1) sm.set_float(anim_sm_new_param_name_, 0.0f);
            else sm.fire_trigger(anim_sm_new_param_name_);
        }

        if (ui_ctx.begin_child("sm_params_list", {0.0f, 160.0f}, true)) {
            std::vector<std::string> bkeys;
            for (const auto& [k, _] : sm.bool_params) bkeys.push_back(k);
            std::sort(bkeys.begin(), bkeys.end());
            for (const auto& k : bkeys) {
                bool v = sm.bool_params[k];
                if (ui_ctx.checkbox(std::format("{} [B]", k), v)) {
                    sm.bool_params[k] = v;
                }
            }
            std::vector<std::string> fkeys;
            for (const auto& [k, _] : sm.float_params) fkeys.push_back(k);
            std::sort(fkeys.begin(), fkeys.end());
            for (const auto& k : fkeys) {
                vx::f32 v = sm.float_params[k];
                if (ui_ctx.drag_float(std::format("{} [F]", k), v, 0.1f, -20.0f, 20.0f, "%.2f")) {
                    sm.float_params[k] = v;
                }
            }
            for (const char* trig : {"jump", "attack", "hit"}) {
                if (ui_ctx.button(std::format("触发 {}", trig))) {
                    sm.fire_trigger(trig);
                    anim_sm_live_test_ = true;
                    sm.active = true;
                }
                ui_ctx.same_line(0.0f, 4.0f);
            }
            ui_ctx.label("");
            ui_ctx.end_child();
        }
    }
}

void VitaminXEditorApp::draw_anim_state_machine_canvas(
    vx::ui::UiContext& ui_ctx,
    vx::ecs::Entity target,
    vx::engine::AnimatorComponent& anim) {
    auto& sm = anim.state_machine;
    if (!sm.states.empty()) {
        bool any_missing = false;
        for (const auto& s : sm.states) {
            if (!s.has_editor_pos) { any_missing = true; break; }
        }
        if (any_missing) sm.auto_layout_editor_nodes();
    }

    if (ui_ctx.button("+ 状态##smc_add")) {
        auto before = scene().to_json();
        vx::engine::AnimationState st{};
        st.name = std::format("State_{}", sm.states.size() + 1);
        if (anim.asset && !anim.asset->clips.empty()) {
            st.clip_index = std::min(anim.clip_index, anim.asset->clips.size() - 1u);
            st.clip_id = std::string{vx::engine::clip_stable_id(anim.asset->clips[st.clip_index])};
        } else {
            st.clip_index = 0u;
        }
        st.editor_pos = {60.0f + static_cast<vx::f32>(sm.states.size() % 4) * 200.0f,
                         50.0f + static_cast<vx::f32>(sm.states.size() / 4) * 110.0f};
        st.has_editor_pos = true;
        sm.add_state(std::move(st));
        anim_sm_selected_state_ = static_cast<int>(sm.states.size()) - 1;
        anim_sm_selected_transition_ = -1;
        anim_inspector_tab_ = 4;
        push_scene_undo("添加状态机节点", before);
    }
    ui_ctx.same_line(0.0f, 4.0f);
    if (ui_ctx.button("从角色模板生成##smc_tpl") && anim.asset) {
        auto before = scene().to_json();
        vx::engine::CharacterControllerComponent tmp_cc{};
        const auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(target);
        vx::engine::apply_character_locomotion(anim, cc ? *cc : tmp_cc);
        sm.auto_layout_editor_nodes();
        anim_sm_selected_state_ = sm.states.empty() ? -1 : 0;
        anim_sm_selected_transition_ = -1;
        anim_inspector_tab_ = 4;
        push_scene_undo("生成角色状态机模板", before);
    }
    ui_ctx.same_line(0.0f, 4.0f);
    if (ui_ctx.button("自动排布##smc_lay")) {
        auto before = scene().to_json();
        sm.auto_layout_editor_nodes();
        push_scene_undo("自动排布状态机节点", before);
    }
    ui_ctx.same_line(0.0f, 4.0f);
    if (ui_ctx.tool_button(anim_sm_live_test_ ? "停止试跑" : "实时试跑", anim_sm_live_test_)) {
        anim_sm_live_test_ = !anim_sm_live_test_;
        if (anim_sm_live_test_ && !sm.states.empty()) sm.active = true;
    }
    ui_ctx.same_line(0.0f, 8.0f);
    ui_ctx.set_next_item_width(86.0f);
    ui_ctx.slider_float("缩放##smz", anim_sm_zoom_, 0.5f, 1.8f, "%.1fx");
    ui_ctx.same_line(0.0f, 8.0f);
    ui_ctx.label(std::format("当前: {}  |  中键/右键拖动画布，节点右圆点拖向目标创建转移",
                             sm.states.empty() ? "(空)" : sm.current_state_name()),
                 {0.72f, 0.80f, 0.90f, 1.0f});

    const auto avail = ui_ctx.content_region_avail();
    const vx::f32 canvas_w = std::max(240.0f, avail.x - 4.0f);
    const vx::f32 canvas_h = std::max(100.0f, avail.y - 4.0f);
    const vx::math::Vec2 origin = ui_ctx.cursor_screen_pos();
    const vx::math::Vec2 mouse = ui_ctx.mouse_pos();

    ui_ctx.push_button_colors({0.07f, 0.08f, 0.11f, 1.0f}, {0.07f, 0.08f, 0.11f, 1.0f}, {0.07f, 0.08f, 0.11f, 1.0f});
    ui_ctx.button("##sm_graph_canvas", {canvas_w, canvas_h});
    ui_ctx.pop_button_colors();
    const bool canvas_hovered = ui_ctx.is_item_hovered();

    if (canvas_hovered && (ui_ctx.is_mouse_clicked(1) || ui_ctx.is_mouse_clicked(2))) {
        anim_sm_panning_ = true;
    }
    if (!ui_ctx.is_mouse_down(1) && !ui_ctx.is_mouse_down(2)) anim_sm_panning_ = false;
    if (anim_sm_panning_) {
        const auto d = ui_ctx.mouse_delta();
        anim_sm_pan_.x += d.x;
        anim_sm_pan_.y += d.y;
    }

    auto to_screen = [&](vx::math::Vec2 p) -> vx::math::Vec2 {
        return {origin.x + anim_sm_pan_.x + p.x * anim_sm_zoom_,
                origin.y + anim_sm_pan_.y + p.y * anim_sm_zoom_};
    };
    auto to_world = [&](vx::math::Vec2 sp) -> vx::math::Vec2 {
        return {(sp.x - origin.x - anim_sm_pan_.x) / std::max(0.1f, anim_sm_zoom_),
                (sp.y - origin.y - anim_sm_pan_.y) / std::max(0.1f, anim_sm_zoom_)};
    };

    // 背景网格
    const vx::f32 grid = 40.0f * anim_sm_zoom_;
    if (grid >= 16.0f) {
        for (vx::f32 gx = std::fmod(anim_sm_pan_.x, grid); gx < canvas_w; gx += grid) {
            ui_ctx.draw_line({origin.x + gx, origin.y}, {origin.x + gx, origin.y + canvas_h},
                             {0.14f, 0.17f, 0.22f, 0.55f}, 1.0f);
        }
        for (vx::f32 gy = std::fmod(anim_sm_pan_.y, grid); gy < canvas_h; gy += grid) {
            ui_ctx.draw_line({origin.x, origin.y + gy}, {origin.x + canvas_w, origin.y + gy},
                             {0.14f, 0.17f, 0.22f, 0.55f}, 1.0f);
        }
    }

    const vx::math::Vec2 node_sz{168.0f * anim_sm_zoom_, 62.0f * anim_sm_zoom_};
    auto find_state_idx = [&](std::string_view name) -> int {
        for (vx::usize i = 0; i < sm.states.size(); ++i) {
            if (sm.states[i].name == name) return static_cast<int>(i);
        }
        return -1;
    };

    // 绘制有向转移连线（支持双向错位与中点拾取）
    int clicked_tr = -1;
    for (vx::usize ti = 0; ti < sm.transitions.size(); ++ti) {
        const auto& tr = sm.transitions[ti];
        const int fi = find_state_idx(tr.from_state);
        const int bi = find_state_idx(tr.to_state);
        if (fi < 0 || bi < 0 || fi == bi) continue;
        const auto& s_from = sm.states[static_cast<vx::usize>(fi)];
        const auto& s_to = sm.states[static_cast<vx::usize>(bi)];
        const vx::math::Vec2 a = to_screen(s_from.editor_pos) + vx::math::Vec2{node_sz.x * 0.5f, node_sz.y * 0.5f};
        const vx::math::Vec2 b = to_screen(s_to.editor_pos) + vx::math::Vec2{node_sz.x * 0.5f, node_sz.y * 0.5f};
        const vx::math::Vec2 d = b - a;
        const vx::f32 len = std::max(1.0f, vx::math::length(d));
        const vx::math::Vec2 dir{d.x / len, d.y / len};
        const vx::math::Vec2 perp{-dir.y, dir.x};
        const vx::f32 offset = 6.0f * anim_sm_zoom_;
        const vx::math::Vec2 p0 = a + perp * offset;
        const vx::math::Vec2 p1 = b + perp * offset;
        const bool sel = (anim_sm_selected_transition_ == static_cast<int>(ti));
        const vx::math::Color col = sel ? vx::math::Color{1.0f, 0.78f, 0.24f, 1.0f}
                                        : vx::math::Color{0.56f, 0.66f, 0.80f, 0.85f};
        ui_ctx.draw_line(p0, p1, col, sel ? 2.6f : 1.5f);

        const vx::math::Vec2 mid = (p0 + p1) * 0.5f;
        const vx::f32 ah = 7.0f * anim_sm_zoom_;
        ui_ctx.draw_triangle_filled(mid + dir * ah,
                                    mid - dir * (ah * 0.7f) + perp * (ah * 0.55f),
                                    mid - dir * (ah * 0.7f) - perp * (ah * 0.55f),
                                    col);
        if (sel || sm.transitions.size() <= 24) {
            std::string lbl = tr.condition_param;
            if (tr.compare == vx::engine::TransitionCompare::OnClipFinished) lbl = "Done";
            else if (tr.has_exit_time && lbl.empty()) lbl = std::format("Exit {:.0f}%", tr.exit_time_normalized * 100.0f);
            if (tr.priority != 0) lbl += std::format(" P{}", tr.priority);
            if (!lbl.empty()) {
                ui_ctx.draw_text_at({mid.x + 4.0f, mid.y - 12.0f}, lbl, col);
            }
        }
        if (canvas_hovered && ui_ctx.is_mouse_clicked(0) &&
            vx::math::length(mouse - mid) <= 12.0f * anim_sm_zoom_) {
            clicked_tr = static_cast<int>(ti);
        }
    }

    // 正在拖拽的新连线预览
    if (anim_sm_connect_from_ >= 0 && static_cast<vx::usize>(anim_sm_connect_from_) < sm.states.size()) {
        const auto& sf = sm.states[static_cast<vx::usize>(anim_sm_connect_from_)];
        const auto port = to_screen(sf.editor_pos) + vx::math::Vec2{node_sz.x, node_sz.y * 0.5f};
        ui_ctx.draw_line(port, mouse, {1.0f, 0.72f, 0.22f, 1.0f}, 2.2f);
    }

    // 交互与绘制状态节点
    int hit_node = -1;
    int hit_port = -1;
    for (vx::usize si = 0; si < sm.states.size(); ++si) {
        const auto& st = sm.states[si];
        const vx::math::Vec2 pmin = to_screen(st.editor_pos);
        const vx::math::Vec2 pmax = pmin + node_sz;
        const vx::math::Vec2 port = {pmax.x, pmin.y + node_sz.y * 0.5f};
        const bool is_cur = (sm.active && sm.current_state == si);
        const bool is_sel = (anim_sm_selected_state_ == static_cast<int>(si));
        const bool is_bs = (st.blend_space_index >= 0 &&
                            static_cast<vx::usize>(st.blend_space_index) < anim.blend_spaces.size());

        if (canvas_hovered && vx::math::length(mouse - port) <= 10.0f * anim_sm_zoom_) {
            hit_port = static_cast<int>(si);
        } else if (canvas_hovered &&
                   mouse.x >= pmin.x && mouse.x <= pmax.x &&
                   mouse.y >= pmin.y && mouse.y <= pmax.y) {
            hit_node = static_cast<int>(si);
        }

        const vx::math::Color bg = is_cur ? vx::math::Color{0.14f, 0.26f, 0.20f, 0.96f}
                                          : (is_bs ? vx::math::Color{0.14f, 0.19f, 0.28f, 0.95f}
                                                   : vx::math::Color{0.15f, 0.16f, 0.19f, 0.95f});
        const vx::math::Color border = is_sel ? vx::math::Color{1.0f, 0.78f, 0.24f, 1.0f}
                                              : (is_cur ? vx::math::Color{0.28f, 0.90f, 0.48f, 1.0f}
                                                        : vx::math::Color{0.38f, 0.44f, 0.54f, 0.95f});
        ui_ctx.draw_rect_filled(pmin, pmax, bg, 6.0f);
        ui_ctx.draw_rect(pmin, pmax, border, 6.0f, (is_sel || is_cur) ? 2.2f : 1.2f);
        std::string title = st.name;
        if (st.root_motion) title += " [RM]";
        ui_ctx.draw_text_at({pmin.x + 8.0f, pmin.y + 8.0f}, title,
                            is_cur ? vx::math::Color{0.62f, 1.0f, 0.72f, 1.0f}
                                   : vx::math::Color{0.92f, 0.94f, 0.98f, 1.0f});
        std::string sub;
        if (is_bs) {
            sub = std::format("[BS] {}", anim.blend_spaces[static_cast<vx::usize>(st.blend_space_index)].name);
        } else if (anim.asset && !anim.asset->clips.empty()) {
            const vx::usize ci = vx::engine::resolve_state_clip_index(*anim.asset, st);
            sub = anim.asset->clips[ci].name;
        }
        if (sub.size() > 20) sub.resize(20);
        ui_ctx.draw_text_at({pmin.x + 8.0f, pmin.y + 28.0f}, sub, {0.68f, 0.74f, 0.84f, 0.95f});

        // 当前运行状态进度条
        if (is_cur && anim.asset && !anim.asset->clips.empty()) {
            const vx::f32 frac = is_bs ? anim.blend_phase
                                       : vx::math::saturate(anim.time_sec / std::max(anim.asset->clips[std::min(anim.clip_index, anim.asset->clips.size() - 1u)].duration, 1e-4f));
            const vx::f32 bar_y = pmax.y - 8.0f;
            ui_ctx.draw_rect_filled({pmin.x + 8.0f, bar_y}, {pmax.x - 8.0f, bar_y + 4.0f}, {0.08f, 0.12f, 0.10f, 1.0f}, 2.0f);
            ui_ctx.draw_rect_filled({pmin.x + 8.0f, bar_y},
                                    {pmin.x + 8.0f + (node_sz.x - 16.0f) * frac, bar_y + 4.0f},
                                    {0.30f, 0.92f, 0.50f, 1.0f}, 2.0f);
        }

        // 右侧连线输出圆点
        ui_ctx.draw_circle_filled(port, 5.5f * anim_sm_zoom_,
                                  (hit_port == static_cast<int>(si)) ? vx::math::Color{1.0f, 0.80f, 0.25f, 1.0f}
                                                                     : vx::math::Color{0.58f, 0.72f, 0.90f, 0.95f},
                                  10);
    }

    if (canvas_hovered && ui_ctx.is_mouse_clicked(0)) {
        if (hit_port >= 0) {
            anim_sm_connect_from_ = hit_port;
        } else if (hit_node >= 0) {
            anim_sm_selected_state_ = hit_node;
            anim_sm_selected_transition_ = -1;
            anim_sm_dragging_state_ = hit_node;
            anim_inspector_tab_ = 4;
            const auto wp = to_world(mouse);
            anim_sm_drag_offset_ = sm.states[static_cast<vx::usize>(hit_node)].editor_pos - wp;
            anim_drag_before_json_ = scene().to_json();
        } else if (clicked_tr >= 0) {
            anim_sm_selected_transition_ = clicked_tr;
            anim_sm_selected_state_ = -1;
            anim_inspector_tab_ = 4;
        }
    }
    if (ui_ctx.is_mouse_down(0) && anim_sm_dragging_state_ >= 0 &&
        static_cast<vx::usize>(anim_sm_dragging_state_) < sm.states.size()) {
        auto& st = sm.states[static_cast<vx::usize>(anim_sm_dragging_state_)];
        st.editor_pos = to_world(mouse) + anim_sm_drag_offset_;
        st.has_editor_pos = true;
    }
    if (!ui_ctx.is_mouse_down(0)) {
        if (anim_sm_connect_from_ >= 0 && hit_node >= 0 && hit_node != anim_sm_connect_from_ &&
            static_cast<vx::usize>(anim_sm_connect_from_) < sm.states.size() &&
            static_cast<vx::usize>(hit_node) < sm.states.size()) {
            auto before = scene().to_json();
            vx::engine::AnimationTransition tr{};
            tr.from_state = sm.states[static_cast<vx::usize>(anim_sm_connect_from_)].name;
            tr.to_state = sm.states[static_cast<vx::usize>(hit_node)].name;
            tr.blend_duration = 0.2f;
            sm.add_transition(std::move(tr));
            anim_sm_selected_transition_ = static_cast<int>(sm.transitions.size()) - 1;
            anim_sm_selected_state_ = -1;
            anim_inspector_tab_ = 4;
            push_scene_undo("创建状态机转移连线", before);
        }
        if (anim_sm_dragging_state_ >= 0) {
            push_scene_undo("移动状态机节点", anim_drag_before_json_);
        }
        anim_sm_dragging_state_ = -1;
        anim_sm_connect_from_ = -1;
    }
}

void VitaminXEditorApp::draw_anim_layers_inspector(
    vx::ui::UiContext& ui_ctx,
    vx::ecs::Entity /*target*/,
    vx::engine::AnimatorComponent& anim) {
    auto preset_label = [](vx::engine::BoneMaskPreset p) -> const char* {
        switch (p) {
        case vx::engine::BoneMaskPreset::FullBody: return "全身";
        case vx::engine::BoneMaskPreset::UpperBody: return "上半身";
        case vx::engine::BoneMaskPreset::LowerBody: return "下半身";
        case vx::engine::BoneMaskPreset::HeadOnly: return "仅头部";
        case vx::engine::BoneMaskPreset::LeftArm: return "左臂";
        case vx::engine::BoneMaskPreset::RightArm: return "右臂";
        case vx::engine::BoneMaskPreset::Custom:
        default: return "自定义";
        }
    };

    if (ui_ctx.button("+ 上半身")) {
        auto before = scene().to_json();
        auto& l = anim.ensure_layer(std::format("UpperBody_{}", anim.layers.size() + 1), vx::engine::BoneMaskPreset::UpperBody);
        l.blend_mode = vx::engine::LayerBlendMode::Override;
        l.weight = 0.0f;
        anim_selected_layer_ = static_cast<int>(anim.layers.size()) - 1;
        push_scene_undo("添加上半身动画层", before);
    }
    ui_ctx.same_line(0.0f, 4.0f);
    if (ui_ctx.button("+ 头部")) {
        auto before = scene().to_json();
        auto& l = anim.ensure_layer(std::format("Head_{}", anim.layers.size() + 1), vx::engine::BoneMaskPreset::HeadOnly);
        l.blend_mode = vx::engine::LayerBlendMode::Override;
        l.weight = 0.0f;
        anim_selected_layer_ = static_cast<int>(anim.layers.size()) - 1;
        push_scene_undo("添加头部动画层", before);
    }
    ui_ctx.same_line(0.0f, 4.0f);
    if (ui_ctx.button("+ 叠加层")) {
        auto before = scene().to_json();
        auto& l = anim.ensure_layer(std::format("Additive_{}", anim.layers.size() + 1), vx::engine::BoneMaskPreset::UpperBody);
        l.blend_mode = vx::engine::LayerBlendMode::Additive;
        l.weight = 0.5f;
        anim_selected_layer_ = static_cast<int>(anim.layers.size()) - 1;
        push_scene_undo("添加叠加动画层", before);
    }

    if (anim.layers.empty()) {
        ui_ctx.label_wrapped("尚未配置动画层。点击上方按钮添加上半身/头部/叠加层，可在跑步或待机时叠加挥剑、喝药或瞄准动作，并自动保护 _Phy 头发/裙装物理模拟。",
                             {0.70f, 0.76f, 0.84f, 1.0f});
        return;
    }

    anim_selected_layer_ = std::clamp(anim_selected_layer_, 0, static_cast<int>(anim.layers.size()) - 1);
    if (ui_ctx.begin_child("anim_layer_list", {0.0f, 110.0f}, true)) {
        for (vx::usize i = 0; i < anim.layers.size(); ++i) {
            const auto& lyr = anim.layers[i];
            const bool sel = (anim_selected_layer_ == static_cast<int>(i));
            const char* mode_tag = (lyr.blend_mode == vx::engine::LayerBlendMode::Additive) ? "ADD" : "OVR";
            if (ui_ctx.selectable(std::format("{} [{}] {} ({:.0f}%)##lyr{}",
                                              lyr.enabled ? "●" : "○", mode_tag, lyr.name, lyr.weight * 100.0f, i), sel)) {
                anim_selected_layer_ = static_cast<int>(i);
            }
        }
        ui_ctx.end_child();
    }

    auto& layer = anim.layers[static_cast<vx::usize>(anim_selected_layer_)];
    ui_ctx.separator();
    ui_ctx.text_input("层名称", layer.name);
    ui_ctx.checkbox("启用该层", layer.enabled);
    ui_ctx.same_line();
    if (ui_ctx.button("删除该层")) {
        auto before = scene().to_json();
        anim.layers.erase(anim.layers.begin() + anim_selected_layer_);
        anim_selected_layer_ = std::max(0, anim_selected_layer_ - 1);
        push_scene_undo("删除动画层", before);
        return;
    }
    ui_ctx.slider_float("混合权重", layer.weight, 0.0f, 1.0f, "%.2f");
    if (ui_ctx.button("试播一次")) {
        anim.play_layer_clip(layer.name, layer.clip_index, 1.0f, 0.08f, false, layer.auto_fade_out);
        anim_sm_live_test_ = true;
    }
    ui_ctx.same_line(0.0f, 6.0f);
    if (ui_ctx.button("淡出归零")) {
        layer.target_weight = 0.0f;
        layer.weight_blend_speed = 1.0f / std::max(layer.fade_out_duration, 0.01f);
    }

    const char* cur_mode = (layer.blend_mode == vx::engine::LayerBlendMode::Additive) ? "叠加 (Additive)" : "覆盖 (Override)";
    if (ui_ctx.begin_combo("混合模式", cur_mode)) {
        if (ui_ctx.selectable("覆盖 (Override)", layer.blend_mode == vx::engine::LayerBlendMode::Override)) {
            layer.blend_mode = vx::engine::LayerBlendMode::Override;
        }
        if (ui_ctx.selectable("叠加 (Additive)", layer.blend_mode == vx::engine::LayerBlendMode::Additive)) {
            layer.blend_mode = vx::engine::LayerBlendMode::Additive;
        }
        ui_ctx.end_combo();
    }

    if (anim.asset && !anim.asset->clips.empty()) {
        layer.clip_index = std::min(layer.clip_index, anim.asset->clips.size() - 1u);
        if (ui_ctx.begin_combo("绑定剪辑##lyrc", anim.asset->clips[layer.clip_index].name)) {
            for (vx::usize ci = 0; ci < anim.asset->clips.size(); ++ci) {
                if (ui_ctx.selectable(std::format("{}##lyrc{}", anim.asset->clips[ci].name, ci), ci == layer.clip_index)) {
                    layer.clip_index = ci;
                    layer.clip_id = std::string{vx::engine::clip_stable_id(anim.asset->clips[ci])};
                }
            }
            ui_ctx.end_combo();
        }
    }
    ui_ctx.checkbox("播放##lyrp", layer.playing);
    ui_ctx.same_line();
    ui_ctx.checkbox("循环##lyrl", layer.looping);
    ui_ctx.drag_float("速率##lyrsp", layer.speed, 0.05f, 0.05f, 4.0f, "%.2f");
    ui_ctx.checkbox("播完自动淡出", layer.auto_fade_out);
    if (layer.auto_fade_out) {
        ui_ctx.drag_float("淡出时长(s)", layer.fade_out_duration, 0.02f, 0.02f, 2.0f, "%.2f");
    }

    ui_ctx.separator();
    ui_ctx.heading("骨骼遮罩");
    if (ui_ctx.begin_combo("遮罩预设", preset_label(layer.mask.preset))) {
        for (int pi = 0; pi <= static_cast<int>(vx::engine::BoneMaskPreset::Custom); ++pi) {
            const auto p = static_cast<vx::engine::BoneMaskPreset>(pi);
            if (ui_ctx.selectable(preset_label(p), layer.mask.preset == p)) {
                layer.mask.preset = p;
            }
        }
        ui_ctx.end_combo();
    }
    ui_ctx.checkbox("保护 _Phy 物理骨（头发/裙装）", layer.mask.exclude_physics_bones);
    ui_ctx.checkbox("3D 视口高亮遮罩骨骼", anim_highlight_layer_mask_);

    if (anim.asset) {
        const auto mw = vx::engine::resolve_bone_mask_weights(anim.asset->skeleton, layer.mask, anim.humanoid_bone_overrides);
        vx::usize active_bones = 0;
        for (vx::f32 w : mw) active_bones += (w > 0.01f) ? 1u : 0u;
        ui_ctx.label(std::format("受影响骨骼: {} / {}", active_bones, mw.size()));

        if (anim_selected_joint_ >= 0 && static_cast<vx::usize>(anim_selected_joint_) < anim.asset->skeleton.joints.size()) {
            const std::string jname = anim.asset->skeleton.joints[static_cast<vx::usize>(anim_selected_joint_)].name;
            ui_ctx.label(std::format("当前选中骨骼: {}", jname));
            if (ui_ctx.button("+ 包含子树")) {
                layer.mask.include_roots.push_back(jname);
            }
            ui_ctx.same_line(0.0f, 4.0f);
            if (ui_ctx.button("+ 排除子树")) {
                layer.mask.exclude_roots.push_back(jname);
            }
        }
        if (!layer.mask.include_roots.empty() || !layer.mask.exclude_roots.empty()) {
            if (ui_ctx.button("清空手动包含/排除列表")) {
                layer.mask.include_roots.clear();
                layer.mask.exclude_roots.clear();
            }
        }
    }
}

void VitaminXEditorApp::draw_anim_timeline_panel(vx::ui::UiContext& ui_ctx) {
    if (!ui_ctx.begin_window("动画时间轴###Assets", {10.0f, 520.0f}, {1260.0f, 180.0f}, &show_assets_)) return;

    const auto target = resolve_anim_target_entity();
    auto* anim = target.is_valid() ? scene().world().try_get<vx::engine::AnimatorComponent>(target) : nullptr;
    if (!anim || !anim->asset || anim->asset->clips.empty()) {
        ui_ctx.label("选择带有动画剪辑的角色后即可使用时间轴、关键帧查看、事件编辑与状态机图");
        ui_ctx.end_window();
        return;
    }

    if (ui_ctx.tool_button("时间轴", anim_bottom_mode_ == 0)) anim_bottom_mode_ = 0;
    ui_ctx.same_line(0.0f, 4.0f);
    if (ui_ctx.tool_button("状态机图", anim_bottom_mode_ == 1)) {
        anim_bottom_mode_ = 1;
        anim_inspector_tab_ = 4;
    }
    ui_ctx.same_line(0.0f, 12.0f);

    if (anim_bottom_mode_ == 1) {
        draw_anim_state_machine_canvas(ui_ctx, target, *anim);
        ui_ctx.end_window();
        return;
    }

    anim->clip_index = std::min(anim->clip_index, anim->asset->clips.size() - 1u);
    const auto& sk = anim->asset->skeleton;
    const auto& clip = anim->asset->clips[anim->clip_index];
    const vx::f32 duration = std::max(clip.duration, 1e-4f);
    const vx::f32 total_frames = duration * anim_timeline_fps_;
    const vx::f32 frame_step = 1.0f / std::max(1.0f, anim_timeline_fps_);

    auto jump_to = [&](vx::f32 t, bool pause) {
        if (pause) anim->playing = false;
        anim->time_sec = std::clamp(t, 0.0f, duration);
        vx::engine::evaluate_animation_ex(sk, clip, anim->time_sec, anim->bone_palette, &anim->global_bone_poses);
    };

    std::vector<vx::f32> kf_times;
    collect_unique_keyframe_times(clip, kf_times);

    // 走带控制栏
    if (ui_ctx.button("|<")) jump_to(0.0f, true);
    ui_ctx.same_line(0.0f, 2.0f);
    if (ui_ctx.button("<<")) {
        auto it = std::lower_bound(kf_times.begin(), kf_times.end(), anim->time_sec - 1e-3f);
        if (it != kf_times.begin()) jump_to(*std::prev(it), true);
        else jump_to(0.0f, true);
    }
    ui_ctx.same_line(0.0f, 2.0f);
    if (ui_ctx.button("<")) jump_to(anim->time_sec - frame_step, true);
    ui_ctx.same_line(0.0f, 3.0f);
    if (ui_ctx.tool_button(anim->playing ? "暂停" : "播放", anim->playing)) anim->playing = !anim->playing;
    ui_ctx.same_line(0.0f, 3.0f);
    if (ui_ctx.button(">")) jump_to(anim->time_sec + frame_step, true);
    ui_ctx.same_line(0.0f, 2.0f);
    if (ui_ctx.button(">>")) {
        auto it = std::upper_bound(kf_times.begin(), kf_times.end(), anim->time_sec + 1e-3f);
        if (it != kf_times.end()) jump_to(*it, true);
        else jump_to(duration, true);
    }
    ui_ctx.same_line(0.0f, 2.0f);
    if (ui_ctx.button(">|")) jump_to(duration, true);
    ui_ctx.same_line(0.0f, 8.0f);
    ui_ctx.checkbox("循环", anim->looping);
    ui_ctx.same_line(0.0f, 8.0f);
    for (vx::f32 sp : {0.25f, 0.5f, 1.0f, 2.0f}) {
        if (ui_ctx.tool_button(std::format("{}x", sp), std::abs(anim->speed - sp) < 0.01f)) anim->speed = sp;
        ui_ctx.same_line(0.0f, 2.0f);
    }
    ui_ctx.set_next_item_width(80.0f);
    ui_ctx.slider_float("##speed", anim->speed, 0.05f, 3.0f, "%.2fx");
    ui_ctx.same_line(0.0f, 8.0f);
    if (ui_ctx.button(std::format("{:.0f}fps", anim_timeline_fps_))) {
        anim_timeline_fps_ = (anim_timeline_fps_ < 45.0f) ? 60.0f : 30.0f;
    }
    ui_ctx.same_line(0.0f, 8.0f);
    ui_ctx.label(std::format("{:.1f}/{:.0f}帧 ({:.3f}/{:.3f}s)",
                             anim->time_sec * anim_timeline_fps_, total_frames, anim->time_sec, duration));
    ui_ctx.same_line(0.0f, 12.0f);
    ui_ctx.checkbox("仅选中骨骼", anim_timeline_only_selected_joint_);
    ui_ctx.same_line(0.0f, 8.0f);
    ui_ctx.set_next_item_width(72.0f);
    ui_ctx.slider_float("缩放", anim_timeline_zoom_, 1.0f, 8.0f, "%.1fx");
    ui_ctx.same_line(0.0f, 8.0f);
    if (ui_ctx.button("+ 事件")) {
        auto before = scene().to_json();
        ensure_unique_skeleton_asset(*anim);
        vx::engine::ensure_clip_ids(anim->asset->clips);
        auto& mut_clip = anim->asset->clips[anim->clip_index];
        const std::string name = sanitize_clip_name(anim_new_event_name_);
        mut_clip.events.push_back({std::clamp(anim->time_sec, 0.0f, duration), name.empty() ? "event" : name});
        vx::engine::sort_animation_events(mut_clip.events);
        anim->clip_event_overrides[std::string{vx::engine::clip_stable_id(mut_clip)}] = mut_clip.events;
        anim_inspector_tab_ = 2;
        push_scene_undo("在当前帧添加事件", before);
    }

    const vx::f32 label_w = 175.0f;
    const vx::math::Vec2 avail = ui_ctx.content_region_avail();
    const vx::f32 track_w = std::max(120.0f, avail.x - label_w - 16.0f);
    const vx::f32 view_dur = duration / std::max(1.0f, anim_timeline_zoom_);
    anim_timeline_scroll_ = std::clamp(anim_timeline_scroll_, 0.0f, std::max(0.0f, duration - view_dur));
    const vx::f32 t_begin = anim_timeline_scroll_;
    const vx::f32 t_end = t_begin + view_dur;
    auto time_to_x = [&](vx::f32 left, vx::f32 t) {
        return left + track_w * ((t - t_begin) / std::max(1e-5f, view_dur));
    };
    auto x_to_time = [&](vx::f32 left, vx::f32 x) {
        return std::clamp(t_begin + ((x - left) / std::max(1.0f, track_w)) * view_dur, 0.0f, duration);
    };

    const vx::math::Vec2 top_pos = ui_ctx.cursor_screen_pos();
    const vx::f32 track_left = top_pos.x + label_w;
    constexpr vx::f32 kRulerH = 22.0f;
    constexpr vx::f32 kEventH = 22.0f;
    const vx::math::Vec2 mouse = ui_ctx.mouse_pos();

    // 时间标尺 Scrubbing
    if (ui_ctx.is_window_hovered() && ui_ctx.is_mouse_clicked(0) &&
        mouse.x >= track_left && mouse.x <= track_left + track_w &&
        mouse.y >= top_pos.y && mouse.y <= top_pos.y + kRulerH) {
        anim_scrubbing_ = true;
    }
    if (!ui_ctx.is_mouse_down(0)) {
        anim_scrubbing_ = false;
        if (anim_dragging_event_ >= 0) {
            ensure_unique_skeleton_asset(*anim);
            vx::engine::ensure_clip_ids(anim->asset->clips);
            auto& mut_clip = anim->asset->clips[anim->clip_index];
            vx::engine::sort_animation_events(mut_clip.events);
            anim->clip_event_overrides[std::string{vx::engine::clip_stable_id(mut_clip)}] = mut_clip.events;
            push_scene_undo("拖动动画事件时间", std::move(anim_drag_before_json_));
            anim_dragging_event_ = -1;
        }
    }
    if (anim_scrubbing_) {
        jump_to(x_to_time(track_left, mouse.x), true);
    }

    // 绘制时间标尺
    ui_ctx.draw_rect_filled(top_pos, {top_pos.x + label_w + track_w, top_pos.y + kRulerH}, {0.11f, 0.13f, 0.16f, 1.0f}, 2.0f);
    ui_ctx.draw_text_at({top_pos.x + 8.0f, top_pos.y + 4.0f}, "时间标尺 / 事件轨", {0.72f, 0.78f, 0.86f, 1.0f});
    const int major_ticks = 8;
    for (int i = 0; i <= major_ticks; ++i) {
        const vx::f32 frac = static_cast<vx::f32>(i) / static_cast<vx::f32>(major_ticks);
        const vx::f32 t = t_begin + frac * view_dur;
        const vx::f32 x = track_left + frac * track_w;
        ui_ctx.draw_line({x, top_pos.y + 6.0f}, {x, top_pos.y + kRulerH}, {0.42f, 0.48f, 0.56f, 0.9f}, 1.0f);
        if (i < major_ticks) {
            ui_ctx.draw_text_at({x + 3.0f, top_pos.y + 3.0f}, std::format("{:.2f}s", t), {0.68f, 0.74f, 0.82f, 0.95f});
        }
    }

    // 事件轨道
    const vx::f32 ev_y = top_pos.y + kRulerH;
    ui_ctx.draw_rect_filled({top_pos.x, ev_y}, {top_pos.x + label_w + track_w, ev_y + kEventH}, {0.15f, 0.12f, 0.08f, 0.95f}, 2.0f);
    ui_ctx.draw_text_at({top_pos.x + 8.0f, ev_y + 4.0f}, std::format("事件 ({})", clip.events.size()), {1.0f, 0.76f, 0.32f, 1.0f});
    for (vx::usize i = 0; i < clip.events.size(); ++i) {
        const auto& ev = clip.events[i];
        if (ev.time_sec < t_begin - 0.01f || ev.time_sec > t_end + 0.01f) continue;
        const vx::f32 ex = time_to_x(track_left, ev.time_sec);
        const vx::f32 ey = ev_y + kEventH * 0.5f;
        const bool sel = (anim_selected_event_ == static_cast<vx::i32>(i));
        if (ui_ctx.is_window_hovered() && ui_ctx.is_mouse_clicked(0) &&
            std::abs(mouse.x - ex) <= 7.0f && mouse.y >= ev_y && mouse.y <= ev_y + kEventH) {
            anim_selected_event_ = static_cast<vx::i32>(i);
            anim_dragging_event_ = static_cast<vx::i32>(i);
            anim_drag_before_json_ = scene().to_json();
            jump_to(ev.time_sec, true);
        }
        const vx::math::Color col = sel ? vx::math::Color{1.0f, 0.96f, 0.55f, 1.0f}
                                        : vx::math::Color{1.0f, 0.68f, 0.20f, 1.0f};
        ui_ctx.draw_triangle_filled({ex, ey - 6.0f}, {ex + 6.0f, ey}, {ex, ey + 6.0f}, col);
        ui_ctx.draw_triangle_filled({ex, ey - 6.0f}, {ex - 6.0f, ey}, {ex, ey + 6.0f}, col);
        ui_ctx.draw_text_at({ex + 8.0f, ev_y + 4.0f}, ev.name, col);
    }
    if (anim_dragging_event_ >= 0 &&
        static_cast<vx::usize>(anim_dragging_event_) < anim->asset->clips[anim->clip_index].events.size()) {
        ensure_unique_skeleton_asset(*anim);
        auto& mut_ev = anim->asset->clips[anim->clip_index].events[static_cast<vx::usize>(anim_dragging_event_)];
        mut_ev.time_sec = x_to_time(track_left, mouse.x);
        jump_to(mut_ev.time_sec, true);
    }

    // 预留标尺与事件轨高度后绘制关键帧 Dope Sheet 子区域
    const vx::f32 header_used = kRulerH + kEventH + 4.0f;
    ui_ctx.push_button_colors({0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0});
    ui_ctx.button("##anim_header_spacer", {1.0f, header_used});
    ui_ctx.pop_button_colors();
    const vx::f32 scroll_bar_h = (anim_timeline_zoom_ > 1.01f) ? 24.0f : 0.0f;
    const vx::f32 sheet_h = std::max(40.0f, avail.y - header_used - scroll_bar_h - 6.0f);
    const vx::f32 sheet_win_top = ui_ctx.cursor_screen_pos().y;
    const vx::f32 sheet_win_bottom = sheet_win_top + sheet_h;
    if (ui_ctx.begin_child("anim_dopesheet", {0.0f, sheet_h}, true)) {
        constexpr vx::f32 kRowH = 20.0f;
        const auto& active_clip = anim->asset->clips[anim->clip_index];
        for (vx::usize ci = 0; ci < active_clip.channels.size(); ++ci) {
            const auto& ch = active_clip.channels[ci];
            if (anim_timeline_only_selected_joint_ && anim_selected_joint_ >= 0 &&
                static_cast<vx::i32>(ch.joint_index) != anim_selected_joint_) {
                continue;
            }
            const auto row_p = ui_ctx.cursor_screen_pos();
            const bool row_visible = (row_p.y + kRowH >= sheet_win_top - 4.0f &&
                                      row_p.y <= sheet_win_bottom + 4.0f);
            if (row_visible) {
                const vx::f32 r_left = row_p.x + label_w;
                const bool j_sel = (anim_selected_joint_ == static_cast<vx::i32>(ch.joint_index));
                ui_ctx.draw_rect_filled(row_p, {row_p.x + label_w + track_w, row_p.y + kRowH - 1.0f},
                                        j_sel ? vx::math::Color{0.20f, 0.28f, 0.38f, 0.95f}
                                              : ((ci % 2 == 0) ? vx::math::Color{0.10f, 0.11f, 0.13f, 0.90f}
                                                               : vx::math::Color{0.12f, 0.13f, 0.15f, 0.90f}));
                const std::string jname = joint_display_name(sk, ch.joint_index);
                const std::string trs = std::format("{}{}{}",
                                                    ch.pos_times.empty() ? "" : "T",
                                                    ch.rot_times.empty() ? "" : "R",
                                                    ch.scale_times.empty() ? "" : "S");
                ui_ctx.draw_text_at({row_p.x + 6.0f, row_p.y + 3.0f},
                                    std::format("{} [{}]", jname.size() > 14 ? jname.substr(0, 14) : jname, trs),
                                    j_sel ? vx::math::Color{1.0f, 0.86f, 0.42f, 1.0f}
                                          : vx::math::Color{0.82f, 0.86f, 0.92f, 1.0f});
                if (ui_ctx.is_window_hovered() && ui_ctx.is_mouse_clicked(0) &&
                    mouse.x >= row_p.x && mouse.x < r_left &&
                    mouse.y >= row_p.y && mouse.y < row_p.y + kRowH) {
                    anim_selected_joint_ = static_cast<vx::i32>(ch.joint_index);
                }

                auto draw_keys = [&](const std::vector<vx::f32>& times, vx::math::Color col, vx::f32 y_off) {
                    vx::f32 last_kx = -1e9f;
                    for (vx::f32 kt : times) {
                        if (kt < t_begin - 0.005f || kt > t_end + 0.005f) continue;
                        const vx::f32 kx = time_to_x(r_left, kt);
                        // 合并同像素过密关键帧，避免高密度动捕片段触发 ImGui 顶点上限
                        if (kx - last_kx < 2.0f) continue;
                        last_kx = kx;
                        const vx::f32 ky = row_p.y + y_off;
                        ui_ctx.draw_circle_filled({kx, ky}, 3.0f, col, 4);
                        if (ui_ctx.is_window_hovered() && ui_ctx.is_mouse_clicked(0) &&
                            std::abs(mouse.x - kx) <= 5.0f && std::abs(mouse.y - ky) <= 6.0f) {
                            anim_selected_joint_ = static_cast<vx::i32>(ch.joint_index);
                            anim_selected_keyframe_channel_ = static_cast<vx::i32>(ci);
                            anim_selected_keyframe_time_ = kt;
                            jump_to(kt, true);
                        }
                    }
                };
                draw_keys(ch.pos_times, {0.32f, 0.90f, 0.50f, 0.95f}, 6.0f);
                draw_keys(ch.rot_times, {0.38f, 0.72f, 1.0f, 0.95f}, 10.0f);
                draw_keys(ch.scale_times, {0.82f, 0.48f, 0.98f, 0.95f}, 14.0f);
            }

            ui_ctx.push_id(static_cast<vx::i32>(40000 + ci));
            ui_ctx.push_button_colors({0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0});
            ui_ctx.button("##row_spacer", {1.0f, kRowH});
            ui_ctx.pop_button_colors();
            ui_ctx.pop_id();
        }
        ui_ctx.end_child();
    }

    // 贯穿标尺、事件轨与关键帧区的播放头游标
    if (anim->time_sec >= t_begin && anim->time_sec <= t_end) {
        const vx::f32 px = time_to_x(track_left, anim->time_sec);
        ui_ctx.draw_line({px, top_pos.y}, {px, top_pos.y + header_used + sheet_h}, {1.0f, 0.96f, 0.88f, 0.95f}, 1.5f);
        ui_ctx.draw_triangle_filled({px - 5.0f, top_pos.y}, {px + 5.0f, top_pos.y}, {px, top_pos.y + 8.0f},
                                    {1.0f, 0.56f, 0.20f, 1.0f});
    }

    if (anim_selected_keyframe_channel_ >= 0 &&
        static_cast<vx::usize>(anim_selected_keyframe_channel_) < anim->asset->clips[anim->clip_index].channels.size() &&
        anim_selected_keyframe_time_ >= 0.0f) {
        const auto& ch = anim->asset->clips[anim->clip_index].channels[static_cast<vx::usize>(anim_selected_keyframe_channel_)];
        if (ch.joint_index < sk.joints.size()) {
            const auto trs = vx::engine::sample_channel_local_transform(sk.joints[ch.joint_index], ch, anim_selected_keyframe_time_);
            const auto eu = trs.rotation.to_euler_xyz();
            ui_ctx.label(std::format("关键帧 {} @ {:.3f}s | T({:.2f},{:.2f},{:.2f}) R({:.1f},{:.1f},{:.1f})° S({:.2f},{:.2f},{:.2f})",
                                     joint_display_name(sk, ch.joint_index),
                                     anim_selected_keyframe_time_,
                                     trs.position.x, trs.position.y, trs.position.z,
                                     vx::math::to_degrees(eu.x), vx::math::to_degrees(eu.y), vx::math::to_degrees(eu.z),
                                     trs.scale.x, trs.scale.y, trs.scale.z),
                         {0.78f, 0.88f, 0.98f, 1.0f});
        }
    }

    if (anim_timeline_zoom_ > 1.01f) {
        ui_ctx.set_next_item_width(-1.0f);
        ui_ctx.slider_float("滚动##anim_scroll", anim_timeline_scroll_, 0.0f, std::max(0.0f, duration - view_dur), "%.2f s");
    }

    ui_ctx.end_window();
}

} // namespace vx::editor_app
