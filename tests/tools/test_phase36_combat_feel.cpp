// ============================================================================
// Phase 36 战斗系统与打击感单元测试
// 覆盖：Hitstop 顿帧与时间缩放衰减、方向击退与受击角、完美闪避子弹时间、
//       完美格挡弹反、韧性破防硬直、连击评级升级与超时重置、武器刀光生命周期。
// ============================================================================
import std;
import vx.core;
import vx.math;
import vx.ecs;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

std::pair<ecs::Entity, ecs::Entity> spawn_duel(Scene& scene) {
    const auto p = scene.spawn("Hero").with_position({0.0f, 0.0f, 0.0f}).entity();
    CombatantComponent pcc{};
    pcc.faction = CombatFaction::Player;
    pcc.hp = pcc.max_hp = 200.0f;
    pcc.resource = pcc.max_resource = 100.0f;
    pcc.armor = 0.0f;
    scene.world().emplace<CombatantComponent>(p, std::move(pcc));

    const auto e = scene.spawn("Dummy").with_position({0.0f, 0.0f, 2.0f}).entity();
    CombatantComponent ecc{};
    ecc.faction = CombatFaction::Enemy;
    ecc.hp = ecc.max_hp = 500.0f;
    ecc.armor = 0.0f;
    ecc.poise = ecc.max_poise = 60.0f;
    scene.world().emplace<CombatantComponent>(e, std::move(ecc));
    scene.update_transforms();
    return {p, e};
}

const test::TestRegistrar kHitstopAndTimeScaleDecay{
    "tools", "phase36_hitstop_and_time_scale_decay", [] {
        Scene scene;
        auto [hero, dummy] = spawn_duel(scene);
        CombatSystemState state{};

        // 普通命中应触发短顿帧
        (void)apply_combat_damage(scene, hero, dummy, 20.0f, "slash", false, false, &state, nullptr);
        const f32 hs_norm = state.hitstop_remaining;
        test::expect_true(hs_norm > 0.02f);
        test::expect_near(state.effective_time_scale(), 0.05f, 1e-4f);

        // 暴击命中应触发更长顿帧
        (void)apply_combat_damage(scene, hero, dummy, 40.0f, "crit_slash", true, false, &state, nullptr);
        test::expect_true(state.hitstop_remaining > hs_norm);

        // 推进战斗系统超过顿帧时长后时间缩放恢复 1.0
        for (int i = 0; i < 15; ++i) {
            step_combat_system(scene, state, 1.0f / 60.0f);
        }
        test::expect_near(state.effective_time_scale(), 1.0f, 1e-4f);
        test::expect_near(state.time_scale, 1.0f, 1e-4f);
    }};

const test::TestRegistrar kDirectionalKnockbackAndHitAngle{
    "tools", "phase36_directional_knockback_and_hit_angle", [] {
        Scene scene;
        auto [hero, dummy] = spawn_duel(scene);
        AnimatorComponent anim{};
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        scene.world().emplace<AnimatorComponent>(dummy, std::move(anim));
        CombatSystemState state{};

        const f32 init_z = scene.world().get<TransformComponent>(dummy).local.position.z;
        (void)apply_combat_damage(scene, hero, dummy, 25.0f, "slash", true, false, &state, nullptr);

        const auto& dcc = scene.world().get<CombatantComponent>(dummy);
        test::expect_true(dcc.knockback_velocity.z > 2.0f);
        const auto& danim = scene.world().get<AnimatorComponent>(dummy);
        test::expect_near(danim.state_machine.get_float("hit_dir"), dcc.hit_direction_angle_deg, 1e-3f);
        test::expect_true(danim.hit_flash_intensity > 0.5f);

        for (int i = 0; i < 60; ++i) {
            step_combat_system(scene, state, 1.0f / 60.0f);
        }
        const f32 after_z = scene.world().get<TransformComponent>(dummy).local.position.z;
        test::expect_true(after_z > init_z + 0.15f);
        test::expect_true(math::length(scene.world().get<CombatantComponent>(dummy).knockback_velocity) < 0.05f);
    }};

