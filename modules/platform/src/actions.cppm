// ============================================================================
// 模块分区：vx.platform:actions（输入动作与轴映射）
// 功能：提供与硬件设备解耦的逻辑输入动作（Action）与连续轴（Axis）映射表，
//       统一整合键盘按键、鼠标按键、标准手柄按键与模拟摇杆，支持死区归一化、
//       多绑定叠加及开箱即用的默认移动/跳跃/暂停/全屏绑定方案。
// 核心接口：
//   ActionBindingKind, ActionBinding（from_key/from_mouse/from_gamepad）
//   AxisBindingKind, AxisBinding（from_keys/from_gamepad_axis）
//   InputActionMap（bind_action/bind_axis/is_action_*/axis_value/axis_2d/register_default_bindings）
// 用法：
//   import vx.platform;
//   vx::platform::InputActionMap actions;
//   actions.register_default_bindings();
//   auto move = actions.axis_2d(input, "MoveX", "MoveY");
//   if (actions.is_action_pressed(input, "Jump")) { /* 起跳 */ }
// ============================================================================
export module vx.platform:actions;

import std;
import vx.core;
import vx.math;
import :input;

export namespace vx::platform {

// 离散动作绑定来源类型
enum class ActionBindingKind : u8 {
    Key = 0,
    MouseButton,
    GamepadButton,
};

// 离散动作绑定描述
struct ActionBinding {
    ActionBindingKind kind{ActionBindingKind::Key};
    KeyCode key{KeyCode::Unknown};
    MouseButton mouse{MouseButton::Left};
    GamepadButton gamepad_button{GamepadButton::A};
    usize gamepad_index{0};

    static constexpr ActionBinding from_key(KeyCode k) noexcept {
        return {.kind = ActionBindingKind::Key, .key = k};
    }

    static constexpr ActionBinding from_mouse(MouseButton m) noexcept {
        return {.kind = ActionBindingKind::MouseButton, .mouse = m};
    }

    static constexpr ActionBinding from_gamepad(GamepadButton b, usize pad_index = 0) noexcept {
        return {.kind = ActionBindingKind::GamepadButton, .gamepad_button = b, .gamepad_index = pad_index};
    }
};

// 连续轴绑定来源类型
enum class AxisBindingKind : u8 {
    KeyPair = 0,
    GamepadAxis,
};

// 连续轴绑定描述
struct AxisBinding {
    AxisBindingKind kind{AxisBindingKind::KeyPair};
    KeyCode negative_key{KeyCode::Unknown};
    KeyCode positive_key{KeyCode::Unknown};
    GamepadAxis gamepad_axis{GamepadAxis::LeftX};
    f32 deadzone{0.15f};
    f32 scale{1.0f};
    usize gamepad_index{0};

    static constexpr AxisBinding from_keys(KeyCode negative, KeyCode positive, f32 s = 1.0f) noexcept {
        return {
            .kind = AxisBindingKind::KeyPair,
            .negative_key = negative,
            .positive_key = positive,
            .scale = s,
        };
    }

    static constexpr AxisBinding from_gamepad_axis(
        GamepadAxis axis,
        f32 dz = 0.15f,
        f32 s = 1.0f,
        usize pad_index = 0) noexcept {
        return {
            .kind = AxisBindingKind::GamepadAxis,
            .gamepad_axis = axis,
            .deadzone = dz,
            .scale = s,
            .gamepad_index = pad_index,
        };
    }
};

// 逻辑输入动作与连续轴映射表
class InputActionMap {
public:
    InputActionMap() = default;

    void bind_action(std::string name, ActionBinding binding) {
        if (name.empty()) {
            return;
        }
        actions_[std::move(name)].push_back(binding);
    }

    void clear_action(std::string_view name) {
        actions_.erase(std::string{name});
    }

    bool has_action(std::string_view name) const noexcept {
        return actions_.find(std::string{name}) != actions_.end();
    }

    void bind_axis(std::string name, AxisBinding binding) {
        if (name.empty()) {
            return;
        }
        axes_[std::move(name)].push_back(binding);
    }

    void clear_axis(std::string_view name) {
        axes_.erase(std::string{name});
    }

    bool has_axis(std::string_view name) const noexcept {
        return axes_.find(std::string{name}) != axes_.end();
    }

    void clear() noexcept {
        actions_.clear();
        axes_.clear();
    }

    bool is_empty() const noexcept {
        return actions_.empty() && axes_.empty();
    }

