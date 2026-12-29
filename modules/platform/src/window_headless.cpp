module vx.platform;

import std;
import vx.core;
import vx.math;
import vx.event;
import :input;
import :window;

namespace vx::platform {

namespace {

// 无头窗口实现，模拟尺寸变化、输入事件与关闭状态，无需依赖系统显示服务
class HeadlessWindow final : public IWindow {
public:
    explicit HeadlessWindow(const WindowDesc& desc)
        : title_(desc.title),
          size_{desc.width, desc.height},
          fullscreen_(desc.fullscreen) {}

    void poll_events() override {
        input_.begin_frame();
    }

    bool should_close() const noexcept override { return should_close_; }

    void request_close() noexcept override {
        if (!should_close_) {
            should_close_ = true;
            events_.publish(WindowCloseEvent{});
        }
    }

    math::Vec2u size() const noexcept override { return size_; }
    math::Vec2u framebuffer_size() const noexcept override { return size_; }

    void set_title(std::string_view title) override {
        title_ = std::string{title};
    }

    void set_fullscreen(bool fullscreen) override {
        fullscreen_ = fullscreen;
    }

    bool is_fullscreen() const noexcept override {
        return fullscreen_;
    }

    InputState& input() noexcept override { return input_; }
    const InputState& input() const noexcept override { return input_; }
    event::EventBus& events() noexcept override { return events_; }
    const event::EventBus& events() const noexcept override { return events_; }

    std::vector<std::string> vulkan_instance_extensions() const override {
        return {};
    }

    Result<u64> create_vulkan_surface_raw(void*) const override {
        return err(ErrorCode::Unsupported, "无头窗口不支持创建 Vulkan 表面");
    }

private:
    std::string title_;
    math::Vec2u size_{};
    bool should_close_{false};
    bool fullscreen_{false};
    InputState input_{};
    event::EventBus events_{};
};

} // namespace

// GLFW 3.4 后端工厂函数前向声明（仅在 VX_HAS_GLFW=1 时由 window_glfw.cpp 实现）
#ifdef VX_HAS_GLFW
Result<std::unique_ptr<IWindow>> create_glfw_window_impl(const WindowDesc& desc);
#endif

bool has_glfw_backend() noexcept {
#ifdef VX_HAS_GLFW
    return true;
#else
    return false;
#endif
}

std::unique_ptr<IWindow> create_headless_window(const WindowDesc& desc) {
    return std::make_unique<HeadlessWindow>(desc);
}

Result<std::unique_ptr<IWindow>> create_window(const WindowDesc& desc) {
    if (desc.backend == WindowBackend::Headless) {
        return create_headless_window(desc);
    }

#ifdef VX_HAS_GLFW
    return create_glfw_window_impl(desc);
#else
    if (desc.backend == WindowBackend::Glfw) {
        return err(ErrorCode::Unsupported, "当前构建未启用 GLFW 窗口后端");
    }
    return create_headless_window(desc);
#endif
}

} // namespace vx::platform
