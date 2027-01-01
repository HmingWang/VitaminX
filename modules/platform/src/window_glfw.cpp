module;

// 严格将 GLFW 3.4 与可选 Vulkan 头文件隔离在后端实现单元的全局模块片段内
#if defined(VX_HAS_VULKAN)
#define GLFW_INCLUDE_VULKAN
#endif
#include <GLFW/glfw3.h>

#if defined(__APPLE__)
#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3native.h>
#include <objc/message.h>
#include <objc/runtime.h>
// AppKit 的外观名称是公开的字符串对象，在纯 C++ 中只需传递其对象指针。
extern "C" id const NSAppearanceNameDarkAqua API_AVAILABLE(macos(10.14));
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <dwmapi.h>
#include <imm.h>
#endif

module vx.platform;

import std;
import vx.core;
import vx.math;
import vx.event;
import :input;
import :window;

namespace vx::platform {

namespace {

// 简单引用计数管理 glfwInit / glfwTerminate 生命周期
std::atomic<u32> g_glfw_window_count{0};
std::atomic<bool> g_glfw_initialized{false};

#if defined(__APPLE__) || defined(_WIN32)
void apply_dark_title_bar(GLFWwindow* handle) noexcept {
#if defined(__APPLE__)
    if (__builtin_available(macOS 10.14, *)) {
        const auto window = glfwGetCocoaWindow(handle);
        const auto appearance_class = objc_lookUpClass("NSAppearance");
        if (!window || !appearance_class) return;

        // 只修改当前 NSWindow，保留原生标题栏与窗口控制按钮。
        using AppearanceNamed = id (*)(Class, SEL, id);
        using SetAppearance = void (*)(id, SEL, id);
        const auto dark = reinterpret_cast<AppearanceNamed>(objc_msgSend)(
            appearance_class, sel_registerName("appearanceNamed:"), NSAppearanceNameDarkAqua);
        if (dark) {
            reinterpret_cast<SetAppearance>(objc_msgSend)(window, sel_registerName("setAppearance:"), dark);
        }
    }
#elif defined(_WIN32)
    const HWND window = glfwGetWin32Window(handle);
    if (!window) return;
    const BOOL dark = TRUE;
    const COLORREF background = RGB(30, 30, 30);
    const COLORREF foreground = RGB(232, 232, 232);
    (void)DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    (void)DwmSetWindowAttribute(window, DWMWA_CAPTION_COLOR, &background, sizeof(background));
    (void)DwmSetWindowAttribute(window, DWMWA_TEXT_COLOR, &foreground, sizeof(foreground));
#endif
}
#endif

// 将 Unicode 码点编码为 1–4 字节 UTF-8 字符串（供 GLFW 字符回调使用）
std::string encode_utf8(unsigned int cp) {
    std::string out;
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
    return out;
}

// 将 GLFW 按键码映射到引擎平台无关 KeyCode（GLFW 基于标准 US 物理布局）
KeyCode map_glfw_key(int key) noexcept {
    switch (key) {
    case GLFW_KEY_ESCAPE: return KeyCode::Escape;
    case GLFW_KEY_ENTER:
    case GLFW_KEY_KP_ENTER: return KeyCode::Enter;
    case GLFW_KEY_SPACE: return KeyCode::Space;
    case GLFW_KEY_TAB: return KeyCode::Tab;
    case GLFW_KEY_BACKSPACE: return KeyCode::Backspace;
    case GLFW_KEY_LEFT: return KeyCode::Left;
    case GLFW_KEY_RIGHT: return KeyCode::Right;
    case GLFW_KEY_UP: return KeyCode::Up;
    case GLFW_KEY_DOWN: return KeyCode::Down;
    case GLFW_KEY_A: return KeyCode::A;
    case GLFW_KEY_B: return KeyCode::B;
    case GLFW_KEY_C: return KeyCode::C;
    case GLFW_KEY_D: return KeyCode::D;
    case GLFW_KEY_E: return KeyCode::E;
    case GLFW_KEY_F: return KeyCode::F;
    case GLFW_KEY_G: return KeyCode::G;
    case GLFW_KEY_H: return KeyCode::H;
    case GLFW_KEY_I: return KeyCode::I;
    case GLFW_KEY_J: return KeyCode::J;
    case GLFW_KEY_K: return KeyCode::K;
    case GLFW_KEY_L: return KeyCode::L;
    case GLFW_KEY_M: return KeyCode::M;
    case GLFW_KEY_N: return KeyCode::N;
    case GLFW_KEY_O: return KeyCode::O;
    case GLFW_KEY_P: return KeyCode::P;
    case GLFW_KEY_Q: return KeyCode::Q;
    case GLFW_KEY_R: return KeyCode::R;
    case GLFW_KEY_S: return KeyCode::S;
    case GLFW_KEY_T: return KeyCode::T;
    case GLFW_KEY_U: return KeyCode::U;
    case GLFW_KEY_V: return KeyCode::V;
    case GLFW_KEY_W: return KeyCode::W;
    case GLFW_KEY_X: return KeyCode::X;
    case GLFW_KEY_Y: return KeyCode::Y;
    case GLFW_KEY_Z: return KeyCode::Z;
    case GLFW_KEY_0: return KeyCode::Num0;
    case GLFW_KEY_1: return KeyCode::Num1;
    case GLFW_KEY_2: return KeyCode::Num2;
    case GLFW_KEY_3: return KeyCode::Num3;
    case GLFW_KEY_4: return KeyCode::Num4;
    case GLFW_KEY_5: return KeyCode::Num5;
    case GLFW_KEY_6: return KeyCode::Num6;
    case GLFW_KEY_7: return KeyCode::Num7;
    case GLFW_KEY_8: return KeyCode::Num8;
    case GLFW_KEY_9: return KeyCode::Num9;
    case GLFW_KEY_F1: return KeyCode::F1;
    case GLFW_KEY_F2: return KeyCode::F2;
    case GLFW_KEY_F3: return KeyCode::F3;
    case GLFW_KEY_F4: return KeyCode::F4;
    case GLFW_KEY_F5: return KeyCode::F5;
    case GLFW_KEY_F6: return KeyCode::F6;
    case GLFW_KEY_F7: return KeyCode::F7;
    case GLFW_KEY_F8: return KeyCode::F8;
    case GLFW_KEY_F9: return KeyCode::F9;
    case GLFW_KEY_F10: return KeyCode::F10;
    case GLFW_KEY_F11: return KeyCode::F11;
    case GLFW_KEY_F12: return KeyCode::F12;
    case GLFW_KEY_LEFT_SHIFT: return KeyCode::LeftShift;
    case GLFW_KEY_RIGHT_SHIFT: return KeyCode::RightShift;
    case GLFW_KEY_LEFT_CONTROL: return KeyCode::LeftCtrl;
    case GLFW_KEY_RIGHT_CONTROL: return KeyCode::RightCtrl;
    case GLFW_KEY_LEFT_ALT: return KeyCode::LeftAlt;
    case GLFW_KEY_RIGHT_ALT: return KeyCode::RightAlt;
    case GLFW_KEY_DELETE: return KeyCode::Delete;
    case GLFW_KEY_HOME: return KeyCode::Home;
    case GLFW_KEY_END: return KeyCode::End;
    case GLFW_KEY_PAGE_UP: return KeyCode::PageUp;
    case GLFW_KEY_PAGE_DOWN: return KeyCode::PageDown;
    default: return KeyCode::Unknown;
    }
}

MouseButton map_glfw_mouse_button(int button) noexcept {
    switch (button) {
    case GLFW_MOUSE_BUTTON_LEFT: return MouseButton::Left;
    case GLFW_MOUSE_BUTTON_MIDDLE: return MouseButton::Middle;
    case GLFW_MOUSE_BUTTON_RIGHT: return MouseButton::Right;
    case GLFW_MOUSE_BUTTON_4: return MouseButton::X1;
    case GLFW_MOUSE_BUTTON_5: return MouseButton::X2;
    default: return MouseButton::Left;
    }
}

std::string glfw_last_error() {
    const char* desc = nullptr;
    const int code = glfwGetError(&desc);
    if (desc && desc[0] != '\0') {
        return std::format("{} (code={})", desc, code);
    }
    return std::format("code={}", code);
}

// 基于内置静态 GLFW 3.4 的跨平台窗口实现（零外部运行时 DLL 依赖）
class GlfwWindow final : public IWindow {
public:
    explicit GlfwWindow(GLFWwindow* handle, bool fullscreen, math::Vec2u windowed_size) noexcept
        : window_(handle),
          fullscreen_(fullscreen),
          windowed_size_{static_cast<int>(windowed_size.x), static_cast<int>(windowed_size.y)} {
        g_glfw_window_count.fetch_add(1, std::memory_order_relaxed);
        glfwGetWindowPos(window_, &windowed_pos_.x, &windowed_pos_.y);
        glfwSetWindowUserPointer(window_, this);
        glfwSetWindowCloseCallback(window_, on_window_close);
        glfwSetWindowSizeCallback(window_, on_window_size);
        glfwSetFramebufferSizeCallback(window_, on_framebuffer_size);
        glfwSetKeyCallback(window_, on_key);
        glfwSetMouseButtonCallback(window_, on_mouse_button);
        glfwSetCursorPosCallback(window_, on_cursor_pos);
        glfwSetScrollCallback(window_, on_scroll);
#if defined(_WIN32)
        ime_context_ = ImmAssociateContext(glfwGetWin32Window(window_), nullptr);
#endif
    }

