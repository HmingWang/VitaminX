// ============================================================================
// Phase 37 RPG 装备、背包、消耗品、技能成长与战利品系统单元测试
// 覆盖：背包堆叠/超容/移除/换格、装备属性重算与等级拦截、attack_power 伤害加成、
//       消耗品回血/冷却/上半身动画层、经验升级/技能升阶/战利品自动掉落与复活再掉落、
//       Scene JSON v2 往返序列化无损。
// ============================================================================
import std;
import vx.core;
import vx.math;
import vx.io;
import vx.ecs;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

std::shared_ptr<SkeletonAsset> make_test_drink_asset() {
    auto asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
    AnimationClip drink_clip{};
    drink_clip.name = "DrinkPotion";
    drink_clip.duration = 0.6f;
    asset->clips.push_back(std::move(drink_clip));
    return asset;
}

const test::TestRegistrar kInventoryStackRemoveSwap{
    "tools", "phase37_inventory_stack_remove_and_swap", [] {
        const auto db = make_default_rpg_item_database();
        InventoryComponent inv{};
        inv.capacity = 2u;
        inv.ensure_slots();

        // 生命药水 max_stack = 20，加入 25 应占满第 0 格(20)与第 1 格(5)
        test::expect_eq(inventory_add_item(inv, db, "health_potion", 25u), 25u);
        test::expect_eq(inv.slots[0].count, 20u);
        test::expect_eq(inv.slots[1].count, 5u);
        test::expect_eq(inv.count_item("health_potion"), 25u);

        // 超容量截断：仅能再放入 15 个
        test::expect_eq(inventory_add_item(inv, db, "health_potion", 20u), 15u);
        test::expect_eq(inv.count_item("health_potion"), 40u);

        // 跨格移除 25 个，剩余 15 个在第 1 格
        test::expect_eq(inventory_remove_item(inv, "health_potion", 25u), 25u);
        test::expect_eq(inv.slots[0].empty(), true);
        test::expect_eq(inv.slots[1].count, 15u);

        // 交换格子 0 与格子 1
        test::expect_true(inventory_swap_slots(inv, 0u, 1u));
        test::expect_eq(inv.slots[0].count, 15u);
        test::expect_eq(inv.slots[1].empty(), true);
    }};

