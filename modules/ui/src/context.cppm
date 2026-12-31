// ============================================================================
// 模块分区：vx.ui:context（Dear ImGui 交互式 UI 上下文封装）
// 功能：采用 PIMPL 模式完全隐藏 imgui.h 头文件，每个 UiContext 实例独占一个
//       ImGuiContext*，内置跨平台中文字体自动探测、现代深色主题配色、
//       Docking 与键盘导航支持，以及 RHI 后端无关的动态纹理同步输出。
// 核心接口：
//   UiContext（initialize/shutdown/begin_frame/end_frame/take_texture_ops/draw_data/stats）
//   窗口与菜单：begin_window/end_window/begin_main_menu_bar/end_main_menu_bar/begin_menu/end_menu/menu_item
//   布局与控件：same_line/collapsing_header/separator/spacing/push_id/pop_id
//              heading/label/label_wrapped/button/checkbox/toggle_switch
//              slider_float/slider_int/drag_float/drag_float3/color_edit3/color_edit4
//              progress_bar/selectable/text_input/begin_combo/end_combo/plot_lines/show_demo_window
// 依赖：vx.core, vx.math, vx.platform, :draw_data
// 用法：
//   import vx.ui;
//   vx::ui::UiContext ui;
//   ui.initialize(15.0f);
//   ui.begin_frame(input, {1280.0f, 720.0f}, 1.0f / 60.0f, 1.0f);
//   ui.end_frame();
// ============================================================================
export module vx.ui:context;

import std;
import vx.core;
import vx.math;
import vx.platform;
import :draw_data;

export namespace vx::ui {

// 跨平台 Dear ImGui 上下文封装（零第三方头文件泄漏）
class UiContext : public NonMovable {
public:
    UiContext();
    ~UiContext();

    // 初始化 ImGui 上下文、主题配色与字体（未调用时会在首次 begin_frame 自动惰性初始化）
    Status initialize(f32 font_size = 15.0f, std::string_view font_path = {});
    void shutdown();
    bool is_initialized() const noexcept;

    // 帧生命周期：同步输入状态 -> 构建控件 -> 生成绘制列表与动态纹理操作
    void begin_frame(
        const platform::InputState& input,
        math::Vec2 logical_size,
        f32 dt_sec,
        f32 dpi_scale = 1.0f);
    void end_frame();

    // 获取并移出本帧产生的动态纹理同步操作（Create / Update / Destroy）
    std::vector<UiTextureOp> take_texture_ops();

    const UiDrawList& draw_data() const noexcept { return draw_list_; }
    const UiFrameStats& stats() const noexcept { return stats_; }
    bool wants_capture_mouse() const noexcept { return stats_.wants_mouse; }
    bool wants_capture_keyboard() const noexcept { return stats_.wants_keyboard; }
    bool wants_text_input() const noexcept { return stats_.wants_text_input; }

    // 窗口与主菜单栏
    bool begin_window(
        std::string_view title,
        math::Vec2 default_pos = {16.0f, 16.0f},
        math::Vec2 default_size = {320.0f, 240.0f},
        bool* open = nullptr);
    void end_window();

    bool begin_main_menu_bar();
    void end_main_menu_bar();
    bool begin_menu(std::string_view label, bool enabled = true);
    void end_menu();
    bool menu_item(std::string_view label, std::string_view shortcut = {}, bool selected = false, bool enabled = true);

    // 布局、分组与 ID 作用域
    void push_id(std::string_view id);
    void push_id(i32 id);
    void pop_id();
    void same_line(f32 offset_from_start_x = 0.0f, f32 spacing = -1.0f);
    bool collapsing_header(std::string_view title, bool default_open = true);
    void separator();
    void spacing();

    // 常用交互控件
    void heading(std::string_view text);
    void label(std::string_view text, math::Color color = {0.0f, 0.0f, 0.0f, 0.0f});
    void label_wrapped(std::string_view text, math::Color color = {0.0f, 0.0f, 0.0f, 0.0f});
    bool button(std::string_view text, math::Vec2 size = {0.0f, 0.0f});
    bool checkbox(std::string_view text, bool& value);
    bool toggle_switch(std::string_view text, bool& value);
    bool slider_float(std::string_view text, f32& value, f32 min_val, f32 max_val, std::string_view fmt = "%.2f");
    bool slider_int(std::string_view text, i32& value, i32 min_val, i32 max_val);
    bool drag_float(std::string_view text, f32& value, f32 speed = 0.1f, f32 min_val = 0.0f, f32 max_val = 0.0f, std::string_view fmt = "%.2f");
    bool drag_float3(std::string_view text, math::Vec3& value, f32 speed = 0.05f, f32 min_val = 0.0f, f32 max_val = 0.0f, std::string_view fmt = "%.2f");
    bool color_edit3(std::string_view text, math::Color& color);
    bool color_edit4(std::string_view text, math::Color& color);
    void progress_bar(f32 fraction, std::string_view overlay_text = {}, f32 height = 0.0f, math::Color fill_color = {0.0f, 0.0f, 0.0f, 0.0f});
    bool selectable(std::string_view text, bool selected = false);
    bool text_input(std::string_view text, std::string& value);
    bool begin_combo(std::string_view label, std::string_view preview_value);
    void end_combo();
    void plot_lines(
        std::string_view label,
        std::span<const f32> values,
        f32 scale_min = 0.0f,
        f32 scale_max = 0.0f,
        math::Vec2 graph_size = {0.0f, 52.0f},
        std::string_view overlay_text = {});