const test::TestRegistrar kPerfectDodgeAndParryCounter{
    "tools", "phase36_perfect_dodge_slowmo_and_parry_counter", [] {
        Scene scene;
        auto [hero, enemy] = spawn_duel(scene);
        CombatSystemState state{};

        // 1. 完美闪避：奖励能量 + 触发子弹时间
        auto& hcc = scene.world().get<CombatantComponent>(hero);
        hcc.resource = 40.0f;
        hcc.action.dodge_left = 0.15f;
        const f32 dealt = apply_combat_damage(scene, enemy, hero, 30.0f, "bite", false, false, &state, nullptr);
        test::expect_near(dealt, 0.0f, 1e-4f);
        test::expect_near(hcc.resource, 60.0f, 1e-4f);
        test::expect_true(state.slowmo_remaining > 0.2f);
        test::expect_true(state.effective_time_scale() < 0.6f);

        // 2. 完美格挡弹反：攻击者硬直 + 反向击退 + 顿帧
        state.clear();
        hcc.action.dodge_left = 0.0f;
        hcc.action.move = BattleMove::Guard;
        hcc.action.frame = 2.0f;
        hcc.battle.parry_frames = 8.0f;
        const f32 p_dealt = apply_combat_damage(scene, enemy, hero, 30.0f, "slam", false, false, &state, nullptr);
        test::expect_near(p_dealt, 0.0f, 1e-4f);
        const auto& ecc = scene.world().get<CombatantComponent>(enemy);
        test::expect_true(ecc.action.stagger > 0.4f);
        test::expect_true(ecc.knockback_velocity.z > 2.0f);
        test::expect_true(state.hitstop_remaining > 0.05f);
        test::expect_true(hcc.action.counter_left > 0.5f);
    }};

const test::TestRegistrar kPoiseBreakAndComboRank{
    "tools", "phase36_poise_break_and_combo_rank_progression", [] {
        Scene scene;
        auto [hero, dummy] = spawn_duel(scene);
        CombatSystemState state{};

        // 连续三次重击应击破韧性（60）触发 stagger
        (void)apply_combat_damage(scene, hero, dummy, 25.0f, "hit", false, false, &state, nullptr);
        (void)apply_combat_damage(scene, hero, dummy, 25.0f, "hit", false, false, &state, nullptr);
        (void)apply_combat_damage(scene, hero, dummy, 25.0f, "hit", false, false, &state, nullptr);
        const auto& dcc = scene.world().get<CombatantComponent>(dummy);
        test::expect_true(dcc.action.stagger >= 0.45f);

        // 连击评级 Progression：D -> C -> B -> A -> S
        auto& hcc = scene.world().get<CombatantComponent>(hero);
        test::expect_eq(hcc.combo_rank(), std::string_view{"D"});
        hcc.combo_hit_count = 5;
        test::expect_eq(hcc.combo_rank(), std::string_view{"C"});
        hcc.combo_hit_count = 8;
        test::expect_eq(hcc.combo_rank(), std::string_view{"B"});
        hcc.combo_hit_count = 12;
        test::expect_eq(hcc.combo_rank(), std::string_view{"A"});
        hcc.combo_hit_count = 18;
        test::expect_eq(hcc.combo_rank(), std::string_view{"S"});

        // 超时后连击数归零
        hcc.combo_decay_timer = 0.05f;
        step_combat_system(scene, state, 0.10f);
        test::expect_eq(hcc.combo_hit_count, static_cast<u32>(0));
        test::expect_true(hcc.combo_rank().empty());
    }};

const test::TestRegistrar kWeaponSlashTrailLifecycle{
    "tools", "phase36_weapon_slash_trail_lifecycle", [] {
        Scene scene;
        CombatSystemState state{};
        DebugDraw dbg;
        record_weapon_slash_trail(state, {0.0f, 1.0f, 0.0f}, {0.8f, 1.2f, 0.5f}, {1.0f, 0.8f, 0.3f, 1.0f}, 0.2f);
        record_weapon_slash_trail(state, {0.2f, 1.0f, 0.1f}, {1.0f, 1.1f, 0.6f}, {1.0f, 0.8f, 0.3f, 1.0f}, 0.2f);
        test::expect_eq(state.slash_trails.size(), static_cast<usize>(2));

        draw_combat_slash_trails(dbg, state);
        test::expect_true(dbg.vertex_count() > 0);

        step_combat_system(scene, state, 0.25f);
        test::expect_true(state.slash_trails.empty());
    }};

} // namespace
