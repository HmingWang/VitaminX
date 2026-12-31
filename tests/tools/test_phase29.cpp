import std;
import vx.core;
import vx.io;
import vx.math;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.platform;
import vx.ui;
import vx.script;
import vx.rhi;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

const test::TestRegistrar kPhase29ThreeStageJumpAndCombatFsm{
    "phase29", "phase29_three_stage_jump_and_combat_fsm", [] {
        auto asset = std::make_shared<SkeletonAsset>(make_demo_combat_humanoid({0.8f, 0.25f, 0.2f, 1.0f}));
        test::expect_eq(asset->skeleton.joints.size(), usize{13});
        test::expect_eq(asset->clips.size(), usize{12});

        const auto binds = resolve_locomotion_clips(*asset);
        test::expect_true(binds.has_jump && binds.jump_clip == usize{3});
        test::expect_true(binds.has_jump_start && binds.jump_start_clip == usize{5});
        test::expect_true(binds.has_jump_end && binds.jump_end_clip == usize{6});
        test::expect_true(binds.has_cast && binds.cast_clip == usize{7});
        test::expect_true(binds.has_hit && binds.hit_clip == usize{8});
        test::expect_true(binds.has_death && binds.death_clip == usize{9});

        AnimatorComponent anim{};
        anim.asset = asset;
        configure_locomotion_state_machine(anim, binds, 0.2f, 3.6f);
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Idle"});

        // 1. 三段跳跃完整衔接：Idle -> JumpStart -> Jump -> JumpEnd -> Idle
        anim.state_machine.fire_trigger("jump");
        advance_animator(anim, 0.02f);
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"JumpStart"});

        anim.state_machine.set_bool("grounded", false);
        for (int i = 0; i < 6; ++i) {
            advance_animator(anim, 0.04f);
        }
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Jump"});

        anim.state_machine.set_bool("grounded", true);
        advance_animator(anim, 0.04f);
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"JumpEnd"});

        for (int i = 0; i < 8; ++i) {
            advance_animator(anim, 0.05f);
        }
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Idle"});

        // 2. 落地移动立即打断 JumpEnd 进入 Walk
        anim.state_machine.fire_trigger("jump");
        advance_animator(anim, 0.02f);
        anim.state_machine.set_bool("grounded", false);
        for (int i = 0; i < 6; ++i) {
            advance_animator(anim, 0.04f);
        }
        anim.state_machine.set_bool("grounded", true);
        advance_animator(anim, 0.02f);
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"JumpEnd"});

        anim.state_machine.set_float("speed", 2.4f);
        advance_animator(anim, 0.02f);
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Walk"});
        anim.state_machine.set_float("speed", 0.0f);
        advance_animator(anim, 0.02f);
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Idle"});

        // 3. Cast 与 Hit 状态转移
        anim.state_machine.set_bool("casting", true);
        advance_animator(anim, 0.04f);
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Cast"});
        anim.state_machine.set_bool("casting", false);
        advance_animator(anim, 0.04f);
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Idle"});

        anim.state_machine.fire_trigger("hit");
        advance_animator(anim, 0.04f);
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Hit"});
        for (int i = 0; i < 10; ++i) {
            advance_animator(anim, 0.05f);
        }
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Idle"});

        // 4. Death 锁定：死亡态屏蔽 attack / jump / hit 触发
        anim.state_machine.set_bool("dead", true);
        advance_animator(anim, 0.04f);
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Death"});

        anim.state_machine.fire_trigger("attack");
        anim.state_machine.fire_trigger("jump");
        anim.state_machine.fire_trigger("hit");
        advance_animator(anim, 0.04f);
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Death"});

        // 5. 死亡状态下角色控制器禁止移动与跳跃输入
        physics::PhysicsWorld phys;
        phys.create_body({
            .type = physics::BodyType::Static,
            .shape = physics::ColliderShape::make_box({10.0f, 0.5f, 10.0f}),
            .position = {0.0f, -0.5f, 0.0f},
        });
        TransformComponent tf{};
        tf.set_position({0.0f, 0.02f, 0.0f});
        CharacterControllerComponent cc{};
        cc.grounded = true;
        cc.move_input = {0.0f, 1.0f};
        cc.jump_requested = true;
        step_character_controller(tf, cc, &anim, phys, 1.0f / 60.0f);
        test::expect_true(std::abs(tf.local.position.z) < 1e-4f);
        test::expect_true(cc.velocity.y <= 1e-3f);

        // 6. 复活恢复 Idle
        anim.state_machine.set_bool("dead", false);
        advance_animator(anim, 0.04f);
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Idle"});
    }};

