module vx.engine;

import std;
import vx.core;
import vx.platform;
import vx.rhi;

namespace vx::engine::detail {

bool has_vulkan_backend_impl() noexcept {
    return false;
}

Result<std::unique_ptr<rhi::IDevice>> create_vulkan_backend_device(
    const std::string& app_name,
    platform::IWindow* window,
    bool enable_validation,
    bool vsync) {
    (void)app_name;
    (void)window;
    (void)enable_validation;
    (void)vsync;
    return err(ErrorCode::Unsupported, "当前构建未启用 Vulkan C++ 后端");
}

} // namespace vx::engine::detail
