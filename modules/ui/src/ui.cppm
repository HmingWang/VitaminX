// ============================================================================
// 模块：vx.ui（纯 C++23 交互式 UI 与 TrueType 中文字体系统）
// 功能：零第三方依赖实现 TrueType（.ttf/.ttc）解析与 4x 超采样抗锯齿中文字体
//       动态图集（无系统字体时自动回退内置 8x8 ASCII 位图字体）、栈式行列布局
//       分配器，以及支持拖拽/折叠窗口、按钮、复选框、滑块、进度条、可选项与
//       UTF-8 文本输入框的即时模式（Immediate Mode）交互式 UI 上下文。
// 子分区：
//   :font    — GlyphMetrics、RasterizedGlyph、LineMetrics、TrueTypeFont 与 FontAtlas
//   :layout  — Rect、LayoutDirection 与 LayoutCursor 栈式布局分配器
//   :context — UiQuad、UiTheme、UiFrameStats 与 UiContext 即时模式控件系统
// 依赖：vx.core, vx.containers, vx.text, vx.math, vx.io, vx.platform
// 用法：
//   import vx.ui;
//   vx::ui::UiContext ui;
//   ui.font().load_system_default(18.0f);
//   ui.begin_frame(input, {1280.0f, 720.0f}, 1.0f / 60.0f);
//   if (ui.begin_window("控制面板", {20.0f, 20.0f}, {320.0f, 240.0f})) {
//       ui.label("你好，VitaminX 中文引擎！");
//       ui.end_window();
//   }
//   ui.end_frame();
// ============================================================================
export module vx.ui;

export import :font;
export import :layout;
export import :context;
