module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.ai;

namespace vx::engine {

namespace {

std::string entity_name_or_empty(const ecs::World& world, ecs::Entity e) {
    if (!e.is_valid() || !world.alive(e)) return {};
    if (const auto* nc = world.try_get<NameComponent>(e)) {
        return nc->name;
    }
    return {};
}

math::Vec3 entity_world_pos(const ecs::World& world, ecs::Entity e) noexcept {
    if (!e.is_valid() || !world.alive(e)) return math::Vec3::zero();
    if (const auto* tf = world.try_get<TransformComponent>(e)) {
        if (tf->dirty) {
            const auto* h = world.try_get<HierarchyComponent>(e);
            if (!h || !h->parent.is_valid()) {
                return tf->local.position;
            }
        }
        const math::Vec3 wp = tf->world_matrix.cols[3].xyz();
        if (std::isfinite(wp.x) && std::isfinite(wp.y) && std::isfinite(wp.z)) {
            return wp;
        }
        return tf->local.position;
    }
    return math::Vec3::zero();
}

math::Vec3 entity_forward_xz(const ecs::World& world, ecs::Entity e) noexcept {
    if (const auto* cc = world.try_get<CharacterControllerComponent>(e)) {
        return {std::sin(cc->facing_yaw_rad), 0.0f, std::cos(cc->facing_yaw_rad)};
    }
    if (const auto* tf = world.try_get<TransformComponent>(e)) {
        const math::Vec3 raw{tf->world_matrix.cols[2].x, 0.0f, tf->world_matrix.cols[2].z};
        return math::normalize_safe(raw, math::Vec3::forward());
    }
    return math::Vec3::forward();
}

void set_status_msg(CombatantComponent& c, std::string msg, f32 duration = 2.0f) {
    c.last_status_message = std::move(msg);
    c.status_message_timer = duration;
}

void set_entity_yaw_toward(ecs::World& world, ecs::Entity e, const math::Vec3& dir_xz) noexcept {
    const f32 len = std::hypot(dir_xz.x, dir_xz.z);
    if (len < 1e-4f) return;
    const f32 yaw = std::atan2(dir_xz.x / len, dir_xz.z / len);
    if (auto* cc = world.try_get<CharacterControllerComponent>(e)) {
        cc->facing_yaw_rad = yaw;
        if (auto* tf = world.try_get<TransformComponent>(e)) {
            apply_character_rotation(*tf, *cc);
        }
    } else if (auto* tf = world.try_get<TransformComponent>(e)) {
        tf->set_rotation(math::Quat::from_axis_angle(math::Vec3::up(), yaw));
    }
}

void spawn_combat_vfx_burst(
    Scene& scene,
    const math::Vec3& pos,
    const math::Color& color,
    bool is_heal,
    f32 lifetime = 0.75f) {
    const ecs::Entity vfx_e = scene.spawn("__vx_combat_vfx").with_position(pos).entity();
    ParticleEmitterComponent pe{};
    pe.enabled = true;
    pe.emit_rate = is_heal ? 36.0f : 52.0f;
    pe.base_velocity = is_heal ? math::Vec3{0.0f, 1.8f, 0.0f} : math::Vec3{0.0f, 1.2f, 0.0f};
    pe.spread = is_heal ? 0.55f : 1.45f;
    pe.gravity = is_heal ? math::Vec3{0.0f, -0.4f, 0.0f} : math::Vec3{0.0f, -5.2f, 0.0f};
    pe.start_size = is_heal ? 0.16f : 0.18f;
    pe.end_size = 0.02f;
    pe.start_color = color;
    pe.end_color = {color.r * 0.4f, color.g * 0.4f, color.b * 0.4f, 0.0f};
    pe.max_particles = 28;
    // 预生成一批颗粒确保首帧即可看到打击火花
    update_particle_emitter(pe, pos, 0.08f);
    scene.world().emplace<ParticleEmitterComponent>(vfx_e, std::move(pe));
    scene.world().emplace<CombatVfxLifetimeComponent>(vfx_e, CombatVfxLifetimeComponent{.remaining_sec = lifetime});
}

void play_hit_sfx(audio::AudioEngine* audio, const math::Vec3& pos, bool is_heal, bool is_crit) {
    if (!audio || !audio->is_initialized()) return;
    const std::string_view key = is_heal ? "combat_heal" : (is_crit ? "combat_crit" : "combat_hit");
    auto clip = audio->find_clip(key);
    if (!clip.is_valid()) {
        if (is_heal) {
            clip = audio->register_clip(std::string{key}, audio::make_sine_wave(660.0f, 0.16f, 48000, 0.35f));
        } else if (is_crit) {
            clip = audio->register_clip(std::string{key}, audio::make_impact_sfx(0.16f, 48000, 210.0f));
        } else {
            clip = audio->register_clip(std::string{key}, audio::make_impact_sfx(0.11f, 48000, 145.0f));
        }
    }
    if (clip.is_valid()) {
        (void)audio->play(clip, {
            .bus = audio::AudioBus::Sfx,
            .volume = is_crit ? 0.65f : 0.42f,
            .spatial = true,
            .position = pos,
        });
    }
}

void play_cast_sfx(audio::AudioEngine* audio, const math::Vec3& pos, SkillType type) {
    if (!audio || !audio->is_initialized()) return;
    const std::string_view key = (type == SkillType::SelfHeal) ? "combat_cast_heal" : "combat_cast_swing";
    auto clip = audio->find_clip(key);
    if (!clip.is_valid()) {
        clip = (type == SkillType::SelfHeal)
                   ? audio->register_clip(std::string{key}, audio::make_sine_wave(520.0f, 0.14f, 48000, 0.28f))
                   : audio->register_clip(std::string{key}, audio::make_sine_wave(340.0f, 0.09f, 48000, 0.30f));
    }
    if (clip.is_valid()) {
        (void)audio->play(clip, {
            .bus = audio::AudioBus::Sfx,
            .volume = 0.38f,
            .spatial = true,
            .position = pos,
        });
    }
}

bool roll_crit(CombatSystemState* state, f32 crit_chance) noexcept {
    if (!state || crit_chance <= 0.0f) return false;
    if (crit_chance >= 1.0f) return true;
    return state->rng.next_f32() < crit_chance;
}

void execute_skill_effect(
    Scene& scene,
    ecs::Entity actor,
    usize skill_index,
    ecs::Entity explicit_target,
    CombatSystemState* state,
    audio::AudioEngine* audio) {
    auto& world = scene.world();
    if (!world.alive(actor)) return;
    auto* cc = world.try_get<CombatantComponent>(actor);
    if (!cc || skill_index >= cc->skills.size()) return;

    // 拷贝关键参数，防止后续 spawn_projectile/vfx 引发组件池重新分配
    const SkillDefinition skill = cc->skills[skill_index];
    const CombatFaction faction = cc->faction;
    const f32 crit_chance = cc->crit_chance;
    const f32 crit_mult = cc->crit_multiplier;
    const f32 attack_power = cc->attack_power;
    const math::Vec3 actor_pos = entity_world_pos(world, actor);
    const math::Vec3 actor_fwd = entity_forward_xz(world, actor);

    if (auto* anim = world.try_get<AnimatorComponent>(actor)) {
        anim->state_machine.fire_trigger("attack");
    }
    play_cast_sfx(audio, actor_pos, skill.type);

    switch (skill.type) {
    case SkillType::SelfHeal: {
        const bool is_crit = roll_crit(state, crit_chance);
        const f32 heal_raw = is_crit ? skill.damage_or_heal * crit_mult : skill.damage_or_heal;
        (void)apply_combat_damage(scene, actor, actor, heal_raw, skill.id, is_crit, true, state, audio);
        break;
    }
    case SkillType::MeleeArc: {
        ecs::Entity target = explicit_target;
        if (!target.is_valid() || !world.alive(target)) {
            if (auto* live_cc = world.try_get<CombatantComponent>(actor)) {
                target = resolve_combat_target(world, *live_cc);
            }
        }
        if (target.is_valid() && world.alive(target)) {
            const bool is_crit = roll_crit(state, crit_chance);
            const f32 eff_base = skill.damage_or_heal + attack_power * 0.5f;
            const f32 dmg_raw = is_crit ? eff_base * crit_mult : eff_base;
            (void)apply_combat_damage(scene, actor, target, dmg_raw, skill.id, is_crit, false, state, audio);
        }
        break;
    }
    case SkillType::AreaBlast: {
        const f32 radius = std::max(skill.radius, skill.range);
        std::vector<ecs::Entity> victims;
        world.view<CombatantComponent>().each([&](ecs::Entity e, const CombatantComponent& victim) {
            if (e == actor || victim.dead) return;
            if (!is_hostile(faction, victim.faction)) return;
            const math::Vec3 vpos = entity_world_pos(world, e);
            if (math::length(vpos - actor_pos) <= radius) {
                victims.push_back(e);
            }
        });
        spawn_combat_vfx_burst(scene, actor_pos + math::Vec3{0.0f, 1.0f, 0.0f}, skill.vfx_color, false, 0.65f);
        for (const ecs::Entity v : victims) {
            const bool is_crit = roll_crit(state, crit_chance);
            const f32 eff_base = skill.damage_or_heal + attack_power * 0.5f;
            const f32 dmg_raw = is_crit ? eff_base * crit_mult : eff_base;
            (void)apply_combat_damage(scene, actor, v, dmg_raw, skill.id, is_crit, false, state, audio);
        }
        break;
    }
    case SkillType::Projectile: {
        ecs::Entity target = explicit_target;
        if (!target.is_valid() || !world.alive(target)) {
            if (auto* live_cc = world.try_get<CombatantComponent>(actor)) {
                target = resolve_combat_target(world, *live_cc);
            }
        }
        const math::Vec3 spawn_pos = actor_pos + math::Vec3{0.0f, 1.25f, 0.0f} + actor_fwd * 0.55f;
        math::Vec3 dir = actor_fwd;
        if (target.is_valid() && world.alive(target)) {
            const math::Vec3 tgt_center = entity_world_pos(world, target) + math::Vec3{0.0f, 1.1f, 0.0f};
            dir = math::normalize_safe(tgt_center - spawn_pos, actor_fwd);
        }

        const ecs::Entity proj_e = scene.spawn("__vx_projectile").with_position(spawn_pos).entity();
        world.emplace<CombatProjectileComponent>(proj_e, CombatProjectileComponent{
            .owner = actor,
            .target = target,
            .faction = faction,
            .skill_id = skill.id,
            .raw_damage = skill.damage_or_heal + attack_power * 0.5f,
            .crit_chance = crit_chance,
            .crit_multiplier = crit_mult,
            .speed = std::max(skill.projectile_speed, 2.0f),
            .hit_radius = 0.72f,
            .life_remaining = 3.5f,
            .homing = target.is_valid(),
            .direction = dir,
            .color = skill.vfx_color,
        });
        world.emplace<ParticleEmitterComponent>(proj_e, ParticleEmitterComponent{
            .enabled = true,
            .emit_rate = 44.0f,
            .base_velocity = {0.0f, 0.1f, 0.0f},
            .spread = 0.18f,
            .gravity = {0.0f, 0.0f, 0.0f},
            .start_size = 0.22f,
            .end_size = 0.03f,
            .start_color = skill.vfx_color,
            .end_color = {skill.vfx_color.r * 0.5f, skill.vfx_color.g * 0.2f, 0.05f, 0.0f},
            .max_particles = 32,
        });
        world.emplace<PointLightComponent>(proj_e, PointLightComponent{
            .color = skill.vfx_color,
            .intensity = 4.2f,
            .range = 6.0f,
            .enabled = true,
        });
        break;
    }
    }
}

void draw_circle_xz(DebugDraw& dbg, const math::Vec3& center, f32 radius, const math::Color& color, u32 segments = 24) {
    if (segments < 8) segments = 8;
    for (u32 i = 0; i < segments; ++i) {
        const f32 a0 = (static_cast<f32>(i) / static_cast<f32>(segments)) * math::kTwoPi;
        const f32 a1 = (static_cast<f32>(i + 1u) / static_cast<f32>(segments)) * math::kTwoPi;
        const math::Vec3 p0{center.x + std::cos(a0) * radius, center.y, center.z + std::sin(a0) * radius};
        const math::Vec3 p1{center.x + std::cos(a1) * radius, center.y, center.z + std::sin(a1) * radius};
        dbg.line(p0, p1, color);
    }
}

} // namespace

std::vector<SkillDefinition> make_default_wow_skills() {
    return {
        SkillDefinition{
            .id = "heroic_strike",
            .display_name = "英勇打击",
            .hotkey_label = "1",
            .type = SkillType::MeleeArc,
            .damage_or_heal = 28.0f,
            .resource_cost = 12.0f,
            .cooldown_sec = 1.5f,
            .cast_time_sec = 0.0f,
            .range = 3.8f,
            .radius = 0.0f,
            .arc_deg = 135.0f,
            .triggers_gcd = true,
            .requires_target = true,
            .requires_facing = true,
            .vfx_color = {1.0f, 0.80f, 0.25f, 1.0f},
        },
        SkillDefinition{
            .id = "fireball",
            .display_name = "火球术",
            .hotkey_label = "2",
            .type = SkillType::Projectile,
            .damage_or_heal = 46.0f,
            .resource_cost = 22.0f,
            .cooldown_sec = 2.5f,
            .cast_time_sec = 1.1f,
            .range = 24.0f,
            .projectile_speed = 19.0f,
            .triggers_gcd = true,
            .requires_target = true,
            .requires_facing = false,
            .vfx_color = {1.0f, 0.42f, 0.12f, 1.0f},
        },
        SkillDefinition{
            .id = "whirlwind",
            .display_name = "旋风斩",
            .hotkey_label = "3",
            .type = SkillType::AreaBlast,
            .damage_or_heal = 34.0f,
            .resource_cost = 26.0f,
            .cooldown_sec = 5.0f,
            .cast_time_sec = 0.0f,
            .range = 4.6f,
            .radius = 4.6f,
            .triggers_gcd = true,
            .requires_target = false,
            .requires_facing = false,
            .vfx_color = {0.35f, 0.88f, 1.0f, 1.0f},
        },
        SkillDefinition{
            .id = "flash_heal",
            .display_name = "圣光闪现",
            .hotkey_label = "4",
            .type = SkillType::SelfHeal,
            .damage_or_heal = 42.0f,
            .resource_cost = 24.0f,
            .cooldown_sec = 4.0f,
            .cast_time_sec = 0.8f,
            .range = 0.0f,
            .triggers_gcd = true,
            .requires_target = false,
            .requires_facing = false,
            .vfx_color = {0.32f, 1.0f, 0.56f, 1.0f},
        },
    };
}

std::vector<SkillDefinition> make_default_enemy_skills() {
    return {
        SkillDefinition{
            .id = "enemy_claw",
            .display_name = "撕裂攻击",
            .hotkey_label = "1",
            .type = SkillType::MeleeArc,
            .damage_or_heal = 12.0f,
            .resource_cost = 0.0f,
            .cooldown_sec = 1.6f,
            .cast_time_sec = 0.0f,
            .range = 3.4f,
            .arc_deg = 160.0f,
            .triggers_gcd = true,
            .requires_target = true,
            .requires_facing = false,
            .vfx_color = {1.0f, 0.25f, 0.22f, 1.0f},
        },
    };
}

ecs::Entity resolve_combat_target(ecs::World& world, CombatantComponent& actor) noexcept {
    if (actor.target_entity.is_valid() && world.alive(actor.target_entity)) {
        const auto* tc = world.try_get<CombatantComponent>(actor.target_entity);
        if (tc && !tc->dead) {
            if (actor.target_name.empty()) {
                actor.target_name = entity_name_or_empty(world, actor.target_entity);
            }
            return actor.target_entity;
        }
    }
    actor.target_entity = ecs::Entity::invalid();
    actor.target_name.clear();
    return ecs::Entity::invalid();
}

ecs::Entity cycle_combat_target(ecs::World& world, ecs::Entity actor, f32 max_range) noexcept {
    if (!actor.is_valid() || !world.alive(actor)) return ecs::Entity::invalid();
    auto* cc = world.try_get<CombatantComponent>(actor);
    if (!cc) return ecs::Entity::invalid();

    const math::Vec3 my_pos = entity_world_pos(world, actor);
    const math::Vec3 my_fwd = entity_forward_xz(world, actor);

    struct Candidate {
        ecs::Entity entity{};
        f32 dist{0.0f};
        bool in_front{false};
    };
    std::vector<Candidate> candidates;
    world.view<CombatantComponent>().each([&](ecs::Entity e, const CombatantComponent& other) {
        if (e == actor || other.dead) return;
        if (!is_hostile(cc->faction, other.faction)) return;
        const math::Vec3 diff = entity_world_pos(world, e) - my_pos;
        const f32 dist = math::length(diff);
        if (dist > max_range) return;
        const math::Vec3 dir_xz = math::normalize_safe({diff.x, 0.0f, diff.z}, my_fwd);
        const bool in_front = math::dot(my_fwd, dir_xz) >= 0.0f;
        candidates.push_back({e, dist, in_front});
    });

    if (candidates.empty()) {
        cc->target_entity = ecs::Entity::invalid();
        cc->target_name.clear();
        return ecs::Entity::invalid();
    }

    // 优先面向前方的目标，其次按距离升序排列
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        if (a.in_front != b.in_front) return a.in_front > b.in_front;
        return a.dist < b.dist;
    });

    usize pick_idx = 0;
    const ecs::Entity cur = resolve_combat_target(world, *cc);
    if (cur.is_valid()) {
        for (usize i = 0; i < candidates.size(); ++i) {
            if (candidates[i].entity == cur) {
                pick_idx = (i + 1u) % candidates.size();
                break;
            }
        }
    }

    cc->target_entity = candidates[pick_idx].entity;
    cc->target_name = entity_name_or_empty(world, cc->target_entity);
    return cc->target_entity;
}