    ~GlfwWindow() override {
        if (window_) {
            glfwSetWindowUserPointer(window_, nullptr);
            glfwSetWindowCloseCallback(window_, nullptr);
            glfwSetWindowSizeCallback(window_, nullptr);
            glfwSetFramebufferSizeCallback(window_, nullptr);
            glfwSetKeyCallback(window_, nullptr);
            glfwSetMouseButtonCallback(window_, nullptr);
            glfwSetCursorPosCallback(window_, nullptr);
            glfwSetScrollCallback(window_, nullptr);
            glfwSetCharCallback(window_, nullptr);
            glfwDestroyWindow(window_);
            window_ = nullptr;
        }
        if (g_glfw_window_count.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            if (g_glfw_initialized.exchange(false, std::memory_order_acq_rel)) {
                glfwTerminate();
            }
        }
    }

    void poll_events() override {
        input_.begin_frame();
        glfwPollEvents();
        poll_gamepads();
        if (window_ && glfwWindowShouldClose(window_)) {
            request_close();
        }
    }

    bool should_close() const noexcept override { return should_close_; }

    void request_close() noexcept override {
        if (!should_close_) {
            should_close_ = true;
            events_.publish(WindowCloseEvent{});
        }
    }

    math::Vec2u size() const noexcept override {
        int w = 0;
        int h = 0;
        if (window_) {
            glfwGetWindowSize(window_, &w, &h);
        }
        return {static_cast<u32>(std::max(0, w)), static_cast<u32>(std::max(0, h))};
    }

