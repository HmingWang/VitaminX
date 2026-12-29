// ============================================================================
// 模块分区：vx.ui:context（即时模式交互式 UI 控件与绘制列表）
// 功能：实现跨平台 GPU 无关的即时模式（Immediate Mode）UI 上下文，内置可拖拽/
//       折叠窗口、行列布局、标签、按钮、复选框、浮点/整数滑块、进度条、可选项
//       与支持 UTF-8 中英文输入的文本框，输出统一 UiQuad 绘制列表并准确汇报
//       wants_capture_mouse / wants_capture_keyboard 捕获状态。
// 核心接口：
//   UiQuad, UiTheme, UiFrameStats
//   UiContext（begin_frame/end_frame/draw_list/font/theme/stats）
//   控件：begin_window/end_window, begin_row/end_row, separator, spacing
//         label, button, checkbox, slider_float, slider_int, progress_bar, selectable, text_input
// 依赖：vx.core, vx.text, vx.math, vx.platform, :font, :layout
// 用法：
//   import vx.ui;
//   vx::ui::UiContext ui;
//   ui.font().load_system_default(18.0f);
//   ui.begin_frame(input, {1280, 720}, 1.0f / 60.0f);
//   if (ui.begin_window("工具栏", {16, 16}, {320, 220})) {
//       if (ui.button("确定")) { /* 点击响应 */ }
//       ui.end_window();
//   }
//   ui.end_frame();
// ============================================================================
export module vx.ui:context;

import std;
import vx.core;
import vx.math;
import vx.platform;
import :font;
import :layout;

export namespace vx::ui {

// GPU 无关的 UI 四边形图元（is_text 为 true 时采样字体图集，否则使用纯色/白纹理）
struct UiQuad {
    Rect rect{};
    math::Vec2 uv_min{0.0f, 0.0f};
    math::Vec2 uv_max{1.0f, 1.0f};
    math::Color color{math::Color::white()};
    bool is_text{false};
    i32 layer{0};
};

// 深色板岩现代 UI 配色与尺寸主题
struct UiTheme {
    f32 font_size{18.0f};
    f32 padding{10.0f};
    f32 item_spacing{6.0f};
    f32 title_bar_height{30.0f};
    f32 widget_height{26.0f};

    math::Color window_bg{0.08f, 0.10f, 0.14f, 0.88f};
    math::Color window_border{0.24f, 0.34f, 0.48f, 0.92f};
    math::Color title_bar{0.12f, 0.20f, 0.31f, 0.96f};
    math::Color text{0.92f, 0.95f, 0.99f, 1.0f};
    math::Color text_muted{0.64f, 0.72f, 0.82f, 1.0f};

    math::Color frame_bg{0.14f, 0.18f, 0.24f, 0.96f};
    math::Color frame_hover{0.20f, 0.27f, 0.37f, 0.98f};
    math::Color frame_active{0.18f, 0.46f, 0.72f, 1.0f};
    math::Color accent{0.28f, 0.68f, 0.98f, 1.0f};
    math::Color separator{0.26f, 0.32f, 0.42f, 0.75f};
};

// 单帧 UI 统计快照
struct UiFrameStats {
    u32 window_count{0};
    u32 widget_count{0};
    u32 quad_count{0};
    u32 text_glyphs{0};
    bool wants_mouse{false};
    bool wants_keyboard{false};
};

// 即时模式跨平台 UI 上下文
class UiContext : public NonMovable {
public:
    UiContext() = default;

    FontAtlas& font() noexcept { return font_; }
    const FontAtlas& font() const noexcept { return font_; }
    UiTheme& theme() noexcept { return theme_; }
    const UiTheme& theme() const noexcept { return theme_; }

    void begin_frame(
        const platform::InputState& input,
        math::Vec2 viewport_size,
        f32 dt_sec);
    void end_frame();

