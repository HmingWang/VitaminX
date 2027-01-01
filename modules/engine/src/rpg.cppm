// ============================================================================
// 模块分区：vx.engine:rpg（RPG 装备、背包、技能成长与战利品系统）
// 功能：提供完整 RPG 数值与道具闭环：道具稀有度/类型/装备槽定义、ItemDatabase、
//       可堆叠背包 InventoryComponent（新增/移除/换格）、穿脱装备与裸属性基准重算、
//       消耗品回血/回能/冷却与上半身动画层联动、经验升级曲线与技能升阶、战利品掉落表
//       LootTableComponent 及自动结算系统 step_rpg_system。
// 核心接口：
//   ItemRarity, ItemType, EquipmentSlot, kEquipmentSlotCount
//   item_rarity_name(), item_rarity_color(), equipment_slot_index(), equipment_slot_name()
//   RpgStatModifiers, ItemDefinition, ItemStack, ItemDatabase, make_default_rpg_item_database()
//   LootDropEntry, LootTableComponent, InventoryComponent
//   RpgLevelUpEvent, RpgLootAwardedEvent
//   compute_xp_for_next_level(), compute_total_rpg_modifiers(), recalculate_rpg_stats()
//   inventory_add_item(), inventory_remove_item(), inventory_swap_slots()
//   equip_item_from_slot(), unequip_item(), use_consumable_from_slot()
//   add_experience(), upgrade_skill_rank(), grant_loot_from_defeated_enemy(), step_rpg_system()
// 依赖：vx.core, vx.math, vx.ecs, vx.audio, :components, :animation, :character, :combat, :scene
// 用法：
//   import vx.engine;
//   auto db = vx::engine::make_default_rpg_item_database();
//   auto& inv = scene.world().emplace<vx::engine::InventoryComponent>(hero);
//   vx::engine::inventory_add_item(inv, db, "iron_blade", 1);
//   vx::engine::equip_item_from_slot(scene.world(), hero, 0, db);
//   vx::engine::step_rpg_system(scene, db, dt, rng_state, &combat_state);
// ============================================================================
export module vx.engine:rpg;

import std;
import vx.core;
import vx.math;
import vx.ecs;
import vx.audio;
import :components;
import :animation;
import :character;
import :combat;
import :scene;

export namespace vx::engine {

// 道具稀有度
enum class ItemRarity : u8 {
    Common = 0,
    Uncommon = 1,
    Rare = 2,
    Epic = 3,
    Legendary = 4,
};

std::string_view item_rarity_name(ItemRarity rarity) noexcept;
math::Color item_rarity_color(ItemRarity rarity) noexcept;

// 道具类型
enum class ItemType : u8 {
    Weapon = 0,
    Armor = 1,
    Accessory = 2,
    Consumable = 3,
    Material = 4,
};

// 装备槽位
enum class EquipmentSlot : u8 {
    None = 0,
    MainHand = 1,
    OffHand = 2,
    Head = 3,
    Chest = 4,
    Legs = 5,
    Boots = 6,
    Accessory = 7,
};

inline constexpr usize kEquipmentSlotCount = 7u;

constexpr std::optional<usize> equipment_slot_index(EquipmentSlot slot) noexcept {
    if (slot == EquipmentSlot::None) return std::nullopt;
    const auto idx = static_cast<usize>(slot) - 1u;
    if (idx >= kEquipmentSlotCount) return std::nullopt;
    return idx;
}

std::string_view equipment_slot_name(EquipmentSlot slot) noexcept;

// 装备与成长属性修正
struct RpgStatModifiers {
    f32 max_hp{0.0f};
    f32 max_resource{0.0f};
    f32 attack_power{0.0f};
    f32 armor{0.0f};
    f32 crit_chance{0.0f};
    f32 move_speed{0.0f};
    f32 poise{0.0f};

    void accumulate(const RpgStatModifiers& other) noexcept {
        max_hp += other.max_hp;
        max_resource += other.max_resource;
        attack_power += other.attack_power;
        armor += other.armor;
        crit_chance += other.crit_chance;
        move_speed += other.move_speed;
        poise += other.poise;
    }
};

// 道具静态定义
struct ItemDefinition {
    std::string id{};
    std::string display_name{};
    std::string description{};
    ItemType type{ItemType::Material};
    ItemRarity rarity{ItemRarity::Common};
    EquipmentSlot slot{EquipmentSlot::None};
    u32 max_stack{20};
    u32 sell_price{10};
    i32 required_level{1};
    RpgStatModifiers stats{};
    f32 heal_hp{0.0f};
    f32 restore_resource{0.0f};
    f32 consume_cooldown_sec{3.0f};
    std::string consume_anim_clip{};
    std::string attach_bone{};
    std::string mesh_asset{};
};

// 背包堆叠格
struct ItemStack {
    std::string item_id{};
    u32 count{0};