    math::Vec2u framebuffer_size() const noexcept override {
        int w = 0;
        int h = 0;
        if (window_) {
            glfwGetFramebufferSize(window_, &w, &h);
        }
        return {static_cast<u32>(std::max(0, w)), static_cast<u32>(std::max(0, h))};
    }

    void set_title(std::string_view title) override {
        if (!window_) {
            return;
        }
        const std::string copy{title};
        glfwSetWindowTitle(window_, copy.c_str());
    }

    void set_fullscreen(bool fullscreen) override {
        if (!window_ || fullscreen_ == fullscreen) {
            return;
        }
        if (fullscreen) {
            glfwGetWindowPos(window_, &windowed_pos_.x, &windowed_pos_.y);
            glfwGetWindowSize(window_, &windowed_size_.x, &windowed_size_.y);
            GLFWmonitor* monitor = glfwGetPrimaryMonitor();
            if (!monitor) {
                return;
            }
            const GLFWvidmode* mode = glfwGetVideoMode(monitor);
            if (!mode) {
                return;
            }
            glfwSetWindowMonitor(window_, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
            fullscreen_ = true;
        } else {
            const int w = std::max(1, windowed_size_.x);
            const int h = std::max(1, windowed_size_.y);
            glfwSetWindowMonitor(window_, nullptr, windowed_pos_.x, windowed_pos_.y, w, h, 0);
            fullscreen_ = false;
        }
        const auto sz = size();
        const auto fb = framebuffer_size();
        events_.publish(WindowResizeEvent{sz.x, sz.y, fb.x, fb.y});
    }

    bool is_fullscreen() const noexcept override {
        return fullscreen_;
    }

    void set_text_input_enabled(bool enabled) override {
        if (text_input_enabled_ == enabled) return;
        text_input_enabled_ = enabled;
        glfwSetCharCallback(window_, enabled ? on_char : nullptr);
#if defined(_WIN32)
        const auto previous = ImmAssociateContext(glfwGetWin32Window(window_), enabled ? ime_context_ : nullptr);
        if (!enabled) ime_context_ = previous;
#endif
    }

    InputState& input() noexcept override { return input_; }
    const InputState& input() const noexcept override { return input_; }
    event::EventBus& events() noexcept override { return events_; }
    const event::EventBus& events() const noexcept override { return events_; }

    std::vector<std::string> vulkan_instance_extensions() const override {
        std::uint32_t count = 0;
        const char** exts = glfwGetRequiredInstanceExtensions(&count);
        std::vector<std::string> out;
        if (!exts || count == 0) {
            return out;
        }
        out.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            out.emplace_back(exts[i]);
        }
        return out;
    }