    std::span<const UiQuad> draw_list() const noexcept { return quads_; }
    const UiFrameStats& stats() const noexcept { return stats_; }
    bool wants_capture_mouse() const noexcept { return stats_.wants_mouse; }
    bool wants_capture_keyboard() const noexcept { return stats_.wants_keyboard; }

    // ID 作用域栈（用于列表中区分同名控件）
    void push_id(std::string_view id);
    void push_id(i32 id);
    void pop_id();

    // 窗口（支持标题栏拖拽与可选关闭按钮；返回 false 表示当前已折叠或关闭）
    bool begin_window(
        std::string_view title,
        math::Vec2 default_pos,
        math::Vec2 default_size,
        bool* open = nullptr);
    void end_window();

    // 行列排布与分隔
    void begin_row(f32 row_height = 0.0f, f32 spacing = -1.0f);
    void end_row();
    void separator();
    void spacing(f32 pixels = -1.0f);

    // 基础交互控件（均支持 "显示文字##隐藏ID" 语法）
    void label(std::string_view text, math::Color color = {0.0f, 0.0f, 0.0f, 0.0f});
    bool button(std::string_view text, math::Vec2 size = {0.0f, 0.0f});
    bool checkbox(std::string_view text, bool& value);
    bool slider_float(std::string_view text, f32& value, f32 min_val, f32 max_val, std::string_view fmt = "{:.2f}");
    bool slider_int(std::string_view text, i32& value, i32 min_val, i32 max_val);
    void progress_bar(f32 fraction, std::string_view overlay_text = {}, f32 height = 0.0f, math::Color fill = {0.0f, 0.0f, 0.0f, 0.0f});
    bool selectable(std::string_view text, bool selected, f32 width = 0.0f);
    bool text_input(std::string_view text, std::string& buffer, usize max_bytes = 128);

    // 直接在指定坐标绘制 UTF-8 文本
    void draw_text(math::Vec2 pos, std::string_view utf8, math::Color color, f32 pixel_size = 0.0f, i32 layer = 2);

private:
    struct WindowState {
        math::Vec2 pos{};
        math::Vec2 size{};
        bool initialized{false};
        bool collapsed{false};
    };

    struct ActiveWindow {
        u64 id{0};
        Rect rect{};
        Rect clip{};
        bool visible{true};
    };

    u64 make_id(std::string_view label_and_id) const noexcept;
    static std::string_view display_text(std::string_view label_and_id) noexcept;
    void emit_quad(const Rect& rect, math::Color color, i32 layer = 0);
    void emit_rect_outline(const Rect& rect, math::Color color, f32 thickness = 1.0f, i32 layer = 1);
    void emit_text_clipped(const Rect& box, std::string_view utf8, math::Color color, bool center_x, bool center_y, i32 layer = 2);
    Rect allocate_widget(f32 width, f32 height);
    bool is_hovered(const Rect& rect) const noexcept;
    i32 base_layer() const noexcept;

    FontAtlas font_{};
    UiTheme theme_{};
    LayoutCursor layout_{};

    std::vector<UiQuad> quads_{};
    std::vector<u64> id_stack_{};
    std::unordered_map<u64, WindowState> windows_{};
    std::vector<ActiveWindow> window_stack_{};

    // 输入帧快照
    math::Vec2 viewport_{1280.0f, 720.0f};
    math::Vec2 mouse_pos_{};
    math::Vec2 mouse_delta_{};
    bool mouse_down_{false};
    bool mouse_pressed_{false};
    bool mouse_released_{false};
    std::string frame_text_input_{};
    bool key_backspace_{false};
    bool key_enter_{false};
    bool key_escape_{false};
    f32 time_sec_{0.0f};

    // 交互焦点状态
    u64 hot_id_{0};
    u64 active_id_{0};
    u64 focused_text_id_{0};
    u64 dragging_window_id_{0};
    math::Vec2 drag_offset_{};
    bool pointer_over_any_window_{false};

    UiFrameStats stats_{};
};

} // namespace vx::ui