    bool empty() const noexcept { return item_id.empty() || count == 0u; }
};

// 道具定义数据库
class ItemDatabase {
public:
    void register_item(ItemDefinition def);
    const ItemDefinition* find(std::string_view id) const noexcept;
    const std::unordered_map<std::string, ItemDefinition>& all() const noexcept { return items_; }

private:
    std::unordered_map<std::string, ItemDefinition> items_{};
};

// 创建内置默认 RPG 道具数据库（武器/护甲/饰品/药水/材料共 10 种）
ItemDatabase make_default_rpg_item_database();

// 战利品掉落条目
struct LootDropEntry {
    std::string item_id{};
    f32 drop_chance{1.0f};
    u32 min_count{1};
    u32 max_count{1};
};

// 战利品掉落表组件（挂载在敌人实体上）
struct LootTableComponent {
    u32 xp_reward{50};
    u32 gold_min{8};
    u32 gold_max{20};
    std::vector<LootDropEntry> entries{};
    bool granted_for_current_death{false};
};

// 背包、装备栏与角色成长组件
struct InventoryComponent {
    u32 capacity{24};
    std::vector<ItemStack> slots{};
    u32 gold{100};
    std::array<std::string, kEquipmentSlotCount> equipped{};

    i32 level{1};
    u32 xp{0};
    u32 xp_to_next_level{100};
    u32 skill_points{1};
    std::unordered_map<std::string, u32> skill_ranks{};
    f32 consumable_cooldown_remaining{0.0f};

    // 裸属性基准快照，避免反复穿脱装备产生浮点漂移
    bool base_stats_captured{false};
    f32 base_max_hp{100.0f};
    f32 base_max_resource{100.0f};
    f32 base_armor{20.0f};
    f32 base_crit_chance{0.20f};
    f32 base_poise{100.0f};
    f32 base_run_speed{6.0f};
    f32 base_walk_speed{2.6f};
    f32 base_sprint_speed{8.4f};

    // 汇总计算结果缓存
    RpgStatModifiers computed_bonus{};
    f32 attack_power{0.0f};

    // 每级成长数值
    f32 hp_per_level{20.0f};
    f32 resource_per_level{10.0f};
    f32 armor_per_level{3.0f};
    f32 attack_power_per_level{4.0f};

    void ensure_slots();
    const std::string& equipped_item(EquipmentSlot slot) const noexcept;
    u32 count_item(std::string_view item_id) const noexcept;
    u32 skill_rank(std::string_view skill_id) const noexcept;
};

// 角色升级事件
struct RpgLevelUpEvent {
    ecs::Entity entity{};
    i32 old_level{1};
    i32 new_level{1};
    u32 skill_points_gained{0};
};

// 击败敌人发放战利品事件
struct RpgLootAwardedEvent {
    ecs::Entity killer{};
    ecs::Entity victim{};
    u32 xp_gained{0};
    u32 gold_gained{0};
    std::vector<ItemStack> items{};
};

// 计算升至下一级所需经验
u32 compute_xp_for_next_level(i32 level) noexcept;

// 计算当前等级成长与所有已穿戴装备的总属性修正
RpgStatModifiers compute_total_rpg_modifiers(const InventoryComponent& inv, const ItemDatabase& db);

// 根据裸属性基准、等级与装备重新计算并写回 CombatantComponent 与 CharacterControllerComponent
void recalculate_rpg_stats(ecs::World& world, ecs::Entity entity, const ItemDatabase& db);

// 向背包添加道具（自动堆叠合并），返回实际成功放入的数量
u32 inventory_add_item(InventoryComponent& inv, const ItemDatabase& db, std::string_view item_id, u32 count);

// 从背包移除指定数量道具，返回实际移除的数量
u32 inventory_remove_item(InventoryComponent& inv, std::string_view item_id, u32 count);

// 交换背包两个格子的物品
bool inventory_swap_slots(InventoryComponent& inv, usize slot_a, usize slot_b);

// 从指定背包格穿戴装备，自动替换旧装备并重算属性
bool equip_item_from_slot(
    ecs::World& world,
    ecs::Entity entity,
    usize bag_slot,
    const ItemDatabase& db,
    std::string* out_error = nullptr);

// 卸下指定槽位的装备放回背包空槽并重算属性
bool unequip_item(
    ecs::World& world,
    ecs::Entity entity,
    EquipmentSlot slot,
    const ItemDatabase& db,
    std::string* out_error = nullptr);

// 使用指定背包格的消耗品（回血/回能/冷却/可选上半身动画层播放）
bool use_consumable_from_slot(
    Scene& scene,
    ecs::Entity entity,
    usize bag_slot,
    const ItemDatabase& db,
    CombatSystemState* combat_state = nullptr,
    audio::AudioEngine* audio = nullptr,
    std::string* out_error = nullptr);

// 增加经验值并自动处理连续升级，返回提升的级数
i32 add_experience(
    ecs::World& world,
    ecs::Entity entity,
    u32 amount,
    const ItemDatabase& db,
    CombatSystemState* combat_state = nullptr);

// 消耗 1 点技能点升级指定技能阶位（提升伤害/治疗并缩短冷却，最高 5 阶）
bool upgrade_skill_rank(
    ecs::World& world,
    ecs::Entity entity,
    std::string_view skill_id,
    std::string* out_error = nullptr);

// 从被击败的敌人处结算经验、金币与掉落物品
RpgLootAwardedEvent grant_loot_from_defeated_enemy(
    ecs::World& world,
    ecs::Entity killer,
    ecs::Entity victim,
    const ItemDatabase& db,
    u32& rng_state,
    CombatSystemState* combat_state = nullptr);

// 推进 RPG 系统（消耗品冷却与死亡敌人战利品自动结算）
void step_rpg_system(
    Scene& scene,
    const ItemDatabase& db,
    f32 dt,
    u32& rng_state,
    CombatSystemState* combat_state = nullptr);

} // namespace vx::engine