    Result<u64> create_vulkan_surface_raw(void* vk_instance) const override {
#if defined(VX_HAS_VULKAN)
        if (!vk_instance) {
            return err(ErrorCode::InvalidArgument, "VkInstance 指针为空");
        }
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        auto instance = static_cast<VkInstance>(vk_instance);
        const VkResult res = glfwCreateWindowSurface(instance, window_, nullptr, &surface);
        if (res != VK_SUCCESS) {
            return err(ErrorCode::InternalError,
                       std::format("glfwCreateWindowSurface 失败: VkResult={}", static_cast<int>(res)));
        }
        return std::bit_cast<u64>(surface);
#else
        (void)vk_instance;
        return err(ErrorCode::Unsupported, "当前构建未启用 Vulkan 支持，无法创建 Surface");
#endif
    }

private:
    static GlfwWindow* from_handle(GLFWwindow* win) noexcept {
        return static_cast<GlfwWindow*>(glfwGetWindowUserPointer(win));
    }

    static void on_window_close(GLFWwindow* win) {
        if (auto* self = from_handle(win)) {
            self->request_close();
        }
    }

    static void on_window_size(GLFWwindow* win, int, int) {
        if (auto* self = from_handle(win)) {
            const auto sz = self->size();
            const auto fb = self->framebuffer_size();
            self->events_.publish(WindowResizeEvent{sz.x, sz.y, fb.x, fb.y});
        }
    }

    static void on_framebuffer_size(GLFWwindow* win, int, int) {
        if (auto* self = from_handle(win)) {
            const auto sz = self->size();
            const auto fb = self->framebuffer_size();
            self->events_.publish(WindowResizeEvent{sz.x, sz.y, fb.x, fb.y});
        }
    }

    static void on_key(GLFWwindow* win, int key, int, int action, int) {
        auto* self = from_handle(win);
        if (!self) {
            return;
        }
        const bool pressed = (action == GLFW_PRESS || action == GLFW_REPEAT);
        const bool repeat = (action == GLFW_REPEAT);
        const KeyCode code = map_glfw_key(key);
        self->input_.on_key(code, pressed);
        self->events_.publish(KeyEvent{code, pressed, repeat});
    }

    static void on_mouse_button(GLFWwindow* win, int button, int action, int) {
        auto* self = from_handle(win);
        if (!self) {
            return;
        }
        const bool pressed = (action == GLFW_PRESS);
        const MouseButton btn = map_glfw_mouse_button(button);
        double cx = 0.0;
        double cy = 0.0;
        glfwGetCursorPos(win, &cx, &cy);
        const math::Vec2 pos{static_cast<f32>(cx), static_cast<f32>(cy)};
        self->input_.on_mouse_button(btn, pressed);
        self->events_.publish(MouseButtonEvent{btn, pressed, pos});
    }

