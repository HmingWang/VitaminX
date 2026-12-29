module vx.ui;

import std;
import vx.core;
import vx.math;

namespace vx::ui {

void LayoutCursor::reset(const Rect& bounds, f32 default_spacing) noexcept {
    default_spacing_ = std::max(0.0f, default_spacing);
    stack_.clear();
    stack_.push_back(Frame{
        .bounds = bounds,
        .direction = LayoutDirection::Vertical,
        .cursor_x = bounds.x,
        .cursor_y = bounds.y,
        .spacing = default_spacing_,
    });
}

void LayoutCursor::begin_vertical(f32 spacing) {
    const Rect parent = stack_.empty() ? Rect{} : Rect{
        stack_.back().cursor_x,
        stack_.back().cursor_y,
        available_width(),
        std::max(0.0f, stack_.back().bounds.bottom() - stack_.back().cursor_y),
    };
    stack_.push_back(Frame{
        .bounds = parent,
        .direction = LayoutDirection::Vertical,
        .cursor_x = parent.x,
        .cursor_y = parent.y,
        .spacing = spacing >= 0.0f ? spacing : default_spacing_,
    });
}

void LayoutCursor::begin_horizontal(f32 row_height, f32 spacing) {
    const Rect parent = stack_.empty() ? Rect{} : Rect{
        stack_.back().cursor_x,
        stack_.back().cursor_y,
        available_width(),
        std::max(0.0f, row_height),
    };
    stack_.push_back(Frame{
        .bounds = parent,
        .direction = LayoutDirection::Horizontal,
        .cursor_x = parent.x,
        .cursor_y = parent.y,
        .spacing = spacing >= 0.0f ? spacing : default_spacing_,
        .row_height = std::max(0.0f, row_height),
    });
}

void LayoutCursor::end() {
    if (stack_.size() <= 1) {
        return;
    }
    const Frame finished = stack_.back();
    stack_.pop_back();

    Frame& parent = stack_.back();
    const f32 advance_y = finished.direction == LayoutDirection::Horizontal
                              ? std::max(finished.row_height, finished.max_cross)
                              : std::max(0.0f, finished.cursor_y - finished.bounds.y);
    const f32 advance_x = finished.direction == LayoutDirection::Horizontal
                              ? std::max(0.0f, finished.cursor_x - finished.bounds.x)
                              : finished.max_cross;

    if (parent.direction == LayoutDirection::Vertical) {
        parent.cursor_y += advance_y + parent.spacing;
        parent.max_cross = std::max(parent.max_cross, advance_x);
    } else {
        parent.cursor_x += advance_x + parent.spacing;
        parent.max_cross = std::max(parent.max_cross, advance_y);
    }
    parent.has_items = true;
}

Rect LayoutCursor::allocate(f32 width, f32 height) noexcept {
    if (stack_.empty()) {
        return {0.0f, 0.0f, std::max(0.0f, width), std::max(0.0f, height)};
    }
    Frame& f = stack_.back();
    const f32 avail_w = std::max(0.0f, f.bounds.right() - f.cursor_x);
    const f32 w = width > 0.0f ? width : avail_w;
    const f32 h = height > 0.0f ? height : f.row_height;

    const Rect r{f.cursor_x, f.cursor_y, w, h};
    if (f.direction == LayoutDirection::Vertical) {
        f.cursor_y += h + f.spacing;
        f.max_cross = std::max(f.max_cross, w);
    } else {
        f.cursor_x += w + f.spacing;
        f.max_cross = std::max(f.max_cross, h);
    }
    f.has_items = true;
    return r;
}

void LayoutCursor::spacing(f32 pixels) noexcept {
    if (stack_.empty()) {
        return;
    }
    Frame& f = stack_.back();
    const f32 s = std::max(0.0f, pixels);
    if (f.direction == LayoutDirection::Vertical) {
        f.cursor_y += s;
    } else {
        f.cursor_x += s;
    }
}

const Rect& LayoutCursor::current_bounds() const noexcept {
    static const Rect kEmpty{};
    return stack_.empty() ? kEmpty : stack_.back().bounds;
}

f32 LayoutCursor::available_width() const noexcept {
    if (stack_.empty()) {
        return 0.0f;
    }
    const Frame& f = stack_.back();
    return std::max(0.0f, f.bounds.right() - f.cursor_x);
}

f32 LayoutCursor::cursor_x() const noexcept {
    return stack_.empty() ? 0.0f : stack_.back().cursor_x;
}

f32 LayoutCursor::cursor_y() const noexcept {
    return stack_.empty() ? 0.0f : stack_.back().cursor_y;
}

} // namespace vx::ui
