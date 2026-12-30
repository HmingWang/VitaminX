// ============================================================================
// 模块分区：vx.engine:combat（魔兽世界风格目标锁定、技能释放、战斗与 AI 敌怪闭环）
// 功能：提供完整的 ARPG/MMO 战斗核心子系统：阵营与敌对判定、Tab 智能切换/射线拾取
//       目标锁定、GCD 与独立技能冷却、瞬发/读条施法与移动打断、近战扇形/AOE/治疗/
//       追踪弹道投射物、护甲减伤与暴击、仇恨拉取、巡逻/警戒/追击/攻击/脱战回巢/
//       死亡复活 AI 敌怪闭环、命中粒子与临时 VFX 生命周期回收、飘字伤害队列及镜头震动。
// 核心接口：
//   CombatFaction, is_hostile(), SkillType, SkillDefinition
//   make_default_wow_skills(), make_default_enemy_skills()
//   CombatantComponent, CombatProjectileComponent, CombatVfxLifetimeComponent
//   EnemyAiState, CombatEnemyAiComponent, CombatDamageEvent, FloatingCombatText
//   CombatSystemState
//   resolve_combat_target(), cycle_combat_target(), pick_combat_target_by_ray(), clear_combat_target()
//   apply_combat_damage(), try_cast_skill(), step_combat_system()
//   draw_combat_debug_gizmos()
// 依赖：vx.core, vx.math, vx.ecs, vx.audio, vx.ai, vx.ui, :components, :animation,
//       :character, :particles, :scene, :debug_draw
// 用法：
//   import vx.engine;
//   vx::engine::CombatSystemState combat_state;
//   vx::engine::cycle_combat_target(scene.world(), player_e);
//   vx::engine::try_cast_skill(scene, player_e, 0, &combat_state, &audio);
//   vx::engine::step_combat_system(scene, combat_state, dt, &audio);
// ============================================================================
export module vx.engine:combat;

import std;
import vx.core;
import vx.math;
import vx.ecs;
import vx.audio;
import vx.ai;
import :components;
import :animation;
import :character;
import :particles;
import :scene;
import :debug_draw;

export namespace vx::engine {

// 战斗阵营
enum class CombatFaction : u8 {
    Neutral = 0,
    Player = 1,
    Enemy = 2,
    Friendly = 3,
};

// 判断两个阵营之间是否敌对
constexpr bool is_hostile(CombatFaction a, CombatFaction b) noexcept {
    if (a == CombatFaction::Neutral || b == CombatFaction::Neutral) {
        return false;
    }
    const bool a_good = (a == CombatFaction::Player || a == CombatFaction::Friendly);
    const bool b_good = (b == CombatFaction::Player || b == CombatFaction::Friendly);
    return a_good != b_good;
}

// 技能类型
enum class SkillType : u8 {
    MeleeArc = 0,
    Projectile = 1,
    SelfHeal = 2,
    AreaBlast = 3,
};

// 单个技能定义与冷却运行态
struct SkillDefinition {
    std::string id{};
    std::string display_name{};
    std::string hotkey_label{};
    SkillType type{SkillType::MeleeArc};
    f32 damage_or_heal{20.0f};
    f32 resource_cost{15.0f};
    f32 cooldown_sec{2.5f};
    f32 cooldown_remaining{0.0f};
    f32 cast_time_sec{0.0f}; // 0 表示瞬发
    f32 range{3.2f};
    f32 radius{0.0f};        // 扇形或 AOE 范围半径
    f32 arc_deg{120.0f};     // 近战扇形角度
    f32 projectile_speed{18.0f};
    bool triggers_gcd{true};
    bool requires_target{true};
    bool requires_facing{true};
    math::Color vfx_color{1.0f, 0.55f, 0.18f, 1.0f};
};

// 构造魔兽世界风格主角默认 4 技能（英勇打击、火球术、旋风斩、圣光闪现）
std::vector<SkillDefinition> make_default_wow_skills();

// 构造敌对怪物默认近战技能表
std::vector<SkillDefinition> make_default_enemy_skills();

// 战斗单位组件（挂载于玩家与所有可战斗/可选中目标实体）
struct CombatantComponent {
    CombatFaction faction{CombatFaction::Neutral};
    i32 level{1};
    f32 hp{100.0f};
    f32 max_hp{100.0f};
    f32 resource{100.0f};
    f32 max_resource{100.0f};
    f32 resource_regen{14.0f};
    f32 armor{20.0f};
    f32 crit_chance{0.20f};
    f32 crit_multiplier{1.75f};
    f32 gcd_duration{1.0f};
    f32 gcd_remaining{0.0f};
    f32 nameplate_height{2.15f};

    // 目标锁定
    ecs::Entity target_entity{ecs::Entity::invalid()};
    std::string target_name{};

    // 技能与施法状态
    std::vector<SkillDefinition> skills{};
    bool is_casting{false};
    usize casting_skill_index{0};
    f32 cast_elapsed{0.0f};
    f32 cast_duration{0.0f};
    ecs::Entity cast_target_entity{ecs::Entity::invalid()};

    // 战斗状态与复活
    bool in_combat{false};
    f32 out_of_combat_timer{0.0f};
    bool dead{false};
    f32 death_timer{0.0f};
    bool allow_respawn{false};
    f32 respawn_delay_sec{6.0f};
    bool has_spawn_pos{false};
    math::Vec3 spawn_position{math::Vec3::zero()};

    // UI 提示消息与统计
    std::string last_status_message{};
    f32 status_message_timer{0.0f};
    u32 kills{0};
    f32 total_damage_dealt{0.0f};

    f32 hp_ratio() const noexcept {
        return max_hp > 1e-4f ? std::clamp(hp / max_hp, 0.0f, 1.0f) : 0.0f;
    }

