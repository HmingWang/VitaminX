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

KeyCode map_sdl_key(SDL_Keycode key) noexcept {
    switch (key) {
    case SDLK_ESCAPE: return KeyCode::Escape;
    case SDLK_RETURN: return KeyCode::Enter;
    case SDLK_SPACE: return KeyCode::Space;
    case SDLK_TAB: return KeyCode::Tab;
    case SDLK_BACKSPACE: return KeyCode::Backspace;
    case SDLK_LEFT: return KeyCode::Left;
    case SDLK_RIGHT: return KeyCode::Right;
    case SDLK_UP: return KeyCode::Up;
    case SDLK_DOWN: return KeyCode::Down;
    case SDLK_A: return KeyCode::A;
    case SDLK_B: return KeyCode::B;
    case SDLK_C: return KeyCode::C;
    case SDLK_D: return KeyCode::D;
    case SDLK_E: return KeyCode::E;
    case SDLK_F: return KeyCode::F;
    case SDLK_G: return KeyCode::G;
    case SDLK_H: return KeyCode::H;
    case SDLK_I: return KeyCode::I;
    case SDLK_J: return KeyCode::J;
    case SDLK_K: return KeyCode::K;
    case SDLK_L: return KeyCode::L;
    case SDLK_M: return KeyCode::M;
    case SDLK_N: return KeyCode::N;
    case SDLK_O: return KeyCode::O;
    case SDLK_P: return KeyCode::P;
    case SDLK_Q: return KeyCode::Q;
    case SDLK_R: return KeyCode::R;
    case SDLK_S: return KeyCode::S;
    case SDLK_T: return KeyCode::T;
    case SDLK_U: return KeyCode::U;
    case SDLK_V: return KeyCode::V;
    case SDLK_W: return KeyCode::W;
    case SDLK_X: return KeyCode::X;
    case SDLK_Y: return KeyCode::Y;
    case SDLK_Z: return KeyCode::Z;
    case SDLK_0: return KeyCode::Num0;
    case SDLK_1: return KeyCode::Num1;
    case SDLK_2: return KeyCode::Num2;
    case SDLK_3: return KeyCode::Num3;
    case SDLK_4: return KeyCode::Num4;
    case SDLK_5: return KeyCode::Num5;
    case SDLK_6: return KeyCode::Num6;
    case SDLK_7: return KeyCode::Num7;
    case SDLK_8: return KeyCode::Num8;
    case SDLK_9: return KeyCode::Num9;
    case SDLK_LSHIFT: return KeyCode::LeftShift;
    case SDLK_RSHIFT: return KeyCode::RightShift;
    case SDLK_LCTRL: return KeyCode::LeftCtrl;
    case SDLK_RCTRL: return KeyCode::RightCtrl;
    case SDLK_LALT: return KeyCode::LeftAlt;
    case SDLK_RALT: return KeyCode::RightAlt;
    case SDLK_DELETE: return KeyCode::Delete;
    case SDLK_HOME: return KeyCode::Home;
    case SDLK_END: return KeyCode::End;
    case SDLK_PAGEUP: return KeyCode::PageUp;
    case SDLK_PAGEDOWN: return KeyCode::PageDown;
    case SDLK_F1: return KeyCode::F1;
    case SDLK_F2: return KeyCode::F2;
    case SDLK_F3: return KeyCode::F3;
    case SDLK_F4: return KeyCode::F4;
    case SDLK_F5: return KeyCode::F5;
    case SDLK_F6: return KeyCode::F6;
    case SDLK_F7: return KeyCode::F7;
    case SDLK_F8: return KeyCode::F8;
    case SDLK_F9: return KeyCode::F9;
    case SDLK_F10: return KeyCode::F10;
    case SDLK_F11: return KeyCode::F11;
    case SDLK_F12: return KeyCode::F12;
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
        SDL_StartTextInput(window_);
    }

    ~Sdl3Window() override {
        if (window_) {
            SDL_StopTextInput(window_);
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
                const KeyCode code = map_sdl_key(ev.key.key);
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
