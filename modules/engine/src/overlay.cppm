// ============================================================================
// 模块分区：vx.engine:overlay（内置 8x8 位图字体与实时调试覆盖层）
// 功能：纯 C++23 内嵌 160x60 防渗色 ASCII 8x8 位图字体图集，直接复用 Renderer2D
//       绘制实时性能 HUD（FPS、帧耗时折线图、RenderStats、Profiler 热点、物理/音频
//       统计）与 vx.reflect 实体属性检查器面板，零外部字体/UI 依赖与零新增着色器。
// 核心接口：
//   make_builtin_font_atlas()
//   OverlayConfig, OverlayStats
//   DebugOverlay（set_config/record_frame_time_ms/draw_panel/draw_text/draw_bar/draw_sparkline/render/reset）
// 依赖：vx.core, vx.math, vx.ecs, :assets, :loaders, :renderer2d, :renderer, :inspector, :scene
// 用法：
//   import vx.engine;
//   vx::engine::DebugOverlay overlay;
//   overlay.set_config({.show_perf_hud = true, .show_inspector_hud = true});
//   overlay.record_frame_time_ms(16.6f);
//   auto st = overlay.render(r2d, assets, {1280, 720}, stats, timer, profiler, scene, e, 3, 1);
// ============================================================================
export module vx.engine:overlay;

import std;
import vx.core;
import vx.math;
import vx.ecs;
import :assets;
import :loaders;
import :scene;
import :renderer2d;
import :renderer;

export namespace vx::engine {

// 生成内嵌 160x60 RGBA8 ASCII 8x8 位图字体图集（16 列 x 6 行，每格 10x10 含 1px 透明防渗色边距）
ImageData make_builtin_font_atlas();

// 调试覆盖层开关与样式配置
struct OverlayConfig {
    bool show_perf_hud{false};
    bool show_inspector_hud{false};
    f32 text_scale{2.0f};
    u32 max_profiler_rows{6};
};

// 单帧调试覆盖层统计快照
struct OverlayStats {
    u32 panel_count{0};
    u32 text_chars{0};
    u32 bar_count{0};
    f32 avg_frame_ms{0.0f};
    f32 max_frame_ms{0.0f};
};

// 轻量内置调试覆盖层（复用 Renderer2D 批渲染，无额外着色器）
class DebugOverlay : public NonMovable {
public:
    DebugOverlay() = default;

    void set_config(const OverlayConfig& cfg) noexcept { config_ = cfg; }
    OverlayConfig& config() noexcept { return config_; }
    const OverlayConfig& config() const noexcept { return config_; }

    // 记录一帧耗时（毫秒），维护最近 60 帧环形缓冲
    void record_frame_time_ms(f32 ms) noexcept;
    void reset() noexcept;

    // 底层图元绘制辅助接口
    void draw_panel(
        Renderer2D& r2d,
        AssetManager& assets,
        math::Vec2 pos,
        math::Vec2 size,
        std::string_view title,
        math::Color bg = {0.06f, 0.08f, 0.13f, 0.82f},
        math::Color border = {0.26f, 0.56f, 0.88f, 0.90f});

    void draw_text(
        Renderer2D& r2d,
        AssetManager& assets,
        math::Vec2 pos,
        std::string_view text,
        math::Color color = math::Color::white(),
        f32 scale = 2.0f,
        i32 layer = 1002);

    void draw_bar(
        Renderer2D& r2d,
        math::Vec2 pos,
        math::Vec2 size,
        f32 fraction,
        math::Color fill,
        math::Color bg = {0.14f, 0.16f, 0.22f, 0.90f},
        i32 layer = 1001);

    void draw_sparkline(
        Renderer2D& r2d,
        math::Vec2 pos,
        math::Vec2 size,
        std::span<const f32> values,
        f32 max_value,
        math::Color bar_color,
        math::Color bg = {0.10f, 0.12f, 0.18f, 0.90f},
        i32 layer = 1001);

    // 根据配置将性能 HUD 与反射检查器提交至 Renderer2D 并完成排序合批
    OverlayStats render(
        Renderer2D& r2d,
        AssetManager& assets,
        math::Vec2u viewport,
        const RenderStats& render_stats,
        const time::FrameTimer& timer,
        const time::Profiler& profiler,
        const Scene& scene,
        ecs::Entity selected_entity,
        usize physics_bodies,
        usize audio_voices);

private:
    static constexpr usize kHistoryCapacity = 60;
    static constexpr std::string_view kFontTextureName = "__vx_builtin_font_8x8";

    TextureAssetHandle ensure_font_texture(AssetManager& assets);

    OverlayConfig config_{};
    std::array<f32, kHistoryCapacity> frame_history_ms_{};
    usize history_write_{0};
    usize history_count_{0};
    OverlayStats last_stats_{};
};

} // namespace vx::engine
