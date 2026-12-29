import std;
import vx.core;
import vx.math;
import vx.text;
import vx.ui;
import vx.test;

namespace {

using namespace vx;

const test::TestRegistrar kLayoutCursorNesting{"ui", "layout_rect_and_cursor_nesting", [] {
    const ui::Rect outer{10.0f, 20.0f, 200.0f, 150.0f};
    test::expect_true(outer.contains({50.0f, 60.0f}));
    test::expect_true(!outer.contains({5.0f, 60.0f}));
    const ui::Rect inner = outer.inset(10.0f);
    test::expect_near(inner.x, 20.0f, 1e-4);
    test::expect_near(inner.w, 180.0f, 1e-4);

    ui::LayoutCursor cursor;
    cursor.reset(inner, 6.0f);
    const ui::Rect r1 = cursor.allocate(0.0f, 24.0f);
    test::expect_near(r1.y, 30.0f, 1e-4);
    test::expect_near(r1.w, 180.0f, 1e-4);

    cursor.begin_horizontal(28.0f, 8.0f);
    const ui::Rect h1 = cursor.allocate(60.0f, 28.0f);
    const ui::Rect h2 = cursor.allocate(70.0f, 28.0f);
    cursor.end();
    test::expect_near(h1.x, 20.0f, 1e-4);
    test::expect_near(h2.x, 88.0f, 1e-4);
    test::expect_near(cursor.cursor_y(), 30.0f + 24.0f + 6.0f + 28.0f + 6.0f, 1e-4);
}};

const test::TestRegistrar kFontAtlasSystemCjkAndFallback{"ui", "font_atlas_cjk_truetype_and_fallback", [] {
    // 1) 系统字体探测：在包含 CJK 字体的环境中验证中文 TrueType 光栅化
    ui::FontAtlas atlas;
    atlas.load_system_default(20.0f);
    const u64 ver_before = atlas.atlas_version();

    const std::u32string samples = U"你好中文引擎A0";
    for (char32_t cp : samples) {
        const auto& g = atlas.get_glyph(cp, 20.0f);
        test::expect_true(g.advance_x > 0.0f);
        test::expect_true(g.has_bitmap);
        test::expect_true(g.width > 0.0f && g.height > 0.0f);
        test::expect_true(g.uv_max.x > g.uv_min.x);
        test::expect_true(g.uv_max.y > g.uv_min.y);
    }
    test::expect_true(atlas.atlas_version() > ver_before);

    const auto measured = atlas.measure_text("你好，VitaminX！", 20.0f);
    test::expect_true(measured.x > 60.0f);
    test::expect_true(measured.y >= 20.0f);

    // 校验图集中存在抗锯齿非零 Alpha 像素
    bool has_ink = false;
    const auto raw = atlas.rgba8_bytes();
    for (usize i = 3; i < raw.size(); i += 4) {
        if (std::to_integer<u8>(raw[i]) > 128u) {
            has_ink = true;
            break;
        }
    }
    test::expect_true(has_ink);

    // 2) 未加载字体时的内置 8x8 ASCII 兜底
    ui::FontAtlas fallback_atlas;
    test::expect_true(!fallback_atlas.is_truetype_loaded());
    const auto& ga = fallback_atlas.get_glyph(U'A', 16.0f);
    test::expect_true(ga.has_bitmap);
    test::expect_true(ga.advance_x > 0.0f);
}};

} // namespace