const test::TestRegistrar kPhase29TargetSkillsAndProjectiles{
    "phase29", "phase29_target_selection_skills_and_projectiles", [] {
        Scene scene;
        CombatSystemState combat_state{};
        u32 dmg_event_count = 0;
        bool saw_kill_event = false;
        auto conn = scene.world().events().subscribe_scoped<CombatDamageEvent>(
            [&](const CombatDamageEvent& ev) {
                ++dmg_event_count;
                if (ev.killed) saw_kill_event = true;
            });

        const auto player = scene.spawn("Hero").with_position({0.0f, 0.0f, 0.0f}).entity();
        CharacterControllerComponent p_ctrl{};
        p_ctrl.facing_yaw_rad = math::kPi; // 面向 -Z
        scene.world().emplace<CharacterControllerComponent>(player, p_ctrl);
        scene.world().emplace<CombatantComponent>(player, CombatantComponent{
            .faction = CombatFaction::Player,
            .hp = 200.0f,
            .max_hp = 200.0f,
            .resource = 100.0f,
            .max_resource = 100.0f,
            .armor = 25.0f,
            .crit_chance = 1.0f, // 必定暴击便于断言
            .skills = make_default_wow_skills(),
        });

        const auto enemy_a = scene.spawn("EnemyA").with_position({0.0f, 0.0f, -3.0f}).entity();
        scene.world().emplace<CombatantComponent>(enemy_a, CombatantComponent{
            .faction = CombatFaction::Enemy,
            .hp = 90.0f,
            .max_hp = 90.0f,
            .armor = 0.0f,
        });
        const auto enemy_b = scene.spawn("EnemyB").with_position({1.5f, 0.0f, -8.0f}).entity();
        scene.world().emplace<CombatantComponent>(enemy_b, CombatantComponent{
            .faction = CombatFaction::Enemy,
            .hp = 60.0f,
            .max_hp = 60.0f,
            .armor = 0.0f,
        });
        scene.update_transforms();

        // 1. Tab 智能切换（优先前方最近）
        const auto t1 = cycle_combat_target(scene.world(), player);
        test::expect_eq(t1.raw(), enemy_a.raw());
        const auto t2 = cycle_combat_target(scene.world(), player);
        test::expect_eq(t2.raw(), enemy_b.raw());

        // 2. 射线拾取 EnemyA
        const math::Ray ray{{0.0f, 1.0f, 2.0f}, {0.0f, 0.0f, -1.0f}};
        const auto picked = pick_combat_target_by_ray(scene, player, ray);
        test::expect_eq(picked.raw(), enemy_a.raw());

        // 3. 近战英勇打击（槽 0）命中 EnemyA 并产生暴击飘字与事件
        test::expect_true(try_cast_skill(scene, player, 0, &combat_state));
        test::expect_true(scene.world().get<CombatantComponent>(enemy_a).hp < 90.0f);
        test::expect_true(!combat_state.floating_texts.empty());
        test::expect_true(dmg_event_count >= 1u);

        // 4. 冷却/GCD 结束，读条火球术（槽 1）被移动打断
        step_combat_system(scene, combat_state, 2.0f);
        test::expect_true(try_cast_skill(scene, player, 1, &combat_state));
        test::expect_true(scene.world().get<CombatantComponent>(player).is_casting);
        scene.world().get<CharacterControllerComponent>(player).horizontal_speed = 3.0f;
        step_combat_system(scene, combat_state, 0.1f);
        test::expect_false(scene.world().get<CombatantComponent>(player).is_casting);
        test::expect_eq(scene.world().get<CombatantComponent>(player).last_status_message, std::string{"移动打断了施法"});

        // 5. 停步完成火球术读条并追踪命中 EnemyB 直至击杀
        scene.world().get<CharacterControllerComponent>(player).horizontal_speed = 0.0f;
        auto& p_cb = scene.world().get<CombatantComponent>(player);
        p_cb.target_entity = enemy_b;
        p_cb.target_name = "EnemyB";
        test::expect_true(try_cast_skill(scene, player, 1, &combat_state));
        for (int i = 0; i < 60; ++i) {
            step_combat_system(scene, combat_state, 0.05f);
        }
        test::expect_true(scene.world().get<CombatantComponent>(enemy_b).dead);
        test::expect_true(saw_kill_event);
        test::expect_eq(combat_state.total_kills, u64{1});

        // 6. 旋风斩 AOE（槽 2）与圣光闪现治疗（槽 3）
        scene.world().get<CombatantComponent>(player).hp = 100.0f;
        scene.world().get<CombatantComponent>(player).resource = 100.0f;
        test::expect_true(try_cast_skill(scene, player, 2, &combat_state));
        step_combat_system(scene, combat_state, 1.5f);
        test::expect_true(try_cast_skill(scene, player, 3, &combat_state));
        for (int i = 0; i < 24; ++i) {
            step_combat_system(scene, combat_state, 0.05f);
        }
        test::expect_true(scene.world().get<CombatantComponent>(player).hp > 140.0f);
        (void)conn;
    }};

