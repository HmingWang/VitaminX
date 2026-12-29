import std;
import vx.core;
import vx.math;
import vx.platform;
import vx.ui;
import vx.test;

namespace {

using namespace vx;

const test::TestRegistrar kWidgetsInteraction{"ui", "widgets_click_checkbox_slider_text_drag", [] {
    ui::UiContext ui;
    ui.font().load_system_default(18.0f);
    platform::InputState input;

    bool win_open = true;
    bool checked = false;
    f32 slider_val = 0.0f;
    std::string text = "初始";
    u32 clicks = 0;

    auto run_frame = [&]() {
        ui.begin_frame(input, {1280.0f, 720.0f}, 1.0f / 60.0f);
        if (ui.begin_window("测试窗口", {100.0f, 100.0f}, {320.0f, 260.0f}, &win_open)) {
            if (ui.button("确定按钮", {200.0f, 26.0f})) {
                ++clicks;
            }
            ui.checkbox("启用特效", checked);
            ui.slider_float("音量", slider_val, 0.0f, 10.0f);
            ui.text_input("名称", text);
            ui.end_window();
        }
        ui.end_frame();
    };

    // 布局参数：win=(100,100), title_h=30, pad=10, spacing=6, widget_h=26
    // content starts at (110, 140), width=300
    // button: (110, 140, 200, 26)
    // checkbox: (110, 172, 300, 26)
    // slider: (110, 204, 300, 26), label_w=min(132, 130)=130 -> track=(240, 206, 170, 22)
    // text_input: (110, 236, 300, 26), label_w=min(108, 110)=108 -> box=(218, 236, 192, 26)

    // 1) 点击按钮
    input.begin_frame();
    input.on_mouse_move({150.0f, 150.0f}, {});
    input.on_mouse_button(platform::MouseButton::Left, true);
    run_frame();
    test::expect_true(ui.wants_capture_mouse());
    input.begin_frame();
    input.on_mouse_button(platform::MouseButton::Left, false);
    run_frame();
    test::expect_eq(clicks, 1u);

    // 2) 切换复选框
    input.begin_frame();
    input.on_mouse_move({150.0f, 182.0f}, {});
    input.on_mouse_button(platform::MouseButton::Left, true);
    run_frame();
    input.begin_frame();
    input.on_mouse_button(platform::MouseButton::Left, false);
    run_frame();
    test::expect_true(checked);

    // 3) 拖拽滑块至中点（track.x=240, track.w=170 -> center=325）
    input.begin_frame();
    input.on_mouse_move({325.0f, 216.0f}, {});
    input.on_mouse_button(platform::MouseButton::Left, true);
    run_frame();
    test::expect_near(slider_val, 5.0, 0.15);
    input.begin_frame();
    input.on_mouse_button(platform::MouseButton::Left, false);
    run_frame();

    // 4) 点击文本框并输入中文 UTF-8 + 按码点退格
    input.begin_frame();
    input.on_mouse_move({260.0f, 248.0f}, {});
    input.on_mouse_button(platform::MouseButton::Left, true);
    run_frame();
    input.begin_frame();
    input.on_mouse_button(platform::MouseButton::Left, false);
    run_frame();
    test::expect_true(ui.wants_capture_keyboard());

    input.begin_frame();
    input.on_text_input("中文");
    run_frame();
    test::expect_eq(text, std::string{"初始中文"});

    input.begin_frame();
    input.on_key(platform::KeyCode::Backspace, true);
    run_frame();
    test::expect_eq(text, std::string{"初始中"});

    // 5) 拖拽标题栏移动窗口
    input.begin_frame();
    input.on_key(platform::KeyCode::Backspace, false);
    input.on_key(platform::KeyCode::Escape, true);
    input.on_mouse_move({220.0f, 114.0f}, {});
    input.on_mouse_button(platform::MouseButton::Left, true);
    run_frame();
    input.begin_frame();
    input.on_mouse_move({270.0f, 154.0f}, {50.0f, 40.0f});
    run_frame();
    input.begin_frame();
    input.on_mouse_button(platform::MouseButton::Left, false);
    run_frame();
    test::expect_true(!ui.wants_capture_keyboard());
    test::expect_true(ui.stats().text_glyphs > 10u);
    test::expect_true(ui.stats().quad_count > 20u);
}};

} // namespace
