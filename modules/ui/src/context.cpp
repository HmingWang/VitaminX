module vx.ui;

import std;
import vx.core;
import vx.text;
import vx.math;
import vx.platform;

namespace vx::ui {

namespace {

void pop_last_utf8_codepoint(std::string& s) {
    while (!s.empty()) {
        const u8 b = static_cast<u8>(s.back());
        s.pop_back();
        // UTF-8 续字节特征为 10xxxxxx，遇到首字节即可停止
        if ((b & 0xC0u) != 0x80u) {
            break;
        }
    }
}

} // namespace

u64 UiContext::make_id(std::string_view label_and_id) const noexcept {
    u64 seed = id_stack_.empty() ? 14695981039346656037ull : id_stack_.back();
    const usize hash_pos = label_and_id.find("##");
    const std::string_view key =
        (hash_pos != std::string_view::npos) ? label_and_id.substr(hash_pos + 2u) : label_and_id;
    for (char ch : key) {
        seed ^= static_cast<u64>(static_cast<u8>(ch));
        seed *= 1099511628211ull;
    }
    return seed == 0 ? 1ull : seed;
}

std::string_view UiContext::display_text(std::string_view label_and_id) noexcept {
    const usize hash_pos = label_and_id.find("##");
    return hash_pos != std::string_view::npos ? label_and_id.substr(0, hash_pos) : label_and_id;
}

void UiContext::begin_frame(
    const platform::InputState& input,
    math::Vec2 viewport_size,
    f32 dt_sec) {
    viewport_ = {std::max(1.0f, viewport_size.x), std::max(1.0f, viewport_size.y)};
    mouse_pos_ = input.mouse_position();
    mouse_delta_ = input.mouse_delta();
    mouse_down_ = input.is_mouse_down(platform::MouseButton::Left);
    mouse_pressed_ = input.is_mouse_pressed(platform::MouseButton::Left);
    mouse_released_ = input.is_mouse_released(platform::MouseButton::Left);
    frame_text_input_ = std::string{input.text_input()};
    key_backspace_ = input.is_key_pressed(platform::KeyCode::Backspace);
    key_enter_ = input.is_key_pressed(platform::KeyCode::Enter);
    key_escape_ = input.is_key_pressed(platform::KeyCode::Escape);
    time_sec_ += std::max(0.0f, dt_sec);

    quads_.clear();
    id_stack_.clear();
    window_stack_.clear();
    hot_id_ = 0;
    pointer_over_any_window_ = false;
    stats_ = {};

    layout_.reset({0.0f, 0.0f, viewport_.x, viewport_.y}, theme_.item_spacing);
}

void UiContext::end_frame() {
    if (mouse_released_) {
        active_id_ = 0;
        dragging_window_id_ = 0;
    }

    stats_.quad_count = static_cast<u32>(quads_.size());
    stats_.wants_mouse = pointer_over_any_window_ || active_id_ != 0 || dragging_window_id_ != 0;
    stats_.wants_keyboard = (focused_text_id_ != 0);
}

void UiContext::push_id(std::string_view id) {
    id_stack_.push_back(make_id(id));
}

void UiContext::push_id(i32 id) {
    u64 seed = id_stack_.empty() ? 14695981039346656037ull : id_stack_.back();
    seed ^= static_cast<u64>(static_cast<u32>(id)) * 0x9E3779B97F4A7C15ull;
    id_stack_.push_back(seed == 0 ? 1ull : seed);
}

void UiContext::pop_id() {
    if (!id_stack_.empty()) {
        id_stack_.pop_back();
    }
}

i32 UiContext::base_layer() const noexcept {
    return static_cast<i32>(window_stack_.size()) * 16;
}

bool UiContext::is_hovered(const Rect& rect) const noexcept {
    if (!window_stack_.empty() && !window_stack_.back().clip.contains(mouse_pos_)) {
        return false;
    }
    return rect.contains(mouse_pos_);
}

void UiContext::emit_quad(const Rect& rect, math::Color color, i32 layer) {
    if (rect.empty() || color.a <= 0.001f) {
        return;
    }
    quads_.push_back(UiQuad{
        .rect = rect,
        .uv_min = {0.0f, 0.0f},
        .uv_max = {1.0f, 1.0f},
        .color = color,
        .is_text = false,
        .layer = layer,
    });
}

void UiContext::emit_rect_outline(const Rect& rect, math::Color color, f32 thickness, i32 layer) {
    const f32 t = std::max(1.0f, thickness);
    emit_quad({rect.x, rect.y, rect.w, t}, color, layer);
    emit_quad({rect.x, rect.bottom() - t, rect.w, t}, color, layer);
    emit_quad({rect.x, rect.y + t, t, std::max(0.0f, rect.h - t * 2.0f)}, color, layer);
    emit_quad({rect.right() - t, rect.y + t, t, std::max(0.0f, rect.h - t * 2.0f)}, color, layer);
}

void UiContext::draw_text(math::Vec2 pos, std::string_view utf8, math::Color color, f32 pixel_size, i32 layer) {
    if (utf8.empty()) {
        return;
    }
    const f32 px = pixel_size > 0.0f ? pixel_size : theme_.font_size;
    const LineMetrics lm = font_.line_metrics(px);
    f32 cx = pos.x;
    f32 baseline_y = pos.y + lm.ascent;

    auto emit_cp = [&](char32_t cp) {
        if (cp == U'\n') {
            cx = pos.x;
            baseline_y += lm.line_height;
            return;
        }
        if (cp == U'\r') {
            return;
        }
        const GlyphMetrics& g = font_.get_glyph(cp, px);
        if (g.has_bitmap) {
            const f32 gx = std::floor(cx + g.bearing_x);
            const f32 gy = std::floor(baseline_y - g.bearing_y);
            quads_.push_back(UiQuad{
                .rect = {gx, gy, g.width, g.height},
                .uv_min = g.uv_min,
                .uv_max = g.uv_max,
                .color = color,
                .is_text = true,
                .layer = layer,
            });
            ++stats_.text_glyphs;
        }
        cx += g.advance_x;
    };

    if (auto u32_res = text::utf8::to_utf32(utf8); u32_res) {
        for (char32_t cp : *u32_res) {
            emit_cp(cp);
        }
    } else {
        for (char ch : utf8) {
            emit_cp(static_cast<char32_t>(static_cast<u8>(ch)));
        }
    }
}

void UiContext::emit_text_clipped(
    const Rect& box,
    std::string_view utf8,
    math::Color color,
    bool center_x,
    bool center_y,
    i32 layer) {
    if (utf8.empty() || box.empty()) {
        return;
    }
    const math::Vec2 ts = font_.measure_text(utf8, theme_.font_size);
    const f32 tx = center_x ? (box.x + std::max(0.0f, (box.w - ts.x) * 0.5f)) : box.x;
    const f32 ty = center_y ? (box.y + std::max(0.0f, (box.h - ts.y) * 0.5f)) : box.y;
    draw_text({tx, ty}, utf8, color, theme_.font_size, layer);
}

Rect UiContext::allocate_widget(f32 width, f32 height) {
    return layout_.allocate(width, height > 0.0f ? height : theme_.widget_height);
}

bool UiContext::begin_window(
    std::string_view title,
    math::Vec2 default_pos,
    math::Vec2 default_size,
    bool* open) {
    if (open && !(*open)) {
        return false;
    }

    const u64 id = make_id(title);
    auto& state = windows_[id];
    if (!state.initialized) {
        state.pos = default_pos;
        state.size = {std::max(120.0f, default_size.x), std::max(60.0f, default_size.y)};
        state.initialized = true;
    }

    const f32 title_h = theme_.title_bar_height;
    const f32 draw_h = state.collapsed ? title_h : state.size.y;
    Rect win_rect{state.pos.x, state.pos.y, state.size.x, draw_h};
    const Rect title_rect{state.pos.x, state.pos.y, state.size.x, title_h};

    // 折叠与关闭按钮区域
    const f32 btn_sz = title_h - 8.0f;
    const Rect collapse_btn{win_rect.x + 6.0f, win_rect.y + 4.0f, btn_sz, btn_sz};
    const Rect close_btn{win_rect.right() - btn_sz - 6.0f, win_rect.y + 4.0f, btn_sz, btn_sz};

    if (collapse_btn.contains(mouse_pos_) && mouse_pressed_) {
        state.collapsed = !state.collapsed;
        active_id_ = id ^ 0xA1B2C3D4ull;
    } else if (open && close_btn.contains(mouse_pos_) && mouse_pressed_) {
        *open = false;
        active_id_ = id ^ 0xD4C3B2A1ull;
        return false;
    } else if (title_rect.contains(mouse_pos_) && mouse_pressed_ && active_id_ == 0) {
        dragging_window_id_ = id;
        drag_offset_ = mouse_pos_ - state.pos;
    }

    if (dragging_window_id_ == id) {
        if (mouse_down_) {
            state.pos.x = std::clamp(mouse_pos_.x - drag_offset_.x, 0.0f, std::max(0.0f, viewport_.x - 80.0f));
            state.pos.y = std::clamp(mouse_pos_.y - drag_offset_.y, 0.0f, std::max(0.0f, viewport_.y - title_h));
            win_rect.x = state.pos.x;
            win_rect.y = state.pos.y;
        } else {
            dragging_window_id_ = 0;
        }
    }

    if (win_rect.contains(mouse_pos_)) {
        pointer_over_any_window_ = true;
    }

    const i32 layer = base_layer();
    ++stats_.window_count;
    id_stack_.push_back(id);

    // 绘制窗口主体与标题栏
    if (!state.collapsed) {
        emit_quad(win_rect, theme_.window_bg, layer);
    }
    emit_quad({win_rect.x, win_rect.y, win_rect.w, title_h}, theme_.title_bar, layer + 1);
    emit_rect_outline(win_rect, theme_.window_border, 1.0f, layer + 2);

    // 折叠标志（- / +）
    const Rect new_collapse{win_rect.x + 6.0f, win_rect.y + 4.0f, btn_sz, btn_sz};
    emit_quad(new_collapse, new_collapse.contains(mouse_pos_) ? theme_.frame_hover : theme_.frame_bg, layer + 2);
    emit_text_clipped(new_collapse, state.collapsed ? "+" : "-", theme_.text, true, true, layer + 3);

    // 标题文本
    const f32 title_right = open ? (win_rect.right() - btn_sz - 12.0f) : (win_rect.right() - 8.0f);
    const Rect title_text_rect{new_collapse.right() + 8.0f, win_rect.y, std::max(0.0f, title_right - new_collapse.right() - 8.0f), title_h};
    emit_text_clipped(title_text_rect, display_text(title), theme_.text, false, true, layer + 3);

    if (open) {
        const Rect new_close{win_rect.right() - btn_sz - 6.0f, win_rect.y + 4.0f, btn_sz, btn_sz};
        emit_quad(new_close, new_close.contains(mouse_pos_) ? math::Color{0.78f, 0.24f, 0.24f, 0.95f} : theme_.frame_bg, layer + 2);
        emit_text_clipped(new_close, "X", theme_.text, true, true, layer + 3);
    }

    const Rect content_rect{
        win_rect.x + theme_.padding,
        win_rect.y + title_h + theme_.padding,
        std::max(0.0f, win_rect.w - theme_.padding * 2.0f),
        std::max(0.0f, win_rect.h - title_h - theme_.padding * 2.0f),
    };

    window_stack_.push_back(ActiveWindow{
        .id = id,
        .rect = win_rect,
        .clip = content_rect,
        .visible = !state.collapsed,
    });
    layout_.reset(content_rect, theme_.item_spacing);

    if (state.collapsed) {
        window_stack_.pop_back();
        id_stack_.pop_back();
        return false;
    }
    return true;
}

void UiContext::end_window() {
    if (!window_stack_.empty()) {
        window_stack_.pop_back();
    }
    if (!id_stack_.empty()) {
        id_stack_.pop_back();
    }
}

void UiContext::begin_row(f32 row_height, f32 spacing) {
    layout_.begin_horizontal(row_height > 0.0f ? row_height : theme_.widget_height, spacing);
}

void UiContext::end_row() {
    layout_.end();
}

void UiContext::separator() {
    const Rect r = layout_.allocate(0.0f, 9.0f);
    emit_quad({r.x, r.y + 4.0f, r.w, 1.0f}, theme_.separator, base_layer() + 1);
}

void UiContext::spacing(f32 pixels) {
    layout_.spacing(pixels >= 0.0f ? pixels : theme_.item_spacing);
}

void UiContext::label(std::string_view text, math::Color color) {
    ++stats_.widget_count;
    const math::Vec2 ts = font_.measure_text(text, theme_.font_size);
    const f32 h = std::max(theme_.font_size + 4.0f, ts.y);
    const Rect r = allocate_widget(0.0f, h);
    const math::Color col = (color.a > 0.001f) ? color : theme_.text;
    emit_text_clipped(r, text, col, false, true, base_layer() + 2);
}

bool UiContext::button(std::string_view text, math::Vec2 size) {
    ++stats_.widget_count;
    const u64 id = make_id(text);
    const std::string_view shown = display_text(text);
    const math::Vec2 ts = font_.measure_text(shown, theme_.font_size);
    const f32 w = size.x > 0.0f ? size.x : std::min(layout_.available_width(), ts.x + 24.0f);
    const f32 h = size.y > 0.0f ? size.y : theme_.widget_height;
    const Rect r = allocate_widget(w, h);

    const bool hov = is_hovered(r);
    bool clicked = false;
    if (hov) {
        hot_id_ = id;
        if (mouse_pressed_ && active_id_ == 0) {
            active_id_ = id;
            focused_text_id_ = 0;
        }
    }
    if (active_id_ == id && mouse_released_) {
        if (hov) {
            clicked = true;
        }
        active_id_ = 0;
    }

    const math::Color bg = (active_id_ == id)
                               ? theme_.frame_active
                               : (hov ? theme_.frame_hover : theme_.frame_bg);
    const i32 layer = base_layer();
    emit_quad(r, bg, layer + 1);
    emit_rect_outline(r, hov ? theme_.accent : theme_.window_border, 1.0f, layer + 2);
    emit_text_clipped(r, shown, theme_.text, true, true, layer + 3);
    return clicked;
}

bool UiContext::checkbox(std::string_view text, bool& value) {
    ++stats_.widget_count;
    const u64 id = make_id(text);
    const std::string_view shown = display_text(text);
    const Rect r = allocate_widget(0.0f, theme_.widget_height);
    const f32 box_sz = std::max(14.0f, theme_.widget_height - 8.0f);
    const Rect box{r.x, r.y + (r.h - box_sz) * 0.5f, box_sz, box_sz};

    const bool hov = is_hovered(r);
    bool changed = false;
    if (hov) {
        hot_id_ = id;
        if (mouse_pressed_ && active_id_ == 0) {
            active_id_ = id;
            focused_text_id_ = 0;
        }
    }
    if (active_id_ == id && mouse_released_) {
        if (hov) {
            value = !value;
            changed = true;
        }
        active_id_ = 0;
    }

    const i32 layer = base_layer();
    emit_quad(box, hov ? theme_.frame_hover : theme_.frame_bg, layer + 1);
    emit_rect_outline(box, hov ? theme_.accent : theme_.window_border, 1.0f, layer + 2);
    if (value) {
        emit_quad(box.inset(4.0f), theme_.accent, layer + 2);
    }
    const Rect text_rect{box.right() + 8.0f, r.y, std::max(0.0f, r.right() - box.right() - 8.0f), r.h};
    emit_text_clipped(text_rect, shown, theme_.text, false, true, layer + 3);
    return changed;
}

bool UiContext::slider_float(
    std::string_view text,
    f32& value,
    f32 min_val,
    f32 max_val,
    std::string_view fmt) {
    ++stats_.widget_count;
    const u64 id = make_id(text);
    const std::string_view shown = display_text(text);
    const Rect r = allocate_widget(0.0f, theme_.widget_height);
    const f32 label_w = shown.empty() ? 0.0f : std::min(r.w * 0.44f, 130.0f);
    const Rect track{r.x + label_w, r.y + 2.0f, std::max(40.0f, r.w - label_w), std::max(12.0f, r.h - 4.0f)};

    const bool hov = is_hovered(track);
    bool changed = false;
    if (hov) {
        hot_id_ = id;
        if (mouse_pressed_ && active_id_ == 0) {
            active_id_ = id;
            focused_text_id_ = 0;
        }
    }
    if (active_id_ == id && mouse_down_) {
        const f32 frac = math::saturate((mouse_pos_.x - track.x) / std::max(1.0f, track.w));
        const f32 new_val = math::lerp(min_val, max_val, frac);
        if (std::abs(new_val - value) > 1e-6f) {
            value = new_val;
            changed = true;
        }
    }

    const f32 range = std::max(1e-6f, max_val - min_val);
    const f32 frac = math::saturate((value - min_val) / range);

    const i32 layer = base_layer();
    if (!shown.empty()) {
        emit_text_clipped({r.x, r.y, label_w - 6.0f, r.h}, shown, theme_.text_muted, false, true, layer + 2);
    }
    emit_quad(track, hov ? theme_.frame_hover : theme_.frame_bg, layer + 1);
    emit_quad({track.x, track.y, track.w * frac, track.h}, (active_id_ == id) ? theme_.accent : theme_.frame_active, layer + 2);
    emit_rect_outline(track, (hov || active_id_ == id) ? theme_.accent : theme_.window_border, 1.0f, layer + 2);

    std::string val_str;
    try {
        val_str = std::vformat(fmt, std::make_format_args(value));
    } catch (...) {
        val_str = std::format("{:.2f}", value);
    }
    emit_text_clipped(track, val_str, theme_.text, true, true, layer + 3);
    return changed;
}

bool UiContext::slider_int(std::string_view text, i32& value, i32 min_val, i32 max_val) {
    f32 fv = static_cast<f32>(value);
    const bool changed = slider_float(text, fv, static_cast<f32>(min_val), static_cast<f32>(max_val), "{:.0f}");
    const i32 rounded = std::clamp(static_cast<i32>(std::lround(fv)), min_val, max_val);
    if (rounded != value) {
        value = rounded;
        return true;
    }
    return changed && rounded != value;
}

void UiContext::progress_bar(
    f32 fraction,
    std::string_view overlay_text,
    f32 height,
    math::Color fill) {
    ++stats_.widget_count;
    const Rect r = allocate_widget(0.0f, height > 0.0f ? height : theme_.widget_height - 4.0f);
    const f32 f = math::saturate(fraction);
    const math::Color fill_col = fill.a > 0.001f ? fill : theme_.accent;
    const i32 layer = base_layer();
    emit_quad(r, theme_.frame_bg, layer + 1);
    emit_quad({r.x, r.y, r.w * f, r.h}, fill_col, layer + 2);
    emit_rect_outline(r, theme_.window_border, 1.0f, layer + 2);
    if (!overlay_text.empty()) {
        emit_text_clipped(r, overlay_text, theme_.text, true, true, layer + 3);
    }
}

bool UiContext::selectable(std::string_view text, bool selected, f32 width) {
    ++stats_.widget_count;
    const u64 id = make_id(text);
    const std::string_view shown = display_text(text);
    const math::Vec2 ts = font_.measure_text(shown, theme_.font_size);
    const f32 w = width > 0.0f ? width : std::min(layout_.available_width(), ts.x + 18.0f);
    const Rect r = allocate_widget(w, theme_.widget_height - 2.0f);

    const bool hov = is_hovered(r);
    bool clicked = false;
    if (hov && mouse_pressed_ && active_id_ == 0) {
        active_id_ = id;
    }
    if (active_id_ == id && mouse_released_) {
        clicked = hov;
        active_id_ = 0;
    }

    const i32 layer = base_layer();
    if (selected || hov) {
        emit_quad(r, selected ? theme_.frame_active : theme_.frame_hover, layer + 1);
    }
    if (selected) {
        emit_rect_outline(r, theme_.accent, 1.0f, layer + 2);
    }
    emit_text_clipped(r.inset(4.0f), shown, theme_.text, false, true, layer + 3);
    return clicked;
}

bool UiContext::text_input(std::string_view text, std::string& buffer, usize max_bytes) {
    ++stats_.widget_count;
    const u64 id = make_id(text);
    const std::string_view shown = display_text(text);
    const Rect r = allocate_widget(0.0f, theme_.widget_height);
    const f32 label_w = shown.empty() ? 0.0f : std::min(r.w * 0.36f, 110.0f);
    const Rect box{r.x + label_w, r.y, std::max(50.0f, r.w - label_w), r.h};

    const bool hov = is_hovered(box);
    if (mouse_pressed_) {
        if (hov) {
            focused_text_id_ = id;
            active_id_ = 0;
        } else if (focused_text_id_ == id) {
            focused_text_id_ = 0;
        }
    }

    bool changed = false;
    const bool focused = (focused_text_id_ == id);
    if (focused) {
        if (key_escape_ || key_enter_) {
            focused_text_id_ = 0;
        } else {
            if (!frame_text_input_.empty()) {
                for (char32_t cp : text::utf8::to_utf32(frame_text_input_).value_or(std::u32string{})) {
                    if (cp < 32u) {
                        continue;
                    }
                    if (auto enc = text::utf8::encode_codepoint(cp); enc && buffer.size() + enc->size() <= max_bytes) {
                        buffer.append(*enc);
                        changed = true;
                    }
                }
            }
            if (key_backspace_ && !buffer.empty()) {
                pop_last_utf8_codepoint(buffer);
                changed = true;
            }
        }
    }

    const i32 layer = base_layer();
    if (!shown.empty()) {
        emit_text_clipped({r.x, r.y, label_w - 6.0f, r.h}, shown, theme_.text_muted, false, true, layer + 2);
    }
    emit_quad(box, focused ? math::Color{0.10f, 0.14f, 0.21f, 0.99f} : (hov ? theme_.frame_hover : theme_.frame_bg), layer + 1);
    emit_rect_outline(box, focused ? theme_.accent : theme_.window_border, 1.0f, layer + 2);

    const Rect text_box = box.inset(4.0f);
    emit_text_clipped(text_box, buffer, theme_.text, false, true, layer + 3);
    if (focused && std::fmod(time_sec_, 1.0f) < 0.5f) {
        const f32 tw = font_.measure_text(buffer, theme_.font_size).x;
        const f32 cx = std::min(text_box.right() - 2.0f, text_box.x + tw + 1.0f);
        emit_quad({cx, text_box.y + 1.0f, 2.0f, std::max(8.0f, text_box.h - 2.0f)}, theme_.accent, layer + 4);
    }
    return changed;
}

} // namespace vx::ui
