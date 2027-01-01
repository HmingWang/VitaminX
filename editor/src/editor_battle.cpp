// 战斗工作区：界面控件、技能装配、动作绑定与时间线。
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

void VitaminXEditorApp::draw_battle_inspector(vx::ui::UiContext& ui) {
    const auto hero = find_first_character_entity();
    auto* unit = hero.is_valid() ? scene().world().try_get<vx::engine::CombatantComponent>(hero) : nullptr;
    if (!unit) {
        ui.heading("战斗工作区");
        if (editor_state_ == EditorState::Edit && hero.is_valid()) {
            ui.label_wrapped("当前角色尚未配置战斗能力。");
            if (ui.button("为角色添加战斗组件")) {
                const auto before = scene().to_json();
                scene().world().emplace<vx::engine::CombatantComponent>(hero, vx::engine::CombatantComponent{
                    .faction = vx::engine::CombatFaction::Player, .skills = vx::engine::make_default_wow_skills()});
                push_scene_undo("添加战斗组件", before);
            }
        } else ui.label_wrapped("请通过实体菜单添加第三人称角色，或在视口上方新建战斗训练场。");
        return;
    }
    ui.heading(std::format("战斗  /  {}", entity_label_name(hero)));
    if (const auto* anim = scene().world().try_get<vx::engine::AnimatorComponent>(hero); anim && anim->asset) {
        const auto& rig = *anim->asset;
        ui.label(std::format("骨骼 {}   动作 {}   弹簧 {}",rig.skeleton.joints.size(),rig.clips.size(),anim->springs.size()));
        if (anim->clip_index<rig.clips.size())
            ui.label(std::format("{}   {:.2f} 秒",rig.clips[anim->clip_index].name,anim->time_sec));
    }
    if (editor_state_ != EditorState::Edit) {
        ui.label(std::format("{}   第 {:.0f} 帧   连段 {}", unit->greatsword() ? "巨剑" : "双刀",
                             unit->action.frame, unit->action.combo));
        ui.progress_bar(unit->action.charge, "蓄力");
        ui.label("停止试玩后可编辑配置");
        return;
    }
    draw_character_import(ui);
    ui.checkbox("显示骨架",show_skeleton_);
    ui.same_line();
    ui.checkbox("显示物理/胶囊",show_spring_physics_);
    ui.same_line();
    if (ui.button("角色正面")) {
        editor_cam_.yaw_deg = 180.0f;
        editor_cam_.pitch_deg = -3.0f;
        editor_cam_.focus_on(scene().world().get<vx::engine::TransformComponent>(hero).world_matrix[3].xyz()
                             +vx::math::Vec3{0,0.85f,0},2.70f);
    }
    auto& cfg = unit->battle;
    ui.checkbox("自由近战", cfg.enabled);
    ui.same_line();
    ui.checkbox("巨剑起手", cfg.start_greatsword);
    auto& widgets = cfg.widgets;
    if (ui.collapsing_header("界面控件", true)) {
        ui.checkbox("角色框", cfg.show_builtin_frame);
        ui.same_line();
        ui.checkbox("技能栏", cfg.show_builtin_bar);
        constexpr const char* kinds[]{"文本", "生命", "能量", "蓄力", "技能"};
        for (int i = 0; i < 5; ++i) {
            if (i) ui.same_line();
            if (ui.button(std::format("+{}", kinds[i]))) {
                vx::engine::HudWidget item{};
                item.kind = i;
                item.text = kinds[i];
                item.y = 0.23f + 0.08f * static_cast<float>(widgets.size() % 7);
                if (i == 4 && !unit->skills.empty()) item.skill_id = unit->skills.front().id;
                widgets.push_back(std::move(item));
                widget_selection_ = static_cast<int>(widgets.size()) - 1;
            }
        }
        for (vx::usize i = 0; i < widgets.size(); ++i) {
            const auto& item = widgets[i];
            if (ui.selectable(std::format("{}  {}  {}##w{}", i+1, item.text, item.visible ? "" : "(隐藏)", i),
                              widget_selection_ == static_cast<int>(i))) widget_selection_ = static_cast<int>(i);
        }
        if (widget_selection_ >= 0 && static_cast<vx::usize>(widget_selection_) < widgets.size()) {
            auto& item = widgets[static_cast<vx::usize>(widget_selection_)];
            ui.push_id("hud_widget");
            ui.text_input("标签", item.text);
            ui.checkbox("可见", item.visible);
            if (item.kind == 4 && ui.begin_combo("释放技能", item.skill_id.empty() ? "选择技能" : item.skill_id)) {
                for (const auto& sk : unit->skills) {
                    if (ui.selectable(sk.display_name + "##" + sk.id, sk.id == item.skill_id)) item.skill_id = sk.id;
                }
                ui.end_combo();
            }
            ui.color_edit3("颜色", item.tint);
            ui.slider_float("水平锚点", item.x, 0, 1);
            ui.slider_float("垂直锚点", item.y, 0, 1);
            ui.slider_float("宽度", item.width, 32, 960, "%.0f");
            ui.slider_float("高度", item.height, 20, 320, "%.0f");
            if (ui.button("复制控件")) {
                auto copy = item;
                copy.y = std::min(1.0f, copy.y + 0.08f);
                widgets.push_back(std::move(copy));
                widget_selection_ = static_cast<int>(widgets.size()) - 1;
            }
            ui.same_line();
            if (ui.button("删除控件")) {
                widgets.erase(widgets.begin() + widget_selection_);
                widget_selection_ = -1;
            }
            ui.pop_id();
        }
    }
    if (ui.collapsing_header("技能栏布局", true)) {
        ui.label("在视口中拖动技能栏，点击选择技能");
        ui.slider_float("水平锚点", cfg.bar_x, 0, 1);
        ui.slider_float("距底部", cfg.bottom_margin, 0, 400, "%.0f");
        ui.slider_float("槽位尺寸", cfg.slot_size, 42, 96, "%.0f");
        if (ui.button("恢复布局")) { cfg.bar_x = 0.5f; cfg.bottom_margin = 22; cfg.slot_size = 56; }
    }
    if (ui.collapsing_header("技能装配", true)) {
        auto& skills = unit->skills;
        const int count = static_cast<int>(std::min<vx::usize>(9, skills.size()));
        for (int i = 0; i < count; ++i) {
            if (i) ui.same_line();
            if (ui.tool_button(std::to_string(i+1), i == skill_selection_)) skill_selection_ = i;
        }
        if (count < 9) {
            if (count) ui.same_line();
            if (ui.button("+ 新技能")) {
                auto skill = vx::engine::make_default_wow_skills()[1];
                skill.id = std::format("custom_{}", count+1);
                while (std::ranges::any_of(skills, [&](const auto& s){ return s.id == skill.id; })) skill.id += "_";
                skill.hotkey_label = std::to_string(count+1);
                skill.display_name = "新技能";
                skills.push_back(std::move(skill));
                skill_selection_ = count;
            }
        }
        if (!skills.empty()) {
            skill_selection_ = std::clamp(skill_selection_, 0, static_cast<int>(skills.size()) - 1);
            auto& sk = skills[static_cast<vx::usize>(skill_selection_)];
            ui.push_id(skill_selection_);
            ui.text_input("名称", sk.display_name);
            ui.text_input("冷却组", sk.cooldown_group);
            const auto mapped = std::ranges::find(skills, sk.greatsword_skill, &vx::engine::SkillDefinition::id);
            if (ui.begin_combo("巨剑替换", mapped == skills.end() ? "保持原技能" : mapped->display_name)) {
                if (ui.selectable("保持原技能", mapped == skills.end())) sk.greatsword_skill.clear();
                for (const auto& alt : skills)
                    if (alt.id != sk.id && ui.selectable(alt.display_name + "##" + alt.id, alt.id == sk.greatsword_skill))
                        sk.greatsword_skill = alt.id;
                ui.end_combo();
            }
            constexpr const char* types[]{"近战", "弹道", "治疗", "范围"};
            const int kind = std::clamp(static_cast<int>(sk.type), 0, 3);
            if (ui.begin_combo("类型", types[kind])) {
                for (int i = 0; i < 4; ++i) {
                    if (ui.selectable(types[i], kind == i)) {
                        sk.type = static_cast<vx::engine::SkillType>(i);
                        sk.requires_target = i < 2;
                        sk.requires_facing = i < 2;
                    }
                }
                ui.end_combo();
            }
            ui.color_edit3("技能颜色", sk.vfx_color);
            ui.slider_float("效果量", sk.damage_or_heal, 1, 500, "%.0f");
            ui.slider_float("消耗", sk.resource_cost, 0, 150, "%.0f");
            ui.slider_float("冷却秒数", sk.cooldown_sec, 0, 60);
            ui.slider_float("读条秒数", sk.cast_time_sec, 0, 8);
            ui.slider_float("距离", sk.range, 0, 50);
            if (kind == 1) ui.slider_float("弹速", sk.projectile_speed, 2, 60);
            if (kind == 3) ui.slider_float("范围半径", sk.radius, 0, 30);
            ui.checkbox("公共冷却", sk.triggers_gcd);
            if (ui.button("移除技能")) {
                for (auto& other : skills) if (other.greatsword_skill == sk.id) other.greatsword_skill.clear();
                for (auto& item : widgets) if (item.skill_id == sk.id) item.skill_id.clear();
                skills.erase(skills.begin() + skill_selection_);
                for (vx::usize i = 0; i < skills.size(); ++i) skills[i].hotkey_label = std::to_string(i + 1);
                skill_selection_ = 0;
            }
            ui.pop_id();
        }
    }
    if (ui.collapsing_header("连招动画绑定", false)) {
        const auto* anim = scene().world().try_get<vx::engine::AnimatorComponent>(hero);
        if (anim && anim->asset) {
            ui.label(edit_greatsword_ ? "巨剑 · 选择下方武器切换" : "双刀 · 选择下方武器切换");
            auto& clips = cfg.weapons[edit_greatsword_ ? 1 : 0].clips;
            for (vx::usize j = 0; j < clips.size(); ++j) {
                const auto title = j == 3 ? std::string{"重击"} : std::format("轻击 {}",j+1);
                const auto bound = vx::engine::find_clip_index(*anim->asset, clips[j]);
                if (ui.begin_combo(title, bound ? anim->asset->clips[*bound].name :
                                   (clips[j].empty() ? "跟随角色默认攻击" : clips[j]))) {
                    if (ui.selectable("跟随角色默认攻击",clips[j].empty())) clips[j].clear();
                    for (const auto& clip : anim->asset->clips)
                        if (!clip.name.empty() && ui.selectable(clip.name, bound && &clip == &anim->asset->clips[*bound]))
                            clips[j] = vx::engine::clip_stable_id(clip);
                    ui.end_combo();
                }
            }
        } else ui.label("请先绑定骨骼动画资源");
    }
    if (ui.collapsing_header("动作参数与输入优先级", false)) {
        vx::engine::visit_battle_settings(cfg, [&](std::string_view key, std::string_view label, float& val, int lo, int hi) {
            if (key == "bar_x" || key == "bottom_margin" || key == "slot_size") return;
            if (ui.slider_float(label, val, static_cast<float>(lo), static_cast<float>(hi), "%.0f"))
                val = std::round(val);
        });
    }
}

