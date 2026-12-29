// ============================================================================
// 模块：vx.platform（跨平台窗口与输入抽象层）
// 功能：以零第三方头文件泄漏的方式封装窗口生命周期、高分屏尺寸、键盘/鼠标输入
//       与 Vulkan Surface 创建，支持静态 GLFW 3.4 实窗后端与 Headless 无头测试后端。
// 子分区：
//   :input   — KeyCode/MouseButton/GamepadState、窗口/输入事件类型与 InputState 状态机
//   :actions — 跨设备输入动作与连续轴映射表（InputActionMap）
//   :window  — WindowBackend/WindowDesc、IWindow 抽象（含全屏切换）与窗口创建工厂
// 依赖：vx.core, vx.math, vx.event（GLFW 3.4 仅隔离在 .cpp 实现单元内）
// 用法：
//   import vx.platform;
//   auto win = vx::platform::create_window({.title = "VitaminX", .width = 1280, .height = 720});
//   while (win && !(*win)->should_close()) { (*win)->poll_events(); }
// ============================================================================
export module vx.platform;

// 聚合导出平台窗口与输入子模块（零第三方头文件泄漏）
export import :input;
export import :actions;
export import :window;
