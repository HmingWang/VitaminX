module;

// 严格将 SDL3 头文件隔离在后端实现单元的全局模块片段内
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

module vx.platform;

import std;
import vx.core;
import vx.math;
import vx.event;
import :input;
import :window;

namespace vx::platform {

namespace {

// 简单引用计数管理 SDL_Init / SDL_Quit 生命周期
std::atomic<u32> g_sdl_window_count{0};

// 基于物理扫描码映射按键，避免受 Windows 中文输入法、大小写锁定与键位布局影响
KeyCode map_sdl_scancode(SDL_Scancode scancode) noexcept {
    switch (scancode) {
    case SDL_SCANCODE_ESCAPE: return KeyCode::Escape;
    case SDL_SCANCODE_RETURN: return KeyCode::Enter;
    case SDL_SCANCODE_SPACE: return KeyCode::Space;
    case SDL_SCANCODE_TAB: return KeyCode::Tab;
    case SDL_SCANCODE_BACKSPACE: return KeyCode::Backspace;
    case SDL_SCANCODE_LEFT: return KeyCode::Left;
    case SDL_SCANCODE_RIGHT: return KeyCode::Right;
    case SDL_SCANCODE_UP: return KeyCode::Up;
    case SDL_SCANCODE_DOWN: return KeyCode::Down;
    case SDL_SCANCODE_A: return KeyCode::A;
    case SDL_SCANCODE_B: return KeyCode::B;
    case SDL_SCANCODE_C: return KeyCode::C;
    case SDL_SCANCODE_D: return KeyCode::D;
    case SDL_SCANCODE_E: return KeyCode::E;
    case SDL_SCANCODE_F: return KeyCode::F;
    case SDL_SCANCODE_G: return KeyCode::G;
    case SDL_SCANCODE_H: return KeyCode::H;
    case SDL_SCANCODE_I: return KeyCode::I;
    case SDL_SCANCODE_J: return KeyCode::J;
    case SDL_SCANCODE_K: return KeyCode::K;
    case SDL_SCANCODE_L: return KeyCode::L;
    case SDL_SCANCODE_M: return KeyCode::M;
    case SDL_SCANCODE_N: return KeyCode::N;
    case SDL_SCANCODE_O: return KeyCode::O;
    case SDL_SCANCODE_P: return KeyCode::P;
    case SDL_SCANCODE_Q: return KeyCode::Q;
    case SDL_SCANCODE_R: return KeyCode::R;
    case SDL_SCANCODE_S: return KeyCode::S;
    case SDL_SCANCODE_T: return KeyCode::T;
    case SDL_SCANCODE_U: return KeyCode::U;
    case SDL_SCANCODE_V: return KeyCode::V;
    case SDL_SCANCODE_W: return KeyCode::W;
    case SDL_SCANCODE_X: return KeyCode::X;
    case SDL_SCANCODE_Y: return KeyCode::Y;
    case SDL_SCANCODE_Z: return KeyCode::Z;
    case SDL_SCANCODE_0: return KeyCode::Num0;
    case SDL_SCANCODE_1: return KeyCode::Num1;
    case SDL_SCANCODE_2: return KeyCode::Num2;
    case SDL_SCANCODE_3: return KeyCode::Num3;
    case SDL_SCANCODE_4: return KeyCode::Num4;
    case SDL_SCANCODE_5: return KeyCode::Num5;
    case SDL_SCANCODE_6: return KeyCode::Num6;
    case SDL_SCANCODE_7: return KeyCode::Num7;
    case SDL_SCANCODE_8: return KeyCode::Num8;
    case SDL_SCANCODE_9: return KeyCode::Num9;
    case SDL_SCANCODE_LSHIFT: return KeyCode::LeftShift;
    case SDL_SCANCODE_RSHIFT: return KeyCode::RightShift;
    case SDL_SCANCODE_LCTRL: return KeyCode::LeftCtrl;
    case SDL_SCANCODE_RCTRL: return KeyCode::RightCtrl;
    case SDL_SCANCODE_LALT: return KeyCode::LeftAlt;
    case SDL_SCANCODE_RALT: return KeyCode::RightAlt;
    case SDL_SCANCODE_DELETE: return KeyCode::Delete;
    case SDL_SCANCODE_HOME: return KeyCode::Home;
    case SDL_SCANCODE_END: return KeyCode::End;
    case SDL_SCANCODE_PAGEUP: return KeyCode::PageUp;
    case SDL_SCANCODE_PAGEDOWN: return KeyCode::PageDown;
    case SDL_SCANCODE_F1: return KeyCode::F1;
    case SDL_SCANCODE_F2: return KeyCode::F2;
    case SDL_SCANCODE_F3: return KeyCode::F3;
    case SDL_SCANCODE_F4: return KeyCode::F4;
    case SDL_SCANCODE_F5: return KeyCode::F5;
    case SDL_SCANCODE_F6: return KeyCode::F6;
    case SDL_SCANCODE_F7: return KeyCode::F7;
    case SDL_SCANCODE_F8: return KeyCode::F8;
    case SDL_SCANCODE_F9: return KeyCode::F9;
    case SDL_SCANCODE_F10: return KeyCode::F10;
    case SDL_SCANCODE_F11: return KeyCode::F11;
    case SDL_SCANCODE_F12: return KeyCode::F12;
    default: return KeyCode::Unknown;
    }
}

MouseButton map_sdl_mouse_button(Uint8 button) noexcept {
    switch (button) {
    case SDL_BUTTON_LEFT: return MouseButton::Left;
    case SDL_BUTTON_MIDDLE: return MouseButton::Middle;
    case SDL_BUTTON_RIGHT: return MouseButton::Right;
    case SDL_BUTTON_X1: return MouseButton::X1;
    case SDL_BUTTON_X2: return MouseButton::X2;
    default: return MouseButton::Left;
    }
}

// 基于 SDL3 的跨平台窗口实现（支持 Windows / Linux / macOS）
class Sdl3Window final : public IWindow {
public:
    explicit Sdl3Window(SDL_Window* handle) noexcept : window_(handle) {
        g_sdl_window_count.fetch_add(1, std::memory_order_relaxed);
    }

