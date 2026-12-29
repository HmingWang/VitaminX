// ============================================================================
// 模块：vx.rhi.vulkan（Vulkan C++ / Vulkan-Hpp RAII 渲染后端）
// 功能：基于 Khronos 官方 Vulkan-Hpp C++23 模块（import vulkan; + vk::raii::*）
//       实现 vx.rhi::IDevice（动态渲染、Synchronization2、校验层日志转发、MoltenVK
//       可移植扩展与无头 GPU 测试模式），接口层零 Vulkan 头文件泄漏。
// 核心接口：
//   VulkanDeviceDesc{app_name, window, enable_validation, vsync}
//   enumerate_vulkan_adapters()
//   create_vulkan_device(desc)
// 依赖：vx.core, vx.platform, vx.rhi（Vulkan-Hpp 模块仅在 .cpp 实现单元导入）
// 用法：
//   import vx.rhi.vulkan;
//   auto adapters = vx::rhi::vulkan::enumerate_vulkan_adapters();
//   auto device = vx::rhi::vulkan::create_vulkan_device({.window = nullptr});
// ============================================================================
export module vx.rhi.vulkan;

import std;
import vx.core;
import vx.platform;
import vx.rhi;

export namespace vx::rhi::vulkan {

// Vulkan C++（Vulkan-Hpp RAII）后端设备创建描述
// 外部模块接口零 Vulkan 头文件泄漏
struct VulkanDeviceDesc {
    std::string app_name{"VitaminX"};
    // 窗口指针；为空时以无头模式创建真实 GPU 设备（用于测试与离屏计算）
    platform::IWindow* window{nullptr};
    bool enable_validation{platform::kIsDebug};
    bool vsync{true};
};

// 枚举本机可用的 Vulkan 物理设备名称列表
Result<std::vector<std::string>> enumerate_vulkan_adapters();

// 创建基于 Khronos 官方 Vulkan-Hpp C++ 模块（vk::raii）的 RHI 设备
Result<std::unique_ptr<IDevice>> create_vulkan_device(const VulkanDeviceDesc& desc = {});

} // namespace vx::rhi::vulkan
