// ============================================================================
// 模块分区：vx.platform:input（输入状态与窗口事件）
// 功能：定义平台无关的键鼠/手柄枚举与窗口/输入事件结构体，并提供帧级 InputState
//       状态机，精确区分按下脉冲（pressed）、持续按住（down）与抬起（released）。
// 核心接口：
//   KeyCode, MouseButton, GamepadButton, GamepadAxis, GamepadState
//   WindowCloseEvent, WindowResizeEvent, KeyEvent, MouseButtonEvent, MouseMoveEvent, MouseScrollEvent
//   InputState（begin_frame/on_*/update_gamepad/is_key_*/is_mouse_*/gamepad/mouse_position/scroll_delta）
// 用法：
//   import vx.platform;
//   vx::platform::InputState input;
//   input.begin_frame();
//   input.on_key(vx::platform::KeyCode::Space, true);
//   bool jumped = input.is_key_pressed(vx::platform::KeyCode::Space);
// ============================================================================
export module vx.platform:input;

import std;
import vx.core;
import vx.math;

export namespace vx::platform {

// 平台无关的键盘按键枚举
enum class KeyCode : u16 {
    Unknown = 0,
    Escape,
    Enter,
    Space,
    Tab,
    Backspace,
    Left,
    Right,
    Up,
    Down,
    A, B, C, D, E, F, G, H, I, J, K, L, M,
    N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    LeftShift,
    RightShift,
    LeftCtrl,
    RightCtrl,
    LeftAlt,
    RightAlt,
    Delete,
    Home,
    End,
    PageUp,
    PageDown,
    Count,
};

// 平台无关的鼠标按键枚举
enum class MouseButton : u8 {
    Left = 0,
    Middle,
    Right,
    X1,
    X2,
    Count,
};

// 平台无关的标准手柄按键枚举（对齐 Xbox / GLFW Gamepad 布局）
enum class GamepadButton : u8 {
    A = 0,
    B,
    X,
    Y,
    LeftBumper,
    RightBumper,
    Back,
    Start,
    Guide,
    LeftThumb,
    RightThumb,
    DpadUp,
    DpadRight,
    DpadDown,
    DpadLeft,
    Count,
};

// 平台无关的标准手柄摇杆与扳机轴枚举
enum class GamepadAxis : u8 {
    LeftX = 0,
    LeftY,
    RightX,
    RightY,
    LeftTrigger,
    RightTrigger,
    Count,
};

inline constexpr usize kMaxGamepads = 4;
inline constexpr usize kGamepadButtonCount = static_cast<usize>(GamepadButton::Count);
inline constexpr usize kGamepadAxisCount = static_cast<usize>(GamepadAxis::Count);

// 单个手柄的帧级输入状态（含按下/松开边沿脉冲与带死区轴值查询）
struct GamepadState {
    bool connected{false};
    std::string name{};
    std::array<bool, kGamepadButtonCount> buttons_down{};
    std::array<bool, kGamepadButtonCount> buttons_pressed{};
    std::array<bool, kGamepadButtonCount> buttons_released{};
    std::array<f32, kGamepadAxisCount> axes{};

    bool is_button_down(GamepadButton btn) const noexcept {
        const auto idx = static_cast<usize>(btn);
        return connected && idx < kGamepadButtonCount && buttons_down[idx];
    }

    bool is_button_pressed(GamepadButton btn) const noexcept {
        const auto idx = static_cast<usize>(btn);
        return connected && idx < kGamepadButtonCount && buttons_pressed[idx];
    }

    bool is_button_released(GamepadButton btn) const noexcept {
        const auto idx = static_cast<usize>(btn);
        return connected && idx < kGamepadButtonCount && buttons_released[idx];
    }

    // 返回施加死区并重新归一化到 [-1, 1]（或原始扳机区间）的轴值
    f32 axis(GamepadAxis ax, f32 deadzone = 0.15f) const noexcept {
        const auto idx = static_cast<usize>(ax);
        if (!connected || idx >= kGamepadAxisCount) {
            return 0.0f;
        }
        const f32 raw = axes[idx];
        const f32 dz = std::clamp(deadzone, 0.0f, 0.95f);
        const f32 abs_val = std::abs(raw);
        if (abs_val <= dz) {
            return 0.0f;
        }
        const f32 sign = raw >= 0.0f ? 1.0f : -1.0f;
        return std::clamp(sign * ((abs_val - dz) / (1.0f - dz)), -1.0f, 1.0f);
    }
};

// 窗口与输入事件结构体（通过 IWindow::events() 发布）
struct WindowCloseEvent {};

struct WindowResizeEvent {
    u32 width{0};
    u32 height{0};
    u32 framebuffer_width{0};
    u32 framebuffer_height{0};
};

struct KeyEvent {
    KeyCode key{KeyCode::Unknown};
    bool pressed{false};
    bool repeat{false};
};

struct MouseButtonEvent {
    MouseButton button{MouseButton::Left};
    bool pressed{false};
    math::Vec2 position{};
};

struct MouseMoveEvent {
    math::Vec2 position{};
    math::Vec2 delta{};
};

struct MouseScrollEvent {
    math::Vec2 delta{};
};

struct TextInputEvent {
    std::string text{};
};

// 帧级输入状态机，支持按下（Pressed）、保持（Down）、松开（Released）边缘检测
class InputState {
public:
    InputState() = default;