void VitaminXEditorApp::draw_action_tracks(vx::ui::UiContext& ui) {
    const auto hero = find_first_character_entity();
    auto* unit = hero.is_valid() ? scene().world().try_get<vx::engine::CombatantComponent>(hero) : nullptr;
    if (!unit) { ui.label("选择带战斗角色的场景即可编辑动作时间线"); return; }
    const bool editing = editor_state_ == EditorState::Edit;
    if (!editing) edit_greatsword_ = unit->greatsword();
    if (ui.tool_button("双刀", !edit_greatsword_) && editing) edit_greatsword_ = false;
    ui.same_line();
    if (ui.tool_button("巨剑", edit_greatsword_) && editing) edit_greatsword_ = true;
    ui.same_line();
    auto& w = unit->battle.weapons[edit_greatsword_ ? 1 : 0];
    ui.label(std::format("动作时间线    {:.0f} 帧   /   60 fps     {}", w.duration,
                         editing ? "拖动色条起点调整帧位" : "试玩中"));
    if (editing && ui.content_region_avail().x > 650.0f) {
        ui.same_line();
        ui.checkbox("预览", preview_pose_);
        ui.same_line();
        ui.set_next_item_width(86);
        constexpr const char* hits[]{"轻击一","轻击二","轻击三","重击"};
        if (ui.begin_combo("##动作", hits[preview_hit_])) {
            for (int i = 0; i < 4; ++i)
                if (ui.selectable(hits[i], preview_hit_ == i)) { preview_hit_ = i; preview_pose_ = true; }
            ui.end_combo();
        }
        ui.same_line();
        ui.set_next_item_width(116);
        if (ui.slider_float("帧位", preview_frame_, 0, w.duration, "%.0f")) {
            preview_frame_ = std::round(preview_frame_);
            preview_pose_ = true;
        }
    }
    const auto pos = ui.cursor_screen_pos();
    const auto size = ui.content_region_avail();
    const auto mouse = ui.mouse_pos();
    const float x = pos.x + 90;
    const float width = std::max(1.0f, size.x - 108);
    const float step = std::clamp(size.y / 5, 16.0f, 27.0f);
    constexpr const char* names[]{"命中","连招","闪避","格挡","换武"};
    float* marks[]{&w.impact, &w.chain, &w.evade, &w.block, &w.swap};
    constexpr vx::math::Color colors[]{{1,.54f,.25f,1},{.43f,.67f,1,1},{.29f,.84f,.74f,1},
                                      {.74f,.59f,1,1},{.98f,.78f,.32f,1}};
    if (!ui.is_mouse_down(0) || !editing) dragging_marker_ = -1;
    for (int i = 0; i < 5; ++i) {
        const float y = pos.y + step * static_cast<float>(i);
        if (editing && ui.is_window_hovered() && ui.is_mouse_clicked(0) && mouse.x >= x &&
            mouse.x <= x + width && mouse.y >= y && mouse.y < y + step) dragging_marker_ = i;
        auto& frame = *marks[i];
        if (dragging_marker_ == i)
            frame = std::clamp(std::round((mouse.x - x) * w.duration / width), i < 2 ? 1.0f : 0.0f, w.duration);
        const float left = x + width * std::min(1.0f, frame / w.duration);
        ui.draw_text_at({pos.x,y}, std::format("{}  {:02.0f}", names[i], frame), colors[i]);
        ui.draw_rect_filled({x,y+3}, {x+width,y+step-3}, {.10f,.11f,.13f,1}, 3);
        ui.draw_rect_filled({left,y+3}, {i ? x+width : left+4,y+step-3}, colors[i], 2);
        ui.draw_circle_filled({left,y+step*0.5f}, 4, {1,1,1,1});
    }
    if ((editing && preview_pose_) || (!editing && unit->action.move != vx::engine::BattleMove::Idle)) {
        const float playhead = x + width * std::min(1.0f, (editing ? preview_frame_ : unit->action.frame) / w.duration);
        ui.draw_line({playhead,pos.y}, {playhead,pos.y+5*step}, {1,1,1,1});
    }
}

} // namespace vx::editor_app
