module vx.engine;

import std;
import vx.core;
import vx.platform;
import vx.rhi;
import vx.rhi.vulkan;

namespace vx::engine::detail {

bool has_vulkan_backend_impl() noexcept {
    return true;
}

Result<std::unique_ptr<rhi::IDevice>> create_vulkan_backend_device(
    const std::string& app_name,
    platform::IWindow* window,
    bool enable_validation,
    bool vsync) {
    return rhi::vulkan::create_vulkan_device({
        .app_name = app_name,
        .window = window,
        .enable_validation = enable_validation,
        .vsync = vsync,
    });
}

} // namespace vx::engine::detail