ecs::Entity pick_combat_target_by_ray(
    const Scene& scene,
    ecs::Entity actor,
    const math::Ray& ray,
    f32 max_range) {
    auto& world = const_cast<ecs::World&>(scene.world());
    if (!actor.is_valid() || !world.alive(actor)) return ecs::Entity::invalid();
    auto* cc = world.try_get<CombatantComponent>(actor);
    if (!cc) return ecs::Entity::invalid();

    ecs::Entity best = ecs::Entity::invalid();
    f32 best_t = max_range;
    world.view<CombatantComponent, TransformComponent>().each(
        [&](ecs::Entity e, const CombatantComponent& other, const TransformComponent&) {
            if (e == actor || other.dead) return;
            const math::Vec3 pos = entity_world_pos(world, e);
            const math::Aabb box = math::Aabb::from_center_extents(
                pos + math::Vec3{0.0f, 1.0f, 0.0f},
                {0.65f, 1.15f, 0.65f});
            if (auto hit_t = math::intersect_ray_aabb(ray, box); hit_t && *hit_t >= 0.0f && *hit_t < best_t) {
                best_t = *hit_t;
                best = e;
            }
        });

    if (best.is_valid()) {
        cc->target_entity = best;
        cc->target_name = entity_name_or_empty(world, best);
    }
    return best;
}