    static void on_cursor_pos(GLFWwindow* win, double xpos, double ypos) {
        auto* self = from_handle(win);
        if (!self) {
            return;
        }
        const math::Vec2 pos{static_cast<f32>(xpos), static_cast<f32>(ypos)};
        const math::Vec2 delta = self->has_cursor_pos_ ? (pos - self->last_cursor_pos_) : math::Vec2::zero();
        self->has_cursor_pos_ = true;
        self->last_cursor_pos_ = pos;
        self->input_.on_mouse_move(pos, delta);
        self->events_.publish(MouseMoveEvent{pos, delta});
    }

    static void on_scroll(GLFWwindow* win, double xoffset, double yoffset) {
        auto* self = from_handle(win);
        if (!self) {
            return;
        }
        const math::Vec2 delta{static_cast<f32>(xoffset), static_cast<f32>(yoffset)};
        self->input_.on_mouse_scroll(delta);
        self->events_.publish(MouseScrollEvent{delta});
    }

    static void on_char(GLFWwindow* win, unsigned int codepoint) {
        auto* self = from_handle(win);
        if (!self || !self->text_input_enabled_) {
            return;
        }
        const std::string utf8 = encode_utf8(codepoint);
        if (!utf8.empty()) {
            self->input_.on_text_input(utf8);
            self->events_.publish(TextInputEvent{utf8});
        }
    }

    void poll_gamepads() {
        for (usize i = 0; i < kMaxGamepads; ++i) {
            const int jid = GLFW_JOYSTICK_1 + static_cast<int>(i);
            std::array<bool, kGamepadButtonCount> buttons{};
            std::array<f32, kGamepadAxisCount> axes{};
            if (!glfwJoystickPresent(jid) || !glfwJoystickIsGamepad(jid)) {
                input_.update_gamepad(i, false, {}, buttons, axes);
                continue;
            }
            GLFWgamepadstate state{};
            if (!glfwGetGamepadState(jid, &state)) {
                input_.update_gamepad(i, false, {}, buttons, axes);
                continue;
            }
            buttons[static_cast<usize>(GamepadButton::A)] = state.buttons[GLFW_GAMEPAD_BUTTON_A] == GLFW_PRESS;
            buttons[static_cast<usize>(GamepadButton::B)] = state.buttons[GLFW_GAMEPAD_BUTTON_B] == GLFW_PRESS;
            buttons[static_cast<usize>(GamepadButton::X)] = state.buttons[GLFW_GAMEPAD_BUTTON_X] == GLFW_PRESS;
            buttons[static_cast<usize>(GamepadButton::Y)] = state.buttons[GLFW_GAMEPAD_BUTTON_Y] == GLFW_PRESS;
            buttons[static_cast<usize>(GamepadButton::LeftBumper)] = state.buttons[GLFW_GAMEPAD_BUTTON_LEFT_BUMPER] == GLFW_PRESS;
            buttons[static_cast<usize>(GamepadButton::RightBumper)] = state.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER] == GLFW_PRESS;
            buttons[static_cast<usize>(GamepadButton::Back)] = state.buttons[GLFW_GAMEPAD_BUTTON_BACK] == GLFW_PRESS;
            buttons[static_cast<usize>(GamepadButton::Start)] = state.buttons[GLFW_GAMEPAD_BUTTON_START] == GLFW_PRESS;
            buttons[static_cast<usize>(GamepadButton::Guide)] = state.buttons[GLFW_GAMEPAD_BUTTON_GUIDE] == GLFW_PRESS;
            buttons[static_cast<usize>(GamepadButton::LeftThumb)] = state.buttons[GLFW_GAMEPAD_BUTTON_LEFT_THUMB] == GLFW_PRESS;
            buttons[static_cast<usize>(GamepadButton::RightThumb)] = state.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_THUMB] == GLFW_PRESS;
            buttons[static_cast<usize>(GamepadButton::DpadUp)] = state.buttons[GLFW_GAMEPAD_BUTTON_DPAD_UP] == GLFW_PRESS;
            buttons[static_cast<usize>(GamepadButton::DpadRight)] = state.buttons[GLFW_GAMEPAD_BUTTON_DPAD_RIGHT] == GLFW_PRESS;
            buttons[static_cast<usize>(GamepadButton::DpadDown)] = state.buttons[GLFW_GAMEPAD_BUTTON_DPAD_DOWN] == GLFW_PRESS;
            buttons[static_cast<usize>(GamepadButton::DpadLeft)] = state.buttons[GLFW_GAMEPAD_BUTTON_DPAD_LEFT] == GLFW_PRESS;

