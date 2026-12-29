import std;
import vx.core;
import vx.math;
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

const vx::test::TestRegistrar t_fullscreen{"platform", "headless_fullscreen_toggle", [] {
    auto win = vx::platform::create_window({
        .title = "全屏测试",
        .width = 640,
        .height = 360,
        .fullscreen = true,
        .backend = vx::platform::WindowBackend::Headless,
    });
    vx::test::require_true(win.has_value());
    vx::test::expect_true((*win)->is_fullscreen());
    (*win)->set_fullscreen(false);
    vx::test::expect_false((*win)->is_fullscreen());
    (*win)->set_fullscreen(true);
    vx::test::expect_true((*win)->is_fullscreen());
}};

const vx::test::TestRegistrar t_gamepad{"platform", "gamepad_state_and_deadzone", [] {
    vx::platform::InputState input;
    std::array<bool, vx::platform::kGamepadButtonCount> buttons{};
    std::array<vx::f32, vx::platform::kGamepadAxisCount> axes{};

    buttons[static_cast<vx::usize>(vx::platform::GamepadButton::A)] = true;
    axes[static_cast<vx::usize>(vx::platform::GamepadAxis::LeftX)] = 0.08f; // 死区内应为 0
    axes[static_cast<vx::usize>(vx::platform::GamepadAxis::LeftY)] = -1.0f;

    input.begin_frame();
    input.update_gamepad(0, true, "Mock Xbox", buttons, axes);
    vx::test::expect_true(input.any_gamepad_connected());
    vx::test::expect_true(input.gamepad(0).is_button_pressed(vx::platform::GamepadButton::A));
    vx::test::expect_true(input.gamepad(0).is_button_down(vx::platform::GamepadButton::A));
    vx::test::expect_near(input.gamepad(0).axis(vx::platform::GamepadAxis::LeftX, 0.15f), 0.0);
    vx::test::expect_near(input.gamepad(0).axis(vx::platform::GamepadAxis::LeftY, 0.15f), -1.0);

    // 下一帧保持按下，pressed 脉冲应清零
    input.begin_frame();
    input.update_gamepad(0, true, "Mock Xbox", buttons, axes);
    vx::test::expect_false(input.gamepad(0).is_button_pressed(vx::platform::GamepadButton::A));
    vx::test::expect_true(input.gamepad(0).is_button_down(vx::platform::GamepadButton::A));

    // 断开连接后所有状态归零
    input.begin_frame();
    input.update_gamepad(0, false, {}, {}, {});
    vx::test::expect_false(input.any_gamepad_connected());
    vx::test::expect_false(input.gamepad(0).is_button_down(vx::platform::GamepadButton::A));
}};

const vx::test::TestRegistrar t_action_map{"platform", "input_action_map_and_axes", [] {
    vx::platform::InputActionMap map;
    map.register_default_bindings();

    vx::platform::InputState input;
    input.begin_frame();
    input.on_key(vx::platform::KeyCode::Space, true);
    input.on_key(vx::platform::KeyCode::W, true);
    input.on_key(vx::platform::KeyCode::D, true);

    vx::test::expect_true(map.is_action_pressed(input, "Jump"));
    vx::test::expect_true(map.is_action_down(input, "Jump"));
    vx::test::expect_near(map.axis_value(input, "MoveX"), 1.0);
    vx::test::expect_near(map.axis_value(input, "MoveY"), 1.0);

    // 对角线输入应自动归一化到单位圆（长度 <= 1.0）
    const auto move = map.axis_2d(input, "MoveX", "MoveY");
    vx::test::expect_near(vx::math::length(move), 1.0, 1e-4);

    // 手柄摇杆 Y 上推 (-1.0) 经过默认 scale=-1.0 后应输出 +1.0
    input.begin_frame();
    input.on_key(vx::platform::KeyCode::W, false);
    input.on_key(vx::platform::KeyCode::D, false);
    std::array<bool, vx::platform::kGamepadButtonCount> buttons{};
    std::array<vx::f32, vx::platform::kGamepadAxisCount> axes{};
    buttons[static_cast<vx::usize>(vx::platform::GamepadButton::Start)] = true;
    axes[static_cast<vx::usize>(vx::platform::GamepadAxis::LeftY)] = -1.0f;
    input.update_gamepad(0, true, "Mock Pad", buttons, axes);

    vx::test::expect_true(map.is_action_pressed(input, "Pause"));
    vx::test::expect_near(map.axis_value(input, "MoveY"), 1.0, 1e-4);
}};

} // namespace
