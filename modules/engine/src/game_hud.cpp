module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.ecs;
import vx.ui;

namespace vx::engine {

namespace {

std::string hud_entity_label(const ecs::World& world, ecs::Entity e) {
    if (!e.is_valid() || !world.alive(e)) return {};
    if (const auto* nc = world.try_get<NameComponent>(e); nc && !nc->name.empty()) {
        return nc->name;
    }
    return std::format("单位 #{}", e.index());
}

math::Vec3 hud_entity_pos(const ecs::World& world, ecs::Entity e) noexcept {
    if (!e.is_valid() || !world.alive(e)) return math::Vec3::zero();
    if (const auto* tf = world.try_get<TransformComponent>(e)) {
        const math::Vec3 wp = tf->world_matrix.cols[3].xyz();
        if (std::isfinite(wp.x) && std::isfinite(wp.y) && std::isfinite(wp.z)) {
            return wp;
        }
        return tf->local.position;
    }
    return math::Vec3::zero();
}

void draw_unit_frame(
    ui::UiContext& ui,
    math::Vec2 pos,
    const std::string& name,
    const CombatantComponent& cc,
    bool is_target,
    bool hostile_to_player,
    f32 distance_m) {
    const f32 w = 236.0f;
    const f32 h = 68.0f;
    const math::Color bg{0.05f, 0.07f, 0.11f, 0.86f};
    const math::Color border = is_target
                                   ? (hostile_to_player ? math::Color{0.92f, 0.28f, 0.24f, 0.96f}
                                                        : math::Color{0.34f, 0.88f, 0.48f, 0.96f})
                                   : (cc.in_combat ? math::Color{0.96f, 0.30f, 0.22f, 0.96f}
                                                   : math::Color{0.46f, 0.62f, 0.82f, 0.92f});

    ui.draw_rect_filled(pos, {pos.x + w, pos.y + h}, bg, 6.0f);
    ui.draw_rect(pos, {pos.x + w, pos.y + h}, border, 6.0f, 2.0f);

    // 圆形头像徽章与等级
    const math::Vec2 avatar_c{pos.x + 28.0f, pos.y + 34.0f};
    const math::Color avatar_col = is_target
                                       ? (hostile_to_player ? math::Color{0.58f, 0.14f, 0.14f, 1.0f}
                                                            : math::Color{0.16f, 0.46f, 0.28f, 1.0f})
                                       : math::Color{0.16f, 0.36f, 0.62f, 1.0f};
    ui.draw_circle_filled(avatar_c, 20.0f, avatar_col, 24);
    ui.draw_circle(avatar_c, 20.0f, border, 1.8f, 24);
    const std::string lv_str = std::format("Lv{}", cc.level);
    ui.draw_text_at({avatar_c.x - 12.0f, avatar_c.y - 7.0f}, lv_str, {1.0f, 0.95f, 0.78f, 1.0f});

    // 单位名称与距离
    const std::string title = is_target
                                  ? std::format("{}  {:.0f}m", name, distance_m)
                                  : (cc.in_combat ? std::format("{} [战斗]", name) : name);
    ui.draw_text_at({pos.x + 56.0f, pos.y + 8.0f}, title, {0.96f, 0.97f, 1.0f, 1.0f});

    // 血条
    const math::Vec2 hp_min{pos.x + 56.0f, pos.y + 28.0f};
    const math::Vec2 hp_max{pos.x + w - 10.0f, pos.y + 45.0f};
    ui.draw_rect_filled(hp_min, hp_max, {0.10f, 0.12f, 0.16f, 0.95f}, 3.0f);
    const f32 hp_r = cc.hp_ratio();
    const math::Color hp_col = hostile_to_player
                                   ? math::Color{0.86f, 0.22f, 0.20f, 1.0f}
                                   : math::Color{0.20f, 0.78f, 0.34f, 1.0f};
    if (hp_r > 0.001f) {
        ui.draw_rect_filled(hp_min, {hp_min.x + (hp_max.x - hp_min.x) * hp_r, hp_max.y}, hp_col, 3.0f);
    }
    ui.draw_text_at(
        {hp_min.x + 6.0f, hp_min.y + 1.0f},
        std::format("{:.0f} / {:.0f}", cc.hp, cc.max_hp),
        {1.0f, 1.0f, 1.0f, 0.96f});

    // 能量条
    const math::Vec2 res_min{pos.x + 56.0f, pos.y + 49.0f};
    const math::Vec2 res_max{pos.x + w - 10.0f, pos.y + 60.0f};
    ui.draw_rect_filled(res_min, res_max, {0.10f, 0.12f, 0.16f, 0.95f}, 2.0f);
    const f32 res_r = cc.resource_ratio();
    if (res_r > 0.001f) {
        ui.draw_rect_filled(
            res_min,
            {res_min.x + (res_max.x - res_min.x) * res_r, res_max.y},
            {0.24f, 0.56f, 0.96f, 1.0f},
            2.0f);
    }
}

} // namespace

std::optional<math::Mat4> compute_primary_camera_view_proj(const Scene& scene, f32 aspect) noexcept {
    const auto& world = scene.world();
    bool found = false;
    CameraComponent best_cam{};
    math::Mat4 best_world = math::Mat4::identity();
    const_cast<ecs::World&>(world).view<TransformComponent, CameraComponent>().each(
        [&](const TransformComponent& tf, const CameraComponent& cam) {
            if (cam.primary || !found) {
                best_cam = cam;
                best_world = tf.world_matrix;
                found = true;
            }
        });
    if (!found) {
        return std::nullopt;
    }
    const math::Mat4 view = CameraComponent::view_matrix(best_world);
    const math::Mat4 proj = best_cam.projection_matrix(aspect > 1e-4f ? aspect : 16.0f / 9.0f, false);
    return proj * view;
}

math::Vec2 project_world_to_screen(
    const math::Vec3& world_pos,
    const math::Mat4& view_proj,
    math::Vec2 vp_origin,
    math::Vec2 vp_size,
    bool& out_visible) noexcept {
    const math::Vec4 clip = view_proj * math::Vec4{world_pos.x, world_pos.y, world_pos.z, 1.0f};
    if (clip.w <= 1e-4f) {
        out_visible = false;
        return {-9999.0f, -9999.0f};
    }
    const math::Vec3 ndc{clip.x / clip.w, clip.y / clip.w, clip.z / clip.w};
    if (ndc.z < 0.0f || ndc.z > 1.0f || ndc.x < -1.15f || ndc.x > 1.15f || ndc.y < -1.15f || ndc.y > 1.15f) {
        out_visible = false;
        return {-9999.0f, -9999.0f};
    }
    out_visible = true;
    return {
        vp_origin.x + (ndc.x * 0.5f + 0.5f) * vp_size.x,
        vp_origin.y + (0.5f - ndc.y * 0.5f) * vp_size.y,
    };
}

GameHudStats render_wow_combat_hud(
    ui::UiContext& ui,
    const Scene& scene,
    ecs::Entity player_entity,
    const CombatSystemState& combat_state,
    math::Vec2 vp_origin,
    math::Vec2 vp_size,
    const GameHudConfig& cfg,
    const SeamlessWorldHudInfo* world_hud) {
    GameHudStats stats{};
    if (vp_size.x < 16.0f || vp_size.y < 16.0f) {
        return stats;
    }

    auto& world = const_cast<ecs::World&>(scene.world());
    const auto* player_cc = (player_entity.is_valid() && world.alive(player_entity))
                                ? world.try_get<CombatantComponent>(player_entity)
                                : nullptr;

    if (!cfg.in_viewport && !ui.begin_hud_overlay("__vx_wow_combat_hud", vp_origin, vp_size)) {
        return stats;
    }

    // 0. 无缝大世界氛围滤镜（例如潜入深海时的蓝绿水下滤镜）
    if (world_hud != nullptr && world_hud->screen_tint.a > 0.01f) {
        ui.draw_rect_filled(
            vp_origin,
            {vp_origin.x + vp_size.x, vp_origin.y + vp_size.y},
            world_hud->screen_tint,
            0.0f);
    }

    const f32 aspect = vp_size.x / std::max(vp_size.y, 1.0f);
    const auto vp_mat = compute_primary_camera_view_proj(scene, aspect);

    // 1. 3D 投影头顶姓名板与血条
    if (cfg.show_nameplates && vp_mat) {
        const ecs::Entity selected_target = player_cc ? player_cc->target_entity : ecs::Entity::invalid();
        world.view<CombatantComponent>().each([&](ecs::Entity e, const CombatantComponent& cc) {
            if (e == player_entity || cc.dead) return;
            const math::Vec3 head_pos = hud_entity_pos(world, e) + math::Vec3{0.0f, cc.nameplate_height, 0.0f};
            bool vis = false;
            const math::Vec2 scr = project_world_to_screen(head_pos, *vp_mat, vp_origin, vp_size, vis);
            if (!vis) return;

            const bool is_sel = (e == selected_target);
            const bool hostile = player_cc ? is_hostile(player_cc->faction, cc.faction) : (cc.faction == CombatFaction::Enemy);
            const f32 bw = is_sel ? 104.0f : 86.0f;
            const f32 bh = 10.0f;
            const math::Vec2 bmin{scr.x - bw * 0.5f, scr.y - bh * 0.5f};
            const math::Vec2 bmax{scr.x + bw * 0.5f, scr.y + bh * 0.5f};

            const std::string name = hud_entity_label(world, e);
            const math::Vec2 ts = ui.calc_text_size(name);
            ui.draw_text_at(
                {scr.x - ts.x * 0.5f, bmin.y - ts.y - 2.0f},
                name,
                is_sel ? math::Color{1.0f, 0.88f, 0.28f, 1.0f} : math::Color{0.96f, 0.96f, 0.98f, 0.92f});

            ui.draw_rect_filled(bmin, bmax, {0.06f, 0.07f, 0.10f, 0.86f}, 2.0f);
            const f32 ratio = cc.hp_ratio();
            if (ratio > 0.001f) {
                ui.draw_rect_filled(
                    bmin,
                    {bmin.x + bw * ratio, bmax.y},
                    hostile ? math::Color{0.88f, 0.20f, 0.18f, 0.96f} : math::Color{0.24f, 0.82f, 0.36f, 0.96f},
                    2.0f);
            }
            ui.draw_rect(
                bmin, bmax,
                is_sel ? math::Color{1.0f, 0.84f, 0.20f, 1.0f} : math::Color{0.18f, 0.20f, 0.26f, 0.95f},
                2.0f, is_sel ? 2.0f : 1.0f);

            if (is_sel) {
                ui.draw_triangle_filled(
                    {scr.x, bmin.y - ts.y - 5.0f},
                    {scr.x - 6.0f, bmin.y - ts.y - 14.0f},
                    {scr.x + 6.0f, bmin.y - ts.y - 14.0f},
                    {1.0f, 0.86f, 0.18f, 1.0f});
            }
            ++stats.nameplates_drawn;
        });
    }

    // 2. 3D 投影上浮战斗飘字
    if (cfg.show_floating_text && vp_mat) {
        for (const auto& ft : combat_state.floating_texts) {
            bool vis = false;
            const math::Vec2 scr = project_world_to_screen(ft.world_pos, *vp_mat, vp_origin, vp_size, vis);
            if (!vis) continue;
            const f32 alpha = ft.lifetime > 1e-4f ? std::clamp(1.0f - (ft.elapsed / ft.lifetime), 0.0f, 1.0f) : 0.0f;
            const math::Vec2 ts = ui.calc_text_size(ft.text);
            const math::Color col{ft.color.r, ft.color.g, ft.color.b, alpha};
            ui.draw_text_at({scr.x - ts.x * 0.5f + 1.0f, scr.y + 1.0f}, ft.text, {0.0f, 0.0f, 0.0f, alpha * 0.78f});
            ui.draw_text_at({scr.x - ts.x * 0.5f, scr.y}, ft.text, col);
            ++stats.floating_texts_drawn;
        }
    }

    // 3. 左上角主角状态框
    if (cfg.show_player_frame && player_cc != nullptr && player_cc->battle.show_builtin_frame) {
        draw_unit_frame(
            ui,
            {vp_origin.x + 18.0f, vp_origin.y + 26.0f},
            hud_entity_label(world, player_entity),
            *player_cc,
            false,
            false,
            0.0f);
    }

    // 4. 右侧目标状态框
    if (cfg.show_target_frame && player_cc != nullptr &&
        player_cc->target_entity.is_valid() && world.alive(player_cc->target_entity)) {
        if (const auto* tgt_cc = world.try_get<CombatantComponent>(player_cc->target_entity); tgt_cc && !tgt_cc->dead) {
            const f32 dist = math::length(
                hud_entity_pos(world, player_cc->target_entity) - hud_entity_pos(world, player_entity));
            draw_unit_frame(
                ui,
                {vp_origin.x + 270.0f, vp_origin.y + 26.0f},
                hud_entity_label(world, player_cc->target_entity),
                *tgt_cc,
                true,
                is_hostile(player_cc->faction, tgt_cc->faction),
                dist);
            stats.target_frame_shown = true;
        }
    }

    // 5. 底部居中技能动作栏
    f32 bar_y = vp_origin.y + vp_size.y - 78.0f;
    if (cfg.show_action_bar && player_cc != nullptr && player_cc->battle.show_builtin_bar && !player_cc->skills.empty()) {
        const auto& layout = player_cc->battle;
        const usize n = std::min<usize>(player_cc->skills.size(), 9u);
        const f32 slot_gap = std::min(8.0f, vp_size.x * 0.012f);
        const f32 slot_size = std::min(layout.slot_size, std::max(1.0f,
            (vp_size.x - 16.0f + slot_gap) / static_cast<f32>(n) - slot_gap));
        bar_y = vp_origin.y + std::max(0.0f, vp_size.y - slot_size - layout.bottom_margin);
        const f32 total_w = static_cast<f32>(n) * slot_size + static_cast<f32>(n > 0 ? n - 1u : 0u) * slot_gap;
        stats.bar_width = total_w;
        const f32 start_x = vp_origin.x + (vp_size.x - total_w) * layout.bar_x;
        const auto mouse = ui.mouse_pos();
        if (layout.enabled && !player_cc->is_casting && vp_size.x >= 410 && bar_y > vp_origin.y + 40) {
            const auto& a = player_cc->action;
            const f32 cx = vp_origin.x + vp_size.x * 0.5f;
            const f32 y = bar_y - 35;
            const auto label = std::format("{}   J 连击   K 蓄力   L 格挡   U 闪避   I 换武",
                                          player_cc->greatsword() ? "巨剑" : "双刀");
            const f32 half = ui.calc_text_size(label).x * 0.5f + 10;
            ui.draw_rect_filled({cx-half,y}, {cx+half,y+24}, {0.035f,0.048f,0.078f,0.91f}, 5);
            const bool blocking = a.move == BattleMove::Guard;
            const math::Color accent = blocking ? math::Color{0.32f,0.85f,1,1} : math::Color{1,0.77f,0.38f,1};
            ui.draw_text_at({cx-half+10,y+4}, label, accent);
            if (a.move == BattleMove::Charging || blocking || a.flash > 0) {
                const f32 fraction = a.move == BattleMove::Charging ? a.charge : 1.0f;
                ui.draw_rect_filled({cx-half,y+21}, {cx-half+2*half*fraction,y+24}, accent);
            }
        }

        ui.draw_rect_filled(
            {start_x - 8.0f, bar_y - 6.0f},
            {start_x + total_w + 8.0f, bar_y + slot_size + 6.0f},
            {0.05f, 0.06f, 0.10f, 0.84f},
            6.0f);

        for (usize i = 0; i < n; ++i) {
            const auto resolved = player_cc->resolve_slot(i);
            const auto& sk = player_cc->skills[resolved];
            const f32 sx = start_x + static_cast<f32>(i) * (slot_size + slot_gap);
            const math::Vec2 smin{sx, bar_y};
            const math::Vec2 smax{sx + slot_size, bar_y + slot_size};
            const bool on_cd = sk.cooldown_remaining > 0.05f;
            const bool on_gcd = sk.triggers_gcd && player_cc->gcd_remaining > 0.05f;
            const bool enough_res = player_cc->resource >= sk.resource_cost;

            const math::Color fill = enough_res
                                         ? math::Color{sk.vfx_color.r * 0.28f, sk.vfx_color.g * 0.28f, sk.vfx_color.b * 0.28f, 0.94f}
                                         : math::Color{0.12f, 0.14f, 0.20f, 0.94f};
            ui.draw_rect_filled(smin, smax, fill, 5.0f);
            ui.draw_rect(
                smin, smax,
                (on_cd || on_gcd) ? math::Color{0.42f, 0.46f, 0.54f, 0.90f} : sk.vfx_color,
                5.0f, 1.8f);

            if (mouse.x >= smin.x && mouse.y >= smin.y && mouse.x < smax.x && mouse.y < smax.y) {
                stats.hovered_slot = static_cast<i32>(resolved);
                if (ui.is_mouse_clicked(0)) stats.clicked_slot = stats.hovered_slot;
                ui.draw_rect(smin, smax, {1,0.88f,0.55f,1}, 5, 2);
            }
            ui.draw_text_at({smin.x + 5.0f, smin.y + 3.0f}, std::to_string(i + 1), {1.0f, 0.92f, 0.62f, 1.0f});
            const math::Vec2 nsz = ui.calc_text_size(sk.display_name);
            ui.draw_text_at(
                {smin.x + (slot_size - nsz.x) * 0.5f, smin.y + slot_size - nsz.y - 5.0f},
                sk.display_name,
                {0.96f, 0.97f, 1.0f, 0.94f});

            if (on_cd) {
                const f32 frac = std::clamp(sk.cooldown_remaining / std::max(sk.cooldown_sec, 0.001f), 0.0f, 1.0f);
                ui.draw_rect_filled(
                    {smin.x, smax.y - slot_size * frac},
                    smax,
                    {0.02f, 0.03f, 0.06f, 0.72f},
                    4.0f);
                const std::string cd_str = std::format("{:.1f}", sk.cooldown_remaining);
                const math::Vec2 csz = ui.calc_text_size(cd_str);
                ui.draw_text_at(
                    {smin.x + (slot_size - csz.x) * 0.5f, smin.y + (slot_size - csz.y) * 0.5f},
                    cd_str,
                    {1.0f, 0.88f, 0.30f, 1.0f});
            } else if (on_gcd && player_cc->gcd_duration > 1e-4f) {
                const f32 frac = std::clamp(player_cc->gcd_remaining / player_cc->gcd_duration, 0.0f, 1.0f);
                ui.draw_rect_filled(
                    {smin.x, smax.y - slot_size * frac},
                    smax,
                    {0.05f, 0.07f, 0.12f, 0.42f},
                    4.0f);
            }
            ++stats.skill_slots_drawn;
        }
    }

    // 6. 施法读条
    if (cfg.show_cast_bar && player_cc != nullptr && player_cc->is_casting &&
        player_cc->casting_skill_index < player_cc->skills.size()) {
        const auto& sk = player_cc->skills[player_cc->casting_skill_index];
        const f32 cw = 260.0f;
        const f32 ch = 22.0f;
        const math::Vec2 cmin{vp_origin.x + (vp_size.x - cw) * 0.5f, bar_y - 38.0f};
        const math::Vec2 cmax{cmin.x + cw, cmin.y + ch};
        ui.draw_rect_filled(cmin, cmax, {0.06f, 0.08f, 0.12f, 0.90f}, 4.0f);
        ui.draw_rect_filled(cmin, {cmin.x + cw * player_cc->cast_progress(), cmax.y}, {0.96f, 0.72f, 0.18f, 0.95f}, 4.0f);
        ui.draw_rect(cmin, cmax, {0.98f, 0.88f, 0.44f, 1.0f}, 4.0f, 1.5f);
        const std::string txt = std::format("{}  {:.1f} / {:.1f}s", sk.display_name, player_cc->cast_elapsed, player_cc->cast_duration);
        const math::Vec2 tsz = ui.calc_text_size(txt);
        ui.draw_text_at({cmin.x + (cw - tsz.x) * 0.5f, cmin.y + (ch - tsz.y) * 0.5f}, txt, {1.0f, 1.0f, 1.0f, 1.0f});
        stats.cast_bar_shown = true;
    }

    // 7. 屏幕中上方状态提示横幅
    if (cfg.show_status_banner && player_cc != nullptr && !player_cc->last_status_message.empty()) {
        const math::Vec2 tsz = ui.calc_text_size(player_cc->last_status_message);
        const f32 cx = vp_origin.x + vp_size.x * 0.5f;
        const f32 by = vp_origin.y + 84.0f;
        ui.draw_rect_filled(
            {cx - tsz.x * 0.5f - 14.0f, by - 4.0f},
            {cx + tsz.x * 0.5f + 14.0f, by + tsz.y + 6.0f},
            {0.18f, 0.06f, 0.06f, 0.80f},
            4.0f);
        ui.draw_text_at({cx - tsz.x * 0.5f, by}, player_cc->last_status_message, {1.0f, 0.82f, 0.36f, 1.0f});
    }

    // 8. 无缝大世界区域切换横幅、右上角迷你罗盘与水下氧气条
    if (world_hud != nullptr && world_hud->enabled) {
        // 8a. 区域切换金色横幅
        if (world_hud->banner_alpha > 0.01f && !world_hud->banner_zone_name.empty()) {
            const std::string banner = std::format("—  {}  —", world_hud->banner_zone_name);
            const math::Vec2 bsz = ui.calc_text_size(banner);
            const f32 cx = vp_origin.x + vp_size.x * 0.5f;
            const f32 by = vp_origin.y + 126.0f;
            const f32 a = std::clamp(world_hud->banner_alpha, 0.0f, 1.0f);
            ui.draw_rect_filled(
                {cx - bsz.x * 0.5f - 28.0f, by - 8.0f},
                {cx + bsz.x * 0.5f + 28.0f, by + bsz.y + 8.0f},
                {0.04f, 0.05f, 0.08f, 0.72f * a},
                6.0f);
            ui.draw_text_at({cx - bsz.x * 0.5f + 1.0f, by + 1.0f}, banner, {0.0f, 0.0f, 0.0f, 0.85f * a});
            ui.draw_text_at({cx - bsz.x * 0.5f, by}, banner, {1.0f, 0.86f, 0.34f, a});
        }

        // 8b. 右上角迷你状态条（区域/移动形态/坐标/流式地块）
        const f32 mw = 236.0f;
        const f32 mh = 76.0f;
        const math::Vec2 mmin{vp_origin.x + vp_size.x - mw - 16.0f, vp_origin.y + 24.0f};
        const math::Vec2 mmax{mmin.x + mw, mmin.y + mh};
        ui.draw_rect_filled(mmin, mmax, {0.05f, 0.07f, 0.11f, 0.82f}, 6.0f);
        ui.draw_rect(mmin, mmax, {0.42f, 0.62f, 0.84f, 0.88f}, 6.0f, 1.5f);

        const char* mode_label = "陆行";
        math::Color mode_col{0.42f, 0.90f, 0.54f, 1.0f};
        if (world_hud->movement_mode == MovementMode::Swimming) {
            mode_label = world_hud->head_underwater ? "潜水" : "游泳";
            mode_col = {0.28f, 0.78f, 1.0f, 1.0f};
        } else if (world_hud->movement_mode == MovementMode::Flying) {
            mode_label = "飞行";
            mode_col = {1.0f, 0.84f, 0.32f, 1.0f};
        }
        ui.draw_text_at({mmin.x + 10.0f, mmin.y + 7.0f}, std::string{world_hud->zone_name}, {0.98f, 0.92f, 0.68f, 1.0f});
        ui.draw_text_at({mmax.x - 46.0f, mmin.y + 7.0f}, std::format("[{}]", mode_label), mode_col);
        ui.draw_text_at(
            {mmin.x + 10.0f, mmin.y + 29.0f},
            std::format("X:{:.0f}  Y:{:.1f}  Z:{:.0f}", world_hud->player_pos.x, world_hud->player_pos.y, world_hud->player_pos.z),
            {0.88f, 0.92f, 0.98f, 0.95f});
        ui.draw_text_at(
            {mmin.x + 10.0f, mmin.y + 49.0f},
            std::format("地块: {} (排队 {}) | G 飞行 / Space-X", world_hud->loaded_tiles, world_hud->pending_tiles),
            {0.72f, 0.80f, 0.90f, 0.90f});

        // 8c. 水下氧气条
        if (world_hud->head_underwater || world_hud->breath_ratio < 0.995f) {
            const f32 br = std::clamp(world_hud->breath_ratio, 0.0f, 1.0f);
            const f32 bw = 220.0f;
            const f32 bh = 16.0f;
            const math::Vec2 bmin{vp_origin.x + (vp_size.x - bw) * 0.5f, bar_y - 64.0f};
            const math::Vec2 bmax{bmin.x + bw, bmin.y + bh};
            ui.draw_rect_filled(bmin, bmax, {0.05f, 0.08f, 0.14f, 0.88f}, 4.0f);
            const math::Color bcol = (br < 0.25f) ? math::Color{0.92f, 0.24f, 0.20f, 0.96f}
                                                  : math::Color{0.20f, 0.72f, 1.0f, 0.96f};
            if (br > 0.001f) {
                ui.draw_rect_filled(bmin, {bmin.x + bw * br, bmax.y}, bcol, 4.0f);
            }
            ui.draw_rect(bmin, bmax, {0.62f, 0.86f, 1.0f, 0.95f}, 4.0f, 1.4f);
            const std::string btxt = std::format("氧气 {:.0f}%", br * 100.0f);
            const math::Vec2 tsz = ui.calc_text_size(btxt);
            ui.draw_text_at({bmin.x + (bw - tsz.x) * 0.5f, bmin.y + (bh - tsz.y) * 0.5f}, btxt, {1.0f, 1.0f, 1.0f, 1.0f});
        }
    }

    // 8d. 连击评级徽章（2 连击及以上显示，随评级变色并附带剩余时间进度条）
    if (player_cc && player_cc->combo_hit_count >= 2u) {
        const std::string_view rank = player_cc->combo_rank();
        math::Color rank_col{0.78f, 0.84f, 0.92f, 1.0f};
        if (rank == "SSS" || rank == "SS") rank_col = {1.0f, 0.32f, 0.28f, 1.0f};
        else if (rank == "S") rank_col = {1.0f, 0.78f, 0.18f, 1.0f};
        else if (rank == "A") rank_col = {0.98f, 0.56f, 0.20f, 1.0f};
        else if (rank == "B") rank_col = {0.36f, 0.86f, 1.0f, 1.0f};
        else if (rank == "C") rank_col = {0.42f, 0.92f, 0.56f, 1.0f};

        const f32 cw = 152.0f;
        const f32 ch = 54.0f;
        const math::Vec2 cmin{vp_origin.x + vp_size.x - cw - 18.0f, vp_origin.y + 112.0f};
        const math::Vec2 cmax{cmin.x + cw, cmin.y + ch};
        ui.draw_rect_filled(cmin, cmax, {0.06f, 0.08f, 0.12f, 0.86f}, 6.0f);
        ui.draw_rect(cmin, cmax, rank_col, 6.0f, 2.0f);
        ui.draw_text_at({cmin.x + 12.0f, cmin.y + 8.0f},
                        std::format("{} HITS", player_cc->combo_hit_count),
                        {0.98f, 0.98f, 1.0f, 1.0f});
        ui.draw_text_at({cmax.x - 38.0f, cmin.y + 8.0f},
                        std::format("[{}]", rank),
                        rank_col);
        const f32 dr = std::clamp(player_cc->combo_decay_timer / 4.0f, 0.0f, 1.0f);
        ui.draw_rect_filled({cmin.x + 10.0f, cmax.y - 12.0f}, {cmax.x - 10.0f, cmax.y - 6.0f}, {0.14f, 0.16f, 0.20f, 1.0f}, 2.0f);
        if (dr > 0.001f) {
            ui.draw_rect_filled({cmin.x + 10.0f, cmax.y - 12.0f},
                                {cmin.x + 10.0f + (cw - 20.0f) * dr, cmax.y - 6.0f},
                                rank_col, 2.0f);
        }
    }

    // 8e. RPG 经验进度条与金币/技能点摘要（紧贴底部边缘，不遮挡技能栏）
    if (cfg.show_action_bar && player_entity.is_valid() && world.alive(player_entity)) {
        if (const auto* inv = world.try_get<InventoryComponent>(player_entity)) {
            const f32 xpw = std::min(420.0f, vp_size.x - 36.0f);
            const f32 xph = 14.0f;
            const math::Vec2 xmin{vp_origin.x + (vp_size.x - xpw) * 0.5f, vp_origin.y + vp_size.y - xph - 4.0f};
            const math::Vec2 xmax{xmin.x + xpw, xmin.y + xph};
            const f32 xp_ratio = inv->xp_to_next_level > 0u
                                     ? std::clamp(static_cast<f32>(inv->xp) / static_cast<f32>(inv->xp_to_next_level), 0.0f, 1.0f)
                                     : 0.0f;
            ui.draw_rect_filled(xmin, xmax, {0.05f, 0.06f, 0.10f, 0.88f}, 3.0f);
            if (xp_ratio > 0.001f) {
                ui.draw_rect_filled(xmin, {xmin.x + xpw * xp_ratio, xmax.y}, {0.58f, 0.34f, 0.92f, 0.92f}, 3.0f);
            }
            ui.draw_rect(xmin, xmax, {0.72f, 0.58f, 0.96f, 0.82f}, 3.0f, 1.0f);
            const std::string xp_txt = std::format("Lv.{}  XP {}/{}  金币 {}  技能点 {}",
                                                   inv->level, inv->xp, inv->xp_to_next_level, inv->gold, inv->skill_points);
            const math::Vec2 tsz = ui.calc_text_size(xp_txt);
            ui.draw_text_at({xmin.x + (xpw - tsz.x) * 0.5f, xmin.y + (xph - tsz.y) * 0.5f},
                            xp_txt, {0.98f, 0.96f, 1.0f, 0.98f});
        }
    }

    // 后绘制的控件优先接收鼠标，按技能标识绑定，调整槽位顺序时不会串招。
    if (player_cc) {
        const auto mouse = ui.mouse_pos();
        const auto& widgets = player_cc->battle.widgets;
        for (usize i = 0; i < widgets.size(); ++i) {
            const auto& w = widgets[i];
            if (!w.visible) continue;
            const f32 width = std::min(w.width, vp_size.x);
            const f32 height = std::min(w.height, vp_size.y);
            const math::Vec2 start{vp_origin.x + w.x * (vp_size.x-width), vp_origin.y + w.y * (vp_size.y-height)};
            const math::Vec2 end{start.x+width,start.y+height};
            const bool over = mouse.x >= start.x && mouse.y >= start.y && mouse.x < end.x && mouse.y < end.y;
            std::string title = w.text;
            i32 slot = -1;
            f32 ratio = 0;
            if (w.kind == 1) ratio = player_cc->hp_ratio();
            if (w.kind == 2) ratio = player_cc->resource_ratio();
            if (w.kind == 3) ratio = player_cc->action.move == BattleMove::Charging ? player_cc->action.charge : 0;
            if (w.kind > 0 && w.kind < 4) title += std::format("  {:.0f}%", ratio*100);
            if (w.kind == 4) {
                const auto& skills = player_cc->skills;
                auto it = std::ranges::find(skills, w.skill_id, &SkillDefinition::id);
                if (it == skills.end()) title = "未绑定技能";
                else {
                    slot = static_cast<i32>(it - skills.begin());
                    title = it->display_name;
                    const f32 remaining = std::max(it->cooldown_remaining, it->triggers_gcd ? player_cc->gcd_remaining : 0.0f);
                    if (remaining > 0) title += std::format("  {:.1f}s", remaining);
                    else ratio = 1;
                }
            }
            if (over) {
                stats.hovered_widget = static_cast<i32>(i);
                stats.hovered_slot = slot;
                stats.clicked_slot = ui.is_mouse_clicked(0) ? slot : -1;
            }
            ui.draw_rect_filled(start,end,{0.035f,0.048f,0.078f,0.92f},5);
            if (ratio > 0) ui.draw_rect_filled(start,{start.x+width*ratio,end.y},w.tint,5);
            const bool selected = cfg.selected_widget == static_cast<i32>(i);
            ui.draw_rect(start,end,selected || over ? math::Color{1,0.76f,0.38f,1} : w.tint,5,selected ? 2.0f : 1.0f);
            const auto size = ui.calc_text_size(title);
            ui.draw_text_at({start.x + std::max(2.0f,(width-size.x)*0.5f),start.y+(height-size.y)*0.5f},
                            title,w.kind == 0 ? w.tint : math::Color{1,1,1,1});
        }
    }
    if (!cfg.in_viewport) ui.end_hud_overlay();
    return stats;
}

} // namespace vx::engine