void clear_combat_target(ecs::World& world, ecs::Entity actor) noexcept {
    if (!actor.is_valid() || !world.alive(actor)) return;
    if (auto* cc = world.try_get<CombatantComponent>(actor)) {
        cc->target_entity = ecs::Entity::invalid();
        cc->target_name.clear();
    }
}

f32 apply_combat_damage(
    Scene& scene,
    ecs::Entity attacker,
    ecs::Entity target,
    f32 raw_damage,
    std::string_view skill_id,
    bool is_crit,
    bool is_heal,
    CombatSystemState* state,
    audio::AudioEngine* audio) {
    auto& world = scene.world();
    if (!target.is_valid() || !world.alive(target)) return 0.0f;
    auto* target_cc = world.try_get<CombatantComponent>(target);
    if (!target_cc || (target_cc->dead && !is_heal)) return 0.0f;

    const math::Vec3 hit_pos = entity_world_pos(world, target) + math::Vec3{0.0f, 1.25f, 0.0f};
    f32 final_amount = std::max(0.0f, raw_damage);
    bool killed = false;

    if (is_heal) {
        const f32 prev_hp = target_cc->hp;
        target_cc->hp = std::min(target_cc->max_hp, target_cc->hp + final_amount);
        final_amount = target_cc->hp - prev_hp;
        spawn_combat_vfx_burst(scene, hit_pos, {0.32f, 1.0f, 0.56f, 1.0f}, true, 0.85f);
        play_hit_sfx(audio, hit_pos, true, is_crit);
    } else {
        auto& guard = target_cc->action;
        if (guard.dodge_left > 0) {
            target_cc->resource = std::min(target_cc->max_resource, target_cc->resource + 20.0f);
            set_status_msg(*target_cc, "完美闪避!", 0.8f);
            if (state) {
                state->slowmo_remaining = std::max(state->slowmo_remaining, 0.45f);
                state->time_scale = state->effective_time_scale();
                FloatingCombatText fct{};
                fct.world_pos = hit_pos + math::Vec3{0.0f, 0.55f, 0.0f};
                fct.text = "完美闪避!";
                fct.color = {0.42f, 0.92f, 1.0f, 1.0f};
                fct.lifetime = 0.9f;
                fct.rise_speed = 1.4f;
                fct.is_crit = true;
                state->floating_texts.push_back(std::move(fct));
            }
            return 0;
        }
        if (guard.move == BattleMove::Guard && world.alive(attacker) &&
            math::dot(entity_forward_xz(world, target), entity_world_pos(world, attacker) -
                      entity_world_pos(world, target)) > 0) {
            if (guard.frame < target_cc->battle.parry_frames) {
                const math::Vec3 parry_dir = math::normalize_safe(
                    (entity_world_pos(world, attacker) - entity_world_pos(world, target)) * math::Vec3{1.0f, 0.0f, 1.0f},
                    entity_forward_xz(world, target));
                if (auto* source = world.try_get<CombatantComponent>(attacker)) {
                    source->action.stagger = 0.65f;
                    // 只有传入 state 时（实时打击感路径）才施加弹性击退，保持既有纯格挡弹反距离语义
                    if (state) {
                        source->knockback_velocity += parry_dir * 6.5f;
                    }
                }
                if (auto* src_anim = world.try_get<AnimatorComponent>(attacker)) {
                    trigger_animator_hit_flash(*src_anim, {1.0f, 0.92f, 0.45f, 1.0f}, 0.95f);
                }
                guard.counter_left = 1.0f;
                guard.flash = 0.16f;
                set_status_msg(*target_cc, "完美格挡 · 反击", 1.0f);
                if (state) {
                    if (state->enable_hitstop) {
                        state->hitstop_remaining = std::max(state->hitstop_remaining, 0.095f);
                    }
                    state->slowmo_remaining = std::max(state->slowmo_remaining, 0.35f);
                    state->camera_shake_trauma = std::min(1.0f, state->camera_shake_trauma + 0.45f);
                    state->time_scale = state->effective_time_scale();
                }
                return 0;
            }
            const f32 cost = std::max(1.0f, raw_damage * 0.5f);
            if (target_cc->resource >= cost) {
                target_cc->resource -= cost;
                raw_damage *= 0.2f;
                set_status_msg(*target_cc, "格挡", 0.45f);
            } else {
                target_cc->resource = 0;
                guard = {};
                guard.stagger = 0.55f;
                set_status_msg(*target_cc, "破防", 0.55f);
            }
        }
        const f32 mitigation = 100.0f / (100.0f + std::max(0.0f, target_cc->armor));
        final_amount = std::max(1.0f, std::round(raw_damage * mitigation));
        target_cc->hp = std::max(0.0f, target_cc->hp - final_amount);
        target_cc->in_combat = true;
        target_cc->out_of_combat_timer = 0.0f;

        if (attacker.is_valid() && world.alive(attacker)) {
            target_cc->last_attacker = attacker;
            const math::Vec3 att_pos = entity_world_pos(world, attacker);
            const math::Vec3 tgt_pos = entity_world_pos(world, target);
            const math::Vec3 tgt_fwd = entity_forward_xz(world, target);
            const math::Vec3 dir_xz = math::normalize_safe(
                (tgt_pos - att_pos) * math::Vec3{1.0f, 0.0f, 1.0f},
                -tgt_fwd);
            const math::Vec3 to_att = -dir_xz;
            const math::Vec3 tgt_right{-tgt_fwd.z, 0.0f, tgt_fwd.x};
            target_cc->hit_direction_angle_deg = math::to_degrees(
                std::atan2(math::dot(to_att, tgt_right), math::dot(to_att, tgt_fwd)));
            target_cc->knockback_velocity += dir_xz * (is_crit ? 7.5f : 4.2f);

            const f32 poise_dmg = std::max(12.0f, final_amount * (is_crit ? 1.8f : 1.1f));
            target_cc->poise = std::max(0.0f, target_cc->poise - poise_dmg);
            if (target_cc->poise <= 0.0f && target_cc->hp > 0.0f) {
                target_cc->action.stagger = std::max(target_cc->action.stagger, 0.55f);
                target_cc->poise = target_cc->max_poise;
                set_status_msg(*target_cc, "破韧硬直", 0.55f);
            }

            if (auto* att_cc = world.try_get<CombatantComponent>(attacker)) {
                att_cc->in_combat = true;
                att_cc->out_of_combat_timer = 0.0f;
                att_cc->total_damage_dealt += final_amount;
                ++att_cc->combo_hit_count;
                att_cc->combo_decay_timer = 4.0f;
            }
            if (auto* t_anim = world.try_get<AnimatorComponent>(target)) {
                t_anim->state_machine.set_float("hit_dir", target_cc->hit_direction_angle_deg);
                trigger_animator_hit_flash(
                    *t_anim,
                    is_crit ? math::Color{1.0f, 0.90f, 0.40f, 1.0f} : math::Color{1.0f, 0.36f, 0.28f, 1.0f},
                    is_crit ? 1.0f : 0.72f);
                if (const auto* t_tf = world.try_get<TransformComponent>(target)) {
                    add_spring_impulse(*t_anim, t_tf->world_matrix, dir_xz * (is_crit ? 14.0f : 8.0f));
                }
            }
            if (state) {
                const math::Vec3 swing_side{-dir_xz.z, 0.0f, dir_xz.x};
                const math::Color tr_col = is_crit
                                               ? math::Color{1.0f, 0.88f, 0.25f, 1.0f}
                                               : math::Color{1.0f, 0.58f, 0.24f, 1.0f};
                record_weapon_slash_trail(*state, hit_pos - swing_side * 0.45f, hit_pos + swing_side * 0.85f + math::Vec3{0.0f, 0.35f, 0.0f}, tr_col, 0.22f);
            }
            // 拉取敌怪仇恨
            if (auto* ai = world.try_get<CombatEnemyAiComponent>(target); ai && ai->enabled) {
                ai->threat_target = attacker;
                if (ai->state == EnemyAiState::Patrol || ai->state == EnemyAiState::Alert ||
                    ai->state == EnemyAiState::ReturnHome) {
                    ai->state = EnemyAiState::Chase;
                }
            }
        }

        if (target_cc->hp <= 0.0f) {
            target_cc->dead = true;
            target_cc->action = {};
            target_cc->death_timer = 0.0f;
            target_cc->is_casting = false;
            target_cc->in_combat = false;
            killed = true;
            if (auto* anim = world.try_get<AnimatorComponent>(target)) {
                anim->state_machine.set_bool("casting", false);
                anim->state_machine.set_bool("dead", true);
            }
            if (auto* ai = world.try_get<CombatEnemyAiComponent>(target)) {
                ai->state = EnemyAiState::Dead;
            }
            if (attacker.is_valid() && world.alive(attacker)) {
                if (auto* att_cc = world.try_get<CombatantComponent>(attacker)) {
                    ++att_cc->kills;
                    if (att_cc->target_entity == target) {
                        att_cc->target_entity = ecs::Entity::invalid();
                        att_cc->target_name.clear();
                    }
                }
            }
            if (state) {
                ++state->total_kills;
            }
        } else {
            if (auto* anim = world.try_get<AnimatorComponent>(target)) {
                anim->state_machine.fire_trigger("hit");
            }
        }

        spawn_combat_vfx_burst(
            scene,
            hit_pos,
            is_crit ? math::Color{1.0f, 0.85f, 0.18f, 1.0f} : math::Color{1.0f, 0.40f, 0.20f, 1.0f},
            false,
            is_crit ? 0.85f : 0.55f);
        play_hit_sfx(audio, hit_pos, false, is_crit);
    }

    if (state) {
        if (!is_heal) {
            ++state->total_hits;
            state->camera_shake_trauma = std::min(1.0f, state->camera_shake_trauma + (is_crit ? 0.35f : 0.14f));
            state->camera_shake_timer = 0.18f;
            if (state->enable_hitstop) {
                state->hitstop_remaining = std::max(state->hitstop_remaining, is_crit ? 0.075f : 0.035f);
            }
            state->time_scale = state->effective_time_scale();
        }
        FloatingCombatText fct{};
        fct.world_pos = entity_world_pos(world, target) +
                        math::Vec3{(state->rng.next_f32() - 0.5f) * 0.45f,
                                   target_cc->nameplate_height - 0.15f,
                                   (state->rng.next_f32() - 0.5f) * 0.25f};
        if (is_heal) {
            fct.text = std::format("+{:.0f}", final_amount);
            fct.color = {0.32f, 1.0f, 0.52f, 1.0f};
        } else if (is_crit) {
            fct.text = std::format("暴击! {:.0f}", final_amount);
            fct.color = {1.0f, 0.86f, 0.16f, 1.0f};
        } else if (target_cc->faction == CombatFaction::Player) {
            fct.text = std::format("-{:.0f}", final_amount);
            fct.color = {1.0f, 0.30f, 0.26f, 1.0f};
        } else {
            fct.text = std::format("-{:.0f}", final_amount);
            fct.color = {1.0f, 0.96f, 0.88f, 1.0f};
        }
        fct.lifetime = is_crit ? 1.45f : 1.15f;
        fct.rise_speed = is_crit ? 1.55f : 1.25f;
        fct.is_crit = is_crit;
        fct.is_heal = is_heal;
        state->floating_texts.push_back(std::move(fct));
    }

    world.events().publish(CombatDamageEvent{
        .attacker = attacker,
        .target = target,
        .skill_id = std::string{skill_id},
        .raw_amount = raw_damage,
        .final_amount = final_amount,
        .is_crit = is_crit,
        .is_heal = is_heal,
        .killed = killed,
        .hit_position = hit_pos,
    });

    return final_amount;
}

