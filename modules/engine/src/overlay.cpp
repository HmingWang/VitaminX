module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.rhi;
import vx.ecs;

namespace vx::engine {

namespace {

constexpr u32 kAtlasCols = 16;
constexpr u32 kAtlasRows = 6;
constexpr u32 kCellSize = 10; // 8x8 字形 + 四周 1px 透明边距防渗色
constexpr u32 kAtlasWidth = kAtlasCols * kCellSize;  // 160
constexpr u32 kAtlasHeight = kAtlasRows * kCellSize; // 60

// 标准 ASCII 32..126 共 95 个 8x8 单色位图字形（每行 8 位，MSB 在左）
constexpr std::array<std::array<u8, 8>, 95> kFont8x8 = {{
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, // ' '
    {0x18, 0x3C, 0x3C, 0x18, 0x18, 0x00, 0x18, 0x00}, // '!'
    {0x6C, 0x6C, 0x24, 0x00, 0x00, 0x00, 0x00, 0x00}, // '"'
    {0x6C, 0x6C, 0xFE, 0x6C, 0xFE, 0x6C, 0x6C, 0x00}, // '#'
    {0x18, 0x3E, 0x60, 0x3C, 0x06, 0x7C, 0x18, 0x00}, // '$'
    {0x00, 0xC6, 0xCC, 0x18, 0x30, 0x66, 0xC6, 0x00}, // '%'
    {0x38, 0x6C, 0x38, 0x76, 0xDC, 0xCC, 0x76, 0x00}, // '&'
    {0x18, 0x18, 0x30, 0x00, 0x00, 0x00, 0x00, 0x00}, // '\''
    {0x0C, 0x18, 0x30, 0x30, 0x30, 0x18, 0x0C, 0x00}, // '('
    {0x30, 0x18, 0x0C, 0x0C, 0x0C, 0x18, 0x30, 0x00}, // ')'
    {0x00, 0x66, 0x3C, 0xFF, 0x3C, 0x66, 0x00, 0x00}, // '*'
    {0x00, 0x18, 0x18, 0x7E, 0x18, 0x18, 0x00, 0x00}, // '+'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x30}, // ','
    {0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00}, // '-'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x00}, // '.'
    {0x06, 0x0C, 0x18, 0x30, 0x60, 0xC0, 0x80, 0x00}, // '/'
    {0x7C, 0xCE, 0xDE, 0xF6, 0xE6, 0xC6, 0x7C, 0x00}, // '0'
    {0x18, 0x38, 0x18, 0x18, 0x18, 0x18, 0x7E, 0x00}, // '1'
    {0x7C, 0xC6, 0x0C, 0x18, 0x30, 0x66, 0xFE, 0x00}, // '2'
    {0x7C, 0xC6, 0x06, 0x3C, 0x06, 0xC6, 0x7C, 0x00}, // '3'
    {0x1C, 0x3C, 0x6C, 0xCC, 0xFE, 0x0C, 0x1E, 0x00}, // '4'
    {0xFE, 0xC0, 0xFC, 0x06, 0x06, 0xC6, 0x7C, 0x00}, // '5'
    {0x38, 0x60, 0xC0, 0xFC, 0xC6, 0xC6, 0x7C, 0x00}, // '6'
    {0xFE, 0xC6, 0x0C, 0x18, 0x30, 0x30, 0x30, 0x00}, // '7'
    {0x7C, 0xC6, 0xC6, 0x7C, 0xC6, 0xC6, 0x7C, 0x00}, // '8'
    {0x7C, 0xC6, 0xC6, 0x7E, 0x06, 0x0C, 0x78, 0x00}, // '9'
    {0x00, 0x18, 0x18, 0x00, 0x00, 0x18, 0x18, 0x00}, // ':'
    {0x00, 0x18, 0x18, 0x00, 0x00, 0x18, 0x18, 0x30}, // ';'
    {0x0C, 0x18, 0x30, 0x60, 0x30, 0x18, 0x0C, 0x00}, // '<'
    {0x00, 0x00, 0x7E, 0x00, 0x00, 0x7E, 0x00, 0x00}, // '='
    {0x60, 0x30, 0x18, 0x0C, 0x18, 0x30, 0x60, 0x00}, // '>'
    {0x7C, 0xC6, 0x0C, 0x18, 0x18, 0x00, 0x18, 0x00}, // '?'
    {0x7C, 0xC6, 0xDE, 0xDE, 0xDE, 0xC0, 0x78, 0x00}, // '@'
    {0x38, 0x6C, 0xC6, 0xFE, 0xC6, 0xC6, 0xC6, 0x00}, // 'A'
    {0xFC, 0x66, 0x66, 0x7C, 0x66, 0x66, 0xFC, 0x00}, // 'B'
    {0x3C, 0x66, 0xC0, 0xC0, 0xC0, 0x66, 0x3C, 0x00}, // 'C'
    {0xF8, 0x6C, 0x66, 0x66, 0x66, 0x6C, 0xF8, 0x00}, // 'D'
    {0xFE, 0x62, 0x68, 0x78, 0x68, 0x62, 0xFE, 0x00}, // 'E'
    {0xFE, 0x62, 0x68, 0x78, 0x68, 0x60, 0xF0, 0x00}, // 'F'
    {0x3C, 0x66, 0xC0, 0xC0, 0xCE, 0x66, 0x3E, 0x00}, // 'G'
    {0xC6, 0xC6, 0xC6, 0xFE, 0xC6, 0xC6, 0xC6, 0x00}, // 'H'
    {0x3C, 0x18, 0x18, 0x18, 0x18, 0x18, 0x3C, 0x00}, // 'I'
    {0x1E, 0x0C, 0x0C, 0x0C, 0xCC, 0xCC, 0x78, 0x00}, // 'J'
    {0xE6, 0x66, 0x6C, 0x78, 0x6C, 0x66, 0xE6, 0x00}, // 'K'
    {0xF0, 0x60, 0x60, 0x60, 0x62, 0x66, 0xFE, 0x00}, // 'L'
    {0xC6, 0xEE, 0xFE, 0xFE, 0xD6, 0xC6, 0xC6, 0x00}, // 'M'
    {0xC6, 0xE6, 0xF6, 0xDE, 0xCE, 0xC6, 0xC6, 0x00}, // 'N'
    {0x7C, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00}, // 'O'
    {0xFC, 0x66, 0x66, 0x7C, 0x60, 0x60, 0xF0, 0x00}, // 'P'
    {0x7C, 0xC6, 0xC6, 0xC6, 0xD6, 0xDE, 0x7C, 0x06}, // 'Q'
    {0xFC, 0x66, 0x66, 0x7C, 0x6C, 0x66, 0xE6, 0x00}, // 'R'
    {0x7C, 0xC6, 0x60, 0x38, 0x0C, 0xC6, 0x7C, 0x00}, // 'S'
    {0xFF, 0xDB, 0x18, 0x18, 0x18, 0x18, 0x3C, 0x00}, // 'T'
    {0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00}, // 'U'
    {0xC6, 0xC6, 0xC6, 0xC6, 0x6C, 0x38, 0x10, 0x00}, // 'V'
    {0xC6, 0xC6, 0xD6, 0xFE, 0xFE, 0xEE, 0xC6, 0x00}, // 'W'
    {0xC6, 0x6C, 0x38, 0x38, 0x38, 0x6C, 0xC6, 0x00}, // 'X'
    {0x66, 0x66, 0x66, 0x3C, 0x18, 0x18, 0x3C, 0x00}, // 'Y'
    {0xFE, 0xC6, 0x8C, 0x18, 0x32, 0x66, 0xFE, 0x00}, // 'Z'
    {0x3C, 0x30, 0x30, 0x30, 0x30, 0x30, 0x3C, 0x00}, // '['
    {0xC0, 0x60, 0x30, 0x18, 0x0C, 0x06, 0x02, 0x00}, // '\\'
    {0x3C, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x3C, 0x00}, // ']'
    {0x10, 0x38, 0x6C, 0xC6, 0x00, 0x00, 0x00, 0x00}, // '^'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF}, // '_'
    {0x30, 0x18, 0x0C, 0x00, 0x00, 0x00, 0x00, 0x00}, // '`'
    {0x00, 0x00, 0x78, 0x0C, 0x7C, 0xCC, 0x76, 0x00}, // 'a'
    {0xE0, 0x60, 0x7C, 0x66, 0x66, 0x66, 0xDC, 0x00}, // 'b'
    {0x00, 0x00, 0x7C, 0xC6, 0xC0, 0xC6, 0x7C, 0x00}, // 'c'
    {0x1C, 0x0C, 0x7C, 0xCC, 0xCC, 0xCC, 0x76, 0x00}, // 'd'
    {0x00, 0x00, 0x7C, 0xC6, 0xFE, 0xC0, 0x7C, 0x00}, // 'e'
    {0x38, 0x6C, 0x60, 0xF0, 0x60, 0x60, 0xF0, 0x00}, // 'f'
    {0x00, 0x00, 0x76, 0xCC, 0xCC, 0x7C, 0x0C, 0x78}, // 'g'
    {0xE0, 0x60, 0x6C, 0x76, 0x66, 0x66, 0xE6, 0x00}, // 'h'
    {0x18, 0x00, 0x38, 0x18, 0x18, 0x18, 0x3C, 0x00}, // 'i'
    {0x06, 0x00, 0x06, 0x06, 0x06, 0x66, 0x66, 0x3C}, // 'j'
    {0xE0, 0x60, 0x66, 0x6C, 0x78, 0x6C, 0xE6, 0x00}, // 'k'
    {0x38, 0x18, 0x18, 0x18, 0x18, 0x18, 0x3C, 0x00}, // 'l'
    {0x00, 0x00, 0xEC, 0xFE, 0xD6, 0xD6, 0xC6, 0x00}, // 'm'
    {0x00, 0x00, 0xDC, 0x66, 0x66, 0x66, 0x66, 0x00}, // 'n'
    {0x00, 0x00, 0x7C, 0xC6, 0xC6, 0xC6, 0x7C, 0x00}, // 'o'
    {0x00, 0x00, 0xDC, 0x66, 0x66, 0x7C, 0x60, 0xF0}, // 'p'
    {0x00, 0x00, 0x76, 0xCC, 0xCC, 0x7C, 0x0C, 0x1E}, // 'q'
    {0x00, 0x00, 0xDC, 0x76, 0x66, 0x60, 0xF0, 0x00}, // 'r'
    {0x00, 0x00, 0x7E, 0xC0, 0x7C, 0x06, 0xFC, 0x00}, // 's'
    {0x30, 0x30, 0xFC, 0x30, 0x30, 0x36, 0x1C, 0x00}, // 't'
    {0x00, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0x76, 0x00}, // 'u'
    {0x00, 0x00, 0xC6, 0xC6, 0x6C, 0x38, 0x10, 0x00}, // 'v'
    {0x00, 0x00, 0xC6, 0xD6, 0xFE, 0xFE, 0x6C, 0x00}, // 'w'
    {0x00, 0x00, 0xC6, 0x6C, 0x38, 0x6C, 0xC6, 0x00}, // 'x'
    {0x00, 0x00, 0xC6, 0xC6, 0xC6, 0x7E, 0x06, 0x7C}, // 'y'
    {0x00, 0x00, 0xFE, 0x4C, 0x18, 0x32, 0xFE, 0x00}, // 'z'
    {0x0E, 0x18, 0x18, 0x70, 0x18, 0x18, 0x0E, 0x00}, // '{'
    {0x18, 0x18, 0x18, 0x00, 0x18, 0x18, 0x18, 0x00}, // '|'
    {0x70, 0x18, 0x18, 0x0E, 0x18, 0x18, 0x70, 0x00}, // '}'
    {0x76, 0xDC, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, // '~'
}};

static_assert(kFont8x8.size() == 95);

std::string_view short_comp_label(std::string_view full_name) noexcept {
    const usize pos = full_name.rfind("::");
    return pos == std::string_view::npos ? full_name : full_name.substr(pos + 2);
}

std::string fit_text(std::string_view text, usize max_chars) {
    if (text.size() <= max_chars || max_chars <= 2) {
        return std::string{text};
    }
    return std::string{text.substr(0, max_chars - 2)} + "..";
}

} // namespace

ImageData make_builtin_font_atlas() {
    ImageData img{};
    img.width = kAtlasWidth;
    img.height = kAtlasHeight;
    img.rgba8.assign(static_cast<usize>(kAtlasWidth) * static_cast<usize>(kAtlasHeight) * 4u, 0u);

    // 预填充白色 RGB 与透明 Alpha，避免双线性采样在边缘出现黑边
    for (usize i = 0; i < img.rgba8.size(); i += 4) {
        img.rgba8[i + 0] = 255;
        img.rgba8[i + 1] = 255;
        img.rgba8[i + 2] = 255;
        img.rgba8[i + 3] = 0;
    }

    for (usize g = 0; g < kFont8x8.size(); ++g) {
        const u32 col = static_cast<u32>(g % kAtlasCols);
        const u32 row = static_cast<u32>(g / kAtlasCols);
        const u32 origin_x = col * kCellSize + 1u;
        const u32 origin_y = row * kCellSize + 1u;

        for (u32 y = 0; y < 8; ++y) {
            const u8 bits = kFont8x8[g][y];
            for (u32 x = 0; x < 8; ++x) {
                if ((bits & static_cast<u8>(0x80u >> x)) != 0u) {
                    const usize px = ((static_cast<usize>(origin_y + y) * kAtlasWidth) +
                                      static_cast<usize>(origin_x + x)) *
                                     4u;
                    img.rgba8[px + 3] = 255;
                }
            }
        }
    }

    return img;
}

void DebugOverlay::record_frame_time_ms(f32 ms) noexcept {
    const f32 safe_ms = std::max(0.0f, ms);
    frame_history_ms_[history_write_] = safe_ms;
    history_write_ = (history_write_ + 1) % kHistoryCapacity;
    if (history_count_ < kHistoryCapacity) {
        ++history_count_;
    }
}

void DebugOverlay::reset() noexcept {
    frame_history_ms_.fill(0.0f);
    history_write_ = 0;
    history_count_ = 0;
    last_stats_ = {};
}

TextureAssetHandle DebugOverlay::ensure_font_texture(AssetManager& assets) {
    if (const auto existing = assets.find_texture(kFontTextureName); existing.is_valid()) {
        return existing;
    }
    const auto atlas = make_builtin_font_atlas();
    auto created = assets.get_or_create_texture(
        std::string{kFontTextureName},
        atlas.width,
        atlas.height,
        atlas.as_bytes(),
        rhi::Format::R8G8B8A8_Unorm);
    return created ? *created : TextureAssetHandle::invalid();
}

void DebugOverlay::draw_panel(
    Renderer2D& r2d,
    AssetManager& assets,
    math::Vec2 pos,
    math::Vec2 size,
    std::string_view title,
    math::Color bg,
    math::Color border) {
    const f32 title_h = 26.0f;
    // 外边框与背景
    r2d.draw_quad({pos.x - 1.0f, pos.y - 1.0f}, {size.x + 2.0f, size.y + 2.0f}, border, 999);
    r2d.draw_quad(pos, size, bg, 1000);
    // 标题栏
    r2d.draw_quad(pos, {size.x, title_h}, {border.r * 0.35f, border.g * 0.42f, border.b * 0.55f, 0.92f}, 1001);
    const f32 title_scale = std::max(1.0f, std::round(config_.text_scale));
    draw_text(r2d, assets, {pos.x + 8.0f, pos.y + 5.0f}, title, math::Color::white(), title_scale, 1002);
    ++last_stats_.panel_count;
}

void DebugOverlay::draw_text(
    Renderer2D& r2d,
    AssetManager& assets,
    math::Vec2 pos,
    std::string_view text,
    math::Color color,
    f32 scale,
    i32 layer) {
    const auto font_tex = ensure_font_texture(assets);
    const f32 safe_scale = std::max(0.5f, scale);
    const f32 glyph_size = 8.0f * safe_scale;
    const f32 advance = 8.0f * safe_scale;
    const f32 line_h = 10.0f * safe_scale;

    f32 cursor_x = pos.x;
    f32 cursor_y = pos.y;

    const f32 inv_w = 1.0f / static_cast<f32>(kAtlasWidth);
    const f32 inv_h = 1.0f / static_cast<f32>(kAtlasHeight);

    for (char ch : text) {
        if (ch == '\n') {
            cursor_x = pos.x;
            cursor_y += line_h;
            continue;
        }
        const u8 code = static_cast<u8>(ch);
        const u8 safe_code = (code >= 32 && code <= 126) ? code : static_cast<u8>('?');
        const u32 idx = static_cast<u32>(safe_code - 32);
        const u32 col = idx % kAtlasCols;
        const u32 row = idx / kAtlasCols;

        const f32 u0 = static_cast<f32>(col * kCellSize + 1u) * inv_w;
        const f32 v0 = static_cast<f32>(row * kCellSize + 1u) * inv_h;
        const f32 u1 = static_cast<f32>(col * kCellSize + 9u) * inv_w;
        const f32 v1 = static_cast<f32>(row * kCellSize + 9u) * inv_h;

        if (font_tex.is_valid()) {
            r2d.draw_sprite({
                .position = {std::floor(cursor_x), std::floor(cursor_y)},
                .size = {std::floor(glyph_size), std::floor(glyph_size)},
                .uv_min = {u0, v0},
                .uv_max = {u1, v1},
                .tint = color,
                .texture = font_tex,
                .layer = layer,
                .nearest_filter = true,
            });
        }
        cursor_x += advance;
        ++last_stats_.text_chars;
    }
}

void DebugOverlay::draw_bar(
    Renderer2D& r2d,
    math::Vec2 pos,
    math::Vec2 size,
    f32 fraction,
    math::Color fill,
    math::Color bg,
    i32 layer) {
    r2d.draw_quad(pos, size, bg, layer);
    const f32 w = size.x * math::saturate(fraction);
    if (w > 0.5f) {
        r2d.draw_quad(pos, {w, size.y}, fill, layer + 1);
    }
    ++last_stats_.bar_count;
}

void DebugOverlay::draw_sparkline(
    Renderer2D& r2d,
    math::Vec2 pos,
    math::Vec2 size,
    std::span<const f32> values,
    f32 max_value,
    math::Color bar_color,
    math::Color bg,
    i32 layer) {
    r2d.draw_quad(pos, size, bg, layer);
    if (values.empty()) {
        return;
    }
    const f32 safe_max = std::max(1.0f, max_value);
    const f32 step_w = size.x / static_cast<f32>(values.size());
    const f32 bar_w = std::max(1.0f, step_w - 1.0f);
    for (usize i = 0; i < values.size(); ++i) {
        const f32 frac = math::saturate(values[i] / safe_max);
        const f32 bh = std::max(1.0f, size.y * frac);
        const f32 bx = pos.x + static_cast<f32>(i) * step_w;
        const f32 by = pos.y + size.y - bh;
        r2d.draw_quad({bx, by}, {bar_w, bh}, bar_color, layer + 1);
    }
    ++last_stats_.bar_count;
}

OverlayStats DebugOverlay::render(
    Renderer2D& r2d,
    AssetManager& assets,
    math::Vec2u viewport,
    const RenderStats& render_stats,
    const time::FrameTimer& timer,
    const time::Profiler& profiler,
    const Scene& scene,
    ecs::Entity selected_entity,
    usize physics_bodies,
    usize audio_voices) {
    last_stats_ = {};

    // 计算历史帧耗时均值与峰值
    std::vector<f32> ordered_ms;
    ordered_ms.reserve(history_count_);
    f32 sum_ms = 0.0f;
    f32 max_ms = 0.0f;
    const usize start = (history_count_ == kHistoryCapacity) ? history_write_ : 0;
    for (usize i = 0; i < history_count_; ++i) {
        const f32 val = frame_history_ms_[(start + i) % kHistoryCapacity];
        ordered_ms.push_back(val);
        sum_ms += val;
        max_ms = std::max(max_ms, val);
    }
    last_stats_.avg_frame_ms = history_count_ > 0 ? (sum_ms / static_cast<f32>(history_count_)) : 0.0f;
    last_stats_.max_frame_ms = max_ms;

    if (!config_.show_perf_hud && !config_.show_inspector_hud) {
        return last_stats_;
    }

    const f32 vp_w = static_cast<f32>(viewport.x > 0 ? viewport.x : 1280u);
    const f32 vp_h = static_cast<f32>(viewport.y > 0 ? viewport.y : 720u);

    if (!r2d.has_begun()) {
        r2d.begin(Renderer2D::screen_projection(vp_w, vp_h));
    }

    const f32 s = std::max(1.0f, std::round(config_.text_scale));
    const f32 glyph_px = 8.0f * s;
    const f32 line_h = glyph_px + 6.0f;
    const usize max_chars = 24;
    const f32 panel_w = 16.0f + static_cast<f32>(max_chars) * glyph_px + 16.0f;

    // 1. 右上角性能与 Profiler 热点面板
    if (config_.show_perf_hud) {
        auto entries = profiler.snapshot();
        std::sort(entries.begin(), entries.end(), [](const time::ProfileEntry& a, const time::ProfileEntry& b) {
            return a.average().nanoseconds() > b.average().nanoseconds();
        });
        const usize prof_rows = std::min<usize>(entries.size(), config_.max_profiler_rows);

        const f32 panel_h = 34.0f + line_h * 4.0f + 46.0f + static_cast<f32>(prof_rows) * (line_h + 6.0f) + 8.0f;
        const math::Vec2 pos{std::floor(std::max(12.0f, vp_w - panel_w - 14.0f)), 14.0f};

        draw_panel(r2d, assets, pos, {panel_w, panel_h}, "PERF / PROFILER [F1]");

        f32 y = pos.y + 34.0f;
        const f64 fps = timer.fps() > 0.0
                            ? timer.fps()
                            : (last_stats_.avg_frame_ms > 0.01f ? (1000.0 / last_stats_.avg_frame_ms) : 0.0);
        draw_text(
            r2d, assets, {pos.x + 10.0f, y},
            fit_text(std::format("FPS:{:.1f} AVG:{:.1f} MAX:{:.1f}", fps, last_stats_.avg_frame_ms, last_stats_.max_frame_ms), max_chars),
            {0.45f, 0.95f, 0.55f, 1.0f}, s);
        y += line_h;

        draw_sparkline(
            r2d, {pos.x + 10.0f, y}, {panel_w - 20.0f, 36.0f},
            ordered_ms, std::max(33.3f, max_ms),
            {0.28f, 0.78f, 1.0f, 0.92f});
        y += 46.0f;

        draw_text(
            r2d, assets, {pos.x + 10.0f, y},
            fit_text(std::format("D:{} S:{} C:{} T:{}",
                                 render_stats.visible_draw_calls,
                                 render_stats.shadow_draw_calls,
                                 render_stats.culled_count,
                                 render_stats.triangle_count),
                     max_chars),
            {0.88f, 0.92f, 0.98f, 1.0f}, s);
        y += line_h;

        draw_text(
            r2d, assets, {pos.x + 10.0f, y},
            fit_text(std::format("L:{} Spr:{} B:{} Lgt:{}",
                                 render_stats.debug_line_count,
                                 render_stats.sprite_count,
                                 render_stats.sprite_batch_count,
                                 render_stats.point_light_count),
                     max_chars),
            {0.80f, 0.86f, 0.95f, 1.0f}, s);
        y += line_h;

        draw_text(
            r2d, assets, {pos.x + 10.0f, y},
            fit_text(std::format("Bod:{} Voi:{} F:{}",
                                 physics_bodies, audio_voices, timer.frame_count()),
                     max_chars),
            {0.98f, 0.84f, 0.42f, 1.0f}, s);
        y += line_h + 6.0f;

        f64 max_avg_ms = 1.0;
        for (usize i = 0; i < prof_rows; ++i) {
            max_avg_ms = std::max(max_avg_ms, entries[i].average().milliseconds());
        }
        for (usize i = 0; i < prof_rows; ++i) {
            const f64 ms = entries[i].average().milliseconds();
            draw_bar(
                r2d, {pos.x + 10.0f, y + glyph_px + 2.0f}, {panel_w - 20.0f, 3.0f},
                static_cast<f32>(ms / max_avg_ms),
                {0.95f, 0.58f, 0.28f, 0.9f});
            draw_text(
                r2d, assets, {pos.x + 10.0f, y},
                fit_text(std::format("{} {:.2f}ms", entries[i].name, ms), max_chars),
                {0.85f, 0.88f, 0.94f, 1.0f}, s);
            y += line_h + 6.0f;
        }
    }

    // 2. 左下角 vx.reflect 实体属性检查器面板
    if (config_.show_inspector_hud) {
        std::vector<std::string> lines;
        if (auto insp = ReflectInspector::inspect_entity(scene, selected_entity); insp) {
            lines.push_back(fit_text(
                std::format("Ent:{} ({}:{})",
                            insp->name.empty() ? "<unnamed>" : insp->name,
                            insp->entity.index(),
                            insp->entity.generation()),
                max_chars));
            for (const auto& c : insp->components) {
                lines.push_back(fit_text(std::format("[{}]", short_comp_label(c.type_name)), max_chars));
                for (const auto& p : c.properties) {
                    if (lines.size() >= 14) {
                        break;
                    }
                    lines.push_back(fit_text(std::format(" {}:{}", p.name, p.value_text), max_chars));
                }
                if (lines.size() >= 14) {
                    break;
                }
            }
        } else {
            lines.push_back("No entity (Tab)");
        }

        const f32 panel_h = 40.0f + static_cast<f32>(lines.size()) * line_h;
        const math::Vec2 pos{14.0f, std::floor(std::max(14.0f, vp_h - panel_h - 14.0f))};

        draw_panel(r2d, assets, pos, {panel_w, panel_h}, "INSPECTOR [F2/Tab]",
                   {0.07f, 0.09f, 0.14f, 0.82f}, {0.32f, 0.72f, 0.52f, 0.90f});

        f32 y = pos.y + 34.0f;
        for (const auto& line : lines) {
            const bool is_header = !line.empty() && line.front() == '[';
            draw_text(
                r2d, assets, {pos.x + 10.0f, y}, line,
                is_header ? math::Color{0.52f, 0.92f, 0.72f, 1.0f} : math::Color{0.90f, 0.93f, 0.97f, 1.0f},
                s);
            y += line_h;
        }
    }

    r2d.end();
    return last_stats_;
}

} // namespace vx::engine