    // 注册开箱即用的跨设备默认绑定（MoveX/MoveY/Jump/Interact/Pause/Fullscreen）
    void register_default_bindings() {
        bind_axis("MoveX", AxisBinding::from_keys(KeyCode::A, KeyCode::D));
        bind_axis("MoveX", AxisBinding::from_keys(KeyCode::Left, KeyCode::Right));
        bind_axis("MoveX", AxisBinding::from_gamepad_axis(GamepadAxis::LeftX));

        // GLFW 手柄左摇杆 Y 轴上推为 -1.0，乘以 -1.0 使前推为正 +1.0
        bind_axis("MoveY", AxisBinding::from_keys(KeyCode::S, KeyCode::W));
        bind_axis("MoveY", AxisBinding::from_keys(KeyCode::Down, KeyCode::Up));
        bind_axis("MoveY", AxisBinding::from_gamepad_axis(GamepadAxis::LeftY, 0.15f, -1.0f));

        bind_action("Jump", ActionBinding::from_key(KeyCode::Space));
        bind_action("Jump", ActionBinding::from_gamepad(GamepadButton::A));

        bind_action("Interact", ActionBinding::from_key(KeyCode::E));
        bind_action("Interact", ActionBinding::from_gamepad(GamepadButton::X));

        bind_action("Pause", ActionBinding::from_key(KeyCode::Escape));
        bind_action("Pause", ActionBinding::from_gamepad(GamepadButton::Start));

        bind_action("Fullscreen", ActionBinding::from_key(KeyCode::F11));

        // 第三人称角色控制与视角默认绑定
        bind_action("Sprint", ActionBinding::from_key(KeyCode::LeftShift));
        bind_action("Sprint", ActionBinding::from_key(KeyCode::RightShift));
        bind_action("Sprint", ActionBinding::from_gamepad(GamepadButton::LeftBumper));

        bind_action("Attack", ActionBinding::from_key(KeyCode::F));
        bind_action("Attack", ActionBinding::from_gamepad(GamepadButton::B));

        bind_axis("LookX", AxisBinding::from_gamepad_axis(GamepadAxis::RightX, 0.15f, 1.0f));
        bind_axis("LookY", AxisBinding::from_gamepad_axis(GamepadAxis::RightY, 0.15f, -1.0f));
    }

    bool is_action_down(const InputState& input, std::string_view name) const noexcept {
        const auto it = actions_.find(std::string{name});
        if (it == actions_.end()) {
            return false;
        }
        for (const auto& b : it->second) {
            switch (b.kind) {
            case ActionBindingKind::Key:
                if (input.is_key_down(b.key)) return true;
                break;
            case ActionBindingKind::MouseButton:
                if (input.is_mouse_down(b.mouse)) return true;
                break;
            case ActionBindingKind::GamepadButton:
                if (b.gamepad_index < kMaxGamepads && input.gamepad(b.gamepad_index).is_button_down(b.gamepad_button)) {
                    return true;
                }
                break;
            }
        }
        return false;
    }

    bool is_action_pressed(const InputState& input, std::string_view name) const noexcept {
        const auto it = actions_.find(std::string{name});
        if (it == actions_.end()) {
            return false;
        }
        for (const auto& b : it->second) {
            switch (b.kind) {
            case ActionBindingKind::Key:
                if (input.is_key_pressed(b.key)) return true;
                break;
            case ActionBindingKind::MouseButton:
                if (input.is_mouse_pressed(b.mouse)) return true;
                break;
            case ActionBindingKind::GamepadButton:
                if (b.gamepad_index < kMaxGamepads && input.gamepad(b.gamepad_index).is_button_pressed(b.gamepad_button)) {
                    return true;
                }
                break;
            }
        }
        return false;
    }

    bool is_action_released(const InputState& input, std::string_view name) const noexcept {
        const auto it = actions_.find(std::string{name});
        if (it == actions_.end()) {
            return false;
        }
        for (const auto& b : it->second) {
            switch (b.kind) {
            case ActionBindingKind::Key:
                if (input.is_key_released(b.key)) return true;
                break;
            case ActionBindingKind::MouseButton:
                if (input.is_mouse_released(b.mouse)) return true;
                break;
            case ActionBindingKind::GamepadButton:
                if (b.gamepad_index < kMaxGamepads && input.gamepad(b.gamepad_index).is_button_released(b.gamepad_button)) {
                    return true;
                }
                break;
            }
        }
        return false;
    }

    f32 axis_value(const InputState& input, std::string_view name) const noexcept {
        const auto it = axes_.find(std::string{name});
        if (it == axes_.end()) {
            return 0.0f;
        }
        f32 total = 0.0f;
        for (const auto& b : it->second) {
            switch (b.kind) {
            case AxisBindingKind::KeyPair: {
                f32 v = 0.0f;
                if (input.is_key_down(b.positive_key)) v += 1.0f;
                if (input.is_key_down(b.negative_key)) v -= 1.0f;
                total += v * b.scale;
                break;
            }
            case AxisBindingKind::GamepadAxis:
                if (b.gamepad_index < kMaxGamepads) {
                    total += input.gamepad(b.gamepad_index).axis(b.gamepad_axis, b.deadzone) * b.scale;
                }
                break;
            }
        }
        return std::clamp(total, -1.0f, 1.0f);
    }

    // 合成二维移动/视角向量；模长超过 1 时自动归一化至单位圆
    math::Vec2 axis_2d(
        const InputState& input,
        std::string_view x_axis,
        std::string_view y_axis) const noexcept {
        math::Vec2 v{axis_value(input, x_axis), axis_value(input, y_axis)};
        const f32 len_sq = math::length_sq(v);
        if (len_sq > 1.0f) {
            const f32 inv_len = 1.0f / std::sqrt(len_sq);
            v.x *= inv_len;
            v.y *= inv_len;
        }
        return v;
    }

private:
    std::unordered_map<std::string, std::vector<ActionBinding>> actions_{};
    std::unordered_map<std::string, std::vector<AxisBinding>> axes_{};
};

} // namespace vx::platform
