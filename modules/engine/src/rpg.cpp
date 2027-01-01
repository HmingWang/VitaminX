module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.ecs;
import vx.audio;

namespace vx::engine {

namespace {

// 轻量确定性 xorshift32 伪随机数（供掉落率与金币区间使用）
u32 next_rng_u32(u32& state) noexcept {
    if (state == 0u) state = 0x9e3779b9u;
    u32 x = state;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    state = x;
    return x;
}

f32 next_rng_f32(u32& state) noexcept {
    return static_cast<f32>(next_rng_u32(state) & 0x00ffffffu) / static_cast<f32>(0x01000000u);
}

u32 next_rng_range(u32& state, u32 min_v, u32 max_v) noexcept {
    if (max_v <= min_v) return min_v;
    const u32 span = max_v - min_v + 1u;
    return min_v + (next_rng_u32(state) % span);
}

void set_out_error(std::string* out_error, std::string_view msg) {
    if (out_error != nullptr) {
        *out_error = std::string{msg};
    }
}

usize find_empty_slot(const InventoryComponent& inv) noexcept {
    for (usize i = 0; i < inv.slots.size(); ++i) {
        if (inv.slots[i].empty()) return i;
    }
    return inv.slots.size();
}

math::Vec3 rpg_entity_world_pos(const ecs::World& world, ecs::Entity entity) noexcept {
    if (const auto* tf = world.try_get<TransformComponent>(entity)) {
        return tf->local.position;
    }
    return math::Vec3::zero();
}

void push_rpg_floating_text(
    CombatSystemState* combat_state,
    const ecs::World& world,
    ecs::Entity entity,
    std::string text,
    math::Color color) {
    if (!combat_state) return;
    FloatingCombatText fct{};
    fct.world_pos = rpg_entity_world_pos(world, entity) + math::Vec3{0.0f, 2.55f, 0.0f};
    fct.text = std::move(text);
    fct.color = color;
    fct.lifetime = 1.65f;
    fct.rise_speed = 1.35f;
    combat_state->floating_texts.push_back(std::move(fct));
}

} // namespace

std::string_view item_rarity_name(ItemRarity rarity) noexcept {
    switch (rarity) {
    case ItemRarity::Common: return "普通";
    case ItemRarity::Uncommon: return "精良";
    case ItemRarity::Rare: return "稀有";
    case ItemRarity::Epic: return "史诗";
    case ItemRarity::Legendary: return "传说";
    }
    return "未知";
}

math::Color item_rarity_color(ItemRarity rarity) noexcept {
    switch (rarity) {
    case ItemRarity::Common: return {0.86f, 0.88f, 0.92f, 1.0f};
    case ItemRarity::Uncommon: return {0.32f, 0.88f, 0.42f, 1.0f};
    case ItemRarity::Rare: return {0.26f, 0.62f, 1.0f, 1.0f};
    case ItemRarity::Epic: return {0.72f, 0.36f, 0.98f, 1.0f};
    case ItemRarity::Legendary: return {1.0f, 0.62f, 0.16f, 1.0f};
    }
    return math::Color::white();
}

std::string_view equipment_slot_name(EquipmentSlot slot) noexcept {
    switch (slot) {
    case EquipmentSlot::None: return "无";
    case EquipmentSlot::MainHand: return "主手";
    case EquipmentSlot::OffHand: return "副手";
    case EquipmentSlot::Head: return "头部";
    case EquipmentSlot::Chest: return "胸甲";
    case EquipmentSlot::Legs: return "护腿";
    case EquipmentSlot::Boots: return "战靴";
    case EquipmentSlot::Accessory: return "饰品";
    }
    return "无";
}

void ItemDatabase::register_item(ItemDefinition def) {
    if (def.id.empty()) return;
    items_.insert_or_assign(def.id, std::move(def));
}

const ItemDefinition* ItemDatabase::find(std::string_view id) const noexcept {
    if (const auto it = items_.find(std::string{id}); it != items_.end()) {
        return &it->second;
    }
    return nullptr;
}

ItemDatabase make_default_rpg_item_database() {
    ItemDatabase db;
    db.register_item(ItemDefinition{
        .id = "iron_blade",
        .display_name = "铁剑",
        .description = "制式单手铁剑，适合入门战士使用。",
        .type = ItemType::Weapon,
        .rarity = ItemRarity::Common,
        .slot = EquipmentSlot::MainHand,
        .max_stack = 1,
        .sell_price = 25,
        .required_level = 1,
        .stats = {.attack_power = 12.0f, .crit_chance = 0.03f},
        .attach_bone = "hand_r",
    });
    db.register_item(ItemDefinition{
        .id = "runic_greatsword",
        .display_name = "符文巨剑",
        .description = "铭刻古老战纹的双手重剑，需 2 级方可驾驭。",
        .type = ItemType::Weapon,
        .rarity = ItemRarity::Epic,
        .slot = EquipmentSlot::MainHand,
        .max_stack = 1,
        .sell_price = 180,
        .required_level = 2,
        .stats = {.attack_power = 28.0f, .crit_chance = 0.08f, .poise = 25.0f},
        .attach_bone = "hand_r",
    });
    db.register_item(ItemDefinition{
        .id = "oak_shield",
        .display_name = "橡木盾",
        .description = "铁箍加固的橡木圆盾。",
        .type = ItemType::Armor,
        .rarity = ItemRarity::Uncommon,
        .slot = EquipmentSlot::OffHand,
        .max_stack = 1,
        .sell_price = 40,
        .required_level = 1,
        .stats = {.max_hp = 30.0f, .armor = 18.0f},
        .attach_bone = "hand_l",
    });
    db.register_item(ItemDefinition{
        .id = "scout_hood",
        .display_name = "斥候兜帽",
        .description = "轻便耐用的游侠头罩，提升洞察力。",
        .type = ItemType::Armor,
        .rarity = ItemRarity::Uncommon,
        .slot = EquipmentSlot::Head,
        .max_stack = 1,
        .sell_price = 38,
        .required_level = 1,
        .stats = {.armor = 10.0f, .crit_chance = 0.04f},
    });
    db.register_item(ItemDefinition{
        .id = "vanguard_plate",
        .display_name = "先锋板甲",
        .description = "厚重的精钢胸甲，大幅提升生存与韧性。",
        .type = ItemType::Armor,
        .rarity = ItemRarity::Rare,
        .slot = EquipmentSlot::Chest,
        .max_stack = 1,
        .sell_price = 95,
        .required_level = 1,
        .stats = {.max_hp = 60.0f, .armor = 32.0f, .poise = 20.0f},
    });
    db.register_item(ItemDefinition{
        .id = "windwalker_boots",
        .display_name = "疾风战靴",
        .description = "缝入轻羽的战靴，显着提升奔跑速度。",
        .type = ItemType::Armor,
        .rarity = ItemRarity::Rare,
        .slot = EquipmentSlot::Boots,
        .max_stack = 1,
        .sell_price = 85,
        .required_level = 1,
        .stats = {.armor = 12.0f, .move_speed = 0.8f},
    });
    db.register_item(ItemDefinition{
        .id = "crimson_signet",
        .display_name = "绯红印戒",
        .description = "蕴含烈焰微光的指环，增强攻击与能量上限。",
        .type = ItemType::Accessory,
        .rarity = ItemRarity::Epic,
        .slot = EquipmentSlot::Accessory,
        .max_stack = 1,
        .sell_price = 160,
        .required_level = 1,
        .stats = {.max_resource = 20.0f, .attack_power = 14.0f, .crit_chance = 0.06f},
    });
    db.register_item(ItemDefinition{
        .id = "health_potion",
        .display_name = "生命药水",
        .description = "饮用后立即恢复 55 点生命值。",
        .type = ItemType::Consumable,
        .rarity = ItemRarity::Common,
        .slot = EquipmentSlot::None,
        .max_stack = 20,
        .sell_price = 12,
        .required_level = 1,
        .heal_hp = 55.0f,
        .consume_cooldown_sec = 3.0f,
    });
    db.register_item(ItemDefinition{
        .id = "mana_elixir",
        .display_name = "魔力灵药",
        .description = "饮用后立即恢复 50 点能量值。",
        .type = ItemType::Consumable,
        .rarity = ItemRarity::Uncommon,
        .slot = EquipmentSlot::None,
        .max_stack = 20,
        .sell_price = 18,
        .required_level = 1,
        .restore_resource = 50.0f,
        .consume_cooldown_sec = 3.0f,
    });
    db.register_item(ItemDefinition{
        .id = "monster_fang",
        .display_name = "魔兽獠牙",
        .description = "锋利的战利品材料，可出售给商人换取金币。",
        .type = ItemType::Material,
        .rarity = ItemRarity::Common,
        .slot = EquipmentSlot::None,
        .max_stack = 99,
        .sell_price = 15,
        .required_level = 1,
    });
    return db;
}

void InventoryComponent::ensure_slots() {
    if (slots.size() != static_cast<usize>(capacity)) {
        slots.resize(static_cast<usize>(capacity));
    }
}

const std::string& InventoryComponent::equipped_item(EquipmentSlot slot) const noexcept {
    static const std::string kEmpty{};
    const auto idx = equipment_slot_index(slot);
    if (!idx) return kEmpty;
    return equipped[*idx];
}

u32 InventoryComponent::count_item(std::string_view item_id) const noexcept {
    u32 total = 0u;
    for (const auto& s : slots) {
        if (!s.empty() && s.item_id == item_id) {
            total += s.count;
        }
    }
    return total;
}

u32 InventoryComponent::skill_rank(std::string_view skill_id) const noexcept {
    if (const auto it = skill_ranks.find(std::string{skill_id}); it != skill_ranks.end()) {
        return it->second;
    }
    return 1u;
}

u32 compute_xp_for_next_level(i32 level) noexcept {
    const u32 lv = static_cast<u32>(std::max(1, level));
    const u32 prev = lv - 1u;
    return 100u * lv + 40u * prev * prev;
}

RpgStatModifiers compute_total_rpg_modifiers(const InventoryComponent& inv, const ItemDatabase& db) {
    RpgStatModifiers total{};
    const f32 lv_delta = static_cast<f32>(std::max(0, inv.level - 1));
    total.max_hp += lv_delta * inv.hp_per_level;
    total.max_resource += lv_delta * inv.resource_per_level;
    total.armor += lv_delta * inv.armor_per_level;
    total.attack_power += lv_delta * inv.attack_power_per_level;

    for (const auto& item_id : inv.equipped) {
        if (item_id.empty()) continue;
        if (const auto* def = db.find(item_id)) {
            total.accumulate(def->stats);
        }
    }
    return total;
}

void recalculate_rpg_stats(ecs::World& world, ecs::Entity entity, const ItemDatabase& db) {
    if (!entity.is_valid() || !world.alive(entity)) return;
    auto* inv = world.try_get<InventoryComponent>(entity);
    if (!inv) return;

    auto* cc = world.try_get<CombatantComponent>(entity);
    auto* ctrl = world.try_get<CharacterControllerComponent>(entity);

    if (!inv->base_stats_captured) {
        if (cc != nullptr) {
            inv->base_max_hp = cc->max_hp;
            inv->base_max_resource = cc->max_resource;
            inv->base_armor = cc->armor;
            inv->base_crit_chance = cc->crit_chance;
            inv->base_poise = cc->max_poise;
        }
        if (ctrl != nullptr) {
            inv->base_walk_speed = ctrl->walk_speed;
            inv->base_run_speed = ctrl->run_speed;
            inv->base_sprint_speed = ctrl->sprint_speed;
        }
        inv->base_stats_captured = true;
    }

    const RpgStatModifiers bonus = compute_total_rpg_modifiers(*inv, db);
    inv->computed_bonus = bonus;
    inv->attack_power = bonus.attack_power;
    inv->xp_to_next_level = compute_xp_for_next_level(inv->level);

    if (cc != nullptr) {
        cc->level = inv->level;
        cc->max_hp = std::max(1.0f, inv->base_max_hp + bonus.max_hp);
        cc->max_resource = std::max(1.0f, inv->base_max_resource + bonus.max_resource);
        cc->armor = std::max(0.0f, inv->base_armor + bonus.armor);
        cc->crit_chance = std::clamp(inv->base_crit_chance + bonus.crit_chance, 0.0f, 1.0f);
        cc->max_poise = std::max(1.0f, inv->base_poise + bonus.poise);
        cc->attack_power = std::max(0.0f, bonus.attack_power);
        cc->hp = std::min(cc->hp, cc->max_hp);
        cc->resource = std::min(cc->resource, cc->max_resource);
        cc->poise = std::min(cc->poise, cc->max_poise);
    }
    if (ctrl != nullptr) {
        ctrl->walk_speed = std::max(0.5f, inv->base_walk_speed + bonus.move_speed * 0.4f);
        ctrl->run_speed = std::max(1.0f, inv->base_run_speed + bonus.move_speed);
        ctrl->sprint_speed = std::max(ctrl->run_speed, inv->base_sprint_speed + bonus.move_speed * 1.2f);
    }
}

u32 inventory_add_item(InventoryComponent& inv, const ItemDatabase& db, std::string_view item_id, u32 count) {
    if (count == 0u || item_id.empty()) return 0u;
    const auto* def = db.find(item_id);
    if (!def) return 0u;

    inv.ensure_slots();
    const u32 max_stack = std::max(1u, def->max_stack);
    u32 remaining = count;

    // 1. 先填补已有同类未满堆叠
    if (max_stack > 1u) {
        for (auto& slot : inv.slots) {
            if (remaining == 0u) break;
            if (!slot.empty() && slot.item_id == item_id && slot.count < max_stack) {
                const u32 add_n = std::min(remaining, max_stack - slot.count);
                slot.count += add_n;
                remaining -= add_n;
            }
        }
    }

    // 2. 再占用空槽
    for (auto& slot : inv.slots) {
        if (remaining == 0u) break;
        if (slot.empty()) {
            const u32 add_n = std::min(remaining, max_stack);
            slot.item_id = std::string{item_id};
            slot.count = add_n;
            remaining -= add_n;
        }
    }

    return count - remaining;
}

u32 inventory_remove_item(InventoryComponent& inv, std::string_view item_id, u32 count) {
    if (count == 0u || item_id.empty()) return 0u;
    inv.ensure_slots();
    u32 remaining = count;
    for (auto& slot : inv.slots) {
        if (remaining == 0u) break;
        if (!slot.empty() && slot.item_id == item_id) {
            const u32 take = std::min(remaining, slot.count);
            slot.count -= take;
            remaining -= take;
            if (slot.count == 0u) {
                slot.item_id.clear();
            }
        }
    }
    return count - remaining;
}

bool inventory_swap_slots(InventoryComponent& inv, usize slot_a, usize slot_b) {
    inv.ensure_slots();
    if (slot_a >= inv.slots.size() || slot_b >= inv.slots.size()) return false;
    if (slot_a == slot_b) return true;
    std::swap(inv.slots[slot_a], inv.slots[slot_b]);
    return true;
}

bool equip_item_from_slot(
    ecs::World& world,
    ecs::Entity entity,
    usize bag_slot,
    const ItemDatabase& db,
    std::string* out_error) {
    if (!entity.is_valid() || !world.alive(entity)) {
        set_out_error(out_error, "无效实体");
        return false;
    }
    auto* inv = world.try_get<InventoryComponent>(entity);
    if (!inv) {
        set_out_error(out_error, "实体未挂载 InventoryComponent");
        return false;
    }
    inv->ensure_slots();
    if (bag_slot >= inv->slots.size() || inv->slots[bag_slot].empty()) {
        set_out_error(out_error, "背包槽位为空或越界");
        return false;
    }

    const std::string item_id = inv->slots[bag_slot].item_id;
    const auto* def = db.find(item_id);
    if (!def) {
        set_out_error(out_error, "未找到道具定义");
        return false;
    }
    const auto eq_idx = equipment_slot_index(def->slot);
    if (!eq_idx) {
        set_out_error(out_error, "该道具不可穿戴");
        return false;
    }
    if (inv->level < def->required_level) {
        set_out_error(out_error, std::format("需要等级 {} 才可穿戴 {}", def->required_level, def->display_name));
        return false;
    }

    std::string& target_slot = inv->equipped[*eq_idx];
    ItemStack& src = inv->slots[bag_slot];
    if (target_slot.empty()) {
        target_slot = item_id;
        --src.count;
        if (src.count == 0u) src.item_id.clear();
    } else if (src.count == 1u) {
        const std::string prev_item = std::move(target_slot);
        target_slot = item_id;
        src.item_id = prev_item;
        src.count = 1u;
    } else {
        const usize empty_idx = find_empty_slot(*inv);
        if (empty_idx >= inv->slots.size()) {
            set_out_error(out_error, "背包已满，无法替换当前装备");
            return false;
        }
        inv->slots[empty_idx] = ItemStack{.item_id = target_slot, .count = 1u};
        target_slot = item_id;
        --src.count;
    }

    recalculate_rpg_stats(world, entity, db);
    return true;
}

bool unequip_item(
    ecs::World& world,
    ecs::Entity entity,
    EquipmentSlot slot,
    const ItemDatabase& db,
    std::string* out_error) {
    if (!entity.is_valid() || !world.alive(entity)) {
        set_out_error(out_error, "无效实体");
        return false;
    }
    auto* inv = world.try_get<InventoryComponent>(entity);
    if (!inv) {
        set_out_error(out_error, "实体未挂载 InventoryComponent");
        return false;
    }
    const auto eq_idx = equipment_slot_index(slot);
    if (!eq_idx || inv->equipped[*eq_idx].empty()) {
        set_out_error(out_error, "该装备槽位为空");
        return false;
    }
    inv->ensure_slots();
    const usize empty_idx = find_empty_slot(*inv);
    if (empty_idx >= inv->slots.size()) {
        set_out_error(out_error, "背包已满，无法卸下装备");
        return false;
    }

    inv->slots[empty_idx] = ItemStack{.item_id = std::move(inv->equipped[*eq_idx]), .count = 1u};
    inv->equipped[*eq_idx].clear();
    recalculate_rpg_stats(world, entity, db);
    return true;
}

bool use_consumable_from_slot(
    Scene& scene,
    ecs::Entity entity,
    usize bag_slot,
    const ItemDatabase& db,
    CombatSystemState* combat_state,
    audio::AudioEngine* audio,
    std::string* out_error) {
    auto& world = scene.world();
    if (!entity.is_valid() || !world.alive(entity)) {
        set_out_error(out_error, "无效实体");
        return false;
    }
    auto* inv = world.try_get<InventoryComponent>(entity);
    if (!inv) {
        set_out_error(out_error, "实体未挂载 InventoryComponent");
        return false;
    }
    inv->ensure_slots();
    if (bag_slot >= inv->slots.size() || inv->slots[bag_slot].empty()) {
        set_out_error(out_error, "背包槽位为空或越界");
        return false;
    }
    if (inv->consumable_cooldown_remaining > 1e-4f) {
        set_out_error(out_error, std::format("消耗品冷却中 ({:.1f}s)", inv->consumable_cooldown_remaining));
        return false;
    }

    const std::string item_id = inv->slots[bag_slot].item_id;
    const auto* def = db.find(item_id);
    if (!def || def->type != ItemType::Consumable) {
        set_out_error(out_error, "该道具不是消耗品");
        return false;
    }

    auto* cc = world.try_get<CombatantComponent>(entity);
    if (cc && cc->dead) {
        set_out_error(out_error, "已阵亡，无法使用消耗品");
        return false;
    }

    if (def->heal_hp > 0.0f && cc != nullptr) {
        (void)apply_combat_damage(scene, entity, entity, def->heal_hp, def->id, false, true, combat_state, audio);
    }
    if (def->restore_resource > 0.0f && cc != nullptr) {
        cc->resource = std::min(cc->max_resource, cc->resource + def->restore_resource);
        push_rpg_floating_text(
            combat_state,
            world,
            entity,
            std::format("+{:.0f} 能量", def->restore_resource),
            {0.32f, 0.72f, 1.0f, 1.0f});
    }

    if (!def->consume_anim_clip.empty()) {
        if (auto* anim = world.try_get<AnimatorComponent>(entity); anim && anim->asset) {
            if (const auto clip_idx = find_clip_index(*anim->asset, def->consume_anim_clip)) {
                (void)anim->ensure_layer("UpperBody", BoneMaskPreset::UpperBody);
                (void)anim->play_layer_clip("UpperBody", *clip_idx, 1.0f, 0.12f, false, true);
            }
        }
    }

    // 消耗数量并启动冷却（注意 apply_combat_damage 可能已引发组件表变更，重新获取指针）
    if (auto* live_inv = world.try_get<InventoryComponent>(entity)) {
        live_inv->ensure_slots();
        if (bag_slot < live_inv->slots.size() && !live_inv->slots[bag_slot].empty()) {
            --live_inv->slots[bag_slot].count;
            if (live_inv->slots[bag_slot].count == 0u) {
                live_inv->slots[bag_slot].item_id.clear();
            }
        }
        live_inv->consumable_cooldown_remaining = std::max(0.0f, def->consume_cooldown_sec);
    }
    return true;
}

i32 add_experience(
    ecs::World& world,
    ecs::Entity entity,
    u32 amount,
    const ItemDatabase& db,
    CombatSystemState* combat_state) {
    if (amount == 0u || !entity.is_valid() || !world.alive(entity)) return 0;
    auto* inv = world.try_get<InventoryComponent>(entity);
    if (!inv) return 0;

    const i32 old_level = inv->level;
    inv->xp += amount;
    inv->xp_to_next_level = compute_xp_for_next_level(inv->level);

    i32 levels_gained = 0;
    while (inv->xp >= inv->xp_to_next_level) {
        inv->xp -= inv->xp_to_next_level;
        ++inv->level;
        ++inv->skill_points;
        ++levels_gained;
        inv->xp_to_next_level = compute_xp_for_next_level(inv->level);
    }

    if (levels_gained > 0) {
        recalculate_rpg_stats(world, entity, db);
        if (auto* cc = world.try_get<CombatantComponent>(entity)) {
            cc->hp = cc->max_hp;
            cc->resource = cc->max_resource;
            cc->poise = cc->max_poise;
        }
        push_rpg_floating_text(combat_state, world, entity, "LEVEL UP!", {1.0f, 0.86f, 0.20f, 1.0f});
        world.events().publish(RpgLevelUpEvent{
            .entity = entity,
            .old_level = old_level,
            .new_level = inv->level,
            .skill_points_gained = static_cast<u32>(levels_gained),
        });
    }
    return levels_gained;
}

bool upgrade_skill_rank(
    ecs::World& world,
    ecs::Entity entity,
    std::string_view skill_id,
    std::string* out_error) {
    if (!entity.is_valid() || !world.alive(entity)) {
        set_out_error(out_error, "无效实体");
        return false;
    }
    auto* inv = world.try_get<InventoryComponent>(entity);
    auto* cc = world.try_get<CombatantComponent>(entity);
    if (!inv || !cc) {
        set_out_error(out_error, "缺少 InventoryComponent 或 CombatantComponent");
        return false;
    }
    if (inv->skill_points == 0u) {
        set_out_error(out_error, "技能点不足");
        return false;
    }

    SkillDefinition* found = nullptr;
    for (auto& sk : cc->skills) {
        if (sk.id == skill_id) {
            found = &sk;
            break;
        }
    }
    if (!found) {
        set_out_error(out_error, "未找到指定技能");
        return false;
    }

    const u32 cur_rank = inv->skill_rank(skill_id);
    if (cur_rank >= 5u) {
        set_out_error(out_error, "该技能已达最高 5 阶");
        return false;
    }

    --inv->skill_points;
    inv->skill_ranks[std::string{skill_id}] = cur_rank + 1u;
    found->damage_or_heal *= 1.18f;
    found->cooldown_sec = std::max(0.5f, found->cooldown_sec * 0.94f);
    return true;
}

RpgLootAwardedEvent grant_loot_from_defeated_enemy(
    ecs::World& world,
    ecs::Entity killer,
    ecs::Entity victim,
    const ItemDatabase& db,
    u32& rng_state,
    CombatSystemState* combat_state) {
    RpgLootAwardedEvent ev{.killer = killer, .victim = victim};
    if (!killer.is_valid() || !world.alive(killer) || !victim.is_valid() || !world.alive(victim)) {
        return ev;
    }
    auto* inv = world.try_get<InventoryComponent>(killer);
    auto* loot = world.try_get<LootTableComponent>(victim);
    if (!inv || !loot || loot->granted_for_current_death) {
        return ev;
    }

    loot->granted_for_current_death = true;
    ev.xp_gained = loot->xp_reward;
    ev.gold_gained = next_rng_range(rng_state, loot->gold_min, loot->gold_max);
    inv->gold += ev.gold_gained;

    for (const auto& entry : loot->entries) {
        if (entry.item_id.empty() || entry.drop_chance <= 0.0f) continue;
        if (next_rng_f32(rng_state) <= std::clamp(entry.drop_chance, 0.0f, 1.0f)) {
            const u32 cnt = next_rng_range(rng_state, std::max(1u, entry.min_count), std::max(1u, entry.max_count));
            const u32 added = inventory_add_item(*inv, db, entry.item_id, cnt);
            if (added > 0u) {
                ev.items.push_back(ItemStack{.item_id = entry.item_id, .count = added});
            }
        }
    }

    if (ev.gold_gained > 0u) {
        push_rpg_floating_text(
            combat_state,
            world,
            killer,
            std::format("+{}G +{}XP", ev.gold_gained, ev.xp_gained),
            {1.0f, 0.88f, 0.36f, 1.0f});
    }

    if (ev.xp_gained > 0u) {
        (void)add_experience(world, killer, ev.xp_gained, db, combat_state);
    }

    world.events().publish(ev);
    return ev;
}

void step_rpg_system(
    Scene& scene,
    const ItemDatabase& db,
    f32 dt,
    u32& rng_state,
    CombatSystemState* combat_state) {
    auto& world = scene.world();
    if (dt > 0.0f) {
        world.view<InventoryComponent>().each([dt](InventoryComponent& inv) {
            if (inv.consumable_cooldown_remaining > 0.0f) {
                inv.consumable_cooldown_remaining = std::max(0.0f, inv.consumable_cooldown_remaining - dt);
            }
        });
    }

    struct PendingLoot {
        ecs::Entity killer{};
        ecs::Entity victim{};
    };
    std::vector<PendingLoot> pending;
    world.view<CombatantComponent, LootTableComponent>().each(
        [&](ecs::Entity e, const CombatantComponent& cc, LootTableComponent& loot) {
            if (!cc.dead) {
                loot.granted_for_current_death = false;
                return;
            }
            if (!loot.granted_for_current_death && cc.last_attacker.is_valid() && world.alive(cc.last_attacker) &&
                world.has<InventoryComponent>(cc.last_attacker)) {
                pending.push_back(PendingLoot{.killer = cc.last_attacker, .victim = e});
            }
        });

    for (const auto& p : pending) {
        (void)grant_loot_from_defeated_enemy(world, p.killer, p.victim, db, rng_state, combat_state);
    }
}

} // namespace vx::engine
