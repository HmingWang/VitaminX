import std;
import vx.core;
import vx.platform;
import vx.test;

namespace {

const vx::test::TestRegistrar t_input{"platform", "input_state_edges", [] {
    vx::platform::InputState input;
    input.begin_frame();
    input.on_key(vx::platform::KeyCode::Space, true);
    vx::test::expect_true(input.is_key_down(vx::platform::KeyCode::Space));
    vx::test::expect_true(input.is_key_pressed(vx::platform::KeyCode::Space));
    vx::test::expect_false(input.is_key_released(vx::platform::KeyCode::Space));

    // 下一帧保持按下状态时 pressed 应清空，down 仍为 true
    input.begin_frame();
    vx::test::expect_true(input.is_key_down(vx::platform::KeyCode::Space));
    vx::test::expect_false(input.is_key_pressed(vx::platform::KeyCode::Space));

    input.on_key(vx::platform::KeyCode::Space, false);
    vx::test::expect_false(input.is_key_down(vx::platform::KeyCode::Space));
    vx::test::expect_true(input.is_key_released(vx::platform::KeyCode::Space));

    input.on_mouse_move({100.0f, 200.0f}, {5.0f, -3.0f});
    vx::test::expect_near(input.mouse_position().x, 100.0);
    vx::test::expect_near(input.mouse_delta().y, -3.0);
}};

const vx::test::TestRegistrar t_window{"platform", "headless_window_lifecycle", [] {
    auto win = vx::platform::create_window({
        .title = "测试窗口",
        .width = 800,
        .height = 600,
        .backend = vx::platform::WindowBackend::Headless,
    });
    vx::test::require_true(win.has_value());
    vx::test::expect_eq((*win)->size().x, vx::u32{800});
    vx::test::expect_eq((*win)->framebuffer_size().y, vx::u32{600});
    vx::test::expect_false((*win)->should_close());

    bool closed_event = false;
    auto sub = (*win)->events().subscribe_scoped<vx::platform::WindowCloseEvent>(
        [&](const vx::platform::WindowCloseEvent&) { closed_event = true; });
    (*win)->request_close();
    vx::test::expect_true((*win)->should_close());
    vx::test::expect_true(closed_event);
}};

const vx::test::TestRegistrar t_glfw_query{"platform", "glfw_backend_query", [] {
    const bool has_glfw = vx::platform::has_glfw_backend();
#if defined(_WIN32)
    vx::test::expect_true(has_glfw);
#else
    (void)has_glfw;
#endif
}};

} // namespace