            axes[static_cast<usize>(GamepadAxis::LeftX)] = state.axes[GLFW_GAMEPAD_AXIS_LEFT_X];
            axes[static_cast<usize>(GamepadAxis::LeftY)] = state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y];
            axes[static_cast<usize>(GamepadAxis::RightX)] = state.axes[GLFW_GAMEPAD_AXIS_RIGHT_X];
            axes[static_cast<usize>(GamepadAxis::RightY)] = state.axes[GLFW_GAMEPAD_AXIS_RIGHT_Y];
            axes[static_cast<usize>(GamepadAxis::LeftTrigger)] = state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER];
            axes[static_cast<usize>(GamepadAxis::RightTrigger)] = state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER];

            const char* pad_name = glfwGetGamepadName(jid);
            input_.update_gamepad(i, true, pad_name ? pad_name : "Gamepad", buttons, axes);
        }
    }

    GLFWwindow* window_{nullptr};
    bool should_close_{false};
    bool fullscreen_{false};
    math::Vec2i windowed_pos_{100, 100};
    math::Vec2i windowed_size_{1280, 720};
#if defined(_WIN32)
    HIMC ime_context_{};
#endif
    bool text_input_enabled_{false};
    bool has_cursor_pos_{false};
    math::Vec2 last_cursor_pos_{};
    InputState input_{};
    event::EventBus events_{};
};

} // namespace

Result<std::unique_ptr<IWindow>> create_glfw_window_impl(const WindowDesc& desc) {
    bool initialized_here = false;
    if (!g_glfw_initialized.load(std::memory_order_acquire)) {
        if (!glfwInit()) {
            return err(ErrorCode::InternalError,
                       std::format("glfwInit 失败: {}", glfw_last_error()));
        }
        g_glfw_initialized.store(true, std::memory_order_release);
        initialized_here = true;
    }

    glfwDefaultWindowHints();
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_RESIZABLE, desc.resizable ? GLFW_TRUE : GLFW_FALSE);

    GLFWmonitor* monitor = nullptr;
    int create_w = static_cast<int>(desc.width);
    int create_h = static_cast<int>(desc.height);
    if (desc.fullscreen) {
        monitor = glfwGetPrimaryMonitor();
        if (monitor) {
            if (const GLFWvidmode* mode = glfwGetVideoMode(monitor)) {
                create_w = mode->width;
                create_h = mode->height;
            }
        }
    }

#if defined(__APPLE__) || defined(_WIN32)
    // 先配置标题栏再显示，避免浅色系统主题下启动时闪白。
    if (desc.dark_title_bar && !monitor) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
#endif
    GLFWwindow* handle = glfwCreateWindow(
        create_w,
        create_h,
        desc.title.c_str(),
        monitor,
        nullptr);
    if (!handle) {
        const std::string msg = glfw_last_error();
        if (initialized_here && g_glfw_window_count.load(std::memory_order_acquire) == 0) {
            g_glfw_initialized.store(false, std::memory_order_release);
            glfwTerminate();
        }
        return err(ErrorCode::InternalError,
                   std::format("glfwCreateWindow 失败: {}", msg));
    }

#if defined(__APPLE__) || defined(_WIN32)
    if (desc.dark_title_bar) {
        apply_dark_title_bar(handle);
        if (!monitor) glfwShowWindow(handle);
    }
#endif
    return std::unique_ptr<IWindow>(new GlfwWindow(
        handle,
        monitor != nullptr,
        {desc.width, desc.height}));
}

} // namespace vx::platform