    ~Sdl3Window() override {
        if (window_) {
            if (text_input_enabled_) {
                SDL_StopTextInput(window_);
                text_input_enabled_ = false;
            }
            SDL_DestroyWindow(window_);
            window_ = nullptr;
        }
        if (g_sdl_window_count.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
        }
    }

    void poll_events() override {
        input_.begin_frame();
        SDL_Event ev{};
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                request_close();
                break;
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
                const auto sz = size();
                const auto fb = framebuffer_size();
                events_.publish(WindowResizeEvent{sz.x, sz.y, fb.x, fb.y});
                break;
            }
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP: {
                const bool pressed = (ev.type == SDL_EVENT_KEY_DOWN);
                const KeyCode code = map_sdl_scancode(ev.key.scancode);
                input_.on_key(code, pressed);
                events_.publish(KeyEvent{code, pressed, ev.key.repeat});
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP: {
                const bool pressed = (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
                const MouseButton btn = map_sdl_mouse_button(ev.button.button);
                input_.on_mouse_button(btn, pressed);
                events_.publish(MouseButtonEvent{btn, pressed, {ev.button.x, ev.button.y}});
                break;
            }
            case SDL_EVENT_MOUSE_MOTION: {
                const math::Vec2 pos{ev.motion.x, ev.motion.y};
                const math::Vec2 delta{ev.motion.xrel, ev.motion.yrel};
                input_.on_mouse_move(pos, delta);
                events_.publish(MouseMoveEvent{pos, delta});
                break;
            }
            case SDL_EVENT_MOUSE_WHEEL: {
                const math::Vec2 delta{ev.wheel.x, ev.wheel.y};
                input_.on_mouse_scroll(delta);
                events_.publish(MouseScrollEvent{delta});
                break;
            }
            case SDL_EVENT_TEXT_INPUT: {
                if (ev.text.text) {
                    const std::string_view txt{ev.text.text};
                    input_.on_text_input(txt);
                    events_.publish(TextInputEvent{std::string{txt}});
                }
                break;
            }
            default:
                break;
            }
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
        SDL_GetWindowSize(window_, &w, &h);
        return {static_cast<u32>(std::max(0, w)), static_cast<u32>(std::max(0, h))};
    }

    math::Vec2u framebuffer_size() const noexcept override {
        int w = 0;
        int h = 0;
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        return {static_cast<u32>(std::max(0, w)), static_cast<u32>(std::max(0, h))};
    }

    void set_title(std::string_view title) override {
        const std::string copy{title};
        SDL_SetWindowTitle(window_, copy.c_str());
    }

    void set_text_input_enabled(bool enabled) override {
        if (!window_ || text_input_enabled_ == enabled) {
            return;
        }
        text_input_enabled_ = enabled;
        if (enabled) {
            SDL_StartTextInput(window_);
        } else {
            SDL_StopTextInput(window_);
        }
    }

    InputState& input() noexcept override { return input_; }
    const InputState& input() const noexcept override { return input_; }
    event::EventBus& events() noexcept override { return events_; }
    const event::EventBus& events() const noexcept override { return events_; }

    std::vector<std::string> vulkan_instance_extensions() const override {
        Uint32 count = 0;
        const char* const* exts = SDL_Vulkan_GetInstanceExtensions(&count);
        std::vector<std::string> out;
        if (!exts) {
            return out;
        }
        out.reserve(count);
        for (Uint32 i = 0; i < count; ++i) {
            out.emplace_back(exts[i]);
        }
        return out;
    }

    Result<u64> create_vulkan_surface_raw(void* vk_instance) const override {
        if (!vk_instance) {
            return err(ErrorCode::InvalidArgument, "VkInstance 指针为空");
        }
        VkSurfaceKHR surface = nullptr;
        auto instance = static_cast<VkInstance>(vk_instance);
        if (!SDL_Vulkan_CreateSurface(window_, instance, nullptr, &surface)) {
            return err(ErrorCode::InternalError,
                       std::format("SDL_Vulkan_CreateSurface 失败: {}", SDL_GetError()));
        }
        return reinterpret_cast<u64>(surface);
    }

private:
    SDL_Window* window_{nullptr};
    bool should_close_{false};
    bool text_input_enabled_{false};
    InputState input_{};
    event::EventBus events_{};
};

} // namespace

Result<std::unique_ptr<IWindow>> create_sdl3_window_impl(const WindowDesc& desc) {
    if (!SDL_WasInit(SDL_INIT_VIDEO)) {
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            return err(ErrorCode::InternalError,
                       std::format("SDL_Init(VIDEO) 失败: {}", SDL_GetError()));
        }
    }

    SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (desc.resizable) {
        flags |= SDL_WINDOW_RESIZABLE;
    }
    if (desc.vulkan_compatible) {
        flags |= SDL_WINDOW_VULKAN;
    }

    SDL_Window* handle = SDL_CreateWindow(
        desc.title.c_str(),
        static_cast<int>(desc.width),
        static_cast<int>(desc.height),
        flags);
    if (!handle) {
        return err(ErrorCode::InternalError,
                   std::format("SDL_CreateWindow 失败: {}", SDL_GetError()));
    }

    return std::unique_ptr<IWindow>(new Sdl3Window(handle));
}

} // namespace vx::platform
