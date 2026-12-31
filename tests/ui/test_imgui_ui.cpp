import std;
import vx.core;
import vx.math;
import vx.platform;
import vx.ui;
import vx.test;

namespace {

using namespace vx;

const test::TestRegistrar kEditorLayout{"ui", "editor_docking_and_reset", [] {
    ui::UiContext ui;
    test::expect_ok(ui.initialize(11.0f));
    ui.set_ini_filename({});
    ui.apply_editor_theme();
    platform::InputState input;
    math::Vec2 viewport{}, hierarchy{}, inspector{}, assets{};
    math::Vec3 position{1.0f, 2.0f, 3.0f};
    for (int frame = 0; frame < 6; ++frame) {
        // 高分屏只提高光栅化密度，编辑器控件的逻辑高度应保持一致。
        const float scale = frame < 3 ? 1.0f : 2.0f;
        ui.begin_frame(input, {1280.0f, 720.0f}, 1.0f / 60.0f, scale);
        ui.setup_default_editor_docking(ui.dockspace_over_viewport(), "场景", "视口", "属性",
                                        "资产", "控制台", "环境", "性能", frame == 3);
        auto panel = [&](std::string_view name, math::Vec2& origin) {
            if (ui.begin_window(name)) {
                origin = ui.cursor_screen_pos();
                if (name == "属性") ui.drag_float3("位置", position);
                if (name == "视口") {
                    ui.tool_button("移动", true);
                    test::expect_near(ui.calc_text_size("移动").y, 11.0);
                    test::expect_near(ui.cursor_screen_pos().y - origin.y, 20.0);
                }
                ui.end_window();
            }
        };
        panel("场景", hierarchy);
        panel("视口", viewport);
        panel("属性", inspector);
        panel("资产", assets);
        ui.end_frame();
        if (frame == 2 || frame == 5) {
            test::expect_gt(hierarchy.x, viewport.x + 640.0f);
            test::expect_gt(inspector.y, hierarchy.y);
            test::expect_gt(assets.y, viewport.y);
            test::expect_eq(inspector.x, hierarchy.x);
            test::expect_eq(assets.x, viewport.x);
        }
    }
}};

const test::TestRegistrar kImGuiInitAndTextureOps{"ui", "imgui_init_and_dynamic_texture_ops", [] {
    ui::UiContext ui;
    test::expect_ok(ui.initialize(15.0f));
    test::expect_true(ui.is_initialized());
    test::expect_true(ui.raw_imgui_context() != nullptr);

    platform::InputState input;
    ui.begin_frame(input, {1280.0f, 720.0f}, 1.0f / 60.0f, 1.0f);
    if (ui.begin_window("中文测试面板", {20.0f, 20.0f}, {320.0f, 240.0f})) {
        ui.heading("VitaminX 引擎");
        ui.label("你好，Dear ImGui 1.93 动态中文字体！");
        ui.separator();
        ui.progress_bar(0.65f, "65%");
        ui.end_window();
    }
    ui.end_frame();

    const auto ops = ui.take_texture_ops();
    test::expect_true(!ops.empty());
    bool found_create = false;
    for (const auto& op : ops) {
        if (op.kind == ui::UiTextureOpKind::Create) {
            found_create = true;
            test::expect_true(op.texture_id != 0);
            test::expect_gt(op.width, 0u);
            test::expect_gt(op.height, 0u);
            test::expect_eq(op.rgba8_pixels.size(), static_cast<usize>(op.width) * static_cast<usize>(op.height) * 4u);
        }
    }
    test::expect_true(found_create);

    const auto& dl = ui.draw_data();
    test::expect_true(!dl.empty());
    test::expect_ge(ui.stats().window_count, 1u);
    test::expect_gt(ui.stats().draw_cmd_count, 0u);
    test::expect_gt(ui.stats().vertex_count, 0u);
    test::expect_gt(ui.stats().index_count, 0u);

    ui.shutdown();
    test::expect_true(!ui.is_initialized());
}};

const test::TestRegistrar kImGuiWidgetInteraction{"ui", "imgui_widgets_mouse_and_utf8_input", [] {
    ui::UiContext ui;
    test::expect_ok(ui.initialize(15.0f));
    platform::InputState input;

    bool checked = false;
    bool toggled = false;
    f32 slider_val = 2.0f;
    std::string text = "初始";
    u32 clicks = 0;

    auto run_frame = [&]() {
        ui.begin_frame(input, {1280.0f, 720.0f}, 1.0f / 60.0f, 1.0f);
        if (ui.begin_window("交互测试", {100.0f, 100.0f}, {360.0f, 320.0f})) {
            if (ui.button("确定按钮", {200.0f, 28.0f})) {
                ++clicks;
            }
            ui.checkbox("启用特效", checked);
            ui.toggle_switch("胶囊开关", toggled);
            ui.slider_float("音量", slider_val, 0.0f, 10.0f);
            ui.text_input("名称", text);
            if (ui.collapsing_header("高级设置", true)) {
                ui.label("子项内容");
            }
            ui.end_window();
        }
        ui.end_frame();
        (void)ui.take_texture_ops();
    };

    // 先预热一帧让 ImGui 完成窗口布局与位置确立
    input.begin_frame();
    run_frame();

    // 鼠标移动到窗口内部按钮位置，验证 WantCaptureMouse 捕获与按钮点击
    input.begin_frame();
    input.on_mouse_move({150.0f, 145.0f}, {});
    run_frame();
    test::expect_true(ui.wants_capture_mouse());

    input.begin_frame();
    input.on_mouse_button(platform::MouseButton::Left, true);
    run_frame();
    input.begin_frame();
    input.on_mouse_button(platform::MouseButton::Left, false);
    run_frame();
    test::expect_eq(clicks, 1u);

    // 鼠标移动到窗口外空白区域时不应继续捕获鼠标
    input.begin_frame();
    input.on_mouse_move({900.0f, 600.0f}, {});
    run_frame();
    test::expect_true(!ui.wants_capture_mouse());
}};

const test::TestRegistrar kTreeViewReset{"ui", "tree_reset_clears_manual_expansion", [] {
    ui::UiContext ui;
    test::expect_ok(ui.initialize(15.0f));
    ui.set_ini_filename({});
    platform::InputState input;
    math::Vec2 arrow{};
    auto frame = [&](bool reset, bool default_open) {
        bool opened = false;
        ui.begin_frame(input, {800.0f, 600.0f}, 1.0f / 60.0f, 1.0f);
        if (ui.begin_window("场景层级树", {40.0f, 40.0f}, {280.0f, 240.0f})) {
            if (ui.begin_child("tree", {}, false)) {
                if (reset) ui.reset_tree_view();
                const auto row = ui.cursor_screen_pos();
                arrow = {row.x + 7.0f, row.y + 7.0f};
                opened = ui.tree_node_ex("地图地形", false, false, default_open);
                if (opened) ui.tree_pop();
                ui.end_child();
            }
            ui.end_window();
        }
        ui.end_frame();
        (void)ui.take_texture_ops();
        return opened;
    };

    input.begin_frame();
    frame(false, true);
    input.begin_frame();
    test::expect_false(frame(true, false));
    // 手动展开后，即使默认值仍是折叠，节点也应保持展开，直到再次全部收起。
    input.begin_frame();
    input.on_mouse_move(arrow, {});
    frame(false, false);
    input.begin_frame();
    input.on_mouse_button(platform::MouseButton::Left, true);
    frame(false, false);
    input.begin_frame();
    input.on_mouse_button(platform::MouseButton::Left, false);
    test::expect_true(frame(false, false));
    input.begin_frame();
    test::expect_false(frame(true, false));
    input.begin_frame();
    test::expect_true(frame(true, true));
}};

const test::TestRegistrar kImGuiClippedChildWindow{"ui", "imgui_clipped_child_window_does_not_assert", [] {
    ui::UiContext ui;
    test::expect_ok(ui.initialize(15.0f));
    platform::InputState input;

    bool saw_visible = false;
    bool saw_clipped = false;

    for (int frame = 0; frame < 2; ++frame) {
        input.begin_frame();
        ui.begin_frame(input, {1280.0f, 720.0f}, 1.0f / 60.0f, 1.0f);
        if (ui.begin_window("裁剪子窗口测试", {40.0f, 40.0f}, {260.0f, 120.0f})) {
            // 位于窗口顶部的可见子窗口应返回 true 并正常配对 end_child()
            if (ui.begin_child("visible_child", {0.0f, 36.0f}, true)) {
                saw_visible = true;
                ui.label("visible item");
                ui.end_child();
            }

            // 填充足够多行将光标推到窗口裁剪区之外
            for (int i = 0; i < 30; ++i) {
                ui.label(std::format("占位行 {}", i));
            }

            // 被滚动裁剪的 child 窗口会触发 BeginChild 返回 false，内部必须补调 EndChild()
            if (ui.begin_child("anim_clip_list", {0.0f, 150.0f}, true)) {
                ui.label("item");
                ui.end_child();
            } else {
                saw_clipped = true;
            }
            ui.end_window();
        }
        ui.end_frame();
        (void)ui.take_texture_ops();
    }

    test::expect_true(saw_visible);
    test::expect_true(saw_clipped);
}};

} // namespace