const test::TestRegistrar kEquipmentStatRecalcAndDamage{
    "tools", "phase37_equipment_stat_recalculation_and_level_req", [] {
        Scene scene;
        auto& world = scene.world();
        const auto db = make_default_rpg_item_database();

        const auto hero = scene.spawn("Hero").with_position({0.0f, 0.0f, 0.0f}).entity();
        CombatantComponent cc{};
        cc.faction = CombatFaction::Player;
        cc.hp = cc.max_hp = 100.0f;
        cc.resource = cc.max_resource = 100.0f;
        cc.armor = 20.0f;
        cc.crit_chance = 0.20f;
        cc.poise = cc.max_poise = 100.0f;
        cc.skills = make_default_wow_skills();
        world.emplace<CombatantComponent>(hero, std::move(cc));

        CharacterControllerComponent ctrl{};
        ctrl.walk_speed = 2.6f;
        ctrl.run_speed = 6.0f;
        ctrl.sprint_speed = 8.4f;
        world.emplace<CharacterControllerComponent>(hero, ctrl);

        auto& inv = world.emplace<InventoryComponent>(hero);
        inv.level = 1;
        test::expect_eq(inventory_add_item(inv, db, "iron_blade", 1u), 1u);        // slot 0
        test::expect_eq(inventory_add_item(inv, db, "runic_greatsword", 1u), 1u);  // slot 1 (req lvl 2)
        test::expect_eq(inventory_add_item(inv, db, "vanguard_plate", 1u), 1u);    // slot 2
        test::expect_eq(inventory_add_item(inv, db, "windwalker_boots", 1u), 1u);  // slot 3

        // 1 级应拦截 2 级符文巨剑
        std::string err_msg;
        test::expect_true(!equip_item_from_slot(world, hero, 1u, db, &err_msg));
        test::expect_true(!err_msg.empty());

        // 穿戴铁剑、先锋板甲与疾风战靴
        test::expect_true(equip_item_from_slot(world, hero, 0u, db));
        test::expect_true(equip_item_from_slot(world, hero, 2u, db));
        test::expect_true(equip_item_from_slot(world, hero, 3u, db));

        const auto& hcc = world.get<CombatantComponent>(hero);
        const auto& hctrl = world.get<CharacterControllerComponent>(hero);
        test::expect_near(hcc.attack_power, 12.0f, 1e-4f);
        test::expect_near(hcc.max_hp, 160.0f, 1e-4f);
        test::expect_near(hcc.armor, 64.0f, 1e-4f);
        test::expect_near(hcc.crit_chance, 0.23f, 1e-4f);
        test::expect_near(hcc.max_poise, 120.0f, 1e-4f);
        test::expect_near(hctrl.run_speed, 6.8f, 1e-4f);

        // 校验 attack_power 切实提升技能伤害
        const auto dummy = scene.spawn("Dummy").with_position({0.0f, 0.0f, 1.8f}).entity();
        CombatantComponent ecc{};
        ecc.faction = CombatFaction::Enemy;
        ecc.hp = ecc.max_hp = 500.0f;
        ecc.armor = 0.0f;
        world.emplace<CombatantComponent>(dummy, std::move(ecc));
        scene.update_transforms();
        world.get<CombatantComponent>(hero).target_entity = dummy;
        world.get<CombatantComponent>(hero).crit_chance = 0.0f; // 关闭暴击确定性验证
        const f32 base_skill_dmg = world.get<CombatantComponent>(hero).skills[0].damage_or_heal;
        test::expect_true(try_cast_skill(scene, hero, 0u, nullptr, nullptr));
        const f32 dmg_with_sword = 500.0f - world.get<CombatantComponent>(dummy).hp;
        test::expect_near(dmg_with_sword, base_skill_dmg + 12.0f * 0.5f, 0.6f);

        // 反复卸下全部装备应精确回归裸属性零漂移
        test::expect_true(unequip_item(world, hero, EquipmentSlot::MainHand, db));
        test::expect_true(unequip_item(world, hero, EquipmentSlot::Chest, db));
        test::expect_true(unequip_item(world, hero, EquipmentSlot::Boots, db));
        const auto& hcc2 = world.get<CombatantComponent>(hero);
        const auto& hctrl2 = world.get<CharacterControllerComponent>(hero);
        test::expect_near(hcc2.attack_power, 0.0f, 1e-4f);
        test::expect_near(hcc2.max_hp, 100.0f, 1e-4f);
        test::expect_near(hcc2.armor, 20.0f, 1e-4f);
        test::expect_near(hcc2.max_poise, 100.0f, 1e-4f);
        test::expect_near(hctrl2.run_speed, 6.0f, 1e-4f);
    }};

const test::TestRegistrar kConsumableCooldownAndAnimLayer{
    "tools", "phase37_consumable_heal_cooldown_and_anim_layer", [] {
        Scene scene;
        auto& world = scene.world();
        auto db = make_default_rpg_item_database();
        ItemDefinition custom_potion = *db.find("health_potion");
        custom_potion.consume_anim_clip = "DrinkPotion";
        db.register_item(std::move(custom_potion));

        const auto hero = scene.spawn("Hero").entity();
        CombatantComponent cc{};
        cc.faction = CombatFaction::Player;
        cc.hp = 30.0f;
        cc.max_hp = 120.0f;
        world.emplace<CombatantComponent>(hero, std::move(cc));

        AnimatorComponent anim{};
        anim.asset = make_test_drink_asset();
        world.emplace<AnimatorComponent>(hero, std::move(anim));

        auto& inv = world.emplace<InventoryComponent>(hero);
        test::expect_eq(inventory_add_item(inv, db, "health_potion", 2u), 2u);

        CombatSystemState cstate{};
        test::expect_true(use_consumable_from_slot(scene, hero, 0u, db, &cstate));
        test::expect_near(world.get<CombatantComponent>(hero).hp, 85.0f, 1e-4f);
        test::expect_eq(world.get<InventoryComponent>(hero).count_item("health_potion"), 1u);
        test::expect_true(world.get<InventoryComponent>(hero).consumable_cooldown_remaining > 2.5f);

        // 应已自动创建并激活 UpperBody 动画层
        const auto* layer = world.get<AnimatorComponent>(hero).find_layer("UpperBody");
        test::expect_true(layer != nullptr);
        test::expect_true(layer->target_weight > 0.5f);

        // 冷却未结束时应拦截再次使用
        std::string err_msg;
        test::expect_true(!use_consumable_from_slot(scene, hero, 0u, db, &cstate, nullptr, &err_msg));
        test::expect_true(!err_msg.empty());

        // 推进 RPG 系统 3.2 秒后冷却清零，可再次饮用
        u32 rng = 12345u;
        step_rpg_system(scene, db, 3.2f, rng, &cstate);
        test::expect_true(use_consumable_from_slot(scene, hero, 0u, db, &cstate));
        test::expect_near(world.get<CombatantComponent>(hero).hp, 120.0f, 1e-4f);
        test::expect_eq(world.get<InventoryComponent>(hero).count_item("health_potion"), 0u);
    }};

