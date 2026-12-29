import std;
import vx.core;
import vx.math;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

class OverlayTestApp final : public Application {
protected:
    Status on_init() override {
        const auto e = scene().spawn("hud_target")
                           .with_position({1.5f, 2.5f, -3.0f})
                           .with<PointLightComponent>(PointLightComponent{
                               .intensity = 4.2f,
                               .range = 12.0f,
                           })
                           .entity();
        set_inspected_entity(e);
        return ok();
    }
};

const test::TestRegistrar kBuiltinFontAtlas{"tools", "overlay_builtin_font_atlas", [] {
    const ImageData atlas = make_builtin_font_atlas();
    test::expect_eq(atlas.width, 160u);
    test::expect_eq(atlas.height, 60u);
    test::expect_eq(atlas.rgba8.size(), 160u * 60u * 4u);

    auto count_opaque_in_glyph = [&](char ch) {
        const u32 idx = static_cast<u32>(static_cast<u8>(ch) - 32u);
        const u32 col = idx % 16u;
        const u32 row = idx / 16u;
        const u32 ox = col * 10u + 1u;
        const u32 oy = row * 10u + 1u;
        u32 opaque = 0;
        for (u32 y = 0; y < 8u; ++y) {
            for (u32 x = 0; x < 8u; ++x) {
                const usize px = ((static_cast<usize>(oy + y) * 160u) + static_cast<usize>(ox + x)) * 4u;
                if (atlas.rgba8[px + 3] == 255u) {
                    ++opaque;
                }
            }
        }
        return opaque;
    };

    test::expect_eq(count_opaque_in_glyph(' '), 0u);
    test::expect_true(count_opaque_in_glyph('A') > 15u);
    test::expect_true(count_opaque_in_glyph('0') > 15u);
}};

const test::TestRegistrar kScreenProjectionOrientation{"tools", "renderer2d_screen_projection_vulkan_orientation", [] {
    const auto proj = Renderer2D::screen_projection(1280.0f, 720.0f);
    const auto top_left = proj * math::Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    const auto bottom_right = proj * math::Vec4{1280.0f, 720.0f, 0.0f, 1.0f};
    const auto upper = proj * math::Vec4{100.0f, 10.0f, 0.0f, 1.0f};
    const auto lower = proj * math::Vec4{100.0f, 26.0f, 0.0f, 1.0f};

    // Vulkan NDC 中 y = -1 为屏幕顶部，y = +1 为屏幕底部
    test::expect_near(top_left.x, -1.0, 1e-5);
    test::expect_near(top_left.y, -1.0, 1e-5);
    test::expect_near(bottom_right.x, 1.0, 1e-5);
    test::expect_near(bottom_right.y, 1.0, 1e-5);
    test::expect_true(upper.y < lower.y);
}};

const test::TestRegistrar kOverlayHudRendering{"tools", "overlay_hud_rendering_in_application", [] {
    OverlayTestApp app;
    test::expect_ok(app.initialize({
        .app_name = "OverlayHudTest",
        .window_width = 1280,
        .window_height = 720,
        .headless = true,
        .backend = RendererBackend::Null,
        .overlay = {
            .show_perf_hud = true,
            .show_inspector_hud = true,
            .text_scale = 1.5f,
            .max_profiler_rows = 4,
        },
        .max_frames = 5,
    }));

    while (!app.should_quit()) {
        test::expect_ok(app.step_frame());
    }

    const auto& hud = app.last_overlay_stats();
    test::expect_ge(hud.panel_count, 2u);
    test::expect_gt(hud.text_chars, 50u);
    test::expect_ge(hud.bar_count, 1u);
    test::expect_gt(app.last_render_stats().sprite_count, 50u);
    app.shutdown();
}};

class UiInspectorTestApp final : public Application {
public:
    ecs::Entity target{ecs::Entity::invalid()};

protected:
    Status on_init() override {
        target = scene().spawn("测试光源")
                     .with_position({1.0f, 2.0f, 3.0f})
                     .with<PointLightComponent>(PointLightComponent{.intensity = 5.0f, .range = 12.0f})
                     .entity();
        candidates_ = {target};
        set_inspected_entity(target);
        return ok();
    }

    void on_ui(vx::ui::UiContext& ui_ctx) override {
        vx::ecs::Entity sel = inspected_entity();
        ReflectInspector::draw_ui(ui_ctx, scene(), sel, candidates_);
        set_inspected_entity(sel);
    }

private:
    std::vector<ecs::Entity> candidates_{};
};

const test::TestRegistrar kApplicationUiAndInspector{"tools", "application_ui_and_inspector_widget", [] {
    UiInspectorTestApp app;
    test::expect_ok(app.initialize({
        .app_name = "UiInspectorTest",
        .window_width = 1280,
        .window_height = 720,
        .headless = true,
        .backend = RendererBackend::Null,
        .enable_ui = true,
        .max_frames = 3,
    }));
    test::expect_ok(app.step_frame());
    test::expect_ge(app.ui().stats().window_count, 1u);
    test::expect_gt(app.ui().stats().text_glyphs, 10u);
    test::expect_gt(app.last_render_stats().sprite_count, 10u);
    app.shutdown();
}};

} // namespace