static void start_skill_cooldown(CombatantComponent& unit, SkillDefinition& skill) {
    skill.cooldown_remaining = skill.cooldown_sec;
    if (skill.cooldown_group.empty()) return;
    for (auto& other : unit.skills) {
        if (other.cooldown_group == skill.cooldown_group)
            other.cooldown_remaining = std::max(other.cooldown_remaining, skill.cooldown_sec);
    }
}

bool try_cast_skill(
    Scene& scene,
    ecs::Entity actor,
    usize skill_index,
    CombatSystemState* state,
    audio::AudioEngine* audio) {
    auto& world = scene.world();
    if (!actor.is_valid() || !world.alive(actor)) return false;
    auto* cc = world.try_get<CombatantComponent>(actor);
    if (!cc || skill_index >= cc->skills.size()) return false;
    if (cc->action.stagger > 0 || cc->action.move != BattleMove::Idle) return false;

    if (cc->dead) {
        set_status_msg(*cc, "你已阵亡，无法施法");
        return false;
    }
    if (cc->is_casting) {
        set_status_msg(*cc, "正在施法中");
        return false;
    }

    auto& skill = cc->skills[skill_index];
    if (skill.triggers_gcd && cc->gcd_remaining > 1e-4f) {
        set_status_msg(*cc, "公共冷却尚未就绪");
        return false;
    }
    if (skill.cooldown_remaining > 1e-4f) {
        set_status_msg(*cc, std::format("{} 冷却中 ({:.1f}s)", skill.display_name, skill.cooldown_remaining));
        return false;
    }
    if (cc->resource < skill.resource_cost) {
        set_status_msg(*cc, "能量不足");
        return false;
    }

    ecs::Entity target = ecs::Entity::invalid();
    if (skill.requires_target) {
        target = resolve_combat_target(world, *cc);
        if (!target.is_valid()) {
            set_status_msg(*cc, "需要先锁定一个目标");
            return false;
        }
        const auto* tc = world.try_get<CombatantComponent>(target);
        if (!tc || tc->dead || !is_hostile(cc->faction, tc->faction)) {
            set_status_msg(*cc, "无效的敌对目标");
            return false;
        }
        const math::Vec3 my_pos = entity_world_pos(world, actor);
        const math::Vec3 tgt_pos = entity_world_pos(world, target);
        const math::Vec3 diff = tgt_pos - my_pos;
        const f32 dist = math::length(diff);
        if (dist > skill.range) {
            set_status_msg(*cc, "距离太远");
            return false;
        }
        if (skill.requires_facing && dist > 0.25f) {
            const math::Vec3 my_fwd = entity_forward_xz(world, actor);
            const math::Vec3 dir_xz = math::normalize_safe({diff.x, 0.0f, diff.z}, my_fwd);
            const f32 min_cos = std::cos(math::to_radians(std::clamp(skill.arc_deg * 0.5f, 15.0f, 180.0f)));
            if (math::dot(my_fwd, dir_xz) < min_cos) {
                set_status_msg(*cc, "需要面向目标");
                return false;
            }
        }
    }

    if (skill.cast_time_sec > 1e-4f) {
        cc->is_casting = true;
        cc->casting_skill_index = skill_index;
        cc->cast_skill_id = skill.id;
        cc->cast_elapsed = 0.0f;
        cc->cast_duration = skill.cast_time_sec;
        cc->cast_target_entity = target;
        if (auto* anim = world.try_get<AnimatorComponent>(actor)) {
            anim->state_machine.set_bool("casting", true);
        }
        return true;
    }

    // 瞬发技能：先扣资源与进入冷却，再结算效果
    cc->resource = std::max(0.0f, cc->resource - skill.resource_cost);
    start_skill_cooldown(*cc, skill);
    if (skill.triggers_gcd) {
        cc->gcd_remaining = cc->gcd_duration;
    }
    execute_skill_effect(scene, actor, skill_index, target, state, audio);
    return true;
}

