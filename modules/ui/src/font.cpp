module vx.ui;

import std;
import vx.core;
import vx.text;
import vx.math;
import vx.io;

namespace vx::ui {

namespace {

// ---------------------------------------------------------------------------
// 极简内置 8x8 ASCII 兜底字形（仅在未找到任何系统 TrueType 字体时启用）
// ---------------------------------------------------------------------------
constexpr std::array<std::array<u8, 8>, 95> kFallbackFont8x8 = {{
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

// ---------------------------------------------------------------------------
// 大端读取与几何辅助工具
// ---------------------------------------------------------------------------
u16 read_be_u16(std::span<const byte> data, usize offset) noexcept {
    if (offset + 2 > data.size()) {
        return 0;
    }
    return static_cast<u16>((static_cast<u16>(std::to_integer<u8>(data[offset])) << 8u) |
                            static_cast<u16>(std::to_integer<u8>(data[offset + 1])));
}

i16 read_be_i16(std::span<const byte> data, usize offset) noexcept {
    return static_cast<i16>(read_be_u16(data, offset));
}

u32 read_be_u32(std::span<const byte> data, usize offset) noexcept {
    if (offset + 4 > data.size()) {
        return 0;
    }
    return (static_cast<u32>(std::to_integer<u8>(data[offset + 0])) << 24u) |
           (static_cast<u32>(std::to_integer<u8>(data[offset + 1])) << 16u) |
           (static_cast<u32>(std::to_integer<u8>(data[offset + 2])) << 8u) |
           static_cast<u32>(std::to_integer<u8>(data[offset + 3]));
}

constexpr u32 make_tag(char a, char b, char c, char d) noexcept {
    return (static_cast<u32>(static_cast<u8>(a)) << 24u) |
           (static_cast<u32>(static_cast<u8>(b)) << 16u) |
           (static_cast<u32>(static_cast<u8>(c)) << 8u) |
           static_cast<u32>(static_cast<u8>(d));
}

struct Edge2D {
    f32 x0{0.0f}, y0{0.0f};
    f32 x1{0.0f}, y1{0.0f};
};

struct OutlinePoint {
    f32 x{0.0f};
    f32 y{0.0f};
    bool on_curve{true};
};

struct Transform2D {
    f32 a{1.0f}, b{0.0f};
    f32 c{0.0f}, d{1.0f};
    f32 tx{0.0f}, ty{0.0f};

    math::Vec2 apply(f32 x, f32 y) const noexcept {
        return {a * x + c * y + tx, b * x + d * y + ty};
    }

    static Transform2D compose(const Transform2D& outer, const Transform2D& inner) noexcept {
        return {
            outer.a * inner.a + outer.c * inner.b,
            outer.b * inner.a + outer.d * inner.b,
            outer.a * inner.c + outer.c * inner.d,
            outer.b * inner.c + outer.d * inner.d,
            outer.a * inner.tx + outer.c * inner.ty + outer.tx,
            outer.b * inner.tx + outer.d * inner.ty + outer.ty,
        };
    }
};

// De Casteljau 二次贝塞尔曲线递归展平为折线段
void flatten_quad_bezier(
    math::Vec2 p0,
    math::Vec2 p1,
    math::Vec2 p2,
    f32 tolerance,
    int depth,
    std::vector<Edge2D>& out_edges) {
    const math::Vec2 mid_chord = (p0 + p2) * 0.5f;
    const f32 dx = p1.x - mid_chord.x;
    const f32 dy = p1.y - mid_chord.y;
    if (depth >= 8 || (dx * dx + dy * dy) <= (tolerance * tolerance)) {
        out_edges.push_back({p0.x, p0.y, p2.x, p2.y});
        return;
    }
    const math::Vec2 p01 = (p0 + p1) * 0.5f;
    const math::Vec2 p12 = (p1 + p2) * 0.5f;
    const math::Vec2 p012 = (p01 + p12) * 0.5f;
    flatten_quad_bezier(p0, p01, p012, tolerance, depth + 1, out_edges);
    flatten_quad_bezier(p012, p12, p2, tolerance, depth + 1, out_edges);
}

// 4x 垂直超采样非零环绕规则解析覆盖率光栅化（半开区间消除接缝）
RasterizedGlyph rasterize_edges(
    const std::vector<Edge2D>& edges,
    f32 min_x,
    f32 min_y,
    f32 max_x,
    f32 max_y,
    f32 advance_x) {
    RasterizedGlyph glyph{};
    glyph.advance_x = advance_x;
    if (edges.empty() || max_x <= min_x || max_y <= min_y) {
        return glyph;
    }

    const i32 ix0 = static_cast<i32>(std::floor(min_x));
    const i32 iy0 = static_cast<i32>(std::floor(min_y));
    const i32 ix1 = static_cast<i32>(std::ceil(max_x));
    const i32 iy1 = static_cast<i32>(std::ceil(max_y));
    const i32 w = std::clamp(ix1 - ix0, 0, 256);
    const i32 h = std::clamp(iy1 - iy0, 0, 256);
    if (w <= 0 || h <= 0) {
        return glyph;
    }

    glyph.width = static_cast<u32>(w);
    glyph.height = static_cast<u32>(h);
    glyph.bearing_x = static_cast<f32>(ix0);
    // 轮廓坐标系 Y 向上 -> 位图 top 对应 iy1
    glyph.bearing_y = static_cast<f32>(iy1);
    glyph.alpha.assign(static_cast<usize>(w) * static_cast<usize>(h), 0u);

    constexpr int kSubSamplesY = 4;
    constexpr f32 kInvSubSamples = 1.0f / static_cast<f32>(kSubSamplesY);

    struct ActiveCrossing {
        f32 x{0.0f};
        i32 dir{0};
    };
    std::vector<ActiveCrossing> crossings;
    crossings.reserve(32);

    std::vector<f32> row_cov(static_cast<usize>(w), 0.0f);

    for (i32 py = 0; py < h; ++py) {
        std::fill(row_cov.begin(), row_cov.end(), 0.0f);
        // 位图第 0 行对应最高 Y（iy1）
        const f32 pixel_top_y = static_cast<f32>(iy1 - py);

        for (int s = 0; s < kSubSamplesY; ++s) {
            const f32 sy = pixel_top_y - (static_cast<f32>(s) + 0.5f) * kInvSubSamples;
            crossings.clear();

            for (const auto& e : edges) {
                const f32 emin_y = std::min(e.y0, e.y1);
                const f32 emax_y = std::max(e.y0, e.y1);
                if (sy < emin_y || sy >= emax_y || std::abs(e.y1 - e.y0) < 1e-6f) {
                    continue;
                }
                const f32 t = (sy - e.y0) / (e.y1 - e.y0);
                const f32 x = e.x0 + t * (e.x1 - e.x0);
                const i32 dir = (e.y1 > e.y0) ? 1 : -1;
                crossings.push_back({x, dir});
            }

            if (crossings.empty()) {
                continue;
            }
            std::sort(crossings.begin(), crossings.end(), [](const ActiveCrossing& a, const ActiveCrossing& b) {
                return a.x < b.x;
            });

            i32 winding = 0;
            usize i = 0;
            while (i < crossings.size()) {
                const i32 prev_w = winding;
                winding += crossings[i].dir;
                if (prev_w == 0 && winding != 0 && (i + 1) < crossings.size()) {
                    // 进入填充区间：一直扫描直到绕数归零
                    const f32 span_l = crossings[i].x - static_cast<f32>(ix0);
                    usize j = i + 1;
                    while (j < crossings.size()) {
                        winding += crossings[j].dir;
                        if (winding == 0) {
                            break;
                        }
                        ++j;
                    }
                    const f32 span_r = crossings[std::min(j, crossings.size() - 1)].x - static_cast<f32>(ix0);
                    const i32 col_start = std::clamp(static_cast<i32>(std::floor(span_l)), 0, w - 1);
                    const i32 col_end = std::clamp(static_cast<i32>(std::ceil(span_r)), 0, w);
                    for (i32 px = col_start; px < col_end; ++px) {
                        const f32 cl = std::max(span_l, static_cast<f32>(px));
                        const f32 cr = std::min(span_r, static_cast<f32>(px + 1));
                        if (cr > cl) {
                            row_cov[static_cast<usize>(px)] += (cr - cl) * kInvSubSamples;
                        }
                    }
                    i = j + 1;
                    continue;
                }
                ++i;
            }
        }

        u8* dst_row = glyph.alpha.data() + static_cast<usize>(py) * static_cast<usize>(w);
        for (i32 px = 0; px < w; ++px) {
            const f32 a = math::saturate(row_cov[static_cast<usize>(px)]);
            dst_row[px] = static_cast<u8>(std::lround(a * 255.0f));
        }
    }

    return glyph;
}

} // namespace

// ---------------------------------------------------------------------------
// TrueTypeFont 内部解析实现
// ---------------------------------------------------------------------------
struct TrueTypeFont::Impl {
    std::vector<byte> data{};
    usize head_off{0};
    usize hhea_off{0};
    usize maxp_off{0};
    usize hmtx_off{0};
    usize loca_off{0};
    usize glyf_off{0};
    usize cmap_off{0};
    usize cmap_len{0};

    u16 units_per_em{1000};
    i16 ascent{800};
    i16 descent{-200};
    i16 line_gap{0};
    u16 num_hmetrics{0};
    u32 num_glyphs{0};
    i16 index_to_loc_format{0};

    // cmap 解析子表信息
    usize cmap_subtable_off{0};
    u16 cmap_format{0};

    std::span<const byte> bytes() const noexcept { return data; }

    bool locate_table(usize table_dir_off, u16 num_tables, u32 target_tag, usize& out_off, usize& out_len) const noexcept {
        const auto d = bytes();
        for (u16 i = 0; i < num_tables; ++i) {
            const usize entry = table_dir_off + static_cast<usize>(i) * 16u;
            if (entry + 16u > d.size()) {
                return false;
            }
            if (read_be_u32(d, entry) == target_tag) {
                const u32 off = read_be_u32(d, entry + 8u);
                const u32 len = read_be_u32(d, entry + 12u);
                if (static_cast<usize>(off) + static_cast<usize>(len) > d.size()) {
                    return false;
                }
                out_off = off;
                out_len = len;
                return true;
            }
        }
        return false;
    }

    bool select_cmap_subtable() noexcept {
        const auto d = bytes();
        if (cmap_off + 4u > d.size() || cmap_len < 4u) {
            return false;
        }
        const u16 num_enc = read_be_u16(d, cmap_off + 2u);
        usize best_f12 = 0;
        usize best_f4 = 0;

        for (u16 i = 0; i < num_enc; ++i) {
            const usize rec = cmap_off + 4u + static_cast<usize>(i) * 8u;
            if (rec + 8u > d.size()) {
                break;
            }
            const u16 platform_id = read_be_u16(d, rec);
            const u16 encoding_id = read_be_u16(d, rec + 2u);
            const u32 sub_rel = read_be_u32(d, rec + 4u);
            const usize sub_off = cmap_off + static_cast<usize>(sub_rel);
            if (sub_off + 4u > d.size()) {
                continue;
            }
            const u16 fmt = read_be_u16(d, sub_off);
            const bool is_unicode =
                (platform_id == 0) ||
                (platform_id == 3 && (encoding_id == 1 || encoding_id == 10));
            if (!is_unicode) {
                continue;
            }
            if (fmt == 12 && best_f12 == 0) {
                best_f12 = sub_off;
            } else if (fmt == 4 && best_f4 == 0) {
                best_f4 = sub_off;
            }
        }

        if (best_f12 != 0) {
            cmap_subtable_off = best_f12;
            cmap_format = 12;
            return true;
        }
        if (best_f4 != 0) {
            cmap_subtable_off = best_f4;
            cmap_format = 4;
            return true;
        }
        return false;
    }

    u32 glyph_index(char32_t cp) const noexcept {
        const auto d = bytes();
        if (cmap_format == 12) {
            if (cmap_subtable_off + 16u > d.size()) {
                return 0;
            }
            const u32 num_groups = read_be_u32(d, cmap_subtable_off + 12u);
            usize lo = 0;
            usize hi = num_groups;
            while (lo < hi) {
                const usize mid = lo + (hi - lo) / 2u;
                const usize g = cmap_subtable_off + 16u + mid * 12u;
                if (g + 12u > d.size()) {
                    return 0;
                }
                const u32 start_c = read_be_u32(d, g);
                const u32 end_c = read_be_u32(d, g + 4u);
                if (static_cast<u32>(cp) < start_c) {
                    hi = mid;
                } else if (static_cast<u32>(cp) > end_c) {
                    lo = mid + 1u;
                } else {
                    const u32 start_gid = read_be_u32(d, g + 8u);
                    return start_gid + (static_cast<u32>(cp) - start_c);
                }
            }
            return 0;
        }

        if (cmap_format == 4 && cp <= 0xFFFFu) {
            if (cmap_subtable_off + 14u > d.size()) {
                return 0;
            }
            const u16 seg_count_x2 = read_be_u16(d, cmap_subtable_off + 6u);
            const usize seg_count = seg_count_x2 / 2u;
            const usize end_codes = cmap_subtable_off + 14u;
            const usize start_codes = end_codes + seg_count * 2u + 2u;
            const usize id_deltas = start_codes + seg_count * 2u;
            const usize id_range_offs = id_deltas + seg_count * 2u;
            if (id_range_offs + seg_count * 2u > d.size()) {
                return 0;
            }

            const u16 code = static_cast<u16>(cp);
            for (usize i = 0; i < seg_count; ++i) {
                const u16 end_c = read_be_u16(d, end_codes + i * 2u);
                if (code > end_c) {
                    continue;
                }
                const u16 start_c = read_be_u16(d, start_codes + i * 2u);
                if (code < start_c) {
                    return 0;
                }
                const i16 delta = read_be_i16(d, id_deltas + i * 2u);
                const usize ro_pos = id_range_offs + i * 2u;
                const u16 range_off = read_be_u16(d, ro_pos);
                if (range_off == 0) {
                    return static_cast<u16>(static_cast<i32>(code) + static_cast<i32>(delta));
                }
                const usize gid_pos = ro_pos + range_off + static_cast<usize>(code - start_c) * 2u;
                if (gid_pos + 2u > d.size()) {
                    return 0;
                }
                const u16 gid = read_be_u16(d, gid_pos);
                return gid == 0 ? 0u : static_cast<u16>(static_cast<i32>(gid) + static_cast<i32>(delta));
            }
        }
        return 0;
    }

    i32 advance_width_unscaled(u32 gid) const noexcept {
        const auto d = bytes();
        if (num_hmetrics == 0) {
            return static_cast<i32>(units_per_em);
        }
        const u32 idx = std::min<u32>(gid, static_cast<u32>(num_hmetrics - 1u));
        const usize pos = hmtx_off + static_cast<usize>(idx) * 4u;
        if (pos + 2u > d.size()) {
            return static_cast<i32>(units_per_em);
        }
        return static_cast<i32>(read_be_u16(d, pos));
    }

    bool glyph_byte_range(u32 gid, usize& out_start, usize& out_end) const noexcept {
        if (gid >= num_glyphs) {
            return false;
        }
        const auto d = bytes();
        if (index_to_loc_format == 0) {
            const usize p = loca_off + static_cast<usize>(gid) * 2u;
            if (p + 4u > d.size()) {
                return false;
            }
            out_start = glyf_off + static_cast<usize>(read_be_u16(d, p)) * 2u;
            out_end = glyf_off + static_cast<usize>(read_be_u16(d, p + 2u)) * 2u;
        } else {
            const usize p = loca_off + static_cast<usize>(gid) * 4u;
            if (p + 8u > d.size()) {
                return false;
            }
            out_start = glyf_off + static_cast<usize>(read_be_u32(d, p));
            out_end = glyf_off + static_cast<usize>(read_be_u32(d, p + 4u));
        }
        return out_start <= out_end && out_end <= d.size();
    }

    void extract_glyph_edges(
        u32 gid,
        const Transform2D& xform,
        f32 scale,
        int depth,
        std::vector<Edge2D>& out_edges) const {
        if (depth > 8) {
            return;
        }
        usize g_start = 0;
        usize g_end = 0;
        if (!glyph_byte_range(gid, g_start, g_end) || (g_end - g_start) < 10u) {
            return;
        }

        const auto d = bytes();
        const i16 num_contours = read_be_i16(d, g_start);
        if (num_contours > 0) {
            // 简单字形
            usize cursor = g_start + 10u;
            if (cursor + static_cast<usize>(num_contours) * 2u + 2u > g_end) {
                return;
            }
            std::vector<u16> end_pts(static_cast<usize>(num_contours));
            for (i16 c = 0; c < num_contours; ++c) {
                end_pts[static_cast<usize>(c)] = read_be_u16(d, cursor);
                cursor += 2u;
            }
            const u16 inst_len = read_be_u16(d, cursor);
            cursor += 2u + static_cast<usize>(inst_len);
            if (cursor > g_end) {
                return;
            }

            const usize total_pts = static_cast<usize>(end_pts.back()) + 1u;
            if (total_pts == 0 || total_pts > 4096u) {
                return;
            }

            std::vector<u8> flags(total_pts, 0);
            for (usize i = 0; i < total_pts; ) {
                if (cursor >= g_end) {
                    return;
                }
                const u8 f = std::to_integer<u8>(d[cursor++]);
                flags[i++] = f;
                if ((f & 0x08u) != 0u) { // repeat
                    if (cursor >= g_end) {
                        return;
                    }
                    const u8 rep = std::to_integer<u8>(d[cursor++]);
                    for (u8 r = 0; r < rep && i < total_pts; ++r) {
                        flags[i++] = f;
                    }
                }
            }

            std::vector<OutlinePoint> pts(total_pts);
            i32 x = 0;
            for (usize i = 0; i < total_pts; ++i) {
                const u8 f = flags[i];
                if ((f & 0x02u) != 0u) {
                    if (cursor >= g_end) {
                        return;
                    }
                    const i32 dx = static_cast<i32>(std::to_integer<u8>(d[cursor++]));
                    x += ((f & 0x10u) != 0u) ? dx : -dx;
                } else if ((f & 0x10u) == 0u) {
                    if (cursor + 2u > g_end) {
                        return;
                    }
                    x += static_cast<i32>(read_be_i16(d, cursor));
                    cursor += 2u;
                }
                pts[i].x = static_cast<f32>(x);
                pts[i].on_curve = (f & 0x01u) != 0u;
            }

            i32 y = 0;
            for (usize i = 0; i < total_pts; ++i) {
                const u8 f = flags[i];
                if ((f & 0x04u) != 0u) {
                    if (cursor >= g_end) {
                        return;
                    }
                    const i32 dy = static_cast<i32>(std::to_integer<u8>(d[cursor++]));
                    y += ((f & 0x20u) != 0u) ? dy : -dy;
                } else if ((f & 0x20u) == 0u) {
                    if (cursor + 2u > g_end) {
                        return;
                    }
                    y += static_cast<i32>(read_be_i16(d, cursor));
                    cursor += 2u;
                }
                const math::Vec2 tp = xform.apply(pts[i].x, static_cast<f32>(y));
                pts[i].x = tp.x * scale;
                pts[i].y = tp.y * scale;
            }

            // 展开轮廓（处理 TrueType 连续离曲线点隐式在曲线中点规则）
            usize contour_start = 0;
            for (u16 ep : end_pts) {
                const usize contour_end = static_cast<usize>(ep) + 1u;
                if (contour_end > total_pts || contour_end <= contour_start) {
                    break;
                }
                const usize count = contour_end - contour_start;

                std::vector<OutlinePoint> expanded;
                expanded.reserve(count * 2u);
                for (usize k = 0; k < count; ++k) {
                    const OutlinePoint& cur = pts[contour_start + k];
                    const OutlinePoint& nxt = pts[contour_start + ((k + 1u) % count)];
                    expanded.push_back(cur);
                    if (!cur.on_curve && !nxt.on_curve) {
                        expanded.push_back({(cur.x + nxt.x) * 0.5f, (cur.y + nxt.y) * 0.5f, true});
                    }
                }

                // 找到首个在曲线上的点作为起点
                usize start_idx = 0;
                bool found_on = false;
                for (usize k = 0; k < expanded.size(); ++k) {
                    if (expanded[k].on_curve) {
                        start_idx = k;
                        found_on = true;
                        break;
                    }
                }
                if (!found_on && !expanded.empty()) {
                    const usize n = expanded.size();
                    const math::Vec2 mid{
                        (expanded[0].x + expanded[n - 1u].x) * 0.5f,
                        (expanded[0].y + expanded[n - 1u].y) * 0.5f,
                    };
                    expanded.insert(expanded.begin(), {mid.x, mid.y, true});
                    start_idx = 0;
                }

                const usize n = expanded.size();
                if (n >= 2u) {
                    math::Vec2 cur_pos{expanded[start_idx].x, expanded[start_idx].y};
                    usize step = 1u;
                    while (step <= n) {
                        const OutlinePoint& p = expanded[(start_idx + step) % n];
                        if (p.on_curve) {
                            out_edges.push_back({cur_pos.x, cur_pos.y, p.x, p.y});
                            cur_pos = {p.x, p.y};
                            ++step;
                        } else {
                            const OutlinePoint& p2 = expanded[(start_idx + step + 1u) % n];
                            flatten_quad_bezier(
                                cur_pos,
                                {p.x, p.y},
                                {p2.x, p2.y},
                                0.35f,
                                0,
                                out_edges);
                            cur_pos = {p2.x, p2.y};
                            step += 2u;
                        }
                    }
                }

                contour_start = contour_end;
            }
        } else if (num_contours < 0) {
            // 复合字形
            usize cursor = g_start + 10u;
            bool more = true;
            while (more && cursor + 4u <= g_end) {
                const u16 flags = read_be_u16(d, cursor);
                const u16 sub_gid = read_be_u16(d, cursor + 2u);
                cursor += 4u;

                f32 arg1 = 0.0f;
                f32 arg2 = 0.0f;
                if ((flags & 0x0001u) != 0u) { // ARG_1_AND_2_ARE_WORDS
                    if (cursor + 4u > g_end) {
                        break;
                    }
                    arg1 = static_cast<f32>(read_be_i16(d, cursor));
                    arg2 = static_cast<f32>(read_be_i16(d, cursor + 2u));
                    cursor += 4u;
                } else {
                    if (cursor + 2u > g_end) {
                        break;
                    }
                    arg1 = static_cast<f32>(static_cast<i8>(std::to_integer<u8>(d[cursor])));
                    arg2 = static_cast<f32>(static_cast<i8>(std::to_integer<u8>(d[cursor + 1u])));
                    cursor += 2u;
                }

                Transform2D local{};
                if ((flags & 0x0002u) != 0u) { // ARGS_ARE_XY_VALUES
                    local.tx = arg1;
                    local.ty = arg2;
                }

                if ((flags & 0x0008u) != 0u) { // WE_HAVE_A_SCALE
                    if (cursor + 2u > g_end) {
                        break;
                    }
                    const f32 sc = static_cast<f32>(read_be_i16(d, cursor)) / 16384.0f;
                    cursor += 2u;
                    local.a = sc;
                    local.d = sc;
                } else if ((flags & 0x0040u) != 0u) { // WE_HAVE_AN_X_AND_Y_SCALE
                    if (cursor + 4u > g_end) {
                        break;
                    }
                    local.a = static_cast<f32>(read_be_i16(d, cursor)) / 16384.0f;
                    local.d = static_cast<f32>(read_be_i16(d, cursor + 2u)) / 16384.0f;
                    cursor += 4u;
                } else if ((flags & 0x0080u) != 0u) { // WE_HAVE_A_TWO_BY_TWO
                    if (cursor + 8u > g_end) {
                        break;
                    }
                    local.a = static_cast<f32>(read_be_i16(d, cursor)) / 16384.0f;
                    local.b = static_cast<f32>(read_be_i16(d, cursor + 2u)) / 16384.0f;
                    local.c = static_cast<f32>(read_be_i16(d, cursor + 4u)) / 16384.0f;
                    local.d = static_cast<f32>(read_be_i16(d, cursor + 6u)) / 16384.0f;
                    cursor += 8u;
                }

                extract_glyph_edges(sub_gid, Transform2D::compose(xform, local), scale, depth + 1, out_edges);
                more = (flags & 0x0020u) != 0u; // MORE_COMPONENTS
            }
        }
    }
};

TrueTypeFont::TrueTypeFont() = default;
TrueTypeFont::~TrueTypeFont() = default;
TrueTypeFont::TrueTypeFont(TrueTypeFont&&) noexcept = default;
TrueTypeFont& TrueTypeFont::operator=(TrueTypeFont&&) noexcept = default;

void TrueTypeFont::clear() noexcept {
    impl_.reset();
    loaded_ = false;
    units_per_em_ = 1000;
    num_glyphs_ = 0;
}

Status TrueTypeFont::load(std::vector<byte> font_bytes, u32 font_index) {
    clear();
    if (font_bytes.size() < 12u) {
        return err(ErrorCode::InvalidArgument, "TrueType 字体数据过短");
    }

    auto impl = std::make_unique<Impl>();
    impl->data = std::move(font_bytes);
    const auto d = impl->bytes();

    usize sfnt_off = 0;
    const u32 top_tag = read_be_u32(d, 0);
    if (top_tag == make_tag('t', 't', 'c', 'f')) {
        // TrueType Collection (.ttc)
        if (d.size() < 12u) {
            return err(ErrorCode::InvalidArgument, "TTC 字体头过短");
        }
        const u32 num_fonts = read_be_u32(d, 8u);
        if (font_index >= num_fonts || (12u + static_cast<usize>(font_index) * 4u + 4u) > d.size()) {
            return err(ErrorCode::OutOfRange, "TTC 字体索引超出范围");
        }
        sfnt_off = static_cast<usize>(read_be_u32(d, 12u + static_cast<usize>(font_index) * 4u));
        if (sfnt_off + 12u > d.size()) {
            return err(ErrorCode::InvalidArgument, "TTC 子字体偏移无效");
        }
    }

    const u32 sfnt_ver = read_be_u32(d, sfnt_off);
    if (sfnt_ver == make_tag('O', 'T', 'T', 'O')) {
        return err(ErrorCode::Unsupported, "暂不支持 CFF/OpenType (.otf)，请使用 TrueType (.ttf/.ttc)");
    }
    if (sfnt_ver != 0x00010000u && sfnt_ver != make_tag('t', 'r', 'u', 'e')) {
        return err(ErrorCode::InvalidArgument, "无效的 TrueType sfnt 签名");
    }

    const u16 num_tables = read_be_u16(d, sfnt_off + 4u);
    const usize table_dir = sfnt_off + 12u;

    usize dummy_len = 0;
    if (!impl->locate_table(table_dir, num_tables, make_tag('h', 'e', 'a', 'd'), impl->head_off, dummy_len) ||
        !impl->locate_table(table_dir, num_tables, make_tag('h', 'h', 'e', 'a'), impl->hhea_off, dummy_len) ||
        !impl->locate_table(table_dir, num_tables, make_tag('m', 'a', 'x', 'p'), impl->maxp_off, dummy_len) ||
        !impl->locate_table(table_dir, num_tables, make_tag('h', 'm', 't', 'x'), impl->hmtx_off, dummy_len) ||
        !impl->locate_table(table_dir, num_tables, make_tag('l', 'o', 'c', 'a'), impl->loca_off, dummy_len) ||
        !impl->locate_table(table_dir, num_tables, make_tag('g', 'l', 'y', 'f'), impl->glyf_off, dummy_len) ||
        !impl->locate_table(table_dir, num_tables, make_tag('c', 'm', 'a', 'p'), impl->cmap_off, impl->cmap_len)) {
        return err(ErrorCode::InvalidArgument, "TrueType 字体缺少必需表（head/hhea/maxp/hmtx/loca/glyf/cmap）");
    }

    if (impl->head_off + 52u > d.size() || impl->hhea_off + 36u > d.size() || impl->maxp_off + 6u > d.size()) {
        return err(ErrorCode::InvalidArgument, "TrueType 核心表长度不足");
    }

    impl->units_per_em = read_be_u16(d, impl->head_off + 18u);
    if (impl->units_per_em == 0) {
        return err(ErrorCode::InvalidArgument, "TrueType unitsPerEm 为 0");
    }
    impl->index_to_loc_format = read_be_i16(d, impl->head_off + 50u);
    impl->ascent = read_be_i16(d, impl->hhea_off + 4u);
    impl->descent = read_be_i16(d, impl->hhea_off + 6u);
    impl->line_gap = read_be_i16(d, impl->hhea_off + 8u);
    impl->num_hmetrics = read_be_u16(d, impl->hhea_off + 34u);
    impl->num_glyphs = read_be_u16(d, impl->maxp_off + 4u);

    if (!impl->select_cmap_subtable()) {
        return err(ErrorCode::Unsupported, "TrueType 字体不含 Unicode cmap 子表（Format 4 或 12）");
    }

    units_per_em_ = impl->units_per_em;
    num_glyphs_ = impl->num_glyphs;
    impl_ = std::move(impl);
    loaded_ = true;
    return ok();
}

u32 TrueTypeFont::find_glyph_index(char32_t codepoint) const noexcept {
    return impl_ ? impl_->glyph_index(codepoint) : 0u;
}

LineMetrics TrueTypeFont::line_metrics(f32 pixel_size) const noexcept {
    const f32 safe_px = std::max(6.0f, pixel_size);
    if (!impl_) {
        return {safe_px * 0.8f, -safe_px * 0.2f, safe_px * 0.1f, safe_px * 1.1f};
    }
    const f32 scale = safe_px / static_cast<f32>(impl_->units_per_em);
    const f32 asc = static_cast<f32>(impl_->ascent) * scale;
    const f32 desc = static_cast<f32>(impl_->descent) * scale;
    const f32 gap = static_cast<f32>(impl_->line_gap) * scale;
    return {asc, desc, gap, std::max(safe_px, asc - desc + gap)};
}

RasterizedGlyph TrueTypeFont::rasterize_glyph(char32_t codepoint, f32 pixel_size) const {
    if (!impl_) {
        return {};
    }
    const f32 safe_px = std::clamp(pixel_size, 6.0f, 128.0f);
    const f32 scale = safe_px / static_cast<f32>(impl_->units_per_em);
    const u32 gid = impl_->glyph_index(codepoint);
    const f32 advance = static_cast<f32>(impl_->advance_width_unscaled(gid)) * scale;

    std::vector<Edge2D> edges;
    if (gid != 0) {
        impl_->extract_glyph_edges(gid, Transform2D{}, scale, 0, edges);
    }

    if (edges.empty()) {
        RasterizedGlyph empty_g{};
        empty_g.advance_x = advance;
        return empty_g;
    }

    f32 min_x = edges[0].x0;
    f32 max_x = edges[0].x0;
    f32 min_y = edges[0].y0;
    f32 max_y = edges[0].y0;
    for (const auto& e : edges) {
        min_x = std::min({min_x, e.x0, e.x1});
        max_x = std::max({max_x, e.x0, e.x1});
        min_y = std::min({min_y, e.y0, e.y1});
        max_y = std::max({max_y, e.y0, e.y1});
    }

    return rasterize_edges(edges, min_x, min_y, max_x, max_y, advance);
}

// ---------------------------------------------------------------------------
// FontAtlas 动态图集实现
// ---------------------------------------------------------------------------
FontAtlas::FontAtlas() {
    clear_atlas_buffer();
}

void FontAtlas::clear_atlas_buffer() {
    rgba8_.assign(static_cast<usize>(kAtlasSize) * static_cast<usize>(kAtlasSize) * 4u, 0u);
    for (usize i = 0; i < rgba8_.size(); i += 4u) {
        rgba8_[i + 0u] = 255;
        rgba8_[i + 1u] = 255;
        rgba8_[i + 2u] = 255;
        rgba8_[i + 3u] = 0;
    }
    pack_x_ = 1u;
    pack_y_ = 1u;
    shelf_height_ = 0u;
    cache_.clear();
    ++atlas_version_;
}

void FontAtlas::reset() {
    clear_atlas_buffer();
}

Status FontAtlas::load_truetype_bytes(
    std::vector<byte> font_bytes,
    f32 default_pixel_size,
    u32 font_index) {
    TrueTypeFont new_font;
    if (auto st = new_font.load(std::move(font_bytes), font_index); !st) {
        return st;
    }
    ttf_ = std::move(new_font);
    default_pixel_size_ = std::clamp(default_pixel_size, 8.0f, 96.0f);
    font_source_ = "memory_truetype";
    clear_atlas_buffer();
    return ok();
}

Status FontAtlas::load_truetype_file(
    const std::filesystem::path& path,
    f32 default_pixel_size,
    u32 font_index) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        return err(ErrorCode::NotFound, std::format("无法打开字体文件: {}", path.string()));
    }
    const auto sz = ifs.tellg();
    if (sz <= 0) {
        return err(ErrorCode::InvalidArgument, "字体文件为空");
    }
    std::vector<byte> bytes(static_cast<usize>(sz));
    ifs.seekg(0, std::ios::beg);
    if (!ifs.read(reinterpret_cast<char*>(bytes.data()), sz)) {
        return err(ErrorCode::IoError, "读取字体文件失败");
    }
    if (auto st = load_truetype_bytes(std::move(bytes), default_pixel_size, font_index); !st) {
        return st;
    }
    font_source_ = path.string();
    return ok();
}

Status FontAtlas::load_truetype_vfs(
    const io::VirtualFileSystem& vfs,
    std::string_view virtual_path,
    f32 default_pixel_size,
    u32 font_index) {
    auto bytes_res = vfs.read_bytes(virtual_path);
    if (!bytes_res) {
        return std::unexpected(bytes_res.error());
    }
    if (auto st = load_truetype_bytes(std::move(*bytes_res), default_pixel_size, font_index); !st) {
        return st;
    }
    font_source_ = std::string{virtual_path};
    return ok();
}

void FontAtlas::load_system_default(f32 default_pixel_size) {
    default_pixel_size_ = std::clamp(default_pixel_size, 8.0f, 96.0f);

    static constexpr std::array<std::string_view, 12> kCandidates = {
        // Windows（优先微软雅黑 / 等线 / 黑体 / Segoe UI）
        "C:/Windows/Fonts/msyh.ttc",
        "C:/Windows/Fonts/Deng.ttf",
        "C:/Windows/Fonts/simhei.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
        // macOS
        "/System/Library/Fonts/STHeiti Medium.ttc",
        "/System/Library/Fonts/PingFang.ttc",
        "/Library/Fonts/Arial Unicode.ttf",
        "/System/Library/Fonts/Supplemental/Arial.ttf",
        // Linux
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansSC-Regular.ttf",
        "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    };

    for (std::string_view path_sv : kCandidates) {
        const std::filesystem::path p{path_sv};
        if (std::filesystem::exists(p)) {
            if (load_truetype_file(p, default_pixel_size_, 0)) {
                return;
            }
        }
    }

    // 无系统 TrueType 字体时回退至内置 8x8 ASCII 位图字体
    ttf_.clear();
    font_source_ = "builtin_8x8";
    clear_atlas_buffer();
}

LineMetrics FontAtlas::line_metrics(f32 pixel_size) const noexcept {
    const f32 px = pixel_size > 0.0f ? pixel_size : default_pixel_size_;
    if (ttf_.is_loaded()) {
        return ttf_.line_metrics(px);
    }
    return {px * 0.85f, -px * 0.15f, px * 0.15f, px * 1.15f};
}

bool FontAtlas::pack_bitmap(
    u32 w,
    u32 h,
    std::span<const u8> alpha,
    math::Vec2& out_uv0,
    math::Vec2& out_uv1) {
    if (w == 0 || h == 0 || w + 2u >= kAtlasSize || h + 2u >= kAtlasSize) {
        return false;
    }

    if (pack_x_ + w + 1u >= kAtlasSize) {
        pack_x_ = 1u;
        pack_y_ += shelf_height_ + 1u;
        shelf_height_ = 0u;
    }
    if (pack_y_ + h + 1u >= kAtlasSize) {
        // 图集已满时清空并重排，避免无界内存增长
        return false;
    }

    const u32 ox = pack_x_;
    const u32 oy = pack_y_;
    for (u32 y = 0; y < h; ++y) {
        const u8* src_row = alpha.data() + static_cast<usize>(y) * static_cast<usize>(w);
        u8* dst_row = rgba8_.data() + (static_cast<usize>(oy + y) * kAtlasSize + ox) * 4u;
        for (u32 x = 0; x < w; ++x) {
            dst_row[x * 4u + 3u] = src_row[x];
        }
    }

    constexpr f32 kInv = 1.0f / static_cast<f32>(kAtlasSize);
    out_uv0 = {static_cast<f32>(ox) * kInv, static_cast<f32>(oy) * kInv};
    out_uv1 = {static_cast<f32>(ox + w) * kInv, static_cast<f32>(oy + h) * kInv};

    pack_x_ += w + 1u;
    shelf_height_ = std::max(shelf_height_, h);
    ++atlas_version_;
    return true;
}

const GlyphMetrics& FontAtlas::get_glyph(char32_t codepoint, f32 pixel_size) {
    const f32 px = pixel_size > 0.0f ? pixel_size : default_pixel_size_;
    const u32 px_int = static_cast<u32>(std::clamp(std::lround(px), 8l, 96l));
    const GlyphKey key{codepoint, px_int};

    if (const auto it = cache_.find(key); it != cache_.end()) {
        return it->second;
    }

    GlyphMetrics m{};
    m.codepoint = codepoint;

    if (ttf_.is_loaded()) {
        const RasterizedGlyph rg = ttf_.rasterize_glyph(codepoint, static_cast<f32>(px_int));
        m.advance_x = rg.advance_x;
        m.bearing_x = rg.bearing_x;
        m.bearing_y = rg.bearing_y;
        m.width = static_cast<f32>(rg.width);
        m.height = static_cast<f32>(rg.height);

        if (rg.width > 0 && rg.height > 0) {
            math::Vec2 uv0{};
            math::Vec2 uv1{};
            if (pack_bitmap(rg.width, rg.height, rg.alpha, uv0, uv1)) {
                m.uv_min = uv0;
                m.uv_max = uv1;
                m.has_bitmap = true;
            }
        }
    } else {
        // 内置 8x8 ASCII 兜底
        const char32_t safe_cp = (codepoint >= 32 && codepoint <= 126) ? codepoint : U'?';
        const auto& rows = kFallbackFont8x8[static_cast<usize>(safe_cp - 32)];
        std::array<u8, 64> alpha{};
        bool any_ink = false;
        for (u32 y = 0; y < 8u; ++y) {
            for (u32 x = 0; x < 8u; ++x) {
                const bool on = (rows[y] & static_cast<u8>(0x80u >> x)) != 0u;
                alpha[y * 8u + x] = on ? 255u : 0u;
                any_ink = any_ink || on;
            }
        }
        const f32 scale = static_cast<f32>(px_int) / 8.0f;
        m.advance_x = static_cast<f32>(px_int);
        m.bearing_x = 0.0f;
        m.bearing_y = static_cast<f32>(px_int) * 0.85f;
        m.width = 8.0f * scale;
        m.height = 8.0f * scale;
        if (any_ink) {
            math::Vec2 uv0{};
            math::Vec2 uv1{};
            if (pack_bitmap(8u, 8u, alpha, uv0, uv1)) {
                m.uv_min = uv0;
                m.uv_max = uv1;
                m.has_bitmap = true;
            }
        }
    }

    auto [it, inserted] = cache_.emplace(key, m);
    (void)inserted;
    return it->second;
}

math::Vec2 FontAtlas::measure_text(std::string_view utf8, f32 pixel_size) {
    if (utf8.empty()) {
        return math::Vec2::zero();
    }
    const f32 px = pixel_size > 0.0f ? pixel_size : default_pixel_size_;
    const LineMetrics lm = line_metrics(px);
    f32 line_w = 0.0f;
    f32 max_w = 0.0f;
    u32 lines = 1u;

    auto u32_res = text::utf8::to_utf32(utf8);
    if (!u32_res) {
        for (char ch : utf8) {
            if (ch == '\n') {
                max_w = std::max(max_w, line_w);
                line_w = 0.0f;
                ++lines;
            } else {
                line_w += get_glyph(static_cast<char32_t>(static_cast<u8>(ch)), px).advance_x;
            }
        }
    } else {
        for (char32_t cp : *u32_res) {
            if (cp == U'\n') {
                max_w = std::max(max_w, line_w);
                line_w = 0.0f;
                ++lines;
            } else if (cp == U'\r') {
                continue;
            } else {
                line_w += get_glyph(cp, px).advance_x;
            }
        }
    }
    max_w = std::max(max_w, line_w);
    return {max_w, static_cast<f32>(lines) * lm.line_height};
}

} // namespace vx::ui
