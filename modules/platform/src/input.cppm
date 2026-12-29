// ============================================================================
// 模块分区：vx.platform:input（输入状态与窗口事件）
// 功能：定义平台无关的键鼠枚举与窗口/输入事件结构体，并提供帧级 InputState
//       状态机，精确区分按下脉冲（pressed）、持续按住（down）与抬起（released）。
// 核心接口：
//   KeyCode, MouseButton
//   WindowCloseEvent, WindowResizeEvent, KeyEvent, MouseButtonEvent, MouseMoveEvent, MouseScrollEvent
//   InputState（begin_frame/on_*/is_key_*/is_mouse_*/mouse_position/mouse_delta/scroll_delta）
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

    bool is_key_down(KeyCode key) const noexcept { return keys_down_[static_cast<usize>(key)]; }
    bool is_key_pressed(KeyCode key) const noexcept { return keys_pressed_[static_cast<usize>(key)]; }
    bool is_key_released(KeyCode key) const noexcept { return keys_released_[static_cast<usize>(key)]; }

    bool is_mouse_down(MouseButton btn) const noexcept { return mouse_down_[static_cast<usize>(btn)]; }
    bool is_mouse_pressed(MouseButton btn) const noexcept { return mouse_pressed_[static_cast<usize>(btn)]; }
    bool is_mouse_released(MouseButton btn) const noexcept { return mouse_released_[static_cast<usize>(btn)]; }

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

    math::Vec2 mouse_pos_{};
    math::Vec2 mouse_delta_{};
    math::Vec2 scroll_delta_{};
    std::string text_input_{};
};

} // namespace vx::platform