// 同帧先结算旧动作的命中，再开放取消窗口，低帧率跨过命中帧也只结算一次。
static void advance_battle(Scene& scene, ecs::Entity actor, f32 dt, CombatSystemState& state,
                           audio::AudioEngine* audio) {
    auto& world = scene.world();
    auto& cc = world.get<CombatantComponent>(actor);
    auto& a = cc.action;
    const auto& cfg = cc.battle;
    const BattleInput input = std::exchange(a.input, BattleInput{});
    if (cc.dead || !cfg.enabled || cc.faction != CombatFaction::Player) return;
    const auto& profile = cfg.weapons[cc.greatsword() ? 1 : 0];
    const auto animate = [&](bool casting) {
        if (auto* anim = world.try_get<AnimatorComponent>(actor))
            anim->state_machine.set_bool("casting", casting);
    };
    const auto strike = [&](bool heavy) {
        a.move = heavy ? BattleMove::Heavy : BattleMove::Light;
        a.frame = 0;
        a.struck = false;
        a.combo = heavy ? 0 : (a.combo_left > 0 ? a.combo % 3 + 1 : 1);
        a.combo_left = profile.duration / 60.0f + 0.32f;
        a.power = heavy ? 1.35f + 1.65f * a.charge : 1.0f + 0.25f * static_cast<f32>(a.combo - 1);
        if (a.counter_left > 0) { a.power *= 1.65f; a.counter_left = 0; }
        animate(false);
        if (auto* anim = world.try_get<AnimatorComponent>(actor); anim && anim->asset) {
            auto& sm = anim->state_machine;
            const auto* attack = sm.find_state("Attack");
            if (!attack) { sm.fire_trigger("attack"); return; }
            const auto& clips = anim->asset->clips;
            const auto& name = profile.clips[heavy ? 3u : static_cast<usize>(a.combo - 1)];
            const auto found_idx = find_clip_index(*anim->asset, name);
            const usize index = name.empty() || !found_idx ? attack->clip_index : *found_idx;
            if (index >= clips.size()) return;
            // 连续轻击即使复用同一剪辑也必须从第零帧重新采样。
            sm.current_state = static_cast<usize>(attack - sm.states.data());
            sm.triggers.erase("attack");
            anim->crossfade_to(index, 0.06f);
            anim->time_sec = 0;
            anim->speed = std::max(0.01f, clips[index].duration * 60.0f / std::max(1.0f, profile.duration));
            anim->looping = false;
            anim->playing = true;
        }
    };
    a.combo_left = std::max(0.0f, a.combo_left - dt);
    a.counter_left = std::max(0.0f, a.counter_left - dt);
    a.dodge_cooldown = std::max(0.0f, a.dodge_cooldown - dt);
    a.dodge_left = std::max(0.0f, a.dodge_left - dt);
    if (cc.is_casting || a.stagger > 0) { a.pending = {}; return; }
    if (a.move == BattleMove::Idle) {
        a.frame = 0;
        if (a.combo_left <= 0) a.combo = 0;
    } else a.frame += dt * 60.0f;
    if (a.move == BattleMove::Guard && !input.guard_down) a.move = BattleMove::Idle;
    if (a.move == BattleMove::Dodge && a.frame >= 20) a.move = BattleMove::Idle;
    if (a.move == BattleMove::Charging) {
        a.charge = std::min(1.0f, a.frame / std::max(1.0f, cfg.charge_frames));
        if (!input.heavy_down) strike(true);
    }
    const bool attacking = a.move == BattleMove::Light || a.move == BattleMove::Heavy;
    if (attacking && !a.struck && a.frame >= std::min(profile.impact, profile.duration)) {
        a.struck = true;
        const auto origin = entity_world_pos(world, actor);
        const auto forward = entity_forward_xz(world, actor);
        const f32 threshold = std::cos(math::to_radians(profile.arc * 0.5f));
        std::vector<ecs::Entity> hits;
        world.view<TransformComponent, CombatantComponent>().each(
            [&](ecs::Entity other, const TransformComponent&, const CombatantComponent& target) {
                if (target.dead || !is_hostile(cc.faction, target.faction)) return;
                auto delta = entity_world_pos(world, other) - origin;
                if (math::length_sq(delta) > profile.reach * profile.reach || std::abs(delta.y) > 2.1f) return;
                delta.y = 0;
                if (math::dot(math::normalize_safe(delta, forward), forward) >= threshold) hits.push_back(other);
            });
        const bool heavy = a.move == BattleMove::Heavy;
        const f32 damage = (profile.damage + cc.attack_power * 0.4f) * a.power;
        if (!hits.empty()) {
            a.flash = 0.14f;
            set_status_msg(cc, heavy ? "蓄力重击" : std::format("{} 连击", a.combo));
        }
        for (auto other : hits) {
            if (apply_combat_damage(scene, actor, other, damage, heavy ? "heavy" : "light", false, false, &state, audio) > 0) {
                if (auto* victim = world.try_get<CombatantComponent>(other); victim && !victim->dead)
                    victim->action.stagger = std::max(victim->action.stagger, heavy ? 0.42f : 0.11f);
            }
        }
    }
    if (attacking && a.frame >= profile.duration) a.move = BattleMove::Idle;
    if (a.move == BattleMove::Idle) a.charge = 0;
    const f32 opens[]{profile.chain, profile.chain, profile.swap, profile.block, profile.evade};
    int chosen = -1;
    for (usize i = 0; i < a.pending.size(); ++i) {
        a.pending[i] = std::max(0.0f, a.pending[i] - dt * 60.0f);
        if (input.pressed[i]) a.pending[i] = cfg.buffer_frames;
        const auto move = static_cast<BattleMove>(i);
        if (move == BattleMove::Guard && !input.guard_down) { a.pending[i] = 0; continue; }
        if (!input.pressed[i] && a.pending[i] <= 0) continue;
        if (a.move == BattleMove::Dodge || (attacking && a.frame < std::min(opens[i], profile.duration))) continue;
        if (move == BattleMove::Dodge && (a.dodge_cooldown > 0 || cc.resource < 15)) continue;
        if (move == BattleMove::Guard && (cc.resource <= 0 || a.move == BattleMove::Guard)) continue;
        if (chosen < 0 || cfg.priority[i] >= cfg.priority[static_cast<usize>(chosen)]) chosen = static_cast<int>(i);
    }
    if (chosen < 0) return;
    a.pending = {};
    a.frame = 0;
    a.charge = 0;
    animate(false);
    switch (static_cast<BattleMove>(chosen)) {
    case BattleMove::Light: strike(false); break;
    case BattleMove::Heavy:
        a.move = BattleMove::Charging;
        animate(true);
        if (!input.heavy_down) strike(true);
        break;
    case BattleMove::Guard: a.move = BattleMove::Guard; break;
    case BattleMove::Dodge:
        a.move = BattleMove::Dodge;
        a.combo_left = 0;
        a.dodge_left = 0.20f;
        a.dodge_cooldown = 0.55f;
        cc.resource -= 15;
        break;
    case BattleMove::Swap:
        a.move = BattleMove::Idle;
        a.swapped = !a.swapped;
        set_status_msg(cc, cc.greatsword() ? "巨剑" : "双刀");
        break;
    default: break;
    }
}