    f32 resource_ratio() const noexcept {
        return max_resource > 1e-4f ? std::clamp(resource / max_resource, 0.0f, 1.0f) : 0.0f;
    }

    f32 cast_progress() const noexcept {
        return (is_casting && cast_duration > 1e-4f) ? std::clamp(cast_elapsed / cast_duration, 0.0f, 1.0f) : 0.0f;
    }
};

// 远程技能弹道投射物组件
struct CombatProjectileComponent {
    ecs::Entity owner{ecs::Entity::invalid()};
    ecs::Entity target{ecs::Entity::invalid()};
    CombatFaction faction{CombatFaction::Player};
    std::string skill_id{};
    f32 raw_damage{30.0f};
    f32 crit_chance{0.20f};
    f32 crit_multiplier{1.75f};
    f32 speed{18.0f};
    f32 hit_radius{0.65f};
    f32 life_remaining{3.5f};
    bool homing{true};
    math::Vec3 direction{math::Vec3::forward()};
    math::Color color{1.0f, 0.48f, 0.14f, 1.0f};
};

// 临时命中/治疗特效自动销毁组件
struct CombatVfxLifetimeComponent {
    f32 remaining_sec{0.8f};
};

// 敌怪 AI 状态机状态
enum class EnemyAiState : u8 {
    Patrol = 0,
    Alert = 1,
    Chase = 2,
    Attack = 3,
    ReturnHome = 4,
    Dead = 5,
};

// 敌对怪物 AI 闭环组件
struct CombatEnemyAiComponent {
    bool enabled{true};
    EnemyAiState state{EnemyAiState::Patrol};
    f32 aggro_radius{9.0f};
    f32 leash_radius{18.0f};
    f32 attack_range{2.4f};
    f32 patrol_speed{2.1f};
    f32 chase_speed{4.6f};
    f32 attack_interval{1.8f};
    f32 attack_cooldown{0.0f};
    f32 alert_timer{0.0f};
    bool has_home{false};
    math::Vec3 home_position{math::Vec3::zero()};
    std::vector<math::Vec3> patrol_points{};
    usize current_patrol_index{0};
    ecs::Entity threat_target{ecs::Entity::invalid()};
};

// 战斗伤害/治疗事件（通过 scene.world().events() 派发）
struct CombatDamageEvent {
    ecs::Entity attacker{ecs::Entity::invalid()};
    ecs::Entity target{ecs::Entity::invalid()};
    std::string skill_id{};
    f32 raw_amount{0.0f};
    f32 final_amount{0.0f};
    bool is_crit{false};
    bool is_heal{false};
    bool killed{false};
    math::Vec3 hit_position{math::Vec3::zero()};
};

// 世界空间上浮战斗飘字条目
struct FloatingCombatText {
    math::Vec3 world_pos{math::Vec3::zero()};
    std::string text{};
    math::Color color{math::Color::white()};
    f32 elapsed{0.0f};
    f32 lifetime{1.2f};
    f32 rise_speed{1.35f};
    bool is_crit{false};
    bool is_heal{false};
};

// 战斗子系统运行时全局状态（托管飘字队列、镜头微震与统计）
struct CombatSystemState {
    std::vector<FloatingCombatText> floating_texts{};
    f32 camera_shake_trauma{0.0f};
    f32 camera_shake_timer{0.0f};
    u64 total_hits{0};
    u64 total_kills{0};
    math::Rng rng{0xC0BA72026ull};

    void clear() noexcept {
        floating_texts.clear();
        camera_shake_trauma = 0.0f;
        camera_shake_timer = 0.0f;
        total_hits = 0;
        total_kills = 0;
    }
};

// 解析并校验锁定目标实体是否存活有效
ecs::Entity resolve_combat_target(ecs::World& world, CombatantComponent& actor) noexcept;

// Tab 智能切换最近/下一个敌对存活目标（优先面向前方）
ecs::Entity cycle_combat_target(
    ecs::World& world,
    ecs::Entity actor,
    f32 max_range = 28.0f) noexcept;

// 左键射线拾取并锁定战斗目标
ecs::Entity pick_combat_target_by_ray(
    const Scene& scene,
    ecs::Entity actor,
    const math::Ray& ray,
    f32 max_range = 40.0f);

// 清除指定实体的锁定目标
void clear_combat_target(ecs::World& world, ecs::Entity actor) noexcept;

// 结算一次战斗伤害或治疗（含护甲减伤、暴击、仇恨拉取、动画/飘字/粒子与事件派发）
f32 apply_combat_damage(
    Scene& scene,
    ecs::Entity attacker,
    ecs::Entity target,
    f32 raw_damage,
    std::string_view skill_id,
    bool is_crit,
    bool is_heal,
    CombatSystemState* state = nullptr,
    audio::AudioEngine* audio = nullptr);

// 尝试释放指定槽位技能（支持瞬发与读条施法、射程/朝向/GCD/冷却/资源校验）
bool try_cast_skill(
    Scene& scene,
    ecs::Entity actor,
    usize skill_index,
    CombatSystemState* state = nullptr,
    audio::AudioEngine* audio = nullptr);

// 推进战斗系统（冷却、自动回复、读条/打断、投射物飞行命中、AI 敌怪闭环、VFX 销毁与飘字）
void step_combat_system(
    Scene& scene,
    CombatSystemState& state,
    f32 dt,
    audio::AudioEngine* audio = nullptr);

// 在当前锁定目标脚下绘制红/金双环选中光圈与朝向指示
void draw_combat_debug_gizmos(
    DebugDraw& dbg,
    const ecs::World& world,
    ecs::Entity player_entity);

} // namespace vx::engine