const test::TestRegistrar kPhase29EnemyAiLoop{
    "phase29", "phase29_enemy_ai_patrol_chase_attack_leash_respawn", [] {
        Scene scene;
        CombatSystemState combat_state{};

        const auto player = scene.spawn("Hero").with_position({0.0f, 0.0f, 20.0f}).entity();
        scene.world().emplace<CombatantComponent>(player, CombatantComponent{
            .faction = CombatFaction::Player,
            .hp = 200.0f,
            .max_hp = 200.0f,
            .armor = 0.0f,
        });

        const auto enemy = scene.spawn("Guard").with_position({0.0f, 0.0f, 0.0f}).entity();
        scene.world().emplace<CombatantComponent>(enemy, CombatantComponent{
            .faction = CombatFaction::Enemy,
            .hp = 80.0f,
            .max_hp = 80.0f,
            .armor = 0.0f,
            .skills = make_default_enemy_skills(),
            .allow_respawn = true,
            .respawn_delay_sec = 0.5f,
        });
        scene.world().emplace<CombatEnemyAiComponent>(enemy, CombatEnemyAiComponent{
            .enabled = true,
            .aggro_radius = 8.0f,
            .leash_radius = 12.0f,
            .attack_range = 2.2f,
            .patrol_speed = 2.0f,
            .chase_speed = 5.0f,
            .attack_interval = 0.4f,
            .patrol_points = {{0.0f, 0.0f, 0.0f}, {4.0f, 0.0f, 0.0f}},
        });
        scene.update_transforms();

        // 1. 玩家远离时怪物执行巡逻
        step_combat_system(scene, combat_state, 0.5f);
        const auto& ai_ref = scene.world().get<CombatEnemyAiComponent>(enemy);
        test::expect_eq(static_cast<u8>(ai_ref.state), static_cast<u8>(EnemyAiState::Patrol));
        test::expect_true(scene.world().get<TransformComponent>(enemy).local.position.x > 0.2f);

        // 2. 玩家进入警戒范围：Alert -> Chase -> Attack 伤害玩家
        scene.world().get<TransformComponent>(player).set_position({0.0f, 0.0f, -5.0f});
        scene.update_transforms();
        for (int i = 0; i < 60; ++i) {
            step_combat_system(scene, combat_state, 0.05f);
        }
        test::expect_true(scene.world().get<CombatantComponent>(player).hp < 200.0f);

        // 3. 拉脱：玩家远逃超出 leash_radius，怪物进入 ReturnHome 并回满血
        scene.world().get<CombatantComponent>(enemy).hp = 30.0f;
        scene.world().get<TransformComponent>(player).set_position({0.0f, 0.0f, -35.0f});
        scene.update_transforms();
        for (int i = 0; i < 30; ++i) {
            step_combat_system(scene, combat_state, 0.05f);
        }
        for (int i = 0; i < 60; ++i) {
            step_combat_system(scene, combat_state, 0.05f);
        }
        test::expect_eq(static_cast<u8>(scene.world().get<CombatEnemyAiComponent>(enemy).state),
                        static_cast<u8>(EnemyAiState::Patrol));
        test::expect_near(scene.world().get<CombatantComponent>(enemy).hp, 80.0, 1e-2);

        // 4. 击杀与自动复活
        (void)apply_combat_damage(scene, player, enemy, 500.0f, "test_nuke", false, false, &combat_state);
        test::expect_true(scene.world().get<CombatantComponent>(enemy).dead);
        step_combat_system(scene, combat_state, 0.6f);
        test::expect_false(scene.world().get<CombatantComponent>(enemy).dead);
        test::expect_near(scene.world().get<CombatantComponent>(enemy).hp, 80.0, 1e-2);
    }};

