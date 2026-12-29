// ============================================================================
// 模块分区：vx.ui:font（纯 C++23 TrueType 中文字体解析与动态图集）
// 功能：基于 vx.io:binary 实现零外部依赖的 SFNT/TTC 容器解析（支持 head/hhea/
//       maxp/cmap Format 4&12/hmtx/loca/glyf）、简单与复合字形轮廓提取、
//       De Casteljau 二次贝塞尔展平、4x 垂直超采样非零环绕光栅化，以及
//       1024x1024 RGBA8 动态行排布字形缓存图集（支持系统 CJK 字体自动探测与
//       内置 8x8 ASCII 位图兜底）。
// 核心接口：
//   GlyphMetrics, RasterizedGlyph, LineMetrics
//   TrueTypeFont（load/has_glyph/measure_line/rasterize_glyph/font_count）
//   FontAtlas（load_truetype_*/load_system_default/get_glyph/measure_text/rgba8/atlas_version）
// 依赖：vx.core, vx.text, vx.math, vx.io
// 用法：
//   import vx.ui;
//   vx::ui::FontAtlas atlas;
//   atlas.load_system_default(18.0f);
//   const auto& g = atlas.get_glyph(U'中', 18.0f);
//   auto size = atlas.measure_text("你好世界", 18.0f);
// ============================================================================
export module vx.ui:font;

import std;
import vx.core;
import vx.math;
import vx.io;

export namespace vx::ui {

// 图集内单字形度量与 UV 信息
struct GlyphMetrics {
    char32_t codepoint{0};
    f32 advance_x{0.0f};
    f32 bearing_x{0.0f};
    f32 bearing_y{0.0f};
    f32 width{0.0f};
    f32 height{0.0f};
    math::Vec2 uv_min{0.0f, 0.0f};
    math::Vec2 uv_max{0.0f, 0.0f};
    bool has_bitmap{false};
};

// CPU 光栅化后的单字形灰度位图
struct RasterizedGlyph {
    u32 width{0};
    u32 height{0};
    f32 bearing_x{0.0f};
    f32 bearing_y{0.0f};
    f32 advance_x{0.0f};
    std::vector<u8> alpha{};
};

// 行高度量信息（逻辑像素）
struct LineMetrics {
    f32 ascent{14.0f};
    f32 descent{-4.0f};
    f32 line_gap{2.0f};
    f32 line_height{20.0f};
};

// 纯 C++23 TrueType (.ttf / .ttc) 轮廓解析与抗锯齿光栅化器
class TrueTypeFont {
public:
    TrueTypeFont();
    ~TrueTypeFont();

    TrueTypeFont(const TrueTypeFont&) = delete;
    TrueTypeFont& operator=(const TrueTypeFont&) = delete;
    TrueTypeFont(TrueTypeFont&&) noexcept;
    TrueTypeFont& operator=(TrueTypeFont&&) noexcept;

    // 从内存字节解析 TrueType 字体（ttc 时按 font_index 选取子字体）
    Status load(std::vector<byte> font_bytes, u32 font_index = 0);
    bool is_loaded() const noexcept { return loaded_; }
    void clear() noexcept;

    u16 units_per_em() const noexcept { return units_per_em_; }
    u32 glyph_count() const noexcept { return num_glyphs_; }

    // 字符到字形索引映射（优先 Format 12，次选 Format 4）
    u32 find_glyph_index(char32_t codepoint) const noexcept;
    bool has_glyph(char32_t codepoint) const noexcept { return find_glyph_index(codepoint) != 0; }

    // 返回指定像素字号下的行高信息
    LineMetrics line_metrics(f32 pixel_size) const noexcept;

    // 光栅化指定码点（4x 垂直超采样非零环绕规则抗锯齿）
    RasterizedGlyph rasterize_glyph(char32_t codepoint, f32 pixel_size) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    bool loaded_{false};
    u16 units_per_em_{1000};
    u32 num_glyphs_{0};
};

// 1024x1024 RGBA8 动态行排布字形图集（无系统字体时自动回退内置 8x8 ASCII）
class FontAtlas : public NonMovable {
public:
    static constexpr u32 kAtlasSize = 1024;

    FontAtlas();

    // 加载指定内存/本地文件/VFS TrueType 字体
    Status load_truetype_bytes(
        std::vector<byte> font_bytes,
        f32 default_pixel_size = 18.0f,
        u32 font_index = 0);
    Status load_truetype_file(
        const std::filesystem::path& path,
        f32 default_pixel_size = 18.0f,
        u32 font_index = 0);
    Status load_truetype_vfs(
        const io::VirtualFileSystem& vfs,
        std::string_view virtual_path,
        f32 default_pixel_size = 18.0f,
        u32 font_index = 0);

    // 跨平台自动探测并加载系统中文字体（失败时回退内置 8x8 位图字体）
    void load_system_default(f32 default_pixel_size = 18.0f);

    bool is_truetype_loaded() const noexcept { return ttf_.is_loaded(); }
    f32 default_pixel_size() const noexcept { return default_pixel_size_; }
    std::string_view font_source() const noexcept { return font_source_; }

    // 返回行度量（默认使用 default_pixel_size）
    LineMetrics line_metrics(f32 pixel_size = 0.0f) const noexcept;

    // 按需光栅化并缓存指定码点与字号的字形度量
    const GlyphMetrics& get_glyph(char32_t codepoint, f32 pixel_size = 0.0f);

    // 测量 UTF-8 字符串渲染宽高（支持多行 '\n' 与中文全角字形）
    math::Vec2 measure_text(std::string_view utf8, f32 pixel_size = 0.0f);

    // 访问图集 RGBA8 像素与变更版本号（版本号变化时渲染层需重新上传 GPU）
    u32 width() const noexcept { return kAtlasSize; }
    u32 height() const noexcept { return kAtlasSize; }
    std::span<const byte> rgba8_bytes() const noexcept {
        return std::as_bytes(std::span{rgba8_});
    }
    u64 atlas_version() const noexcept { return atlas_version_; }

    // 清空缓存并重置图集
    void reset();

private:
    struct GlyphKey {
        char32_t codepoint{0};
        u32 pixel_size_px{18};
        bool operator==(const GlyphKey&) const noexcept = default;
    };

    struct GlyphKeyHash {
        usize operator()(const GlyphKey& k) const noexcept {
            return static_cast<usize>((static_cast<u64>(k.codepoint) << 16u) ^ k.pixel_size_px);
        }
    };

    void ensure_fallback_initialized();
    bool pack_bitmap(u32 w, u32 h, std::span<const u8> alpha, math::Vec2& out_uv0, math::Vec2& out_uv1);
    void clear_atlas_buffer();

    TrueTypeFont ttf_{};
    f32 default_pixel_size_{18.0f};
    std::string font_source_{"builtin_8x8"};

    std::vector<u8> rgba8_{};
    u32 pack_x_{1};
    u32 pack_y_{1};
    u32 shelf_height_{0};
    u64 atlas_version_{1};
    std::unordered_map<GlyphKey, GlyphMetrics, GlyphKeyHash> cache_{};
};

} // namespace vx::ui