const test::TestRegistrar kXpLevelUpSkillUpgradeAndLoot{
    "tools", "phase37_xp_level_up_skill_upgrade_and_loot_drop", [] {
        Scene scene;
        auto& world = scene.world();
        const auto db = make_default_rpg_item_database();

        i32 level_up_events = 0;
        const auto conn = world.events().subscribe<RpgLevelUpEvent>([&](const RpgLevelUpEvent& ev) {
            ++level_up_events;
            test::expect_true(ev.new_level > ev.old_level);
        });
        (void)conn;

        const auto hero = scene.spawn("Hero").with_position({0.0f, 0.0f, 0.0f}).entity();
        CombatantComponent pcc{};
        pcc.faction = CombatFaction::Player;
        pcc.hp = 40.0f;
        pcc.max_hp = 100.0f;
        pcc.resource = 20.0f;
        pcc.max_resource = 100.0f;
        pcc.skills = make_default_wow_skills();
        world.emplace<CombatantComponent>(hero, std::move(pcc));
        auto& inv = world.emplace<InventoryComponent>(hero);
        inv.gold = 50u;
        inv.skill_points = 0u;

        const auto mob = scene.spawn("Wolf").with_position({0.0f, 0.0f, 1.5f}).entity();
        CombatantComponent mcc{};
        mcc.faction = CombatFaction::Enemy;
        mcc.hp = mcc.max_hp = 30.0f;
        mcc.armor = 0.0f;
        mcc.allow_respawn = true;
        mcc.respawn_delay_sec = 1.0f;
        world.emplace<CombatantComponent>(mob, std::move(mcc));
        LootTableComponent loot{};
        loot.xp_reward = 120u;
        loot.gold_min = 15u;
        loot.gold_max = 15u;
        loot.entries.push_back({.item_id = "monster_fang", .drop_chance = 1.0f, .min_count = 2u, .max_count = 2u});
        world.emplace<LootTableComponent>(mob, std::move(loot));
        scene.update_transforms();

        // 击杀怪物并推进 RPG 系统自动结算战利品与升级
        CombatSystemState cstate{};
        u32 rng = 777u;
        (void)apply_combat_damage(scene, hero, mob, 100.0f, "slash", false, false, &cstate, nullptr);
        test::expect_true(world.get<CombatantComponent>(mob).dead);
        step_rpg_system(scene, db, 0.016f, rng, &cstate);

        // 再次步进不应重复发放
        step_rpg_system(scene, db, 0.016f, rng, &cstate);

        const auto& hinv = world.get<InventoryComponent>(hero);
        test::expect_eq(hinv.level, 2);
        test::expect_eq(hinv.xp, 20u);
        test::expect_eq(hinv.gold, 65u);
        test::expect_eq(hinv.count_item("monster_fang"), 2u);
        test::expect_eq(hinv.skill_points, 1u);
        test::expect_eq(level_up_events, 1);

        // 升级应回满血蓝并提升上限
        const auto& hcc = world.get<CombatantComponent>(hero);
        test::expect_near(hcc.max_hp, 120.0f, 1e-4f);
        test::expect_near(hcc.hp, 120.0f, 1e-4f);
        test::expect_near(hcc.resource, 110.0f, 1e-4f);

        // 消耗技能点升级第一个技能
        const f32 old_dmg = hcc.skills[0].damage_or_heal;
        const f32 old_cd = hcc.skills[0].cooldown_sec;
        const std::string sk_id = hcc.skills[0].id;
        test::expect_true(upgrade_skill_rank(world, hero, sk_id));
        test::expect_eq(world.get<InventoryComponent>(hero).skill_rank(sk_id), 2u);
        test::expect_eq(world.get<InventoryComponent>(hero).skill_points, 0u);
        test::expect_true(world.get<CombatantComponent>(hero).skills[0].damage_or_heal > old_dmg * 1.15f);
        test::expect_true(world.get<CombatantComponent>(hero).skills[0].cooldown_sec <= old_cd);

        // 敌人复活并再次击杀应可重新获得战利品
        step_combat_system(scene, cstate, 1.5f);
        test::expect_true(!world.get<CombatantComponent>(mob).dead);
        step_rpg_system(scene, db, 0.016f, rng, &cstate);
        test::expect_true(!world.get<LootTableComponent>(mob).granted_for_current_death);
        (void)apply_combat_damage(scene, hero, mob, 100.0f, "slash", false, false, &cstate, nullptr);
        step_rpg_system(scene, db, 0.016f, rng, &cstate);
        test::expect_eq(world.get<InventoryComponent>(hero).gold, 80u);
        test::expect_eq(world.get<InventoryComponent>(hero).count_item("monster_fang"), 4u);
    }};

