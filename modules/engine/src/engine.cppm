// ============================================================================
// 模块：vx.engine（通用 3D/2D 游戏引擎层）
// 功能：整合核心基础、容器、文本、IO、数学、并发、事件、反射、ECS、平台窗口与
//       RHI/Vulkan 后端，提供内置组件、程序化网格与资产管理、层级场景图及 JSON
//       序列化、带视锥剔除与 RenderGraph 的场景渲染器以及完整应用主循环框架。
// 子分区：
//   :components  — 资产句柄、内置 ECS 组件（变换/层级/相机/网格渲染/速度/包围盒）与反射注册
//   :assets      — Vertex3D（含 UV）、程序化网格工厂与 AssetManager（网格/纹理/采样器/着色器）
//   :loaders     — 纯 C++23 图像编解码（TGA/BMP/程序化棋盘格）与 glTF 2.0（.gltf/.glb）加载器
//   :scene       — EntityBuilder 流式构造器、Scene 层级变换传播与 JSON 序列化/反序列化
//   :debug_draw  — 3D 线框调试绘制（线段/射线/AABB/坐标轴/网格/球体/视锥体）
//   :renderer2d  — 2D 精灵批渲染器（按图层与纹理排序合批、旋转/锚点/UV/Alpha 混合）
//   :ui_renderer — Dear ImGui RHI 原生批渲染器（双缓冲 + 动态纹理管理 + 逐命令 Scissor）
//   :animation   — 骨骼蒙皮动画（256 骨骼调色板求值、程序化灯塔、glTF 蒙皮加载）
//   :character   — 第三人称角色控制器、弹簧臂防穿墙相机与人形演示角色/动作智能适配
//   :particles   — 3D 广告牌粒子发射器与 HDR 叠加批渲染器
//   :async_loader — 基于 JobSystem 的多线程异步纹理/网格加载器
//   :renderer    — HDR PBR 场景渲染器（Skybox/IBL、Bloom、ACES 色调映射、PCF 阴影与多 Pass RenderGraph）
//   :hot_reload  — 跨平台 VFS 资产内容哈希热重载器（支持纹理/glTF 原位重载与自定义回调）
//   :inspector   — 基于 vx.reflect 的实时实体属性检查、字符串编辑与 JSON 导出器
//   :overlay     — 纯 C++23 内置 8x8 位图字体图集与实时 Profiler/RenderStats/检查器 HUD
//   :editor      — 可视化编辑器核心（自由相机、射线拾取、3D Gizmo 与内存日志缓冲）
//   :combat      — 魔兽世界风格目标锁定、技能释放、弹道投射物、AI 敌怪闭环与飘字伤害
//   :rpg         — RPG 装备、背包、消耗品、经验升级、技能升阶与战利品掉落系统
//   :world_streaming — 无缝流式大地形、地表挖洞、地标建筑/洞穴/浮空岛、水体与区域环境混合
//   :game_hud    — 透明叠加层 WoW 风格游戏内运行时 HUD（头像/目标框、技能栏、读条、姓名板、飘字）
//   :script_api  — 完整引擎脚本 API 绑定、自定义事件队列与 LuaLS（vx_api.lua）生成器
//   :packager    — 项目资产打包、manifest.json 生成、.vxpak 完整性校验与解包工具
//   :application — EngineConfig、RendererBackend 与 Application 主循环生命周期框架
// 依赖：vx.core, vx.containers, vx.text, vx.io, vx.math, vx.async, vx.event,
//       vx.reflect, vx.ecs, vx.physics, vx.audio, vx.platform, vx.ui, vx.rhi（Vulkan 后端通过实现单元按需桥接）
// 用法：
//   import vx.engine;
//   class MyApp final : public vx::engine::Application {
//       vx::Status on_init() override { return vx::ok(); }
//   };
//   int main() { return MyApp{}.run({.app_name = "Demo", .headless = true, .max_frames = 3}); }
// ============================================================================
export module vx.engine;

export import :components;
export import :assets;
export import :loaders;
export import :ibl;
export import :animation;
export import :character;
export import :particles;
export import :scene;
export import :debug_draw;
export import :renderer2d;
export import :ui_renderer;
export import :async_loader;
export import :renderer;
export import :hot_reload;
export import :editor;
export import :combat;
export import :rpg;
export import :world_streaming;
export import :game_hud;
export import :script_api;
export import :packager;
export import :inspector;
export import :overlay;
export import :application;
