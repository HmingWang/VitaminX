// ============================================================================
// 模块分区：vx.engine:game_hud（魔兽世界风格游戏内运行时 HUD）
// 功能：通过 vx.ui 的透明无输入叠加层矢量 API 绘制完整的 WoW 风格战斗 HUD：
//       左上角主角头像/血条/能量条框、右侧目标血条/距离/阵营框、底部居中 1–4
//       技能栏（含冷却遮罩与 GCD 提示）、施法读条、3D 投影头顶姓名板/血条、
//       上浮飘字伤害（含暴击金字与治疗绿字）及状态消息横幅。
// 核心接口：
//   GameHudConfig, GameHudStats
//   compute_primary_camera_view_proj(scene, aspect)
//   project_world_to_screen(world_pos, view_proj, vp_origin, vp_size, out_visible)
//   render_wow_combat_hud(ui, scene, player_entity, combat_state, vp_origin, vp_size, cfg)
// 依赖：vx.core, vx.math, vx.ecs, vx.ui, :components, :combat, :scene
// 用法：
//   import vx.engine;
//   auto stats = vx::engine::render_wow_combat_hud(ui, scene, hero_e, combat_state, {0, 0}, {1280, 720});
// ============================================================================
export module vx.engine:game_hud;

import std;
import vx.core;
import vx.math;
import vx.ecs;
import vx.ui;
import :components;
import :character;
import :combat;
import :scene;

export namespace vx::engine {

// 无缝大世界 HUD 轻量状态快照
struct SeamlessWorldHudInfo {
    bool enabled{false};
    std::string_view zone_name{};
    std::string_view banner_zone_name{};
    f32 banner_alpha{0.0f};
    MovementMode movement_mode{MovementMode::Ground};
    bool head_underwater{false};
    f32 breath_ratio{1.0f};
    math::Vec3 player_pos{math::Vec3::zero()};
    u32 loaded_tiles{0};
    u32 pending_tiles{0};
    math::Color screen_tint{0.0f, 0.0f, 0.0f, 0.0f};
};

// 游戏内运行时 HUD 元素开关配置
struct GameHudConfig {
    bool show_player_frame{true};
    bool show_target_frame{true};
    bool show_action_bar{true};
    bool show_cast_bar{true};
    bool show_nameplates{true};
    bool show_floating_text{true};
    bool show_status_banner{true};
    bool in_viewport{false};
    i32 selected_widget{-1};
};

// 单帧 HUD 绘制统计快照
struct GameHudStats {
    u32 nameplates_drawn{0};
    u32 floating_texts_drawn{0};
    u32 skill_slots_drawn{0};
    i32 hovered_widget{-1};
    i32 hovered_slot{-1};
    i32 clicked_slot{-1};
    f32 bar_width{};
    bool target_frame_shown{false};
    bool cast_bar_shown{false};
};

// 计算场景主相机的标准未翻转 Y 观察投影矩阵（projection_matrix(aspect, false) * view_matrix）
std::optional<math::Mat4> compute_primary_camera_view_proj(const Scene& scene, f32 aspect) noexcept;

// 将世界坐标投影至屏幕坐标（约定传入未翻转 Vulkan Y 轴的 view_proj；NDC +Y 向上）
math::Vec2 project_world_to_screen(
    const math::Vec3& world_pos,
    const math::Mat4& view_proj,
    math::Vec2 vp_origin,
    math::Vec2 vp_size,
    bool& out_visible) noexcept;

// 渲染完整的魔兽世界风格战斗 HUD（支持可选无缝大世界区域横幅、移动形态与氧气条）
GameHudStats render_wow_combat_hud(
    ui::UiContext& ui,
    const Scene& scene,
    ecs::Entity player_entity,
    const CombatSystemState& combat_state,
    math::Vec2 vp_origin,
    math::Vec2 vp_size,
    const GameHudConfig& cfg = {},
    const SeamlessWorldHudInfo* world_hud = nullptr);

} // namespace vx::engine
