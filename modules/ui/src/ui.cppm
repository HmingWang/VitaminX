// ============================================================================
// 模块：vx.ui（基于 Dear ImGui v1.93.1-docking 的 C++23 模块化 UI 系统）
// 功能：在后端实现单元内严格隔离 ImGui 头文件，对外暴露纯 C++23 模块接口，
//       支持 Docking 停靠布局、动态中文字体图集（RendererHasTextures）、
//       现代深色磨砂板岩主题以及完整的编辑器级交互控件封装。
// 子分区：
//   :draw_data — Rect、UiVertex、UiDrawCmd、UiDrawList、UiTextureOp 与 UiFrameStats
//   :context   — UiContext 上下文封装（窗口、菜单栏、控件、绘制列表与纹理指令输出）
// 依赖：vx.core, vx.containers, vx.text, vx.math, vx.platform（内部私有链接 vx_imgui）
// 用法：
//   import vx.ui;
//   vx::ui::UiContext ui;
//   ui.initialize(15.0f);
//   ui.begin_frame(input, {1280.0f, 720.0f}, 1.0f / 60.0f, 1.0f);
//   if (ui.begin_window("控制面板", {20.0f, 20.0f}, {320.0f, 240.0f})) {
//       ui.label("你好，VitaminX + Dear ImGui！");
//       ui.end_window();
//   }
//   ui.end_frame();
// ============================================================================
export module vx.ui;

export import :draw_data;
export import :context;
