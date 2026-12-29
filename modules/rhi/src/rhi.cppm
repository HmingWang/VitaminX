// ============================================================================
// 模块：vx.rhi（渲染硬件抽象层）
// 功能：以零 GPU SDK 头文件泄漏的方式抽象现代图形 API 概念，面向动态渲染与
//       强类型资源句柄，提供命令录制、设备接口、Null 测试后端与声明式渲染图。
// 子分区：
//   :types        — 资源句柄、格式/用途枚举与缓冲/纹理/着色器/管线/渲染描述结构体
//   :command      — ICommandList 图形命令录制接口
//   :device       — IDevice 跨后端设备接口与 create_null_device()
//   :render_graph — 声明式 RenderGraph（依赖拓扑排序、无用 Pass 裁剪与环路检测）
// 依赖：vx.core, vx.math（不包含任何 Vulkan/Metal/DX12 头文件）
// 用法：
//   import vx.rhi;
//   auto dev = vx::rhi::create_null_device();
//   if (auto cmd = dev->begin_frame()) { (void)dev->end_frame(); }
// ============================================================================
export module vx.rhi;

// 聚合导出渲染硬件抽象层（RHI）全部子分区（零 GPU SDK 头文件依赖）
export import :types;
export import :command;
export import :device;
export import :render_graph;