const test::TestRegistrar kBattleWorkspace{
    "editor", "battle_frames_buffer_guard_and_switch", [] {
        Scene scene;
        CombatSystemState state{};
        auto& world = scene.world();
        const auto hero = scene.spawn("玩家").entity();
        world.emplace<CharacterControllerComponent>(hero);
        world.emplace<CombatantComponent>(hero, CombatantComponent{.faction = CombatFaction::Player});
        const auto enemy = [&](float x, float z) {
            auto e = scene.spawn("靶子").with_position({x, 0, z}).entity();
            world.emplace<CombatantComponent>(e, CombatantComponent{.faction = CombatFaction::Enemy, .armor = 0});
            return e;
        };
        const auto left = enemy(-1, 2);
        const auto right = enemy(1, 2);
        const auto rear = enemy(0, -1);
        scene.update_transforms();
        auto& player = world.get<CombatantComponent>(hero);
        auto& a = player.action;
        auto step = [&](int frames) { step_combat_system(scene, state, static_cast<float>(frames) / 60.0f); };
        auto press = [&](BattleMove move) { a.input.pressed[static_cast<usize>(move)] = true; };
        auto hp = [&](ecs::Entity e) { return world.get<CombatantComponent>(e).hp; };
        press(BattleMove::Light);
        step(1);
        step(6);
        test::expect_eq(hp(left), 100.0f);
        step(3);
        test::expect_eq(hp(left), 84.0f);
        test::expect_eq(hp(right), 84.0f);
        test::expect_eq(hp(rear), 100.0f);
        press(BattleMove::Swap);
        step(1);
        test::expect_false(player.greatsword());
        step(5);
        test::expect_true(player.greatsword());
        test::expect_eq(hp(left), 84.0f);
        press(BattleMove::Light);
        press(BattleMove::Dodge);
        step(1);
        test::expect_true(a.move == BattleMove::Dodge);
        test::expect_eq(apply_combat_damage(scene, left, hero, 30, "hit", false, false), 0.0f);
        step(35);
        test::expect_true(a.move == BattleMove::Idle);
        press(BattleMove::Guard);
        a.input.guard_down = true;
        step(1);
        test::expect_eq(apply_combat_damage(scene, left, hero, 30, "hit", false, false), 0.0f);
        test::expect_gt(world.get<CombatantComponent>(left).action.stagger, 0.0f);
        test::expect_gt(apply_combat_damage(scene, rear, hero, 30, "hit", false, false), 0.0f);
        step(1);
        press(BattleMove::Heavy);
        a.input.heavy_down = true;
        step(1);
        a.input.heavy_down = true;
        step(60);
        test::expect_eq(a.charge, 1.0f);
        step(1);
        test::expect_true(a.move == BattleMove::Heavy);
        step(15);
        test::expect_true(world.get<CombatantComponent>(left).dead);
    }};

