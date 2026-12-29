// ============================================================================
// 模块分区：vx.ui:layout（矩形几何与栈式行列布局）
// 功能：提供屏幕逻辑坐标矩形工具（包含测试、内缩、相交裁剪）以及支持嵌套
//       垂直/水平流式排布的 LayoutCursor 布局分配器。
// 核心接口：
//   Rect（right/bottom/contains/inset/intersect）
//   LayoutDirection（Vertical/Horizontal）
//   LayoutCursor（reset/begin_vertical/begin_horizontal/end/allocate/spacing/available）
// 依赖：vx.core, vx.math
// 用法：
//   import vx.ui;
//   vx::ui::LayoutCursor layout;
//   layout.reset({20.0f, 50.0f, 280.0f, 200.0f});
//   auto row = layout.allocate(280.0f, 28.0f);
// ============================================================================
export module vx.ui:layout;

import std;
import vx.core;
import vx.math;

export namespace vx::ui {

// 屏幕逻辑像素矩形（左上角原点，Y 向下）
struct Rect {
    f32 x{0.0f};
    f32 y{0.0f};
    f32 w{0.0f};
    f32 h{0.0f};

    constexpr f32 right() const noexcept { return x + w; }
    constexpr f32 bottom() const noexcept { return y + h; }
    constexpr bool empty() const noexcept { return w <= 0.0f || h <= 0.0f; }

    constexpr bool contains(math::Vec2 p) const noexcept {
        return p.x >= x && p.x <= right() && p.y >= y && p.y <= bottom();
    }

    constexpr Rect inset(f32 pad) const noexcept {
        return {x + pad, y + pad, std::max(0.0f, w - pad * 2.0f), std::max(0.0f, h - pad * 2.0f)};
    }

    constexpr Rect intersect(const Rect& other) const noexcept {
        const f32 nx = std::max(x, other.x);
        const f32 ny = std::max(y, other.y);
        const f32 nr = std::min(right(), other.right());
        const f32 nb = std::min(bottom(), other.bottom());
        return {nx, ny, std::max(0.0f, nr - nx), std::max(0.0f, nb - ny)};
    }
};

// 布局流方向
enum class LayoutDirection : u8 {
    Vertical = 0,
    Horizontal,
};

// 栈式垂直/水平流式布局分配器
class LayoutCursor {
public:
    LayoutCursor() = default;

    void reset(const Rect& bounds, f32 default_spacing = 6.0f) noexcept;
    void begin_vertical(f32 spacing = -1.0f);
    void begin_horizontal(f32 row_height, f32 spacing = -1.0f);
    void end();

    // 在当前容器内分配指定宽高；w <= 0 表示占满剩余宽度
    Rect allocate(f32 width, f32 height) noexcept;
    void spacing(f32 pixels) noexcept;

    const Rect& current_bounds() const noexcept;
    f32 available_width() const noexcept;
    f32 cursor_x() const noexcept;
    f32 cursor_y() const noexcept;
    usize depth() const noexcept { return stack_.size(); }

private:
    struct Frame {
        Rect bounds{};
        LayoutDirection direction{LayoutDirection::Vertical};
        f32 cursor_x{0.0f};
        f32 cursor_y{0.0f};
        f32 spacing{6.0f};
        f32 row_height{0.0f};
        f32 max_cross{0.0f};
        bool has_items{false};
    };

    f32 default_spacing_{6.0f};
    std::vector<Frame> stack_{};
};

} // namespace vx::ui