    // 每帧开始轮询事件前调用，清除单帧脉冲状态与增量
    void begin_frame() noexcept {
        keys_pressed_.fill(false);
        keys_released_.fill(false);
        mouse_pressed_.fill(false);
        mouse_released_.fill(false);
        mouse_delta_ = math::Vec2::zero();
        scroll_delta_ = math::Vec2::zero();
        text_input_.clear();
        for (auto& pad : gamepads_) {
            pad.buttons_pressed.fill(false);
            pad.buttons_released.fill(false);
        }
    }

    // 记录键盘事件
    void on_key(KeyCode key, bool pressed) noexcept {
        const auto idx = static_cast<usize>(key);
        if (idx >= kKeyCount) {
            return;
        }
        if (pressed && !keys_down_[idx]) {
            keys_pressed_[idx] = true;
        } else if (!pressed && keys_down_[idx]) {
            keys_released_[idx] = true;
        }
        keys_down_[idx] = pressed;
    }

    // 记录鼠标按键事件
    void on_mouse_button(MouseButton button, bool pressed) noexcept {
        const auto idx = static_cast<usize>(button);
        if (idx >= kMouseCount) {
            return;
        }
        if (pressed && !mouse_down_[idx]) {
            mouse_pressed_[idx] = true;
        } else if (!pressed && mouse_down_[idx]) {
            mouse_released_[idx] = true;
        }
        mouse_down_[idx] = pressed;
    }

    // 记录鼠标移动事件
    void on_mouse_move(math::Vec2 position, math::Vec2 delta) noexcept {
        mouse_pos_ = position;
        mouse_delta_ += delta;
    }

    // 记录滚轮事件
    void on_mouse_scroll(math::Vec2 delta) noexcept {
        scroll_delta_ += delta;
    }

    // 追加本帧输入的 UTF-8 文本（来自系统输入法或按键映射）
    void on_text_input(std::string_view utf8) {
        text_input_.append(utf8);
    }

    // 更新指定槽位手柄状态（自动基于上一帧状态计算按下/松开边沿脉冲）
    void update_gamepad(
        usize index,
        bool connected,
        std::string_view name,
        const std::array<bool, kGamepadButtonCount>& buttons,
        const std::array<f32, kGamepadAxisCount>& axes) {
        if (index >= kMaxGamepads) {
            return;
        }
        auto& pad = gamepads_[index];
        if (!connected) {
            pad.connected = false;
            pad.name.clear();
            pad.buttons_down.fill(false);
            pad.buttons_pressed.fill(false);
            pad.buttons_released.fill(false);
            pad.axes.fill(0.0f);
            return;
        }
        pad.connected = true;
        pad.name.assign(name);
        for (usize i = 0; i < kGamepadButtonCount; ++i) {
            const bool prev = pad.buttons_down[i];
            const bool cur = buttons[i];
            if (cur && !prev) {
                pad.buttons_pressed[i] = true;
            } else if (!cur && prev) {
                pad.buttons_released[i] = true;
            }
            pad.buttons_down[i] = cur;
        }
        pad.axes = axes;
    }

    bool is_key_down(KeyCode key) const noexcept { return keys_down_[static_cast<usize>(key)]; }
    bool is_key_pressed(KeyCode key) const noexcept { return keys_pressed_[static_cast<usize>(key)]; }
    bool is_key_released(KeyCode key) const noexcept { return keys_released_[static_cast<usize>(key)]; }

    bool is_mouse_down(MouseButton btn) const noexcept { return mouse_down_[static_cast<usize>(btn)]; }
    bool is_mouse_pressed(MouseButton btn) const noexcept { return mouse_pressed_[static_cast<usize>(btn)]; }
    bool is_mouse_released(MouseButton btn) const noexcept { return mouse_released_[static_cast<usize>(btn)]; }

    GamepadState& gamepad(usize index = 0) noexcept {
        return gamepads_[index < kMaxGamepads ? index : 0];
    }
    const GamepadState& gamepad(usize index = 0) const noexcept {
        return gamepads_[index < kMaxGamepads ? index : 0];
    }
    bool any_gamepad_connected() const noexcept {
        for (const auto& pad : gamepads_) {
            if (pad.connected) return true;
        }
        return false;
    }

    math::Vec2 mouse_position() const noexcept { return mouse_pos_; }
    math::Vec2 mouse_delta() const noexcept { return mouse_delta_; }
    math::Vec2 scroll_delta() const noexcept { return scroll_delta_; }
    std::string_view text_input() const noexcept { return text_input_; }

private:
    static constexpr usize kKeyCount = static_cast<usize>(KeyCode::Count);
    static constexpr usize kMouseCount = static_cast<usize>(MouseButton::Count);

    std::array<bool, kKeyCount> keys_down_{};
    std::array<bool, kKeyCount> keys_pressed_{};
    std::array<bool, kKeyCount> keys_released_{};

    std::array<bool, kMouseCount> mouse_down_{};
    std::array<bool, kMouseCount> mouse_pressed_{};
    std::array<bool, kMouseCount> mouse_released_{};

    std::array<GamepadState, kMaxGamepads> gamepads_{};

    math::Vec2 mouse_pos_{};
    math::Vec2 mouse_delta_{};
    math::Vec2 scroll_delta_{};
    std::string text_input_{};
};

} // namespace vx::platform