const test::TestRegistrar kPhase29HudJsonAndScriptApi{
    "phase29", "phase29_hud_projection_json_and_script_api", [] {
        auto dev = rhi::create_null_device("NullPhase29Test");
        io::VirtualFileSystem vfs;
        AssetManager assets(*dev, vfs);
        audio::AudioEngine audio_eng;
        test::expect_ok(audio_eng.initialize({.backend = audio::AudioBackend::Null}));

        Scene src;
        src.spawn("MainCam")
            .with_position({0.0f, 2.0f, 8.0f})
            .with_camera({.fov_y_deg = 60.0f, .near_plane = 0.1f, .far_plane = 100.0f, .primary = true});
        const auto hero = src.spawn("Hero").with_position({0.0f, 0.0f, 0.0f}).entity();
        AnimatorComponent anim{};
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_combat_humanoid());
        anim.asset_path = "procedural:demo_combat_humanoid";
        configure_locomotion_state_machine(anim, resolve_locomotion_clips(*anim.asset));
        src.world().emplace<AnimatorComponent>(hero, std::move(anim));
        src.world().emplace<CharacterControllerComponent>(hero, CharacterControllerComponent{
            .jump_start_clip_name = "JumpStart",
            .jump_end_clip_name = "JumpEnd",
            .cast_clip_name = "SpellCast",
            .hit_clip_name = "CombatWound",
            .death_clip_name = "Death",
        });
        src.world().emplace<CombatantComponent>(hero, CombatantComponent{
            .faction = CombatFaction::Player,
            .level = 60,
            .hp = 200.0f,
            .max_hp = 200.0f,
            .skills = make_default_wow_skills(),
        });

        const auto enemy = src.spawn("Orc").with_position({0.0f, 0.0f, -2.0f}).entity();
        src.world().emplace<CombatantComponent>(enemy, CombatantComponent{
            .faction = CombatFaction::Enemy,
            .level = 58,
            .hp = 120.0f,
            .max_hp = 120.0f,
            .skills = make_default_enemy_skills(),
            .allow_respawn = true,
            .respawn_delay_sec = 5.0f,
        });
        src.world().emplace<CombatEnemyAiComponent>(enemy, CombatEnemyAiComponent{
            .aggro_radius = 9.5f,
            .patrol_points = {{0.0f, 0.0f, -2.0f}, {3.0f, 0.0f, -2.0f}},
        });
        src.world().get<CombatantComponent>(hero).target_entity = enemy;
        src.world().get<CombatantComponent>(hero).target_name = "Orc";
        src.update_transforms();

        // 1. 3D -> 2D 投影与真实 UiContext HUD 渲染统计验证
        const auto vp_mat = compute_primary_camera_view_proj(src, 16.0f / 9.0f);
        test::expect_true(vp_mat.has_value());
        bool vis = false;
        const auto scr = project_world_to_screen({0.0f, 2.0f, 0.0f}, *vp_mat, {0.0f, 0.0f}, {1280.0f, 720.0f}, vis);
        test::expect_true(vis);
        test::expect_near(scr.x, 640.0, 4.0);
        test::expect_near(scr.y, 360.0, 4.0);

        CombatSystemState combat_state{};
        combat_state.floating_texts.push_back({
            .world_pos = {0.0f, 2.0f, -2.0f},
            .text = "暴击! 50",
            .color = {1.0f, 0.85f, 0.2f, 1.0f},
            .is_crit = true,
        });
        ui::UiContext ui_ctx;
        test::expect_ok(ui_ctx.initialize(15.0f));
        platform::InputState empty_input{};
        ui_ctx.begin_frame(empty_input, {1280.0f, 720.0f}, 1.0f / 60.0f, 1.0f);
        const auto hud_stats = render_wow_combat_hud(ui_ctx, src, hero, combat_state, {0.0f, 0.0f}, {1280.0f, 720.0f});
        ui_ctx.end_frame();
        test::expect_eq(hud_stats.skill_slots_drawn, u32{4});
        test::expect_true(hud_stats.target_frame_shown);
        test::expect_eq(hud_stats.nameplates_drawn, u32{1});
        test::expect_eq(hud_stats.floating_texts_drawn, u32{1});

        // 2. JSON v2 全组件序列化往返
        auto& settings = src.world().get<CombatantComponent>(hero).battle;
        settings.bar_x = 0.25f;
        settings.weapons[1].impact = 17;
        settings.weapons[1].clips[3] = "重击动作";
        settings.priority[2] = 91;
        auto& kit = src.world().get<CombatantComponent>(hero).skills;
        kit[0].greatsword_skill = kit[2].id;
        settings.start_greatsword = true;
        kit[2].cooldown_group = "共享";
        kit[3].cooldown_group = "共享";
        settings.widgets.push_back(HudWidget{.text = "旋风", .kind = 4, .skill_id = kit[2].id});
        empty_input.on_mouse_move({640,360}, {});
        empty_input.on_mouse_button(platform::MouseButton::Left, true);
        ui_ctx.begin_frame(empty_input, {1280,720}, 1.0f / 60.0f, 1);
        const auto click = render_wow_combat_hud(ui_ctx, src, hero, combat_state, {}, {1280,720});
        ui_ctx.end_frame();
        test::expect_eq(click.clicked_slot, 2);
        test::expect_true(try_cast_skill(src, hero, 2, &combat_state));
        test::expect_gt(kit[3].cooldown_remaining, 0.0f);
        const auto json = src.to_json();
        Scene dst;
        test::expect_ok(dst.from_json(json, &assets, &audio_eng, &vfs));
        const auto dst_hero = dst.find_by_name("Hero");
        const auto dst_orc = dst.find_by_name("Orc");
        test::expect_true(dst_hero.is_valid() && dst_orc.is_valid());
        const auto& dst_cc = dst.world().get<CharacterControllerComponent>(dst_hero);
        test::expect_eq(dst_cc.jump_start_clip_name, std::string{"JumpStart"});
        test::expect_eq(dst_cc.jump_end_clip_name, std::string{"JumpEnd"});
        test::expect_eq(dst_cc.death_clip_name, std::string{"Death"});
        const auto& dst_anim = dst.world().get<AnimatorComponent>(dst_hero);
        test::expect_true(dst_anim.asset != nullptr && dst_anim.asset->clips.size() == usize{12});
        const auto& dst_cb = dst.world().get<CombatantComponent>(dst_hero);
        test::expect_eq(dst_cb.battle.widgets.size(), usize{1});
        if (!dst_cb.battle.widgets.empty())
            test::expect_eq(dst_cb.battle.widgets[0].skill_id, kit[2].id);
        test::expect_eq(dst_cb.battle.bar_x, 0.25f);
        test::expect_eq(dst_cb.battle.weapons[1].impact, 17.0f);
        test::expect_eq(dst_cb.battle.weapons[1].clips[3], std::string{"重击动作"});
        test::expect_eq(dst_cb.resolve_slot(0), usize{2});
        test::expect_eq(dst_cb.battle.priority[2], 91.0f);
        test::expect_eq(dst_cb.skills.size(), usize{4});
        test::expect_eq(dst_cb.target_name, std::string{"Orc"});
        const auto& dst_ai = dst.world().get<CombatEnemyAiComponent>(dst_orc);
        test::expect_eq(dst_ai.patrol_points.size(), usize{2});
        test::expect_near(dst_ai.aggro_radius, 9.5, 1e-3);

        // 3. Lua 脚本战斗 API 与 LuaLS 定义导出
        dst.world().get<CharacterControllerComponent>(dst_hero).facing_yaw_rad = math::kPi; // 面向 -Z 的 Orc
        dst.update_transforms();
        script::ScriptEngine scripts;
        test::expect_ok(scripts.initialize());
        test::expect_ok(bind_engine_script_api(scripts, ScriptApiContext{
            .scene = &dst,
            .audio = &audio_eng,
            .vfs = &vfs,
            .assets = &assets,
            .combat = &combat_state,
        }));

        const std::string lua_code = std::format(R"(
            local hero = {}
            local orc = {}
            assert(vx_combat_get_max_hp(hero) == 200)
            local picked = vx_combat_cycle_target(hero, 30)
            assert(picked == orc)
            assert(vx_combat_get_target(hero) == orc)
            local dealt = vx_combat_apply_damage(hero, orc, 25, false, false)
            assert(dealt >= 1)
            assert(vx_combat_get_hp(orc) < 120)
            assert(vx_combat_cast_skill(hero, 0) == true)
            assert(vx_combat_set_target(hero, 0) == true)
            assert(vx_combat_get_target(hero) == 0)
        )", dst_hero.raw(), dst_orc.raw());
        test::expect_ok(scripts.execute(lua_code, "test_phase29.lua"));

        const std::string meta = generate_luals_definitions(scripts);
        register_builtin_components();
        const std::string meta_reg = generate_luals_definitions(scripts);
        test::expect_true(meta_reg.find("vx_combat_cast_skill") != std::string::npos);
        test::expect_true(meta_reg.find("vx_combat_cycle_target") != std::string::npos);
        test::expect_true(meta_reg.find("CombatantComponent") != std::string::npos);
        (void)meta;
    }};

} // namespace
