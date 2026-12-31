// ============================================================================
// 模块分区：vx.platform:window（跨平台窗口抽象与工厂）
// 功能：定义统一的 IWindow 接口（事件轮询、逻辑/像素双尺寸兼容 Retina、输入与
//       事件总线访问、Vulkan 表面扩展与 Surface 创建），隐藏 GLFW/OS 平台差异。
// 核心接口：
//   WindowBackend（Auto/Glfw/Headless）, WindowDesc, IWindow
//   has_glfw_backend(), create_window(desc), create_headless_window(desc)
// 用法：
//   import vx.platform;
//   auto win = vx::platform::create_headless_window({.width = 800, .height = 600});
//   win->poll_events();
//   auto fb = win->framebuffer_size();
// ============================================================================
export module vx.platform:window;

import std;
import vx.core;
import vx.math;
import vx.event;
import :input;

export namespace vx::platform {

// 窗口后端选择策略
enum class WindowBackend : u8 {
    Auto = 0,
    Glfw,
    Headless,
};

// 窗口创建参数描述
struct WindowDesc {
    std::string title{"VitaminX"};
    u32 width{1280};
    u32 height{720};
    bool resizable{true};
    bool fullscreen{false};
    bool vulkan_compatible{true};
    WindowBackend backend{WindowBackend::Auto};
    bool dark_title_bar{false}; // 当前窗口单独启用，平台不支持时沿用系统外观
};

// 跨平台窗口抽象接口，底层 GLFW/OS 细节全部隐藏在实现单元内
class IWindow : public NonMovable {
public:
    virtual ~IWindow() = default;

    // 轮询平台事件并更新 InputState，同时经由 events() 派发强类型事件
    virtual void poll_events() = 0;

    // 查询/请求关闭窗口
    virtual bool should_close() const noexcept = 0;
    virtual void request_close() noexcept = 0;

    // 逻辑窗口尺寸与实际帧缓冲像素尺寸（兼容 macOS Retina 高分屏）
    virtual math::Vec2u size() const noexcept = 0;
    virtual math::Vec2u framebuffer_size() const noexcept = 0;

    // 修改窗口标题
    virtual void set_title(std::string_view title) = 0;

    // 切换全屏/窗口模式
    virtual void set_fullscreen(bool fullscreen) { (void)fullscreen; }
    virtual bool is_fullscreen() const noexcept { return false; }

    // 按需启停系统文本输入法（IME），避免平时游戏/编辑器快捷键被中文输入法拦截
    virtual void set_text_input_enabled(bool enabled) { (void)enabled; }

    // 访问输入状态与窗口事件总线
    virtual InputState& input() noexcept = 0;
    virtual const InputState& input() const noexcept = 0;
    virtual event::EventBus& events() noexcept = 0;
    virtual const event::EventBus& events() const noexcept = 0;

    // 返回创建 Vulkan Instance 所需的平台表面扩展名列表
    virtual std::vector<std::string> vulkan_instance_extensions() const = 0;

    // 为当前窗口创建 Vulkan Surface（参数与返回值为擦除后的 VkInstance / VkSurfaceKHR 句柄）
    virtual Result<u64> create_vulkan_surface_raw(void* vk_instance) const = 0;
};

// 查询当前构建是否包含静态 GLFW 3.4 窗口后端
bool has_glfw_backend() noexcept;

// 按描述创建窗口实例
Result<std::unique_ptr<IWindow>> create_window(const WindowDesc& desc = {});

// 创建无头窗口（主要用于单元测试或无显示服务器环境）
std::unique_ptr<IWindow> create_headless_window(const WindowDesc& desc = {});

} // namespace vx::platform