const test::TestRegistrar kSceneJsonRoundtripInventoryLoot{
    "tools", "phase37_scene_json_roundtrip_inventory_and_loot", [] {
        Scene src;
        const auto db = make_default_rpg_item_database();

        const auto hero = src.spawn("RpgHero").entity();
        auto& inv = src.world().emplace<InventoryComponent>(hero);
        inv.capacity = 16u;
        inv.gold = 345u;
        inv.level = 3;
        inv.xp = 88u;
        inv.xp_to_next_level = compute_xp_for_next_level(3);
        inv.skill_points = 2u;
        inv.skill_ranks["heroic_strike"] = 3u;
        inv.equipped[*equipment_slot_index(EquipmentSlot::MainHand)] = "runic_greatsword";
        (void)inventory_add_item(inv, db, "health_potion", 7u);

        const auto boss = src.spawn("RpgBoss").entity();
        LootTableComponent loot{};
        loot.xp_reward = 400u;
        loot.gold_min = 50u;
        loot.gold_max = 90u;
        loot.entries.push_back({.item_id = "crimson_signet", .drop_chance = 0.5f, .min_count = 1u, .max_count = 1u});
        src.world().emplace<LootTableComponent>(boss, std::move(loot));

        const io::JsonValue dom = src.to_json();
        Scene dst;
        const auto st = dst.from_json(dom);
        test::expect_true(st.has_value());

        const auto dst_hero = dst.find_by_name("RpgHero");
        test::expect_true(dst_hero.is_valid());
        const auto* dst_inv = dst.world().try_get<InventoryComponent>(dst_hero);
        test::expect_true(dst_inv != nullptr);
        test::expect_eq(dst_inv->capacity, 16u);
        test::expect_eq(dst_inv->gold, 345u);
        test::expect_eq(dst_inv->level, 3);
        test::expect_eq(dst_inv->xp, 88u);
        test::expect_eq(dst_inv->skill_points, 2u);
        test::expect_eq(dst_inv->skill_rank("heroic_strike"), 3u);
        test::expect_eq(dst_inv->equipped_item(EquipmentSlot::MainHand), std::string{"runic_greatsword"});
        test::expect_eq(dst_inv->count_item("health_potion"), 7u);

        const auto dst_boss = dst.find_by_name("RpgBoss");
        test::expect_true(dst_boss.is_valid());
        const auto* dst_loot = dst.world().try_get<LootTableComponent>(dst_boss);
        test::expect_true(dst_loot != nullptr);
        test::expect_eq(dst_loot->xp_reward, 400u);
        test::expect_eq(dst_loot->gold_min, 50u);
        test::expect_eq(dst_loot->gold_max, 90u);
        test::expect_eq(dst_loot->entries.size(), usize{1});
        test::expect_eq(dst_loot->entries[0].item_id, std::string{"crimson_signet"});
        test::expect_near(dst_loot->entries[0].drop_chance, 0.5f, 1e-4f);
    }};

} // namespace
