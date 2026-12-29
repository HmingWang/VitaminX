// ============================================================================
// 模块分区：vx.ui:draw_data（UI 绘制列表、顶点格式与纹理同步操作定义）
// 功能：定义与 Dear ImGui 及具体渲染后端完全解耦的绘制命令数据结构、
//       20 字节紧凑顶点布局、动态纹理 Create/Update/Destroy 同步指令，
//       以及单帧 UI 统计快照，确保 .cppm 模块接口零第三方头文件泄漏。
// 核心接口：
//   Rect, UiVertex（20B 平凡可拷贝）, UiDrawCmd, UiDrawList
//   UiTextureOpKind（Create/Update/Destroy）, UiTextureOp, UiFrameStats
// 依赖：vx.core, vx.math
// 用法：
//   import vx.ui;
//   for (const auto& op : ui.take_texture_ops()) { /* 同步到 GPU 纹理 */ }
//   const vx::ui::UiDrawList& dl = ui.draw_data();
// ============================================================================
export module vx.ui:draw_data;

import std;
import vx.core;
import vx.math;

export namespace vx::ui {

// 屏幕逻辑坐标矩形
struct Rect {
    f32 x{0.0f};
    f32 y{0.0f};
    f32 w{0.0f};
    f32 h{0.0f};

    constexpr f32 right() const noexcept { return x + w; }
    constexpr f32 bottom() const noexcept { return y + h; }
    constexpr bool empty() const noexcept { return w <= 0.0f || h <= 0.0f; }
};

// 与 ImDrawVert 布局完全一致的 20 字节 UI 顶点
struct UiVertex {
    math::Vec2 pos{math::Vec2::zero()};
    math::Vec2 uv{math::Vec2::zero()};
    u32 col_rgba8{0xFFFFFFFFu};
};

static_assert(std::is_trivially_copyable_v<UiVertex> && sizeof(UiVertex) == 20);

// 单条索引绘制命令（绑定对应纹理与物理/逻辑裁剪区域）
struct UiDrawCmd {
    Rect clip_rect{};
    u64 texture_id{0};
    u32 elem_count{0};
    u32 idx_offset{0};
    i32 vtx_offset{0};
};

// 合并后的单帧 UI 绘制列表（已统一为 32 位索引）
struct UiDrawList {
    std::vector<UiVertex> vertices{};
    std::vector<u32> indices{};
    std::vector<UiDrawCmd> commands{};
    math::Vec2 display_pos{math::Vec2::zero()};
    math::Vec2 display_size{math::Vec2::zero()};
    math::Vec2 framebuffer_scale{1.0f, 1.0f};

    void clear() noexcept {
        vertices.clear();
        indices.clear();
        commands.clear();
        display_pos = math::Vec2::zero();
        display_size = math::Vec2::zero();
        framebuffer_scale = {1.0f, 1.0f};
    }

    bool empty() const noexcept {
        return commands.empty() || vertices.empty() || indices.empty();
    }
};

// ImGui 1.93 动态纹理同步操作类型
enum class UiTextureOpKind : u8 {
    Create = 0,
    Update,
    Destroy,
};

// 单条动态纹理同步指令（像素统一转换为 RGBA8 格式）
struct UiTextureOp {
    u64 texture_id{0};
    u32 width{0};
    u32 height{0};
    std::vector<byte> rgba8_pixels{};
    UiTextureOpKind kind{UiTextureOpKind::Create};
};

// 单帧 UI 统计快照
struct UiFrameStats {
    u32 window_count{0};
    u32 draw_cmd_count{0};
    u32 vertex_count{0};
    u32 index_count{0};
    bool wants_mouse{false};
    bool wants_keyboard{false};
    bool wants_text_input{false};
};

} // namespace vx::ui