    // 内置 ImGui Demo 演示窗口（便于验证 Docking、表格、绘图等高级能力）
    void show_demo_window(bool* open = nullptr);

    // Docking 布局与持久化
    void apply_editor_theme();
    bool tool_button(std::string_view label, bool selected = false);
    void set_ini_filename(std::string_view path);
    u32 dockspace_over_viewport();
    void setup_default_editor_docking(
        u32 dockspace_id,
        std::string_view left_win,
        std::string_view center_win,
        std::string_view right_win,
        std::string_view bottom_a,
        std::string_view bottom_b,
        std::string_view environment = {}, std::string_view profiler = {},
        bool reset = false);

    // 视口图像与交互状态查询
    bool begin_window_no_padding(std::string_view title, bool* open = nullptr);
    math::Vec2 content_region_avail() const;
    math::Vec2 cursor_screen_pos() const;
    void image(u64 texture_id, math::Vec2 size);
    bool is_window_hovered() const;
    bool is_window_focused() const;
    bool is_item_hovered() const;
    bool is_item_clicked(i32 mouse_button = 0) const;
    bool is_item_double_clicked(i32 mouse_button = 0) const;
    void set_tooltip(std::string_view text);
    bool is_mouse_clicked(i32 mouse_button = 0) const;
    bool is_mouse_down(i32 mouse_button = 0) const;
    bool is_mouse_dragging(i32 mouse_button = 0) const;
    math::Vec2 mouse_pos() const;
    math::Vec2 mouse_delta() const;

    // 树形、拖放、子窗口、右键菜单、宽度与按钮配色
    // 仅在树独占的子窗口内调用，清除该窗口的控件状态并滚回顶部。
    void reset_tree_view();
    bool tree_node_ex(std::string_view label, bool is_leaf, bool is_selected, bool default_open = true);
    void tree_pop();
    bool begin_drag_drop_source();
    void set_drag_drop_payload_u64(std::string_view type, u64 value);
    void set_drag_drop_payload_string(std::string_view type, std::string_view value);
    void end_drag_drop_source();
    bool begin_drag_drop_target();
    std::optional<u64> accept_drag_drop_payload_u64(std::string_view type);
    std::optional<std::string> accept_drag_drop_payload_string(std::string_view type);
    void end_drag_drop_target();
    // 仅在 begin_child 返回 true 时配对调用 end_child（返回 false 时内部已自动结束子窗口）
    bool begin_child(std::string_view id, math::Vec2 size = {0.0f, 0.0f}, bool border = false);
    void end_child();
    bool begin_popup_context_window(std::string_view id = {});
    bool begin_popup_context_item(std::string_view id = {});
    // 在需要显示时逐帧调用，返回 true 后须配对 end_popup()。
    bool begin_modal(std::string_view title, f32 width);
    void close_current_popup();
    void end_popup();
    void set_next_item_width(f32 width);
    void push_button_colors(math::Color normal, math::Color hovered, math::Color active);
    void pop_button_colors();

    // 视口叠加层 2D 矢量绘制（供 3D Gizmo 与运行时 HUD 使用）
    bool begin_hud_overlay(std::string_view id, math::Vec2 pos, math::Vec2 size);
    void end_hud_overlay();
    void draw_line(math::Vec2 a, math::Vec2 b, math::Color col, f32 thickness = 2.0f);
    void draw_rect_filled(math::Vec2 min_pos, math::Vec2 max_pos, math::Color col, f32 rounding = 0.0f);
    void draw_rect(math::Vec2 min_pos, math::Vec2 max_pos, math::Color col, f32 rounding = 0.0f, f32 thickness = 1.5f);
    void draw_circle(math::Vec2 center, f32 radius, math::Color col, f32 thickness = 2.0f, i32 segments = 32);
    void draw_circle_filled(math::Vec2 center, f32 radius, math::Color col, i32 segments = 16);
    void draw_triangle_filled(math::Vec2 a, math::Vec2 b, math::Vec2 c, math::Color col);
    void draw_text_at(math::Vec2 pos, std::string_view text, math::Color col);
    math::Vec2 calc_text_size(std::string_view text) const;

    // 供高级用户或扩展插件访问底层 ImGuiContext*
    void* raw_imgui_context() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    UiDrawList draw_list_{};
    std::vector<UiTextureOp> pending_tex_ops_{};
    UiFrameStats stats_{};
};

} // namespace vx::ui