void step_combat_system(
    Scene& scene,
    CombatSystemState& state,
    f32 dt,
    audio::AudioEngine* audio,
    const physics::PhysicsWorld* physics) {
    if (dt <= 0.0f) return;
    auto& world = scene.world();

    struct PendingCastFinish {
        ecs::Entity actor{};
        usize skill_index{0};
        ecs::Entity target{};
    };
    struct PendingProjectileHit {
        ecs::Entity proj{};
        ecs::Entity owner{};
        ecs::Entity target{};
        std::string skill_id{};
        f32 raw_damage{0.0f};
        f32 crit_chance{0.0f};
        f32 crit_multiplier{1.75f};
    };
    struct PendingAiAttack {
        ecs::Entity ai_entity{};
        ecs::Entity target{};
    };

    std::vector<PendingCastFinish> finished_casts;
    std::vector<PendingProjectileHit> proj_hits;
    std::vector<PendingAiAttack> ai_attacks;
    std::vector<ecs::Entity> to_destroy;

    // 先收集实体，避免结算命中时创建特效导致遍历失效。
    if (state.hitstop_remaining > 0.0f) {
        state.hitstop_remaining = std::max(0.0f, state.hitstop_remaining - dt);
    }
    if (state.slowmo_remaining > 0.0f) {
        state.slowmo_remaining = std::max(0.0f, state.slowmo_remaining - dt);
    }
    state.time_scale = state.effective_time_scale();

    std::vector<ecs::Entity> fighters;
    world.view<CombatantComponent>().each([&](ecs::Entity e, CombatantComponent& unit) {
        unit.action.stagger = std::max(0.0f, unit.action.stagger - dt);
        unit.action.flash = std::max(0.0f, unit.action.flash - dt);
        if (unit.combo_decay_timer > 0.0f) {
            unit.combo_decay_timer = std::max(0.0f, unit.combo_decay_timer - dt);
            if (unit.combo_decay_timer <= 0.0f) {
                unit.combo_hit_count = 0;
            }
        }
        if (!unit.dead && unit.action.stagger <= 0.0f && unit.poise < unit.max_poise) {
            unit.poise = std::min(unit.max_poise, unit.poise + unit.poise_regen * dt);
        }
        if (math::length_sq(unit.knockback_velocity) > 1e-4f) {
            constexpr f32 kKnockbackDamp = 11.0f;
            const f32 decay = std::exp(-kKnockbackDamp * dt);
            const f32 eff_dt = (1.0f - decay) / kKnockbackDamp;
            if (auto* tf = world.try_get<TransformComponent>(e)) {
                if (physics != nullptr) {
                    if (const auto* cc = world.try_get<CharacterControllerComponent>(e)) {
                        const math::Vec3 off{0.0f, cc->capsule_center_offset_y(), 0.0f};
                        const auto res = physics->move_capsule_character(
                            tf->local.position + off,
                            {0.0f, 0.0f, 0.0f},
                            unit.knockback_velocity,
                            cc->capsule_radius,
                            cc->capsule_half_height,
                            eff_dt,
                            cc->collision_layer_mask,
                            cc->max_slope_cos,
                            e,
                            0.0f,
                            cc->step_height);
                        tf->set_position(res.position - off);
                    } else {
                        tf->set_position(tf->local.position + unit.knockback_velocity * eff_dt);
                    }
                } else {
                    tf->set_position(tf->local.position + unit.knockback_velocity * eff_dt);
                }
            }
            unit.knockback_velocity *= decay;
            if (math::length_sq(unit.knockback_velocity) < 1e-3f) {
                unit.knockback_velocity = math::Vec3::zero();
            }
        }
        if (unit.faction == CombatFaction::Player) fighters.push_back(e);
    });
    for (const auto e : fighters) advance_battle(scene, e, dt, state, audio);

    // 1. 推进全部战斗单位冷却、资源回复、施法读条、移动打断与复活
    world.view<CombatantComponent>().each([&](ecs::Entity e, CombatantComponent& cc) {
        if (!cc.has_spawn_pos) {
            cc.spawn_position = entity_world_pos(world, e);
            cc.has_spawn_pos = true;
        }
        if (cc.status_message_timer > 0.0f) {
            cc.status_message_timer = std::max(0.0f, cc.status_message_timer - dt);
            if (cc.status_message_timer <= 0.0f) {
                cc.last_status_message.clear();
            }
        }
        cc.gcd_remaining = std::max(0.0f, cc.gcd_remaining - dt);
        for (auto& sk : cc.skills) {
            sk.cooldown_remaining = std::max(0.0f, sk.cooldown_remaining - dt);
        }

        if (cc.dead) {
            cc.death_timer += dt;
            if (cc.allow_respawn && cc.death_timer >= cc.respawn_delay_sec) {
                cc.dead = false;
                cc.death_timer = 0.0f;
                cc.hp = cc.max_hp;
                cc.resource = cc.max_resource;
                cc.in_combat = false;
                cc.out_of_combat_timer = 0.0f;
                cc.is_casting = false;
                cc.last_attacker = ecs::Entity::invalid();
                if (auto* tf = world.try_get<TransformComponent>(e)) {
                    tf->set_position(cc.spawn_position);
                }
                if (auto* anim = world.try_get<AnimatorComponent>(e)) {
                    anim->state_machine.set_bool("dead", false);
                    anim->state_machine.set_bool("casting", false);
                }
                if (auto* ai = world.try_get<CombatEnemyAiComponent>(e)) {
                    ai->state = EnemyAiState::Patrol;
                    ai->threat_target = ecs::Entity::invalid();
                    ai->attack_cooldown = 0.0f;
                }
            }
            return;
        }

        // 资源持续回复与脱战回血
        cc.resource = std::min(cc.max_resource, cc.resource + cc.resource_regen * dt);
        if (cc.in_combat) {
            cc.out_of_combat_timer += dt;
            if (cc.out_of_combat_timer >= 5.0f) {
                cc.in_combat = false;
            }
        } else {
            cc.hp = std::min(cc.max_hp, cc.hp + cc.max_hp * 0.06f * dt);
        }

        // 读条施法推进与移动打断
        if (cc.is_casting) {
            if (const auto* char_ctrl = world.try_get<CharacterControllerComponent>(e);
                char_ctrl != nullptr && char_ctrl->horizontal_speed > 0.35f) {
                cc.is_casting = false;
                cc.cast_elapsed = 0.0f;
                set_status_msg(cc, "移动打断了施法");
                if (auto* anim = world.try_get<AnimatorComponent>(e)) {
                    anim->state_machine.set_bool("casting", false);
                }
                return;
            }
            cc.cast_elapsed += dt;
            if (cc.cast_elapsed >= cc.cast_duration) {
                const usize idx = cc.casting_skill_index;
                const ecs::Entity tgt = cc.cast_target_entity;
                cc.is_casting = false;
                cc.cast_elapsed = 0.0f;
                if (auto* anim = world.try_get<AnimatorComponent>(e)) {
                    anim->state_machine.set_bool("casting", false);
                }
                if (idx < cc.skills.size() && cc.skills[idx].id == cc.cast_skill_id) {
                    auto& sk = cc.skills[idx];
                    if (cc.resource >= sk.resource_cost) {
                        cc.resource = std::max(0.0f, cc.resource - sk.resource_cost);
                        start_skill_cooldown(cc, sk);
                        if (sk.triggers_gcd) {
                            cc.gcd_remaining = cc.gcd_duration;
                        }
                        finished_casts.push_back({e, idx, tgt});
                    } else {
                        set_status_msg(cc, "能量不足");
                    }
                }
            }
        }
    });

    for (const auto& fc : finished_casts) {
        execute_skill_effect(scene, fc.actor, fc.skill_index, fc.target, &state, audio);
    }

    // 2. 推进远程弹道投射物
    world.view<TransformComponent, CombatProjectileComponent>().each(
        [&](ecs::Entity e, TransformComponent& tf, CombatProjectileComponent& proj) {
            proj.life_remaining -= dt;
            if (proj.life_remaining <= 0.0f) {
                to_destroy.push_back(e);
                return;
            }
            if (proj.homing && proj.target.is_valid() && world.alive(proj.target)) {
                const math::Vec3 target_pos = entity_world_pos(world, proj.target) + math::Vec3{0.0f, 1.1f, 0.0f};
                const math::Vec3 to_tgt = target_pos - tf.local.position;
                const f32 dist = math::length(to_tgt);
                if (dist <= proj.hit_radius + proj.speed * dt * 0.5f) {
                    proj_hits.push_back({
                        e, proj.owner, proj.target, proj.skill_id,
                        proj.raw_damage, proj.crit_chance, proj.crit_multiplier,
                    });
                    to_destroy.push_back(e);
                    return;
                }
                proj.direction = to_tgt * (1.0f / std::max(dist, 1e-4f));
            }
            tf.set_position(tf.local.position + proj.direction * proj.speed * dt);
        });

    for (const auto& ph : proj_hits) {
        const bool is_crit = roll_crit(&state, ph.crit_chance);
        const f32 dmg = is_crit ? ph.raw_damage * ph.crit_multiplier : ph.raw_damage;
        (void)apply_combat_damage(scene, ph.owner, ph.target, dmg, ph.skill_id, is_crit, false, &state, audio);
    }

    // 3. 推进敌对怪物 AI 状态机（巡逻 -> 警戒 -> 追击 -> 攻击 -> 脱战回巢 -> 死亡）
    world.view<TransformComponent, CombatantComponent, CombatEnemyAiComponent>().each(
        [&](ecs::Entity e, TransformComponent& tf, CombatantComponent& cc, CombatEnemyAiComponent& ai) {
            if (!ai.enabled || cc.action.stagger > 0) return;
            if (!ai.has_home) {
                ai.home_position = tf.local.position;
                ai.has_home = true;
            }
            if (cc.dead) {
                ai.state = EnemyAiState::Dead;
                if (auto* anim = world.try_get<AnimatorComponent>(e)) {
                    anim->state_machine.set_float("speed", 0.0f);
                    anim->state_machine.set_bool("dead", true);
                }
                return;
            }
            ai.attack_cooldown = std::max(0.0f, ai.attack_cooldown - dt);

            auto move_toward = [&](const math::Vec3& dest, f32 speed) -> f32 {
                const math::Vec3 diff{dest.x - tf.local.position.x, 0.0f, dest.z - tf.local.position.z};
                const f32 dist = std::hypot(diff.x, diff.z);
                if (dist > 0.05f) {
                    const math::Vec3 dir{diff.x / dist, 0.0f, diff.z / dist};
                    const f32 step = std::min(dist, speed * dt);
                    const f32 new_x = tf.local.position.x + dir.x * step;
                    const f32 new_z = tf.local.position.z + dir.z * step;
                    f32 new_y = tf.local.position.y;
                    if (physics != nullptr) {
                        const math::Ray ray{{new_x, tf.local.position.y + 1.8f, new_z}, {0.0f, -1.0f, 0.0f}};
                        const auto hits = physics->raycast_all(ray, 6.0f);
                        f32 best_d = 6.01f;
                        for (const auto& hit : hits) {
                            if (!hit.entity.is_valid() || hit.entity == e) continue;
                            if (world.has<CombatantComponent>(hit.entity)) continue;
                            if (hit.distance >= 0.0f && hit.distance < best_d) {
                                best_d = hit.distance;
                                new_y = hit.point.y;
                            }
                        }
                    }
                    tf.set_position({new_x, new_y, new_z});
                    set_entity_yaw_toward(world, e, dir);
                    if (auto* anim = world.try_get<AnimatorComponent>(e)) {
                        anim->state_machine.set_float("speed", speed);
                        anim->state_machine.set_bool("moving", true);
                        anim->state_machine.set_bool("running", speed >= 3.6f);
                    }
                } else if (auto* anim = world.try_get<AnimatorComponent>(e)) {
                    anim->state_machine.set_float("speed", 0.0f);
                    anim->state_machine.set_bool("moving", false);
                    anim->state_machine.set_bool("running", false);
                }
                return dist;
            };

            auto find_nearest_hostile = [&]() -> ecs::Entity {
                ecs::Entity found = ecs::Entity::invalid();
                f32 best_d = ai.aggro_radius;
                world.view<CombatantComponent>().each([&](ecs::Entity other_e, const CombatantComponent& other_cc) {
                    if (other_e == e || other_cc.dead) return;
                    if (!is_hostile(cc.faction, other_cc.faction)) return;
                    const f32 d = math::length(entity_world_pos(world, other_e) - tf.local.position);
                    if (d <= best_d) {
                        best_d = d;
                        found = other_e;
                    }
                });
                return found;
            };

            switch (ai.state) {
            case EnemyAiState::Patrol: {
                if (const ecs::Entity hostile = find_nearest_hostile(); hostile.is_valid()) {
                    ai.threat_target = hostile;
                    ai.alert_timer = 0.25f;
                    ai.state = EnemyAiState::Alert;
                    break;
                }
                if (!ai.patrol_points.empty()) {
                    ai.current_patrol_index %= ai.patrol_points.size();
                    const f32 d = move_toward(ai.patrol_points[ai.current_patrol_index], ai.patrol_speed);
                    if (d < 0.35f && ai.patrol_points.size() > 1u) {
                        ai.current_patrol_index = (ai.current_patrol_index + 1u) % ai.patrol_points.size();
                        (void)move_toward(ai.patrol_points[ai.current_patrol_index], ai.patrol_speed);
                    }
                } else if (auto* anim = world.try_get<AnimatorComponent>(e)) {
                    anim->state_machine.set_float("speed", 0.0f);
                    anim->state_machine.set_bool("moving", false);
                    anim->state_machine.set_bool("running", false);
                }
                break;
            }
            case EnemyAiState::Alert: {
                if (auto* anim = world.try_get<AnimatorComponent>(e)) {
                    anim->state_machine.set_float("speed", 0.0f);
                }
                ai.alert_timer -= dt;
                if (ai.alert_timer <= 0.0f) {
                    ai.state = EnemyAiState::Chase;
                }
                break;
            }
            case EnemyAiState::Chase: {
                if (!ai.threat_target.is_valid() || !world.alive(ai.threat_target)) {
                    ai.state = EnemyAiState::ReturnHome;
                    break;
                }
                const auto* tgt_cc = world.try_get<CombatantComponent>(ai.threat_target);
                if (!tgt_cc || tgt_cc->dead) {
                    ai.threat_target = ecs::Entity::invalid();
                    ai.state = EnemyAiState::ReturnHome;
                    break;
                }
                const f32 home_dist = math::length(tf.local.position - ai.home_position);
                if (home_dist > ai.leash_radius) {
                    ai.threat_target = ecs::Entity::invalid();
                    ai.state = EnemyAiState::ReturnHome;
                    break;
                }
                cc.target_entity = ai.threat_target;
                const math::Vec3 tgt_pos = entity_world_pos(world, ai.threat_target);
                const f32 dist = math::length(tgt_pos - tf.local.position);
                if (dist <= ai.attack_range) {
                    set_entity_yaw_toward(world, e, tgt_pos - tf.local.position);
                    if (auto* anim = world.try_get<AnimatorComponent>(e)) {
                        anim->state_machine.set_float("speed", 0.0f);
                        anim->state_machine.set_bool("moving", false);
                        anim->state_machine.set_bool("running", false);
                    }
                    ai.state = EnemyAiState::Attack;
                } else {
                    (void)move_toward(tgt_pos, ai.chase_speed);
                }
                break;
            }
            case EnemyAiState::Attack: {
                if (!ai.threat_target.is_valid() || !world.alive(ai.threat_target)) {
                    ai.state = EnemyAiState::ReturnHome;
                    break;
                }
                const auto* tgt_cc = world.try_get<CombatantComponent>(ai.threat_target);
                if (!tgt_cc || tgt_cc->dead) {
                    ai.threat_target = ecs::Entity::invalid();
                    ai.state = EnemyAiState::ReturnHome;
                    break;
                }
                const math::Vec3 tgt_pos = entity_world_pos(world, ai.threat_target);
                const f32 dist = math::length(tgt_pos - tf.local.position);
                const f32 skill_range = !cc.skills.empty() ? cc.skills[0].range : (ai.attack_range * 1.15f);
                const f32 max_attack_dist = std::min(ai.attack_range * 1.15f, std::max(ai.attack_range, skill_range - 0.15f));
                if (dist > max_attack_dist) {
                    ai.state = EnemyAiState::Chase;
                    break;
                }
                set_entity_yaw_toward(world, e, tgt_pos - tf.local.position);
                if (ai.attack_cooldown <= 0.0f) {
                    cc.target_entity = ai.threat_target;
                    ai_attacks.push_back({e, ai.threat_target});
                }
                break;
            }
            case EnemyAiState::ReturnHome: {
                cc.target_entity = ecs::Entity::invalid();
                cc.in_combat = false;
                const f32 d = move_toward(ai.home_position, ai.chase_speed);
                if (d < 0.35f) {
                    cc.hp = cc.max_hp;
                    cc.resource = cc.max_resource;
                    ai.state = EnemyAiState::Patrol;
                }
                break;
            }
            case EnemyAiState::Dead:
                break;
            }
        });

    if (!ai_attacks.empty()) {
        scene.update_transforms();
    }
    for (const auto& atk : ai_attacks) {
        if (!world.alive(atk.ai_entity)) continue;
        if (auto* cc = world.try_get<CombatantComponent>(atk.ai_entity)) {
            bool casted = false;
            if (!cc->skills.empty()) {
                casted = try_cast_skill(scene, atk.ai_entity, 0, &state, audio);
            } else {
                (void)apply_combat_damage(scene, atk.ai_entity, atk.target, 10.0f, "melee", false, false, &state, audio);
                casted = true;
            }
            if (auto* ai = world.try_get<CombatEnemyAiComponent>(atk.ai_entity)) {
                ai->attack_cooldown = casted ? ai->attack_interval : 0.15f;
            }
        }
    }

    // 4. 推进临时 VFX 生命周期并统一清理待销毁实体
    world.view<CombatVfxLifetimeComponent>().each([&](ecs::Entity e, CombatVfxLifetimeComponent& vfx) {
        vfx.remaining_sec -= dt;
        if (vfx.remaining_sec <= 0.0f) {
            to_destroy.push_back(e);
        }
    });

    std::sort(to_destroy.begin(), to_destroy.end(), [](ecs::Entity a, ecs::Entity b) {
        return a.raw() < b.raw();
    });
    to_destroy.erase(std::unique(to_destroy.begin(), to_destroy.end()), to_destroy.end());
    for (const ecs::Entity e : to_destroy) {
        if (world.alive(e)) {
            scene.destroy_recursive(e);
        }
    }

    // 5. 推进战斗飘字队列与镜头微震衰减
    for (usize i = 0; i < state.floating_texts.size();) {
        auto& ft = state.floating_texts[i];
        ft.elapsed += dt;
        ft.world_pos.y += ft.rise_speed * dt;
        if (ft.elapsed >= ft.lifetime) {
            state.floating_texts.erase(state.floating_texts.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }

    if (state.camera_shake_timer > 0.0f) {
        state.camera_shake_timer = std::max(0.0f, state.camera_shake_timer - dt);
    }
    state.camera_shake_trauma = std::max(0.0f, state.camera_shake_trauma - dt * 1.8f);

    // 6. 老化并清理过期刀光拖尾段
    for (usize i = 0; i < state.slash_trails.size();) {
        auto& seg = state.slash_trails[i];
        seg.age += dt;
        if (seg.age >= seg.lifetime) {
            state.slash_trails.erase(state.slash_trails.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

void record_weapon_slash_trail(
    CombatSystemState& state,
    math::Vec3 base_pos,
    math::Vec3 tip_pos,
    math::Color color,
    f32 lifetime) {
    if (state.slash_trails.size() >= 128u) {
        state.slash_trails.erase(state.slash_trails.begin());
    }
    state.slash_trails.push_back(SlashTrailSegment{
        .base_pos = base_pos,
        .tip_pos = tip_pos,
        .color = color,
        .age = 0.0f,
        .lifetime = std::max(0.04f, lifetime),
    });
}

void draw_combat_slash_trails(
    DebugDraw& dbg,
    const CombatSystemState& state) {
    for (usize i = 0; i < state.slash_trails.size(); ++i) {
        const auto& seg = state.slash_trails[i];
        const f32 fade = math::saturate(1.0f - seg.age / std::max(seg.lifetime, 1e-4f));
        const math::Color col{seg.color.r, seg.color.g, seg.color.b, seg.color.a * fade};
        dbg.line(seg.base_pos, seg.tip_pos, col);
        if (i > 0u) {
            const auto& prev = state.slash_trails[i - 1u];
            if (prev.age < prev.lifetime && math::length_sq(seg.tip_pos - prev.tip_pos) < 16.0f) {
                dbg.line(prev.tip_pos, seg.tip_pos, {1.0f, 0.96f, 0.80f, fade});
                dbg.line(prev.base_pos, seg.base_pos, col);
            }
        }
    }
}

void draw_combat_debug_gizmos(
    DebugDraw& dbg,
    const ecs::World& world,
    ecs::Entity player_entity) {
    if (!player_entity.is_valid() || !world.alive(player_entity)) return;
    const auto* pc = world.try_get<CombatantComponent>(player_entity);
    if (!pc) return;

    const ecs::Entity target = pc->target_entity;
    if (!target.is_valid() || !world.alive(target)) return;
    const auto* tc = world.try_get<CombatantComponent>(target);
    if (!tc || tc->dead) return;

    const math::Vec3 pos = entity_world_pos(world, target);
    const bool hostile = is_hostile(pc->faction, tc->faction);
    const math::Color outer_col = hostile ? math::Color{0.96f, 0.22f, 0.20f, 1.0f} : math::Color{0.25f, 0.92f, 0.45f, 1.0f};
    const math::Color inner_col{1.0f, 0.84f, 0.22f, 1.0f};
    draw_circle_xz(dbg, {pos.x, pos.y + 0.05f, pos.z}, 0.85f, outer_col, 28);
    draw_circle_xz(dbg, {pos.x, pos.y + 0.06f, pos.z}, 0.68f, inner_col, 24);
    const math::Vec3 fwd = entity_forward_xz(world, target);
    dbg.line({pos.x, pos.y + 0.08f, pos.z}, {pos.x + fwd.x * 1.2f, pos.y + 0.08f, pos.z + fwd.z * 1.2f}, inner_col);
}

} // namespace vx::engine
