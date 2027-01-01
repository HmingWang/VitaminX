# VitaminX

一个从零打造的模块化 **C++23（`import std;`）** 瑞士军刀工具库。基础层保持零第三方依赖，面向 **Windows / macOS / Linux** 跨平台设计，最终目标是一个现代通用 3D/2D 游戏引擎（Vulkan 优先的 RHI 抽象、ECS 与工作窃取 `JobSystem` 驱动）。

## 模块特性（Phase 1 – Phase 38）

- **`vx.core`**（纯 C++23 模块，零导出宏）：
  - `:types` — 定宽标量别名、字节单位辅助函数、`NonCopyable` / `NonMovable`、带代际校验的强类型 `Handle<Tag>`、类型安全位标志 `Flags<Enum>`、`ScopeExit`、`Overloaded`、编译期 FNV-1a 与 `StringHash` / `_h32` / `_h64` 字面量。
  - `:platform` — 编译期操作系统 / 架构 / 编译器 / 构建配置检测、`kCacheLineSize`（Apple Silicon 为 128 B，其余为 64 B）、`hardware_concurrency()`、跨平台 `get_env()`、`user_config_dir()` 与 `user_cache_dir()`。
  - `:error` — `ErrorCode`、携带 `std::source_location` 的 `Error`、`Result<T>` / `Status`（基于 `std::expected`）、`ensure`、可替换的 `AssertHandler` 与 `panic`。
  - `:time` — `Duration`、单调 `Clock`、`Stopwatch`、支持固定步长与确定性 `advance()` 的 `FrameTimer`、线程安全 `Profiler` 与 `ScopedProfile`。
  - `:log` — 线程安全多 Sink 日志器（`ConsoleSink` / `FileSink` / `MemorySink`）、`CategoryLogger`、基于 `std::format_string` 与 `std::source_location` 的编译期格式检查。
  - `:memory` — 对齐工具、`IAllocator`、`Box<T>` 智能指针、无锁原子统计 `SystemAllocator`、`LinearAllocator`（含 `ScopedMark`）、定长块 `PoolAllocator` 与双向合并 `FreeListAllocator`。
- **`vx.containers`**（高性能通用容器）：
  - `:sparse_set`（分页稀疏集合 `SparseSet<T, Key>`）、`:slot_map`（代际句柄池 `SlotMap<T, Tag>`）、`:small_vector`（栈内联且支持过对齐堆溢出的 `SmallVector<T, N>`）、`:ring_buffer`（定长环形缓冲 `RingBuffer<T>`）、`:bit_set`（动态位集 `BitSet`）。
- **`vx.text`**（文本与编码）：
  - `:string_utils`（`trim` / `split` / `join` / ASCII 大小写与忽略大小写比较 / `replace_all` / 基于 `std::from_chars` 的数值与布尔解析）、`:utf8`（严格 RFC 3629 UTF-8 编解码与校验）、`:intern`（线程安全字符串驻留池 `StringInterner` 与 `StringId`）。
- **`vx.io`**（流、序列化与虚拟文件系统）：
  - `:binary`（支持小端/大端的边界安全 `ByteReader` / `ByteWriter`）、`:json`（RFC 8259 DOM 解析与序列化，支持 UTF-16 代理对）、`:vfs`（`VirtualFileSystem`、`MemoryMount`、`PhysicalMount`）、`:pak`（纯 C++23 快速 LZ77 编解码、FNV-1a 64 位校验、`.vxpak` 构建器 `PakBuilder` 与支持按需读取和子目录列举的只读 `PakMount`）。
- **`vx.math`**（右手 Y-up、列主序、Vulkan `[0, 1]` 深度范围）：
  - `:scalar`（数学常量、角度转换、`approx_eq`、`clamp`/`lerp`/`smoothstep`/缓动函数）、`:vec`（`Vec2/3/4/2i/2u`）、`:mat`（`Mat3/4`、`look_at_rh`、`perspective_rh_zo`、Reversed-Z、`ortho_rh_zo`）、`:quat`（Shepperd、欧拉、`slerp`/`nlerp`）、`:transform`、`:geometry`（`Ray`/`Plane`/`Aabb`/`Sphere`/`Frustum` 与射线求交）、`:color`（RGBA8/Hex、sRGB ↔ 线性空间）、`:random`（确定性 PCG32 `Rng`）。
- **`vx.async`**（并发与任务调度）：
  - `:queues`（按缓存行显式填充的无锁 `SpscQueue` 与 Vyukov `MpmcQueue`）、`:job_system`（工作窃取 `JobSystem`、`JobCounter` DAG 依赖链、`parallel_for` 与防嵌套死锁协作式 `wait`）、`:channel`（有界/无界 MPMC `Channel`）。
- **`vx.event`**（事件与观察者）：
  - `:signal`（可重入安全的 `Signal<Args...>` 与 RAII `ScopedConnection`）、`:event_bus`（线程安全立即 `publish` 与帧级延迟 `enqueue` / `dispatch_queued`）。
- **`vx.reflect`**（轻量反射）：
  - `:type_id`（编译期 `type_name<T>()` 与 FNV-1a `TypeId`）、`:registry`（`TypeRegistry`、`TypeBuilder`、`PropertyInfo` 成员指针/getter/setter/只读属性绑定）。
- **`vx.ecs`**（现代实体组件系统）：
  - `:entity`（带代际校验的 `Entity` 句柄与创建/销毁事件）、`:storage`（基于 `SparseSet` 的紧凑 `ComponentPool<T>`）、`:world`（`World` 容器、全局资源单例与最小驱动池多组件 `View<Cs...>`，支持 `parallel_each`）、`:commands`（线程安全延迟 `CommandBuffer`）、`:schedule`（基于读写冲突自动波次划分并结合 `JobSystem` 并行执行的 `Schedule`）。
- **`vx.physics`**（纯 C++23 轻量物理与碰撞模块）：
  - `:shapes` — `BodyHandle`、`ColliderShape`（Sphere/Box/Capsule 工厂与世界 AABB）、`BodyType`（Static/Kinematic/Dynamic）、`PhysicsMaterial`、`BodyState`。
  - `:broadphase` — `SpatialHashGrid` 三维空间哈希宽相加速（自动隔离超大包围盒并去重输出）。
  - `:narrowphase` — 全部 6 组对称形状窄相碰撞检测与精确射线求交（Sphere/Box/Capsule）。
  - `:bvh` — `TriangleMeshBvh` 静态三角网格 BVH 加速结构、双面射线求交与球/胶囊精确碰撞（支持地形块/建筑/洞穴/浮空岛）。
  - `:world` — `PhysicsWorld`（半隐式欧拉积分、迭代冲量与库仑摩擦求解器、Baumgarte 位置修正、`EventBus` 碰撞进入/持续/退出事件、`raycast`/`raycast_all`/`overlap_sphere`/`overlap_aabb`、静态三角网格碰撞体、胶囊体角色控制器 `move_capsule_character`（含 `step_height` 自动上台阶）及 `move_capsule_free_3d`）。
- **`vx.ai`**（纯 C++23 寻路、转向与行为树 AI 模块）：
  - `:nav_grid` — 8 方向防切角 A* 寻路、AABB 障碍自动烘焙与 Bresenham 超覆盖视线拉直平滑。
  - `:steering` — `steer_seek`、`steer_flee`、`steer_arrive` 与 `steer_follow_path`（支持循环巡逻）。
  - `:behavior_tree` — 强类型 `Blackboard`、组合/装饰/叶子节点（`Sequence`/`Selector`/`Parallel`/`Inverter`/`Repeater`/`Condition`/`Action`/`Wait`）与 `BehaviorTree` 执行器。
- **`vx.audio`**（纯 C++23 空间音频模块，无外部窗口库耦合）：
  - `:clip` — `AudioClip`、`AudioClipHandle`、纯 C++23 WAV 编解码器（支持 PCM 8/16/24-bit 与 IEEE float 32-bit 解码、标准 16-bit PCM 编码）与程序化波形/碰撞音效生成器（`make_sine_wave` / `make_square_wave` / `make_impact_sfx`）。
  - `:mixer` — 线程安全 `SoftwareMixer`（Master/SFX/Music 三总线增益与静音、`SlotMap` 音色池、线性插值重采样、循环与暂停、基于听者右向量的等功率 3D 声像、距离平方衰减与 `tanh` 软限幅）。
  - `:engine` — `IAudioOutput` 与 `AudioEngine`（VFS `load_wav` 缓存、离线渲染 `render_offline_frames`；已内置官方 **miniaudio 0.11.26** 跨平台真实音频输出、`Null` 后端及 Windows 原生 `WinMM` 回退）。
- **`vx.platform`**（跨平台窗口与输入）：
  - `:input`（帧级边缘检测 `InputState`、键鼠/窗口事件、标准手柄 `GamepadState` 与 UTF-8 `TextInputEvent`）、`:actions`（跨设备 `InputActionMap` 动作/轴/死区归一化映射）、`:window`（抽象 `IWindow` 含全屏切换、无头后端与内置静态 **GLFW 3.4** 后端，头文件隔离在 `.cpp` 实现单元内，零外部运行时 DLL 依赖）。
- **`vx.ui`**（基于 **Dear ImGui `v1.93.1-docking`** 的 C++23 模块化 UI 系统）：
  - `:draw_data` — 后端无关的 `UiVertex`（20 B）、`UiDrawCmd`、`UiDrawList`、ImGui 1.93 动态纹理操作指令（`UiTextureOp`：`Create` / `Update` / `Destroy`）与 `UiFrameStats`。
  - `:context` — `UiContext`（PIMPL 严格隔离 `imgui.h`），支持 Docking、键盘导航、自动探测系统 CJK 中文字体与动态图集光栅化、主菜单栏、折叠分区、胶囊开关、拖拽 `Vec3`、颜色选择器、折线图、UTF-8 输入框与 `show_demo_window()`；由 `vx.engine` 的 `UiRenderer` 配合 `imgui.{vert,frag}` 通过原生 `vx.rhi` 双缓冲与 sRGB 校正渲染。
- **`vx.rhi` & `vx.rhi.vulkan`**（渲染硬件抽象与纯 C++ Vulkan-Hpp 后端）：
  - `vx.rhi`：零 GPU SDK 头文件依赖的 `IDevice`、`ICommandList`、动态渲染描述符（含 `D32_Float` 深度附件）、纹理/采样器/BindGroup（Descriptor Set）、Null 无头设备与拓扑排序/自动裁剪 `RenderGraph`。
  - `vx.rhi.vulkan`：基于 **Khronos 官方 `vulkan.cppm` 模块（`import vulkan;` + `vk::raii::*`）** 的纯 C++ Vulkan 1.3/1.4 后端，支持 Dynamic Rendering、Synchronization2、交换链深度缓冲、Staging 纹理上传、描述符池与 macOS MoltenVK 可移植扩展。
  - 示例：`examples/vulkan_triangle/`（支持 `--headless --frames=<N>` 无头运行与真实窗口旋转三角形渲染）。
- **`vx.engine`**（通用 3D/2D 游戏引擎层）：
  - `:components` — `MeshHandle` / `TextureAssetHandle` / `ShaderAssetHandle`、内置 ECS 组件（含 `MaterialParams`、`PointLightComponent`、`CameraComponent`、`MeshRendererComponent` 等）与 `register_builtin_components()` 反射注册。
  - `:assets` — `Vertex3D`（48 B 位置/法线/颜色/UV）、程序化几何体工厂（`make_quad` / `make_cube` / `make_pyramid` / `make_uv_sphere`）与 `AssetManager`（GPU 缓冲/纹理/采样器缓存 + VFS glTF/TGA/BMP/SPIR-V 加载）。
  - `:loaders` — C++23 图像生成/编解码（程序化棋盘格、法线贴图、**PNG**、**JPEG**（通过内置的 stb_image 解码）、**TGA**、**BMP**、Radiance **`.hdr` / RGBE** 与 fp16 打包）及 **glTF 2.0（`.gltf` / `.glb`）** 网格加载器。
  - `:ibl` — 真实 **Split-Sum HDR IBL** 预计算（Irradiance 半球卷积、4 档粗糙度 GGX Prefiltered Specular 图集、Hammersley BRDF LUT）与带纹素对齐防抖动的 **3 级联 PSSM CSM** 阴影矩阵计算。
  - `:scene` — 流式 `EntityBuilder`、`Scene` 父子层级（含环路检测与递归销毁）、自顶向下世界矩阵传播、全组件 **JSON v2** 序列化/反序列化往返，以及 **Prefab（`.vxprefab.json`）** 导出与实例化（`export_prefab` / `instantiate_prefab`）。
  - `:debug_draw` — `DebugDraw` 3D 线框调试绘制器（线段/射线/AABB/坐标轴/网格/球体/视锥体）。
  - `:renderer2d` — `Renderer2D` 2D 精灵批渲染器（按 `(layer, texture)` 自动排序合批、旋转/锚点/UV 图集与 Alpha 混合）。
  - `:animation` — **256 骨骼**蒙皮动画（`SkinnedVertex3D`、`Joint::pre_transform` 兼容中间 Pivot 父节点、记忆化任意顺序求值、二分关键帧采样、双剪辑 Crossfade 交叉融合、`AnimationStateMachine` 含浮点阈值与 `OnClipFinished` 转移、时间轴事件、多材质贴图 `SkinnedSubMesh` 与高速流式 **glTF 2.0 `skins` + `animations` 完整加载器**）。
  - `:character` — **第三人称角色控制**：胶囊体 `CharacterControllerComponent`（土狼时间、跳跃缓冲、相机相对移动、平滑转向、默认 **WoW 经典操作与跳跃物理**及 **三段跳 `JumpStart -> Jump -> JumpEnd` + 施法/受击/死亡状态机**）、带 **5 射线探针防穿墙**的 `SpringArmCameraComponent`、13 骨骼程序化人形资产 `make_demo_skinned_humanoid()` / `make_demo_combat_humanoid()` 及面向外部 glTF 骨骼模型的动作剪辑/朝向偏航/挂点骨骼智能适配；配套独立可玩演示 **`examples/third_person_demo/`**（`vx_third_person_demo`，优先加载 `bloodelffemale_hd.glb` 并自动回退程序化战斗人形）与编辑器第三人称战斗场景模板。
  - `:combat` — **WoW 风格目标锁定、战斗技能、AI 敌怪闭环与打击感（Phase 29 / Phase 36）**：阵营与敌对判定、Tab 智能切换/左键射线目标锁定、GCD 与独立技能冷却、瞬发/读条施法（含移动打断）、近战扇形/AOE/治疗/追踪弹道投射物、护甲减伤与暴击、巡逻/警戒/追击/攻击/脱战回巢/死亡复活 `CombatEnemyAiComponent`、Hitstop 顿帧与子弹时间、解析阻尼方向击退、破韧硬直、连击评级（D–SSS）、武器刀光拖尾、命中粒子与 VFX 自动回收、飘字队列与 `CombatDamageEvent`。
  - `:rpg` — **RPG 装备、背包、消耗品、技能成长与战利品系统（Phase 37）**：道具稀有度/类型/7 槽装备系统、`ItemDatabase`、`InventoryComponent`（堆叠合并/移除/换格/裸属性基准重算防漂移）、消耗品回血/回能/冷却与上半身动画层联动、经验升级曲线与 `RpgLevelUpEvent`、技能升阶、`LootTableComponent` 与死亡自动结算 `step_rpg_system`。
  - `:world_streaming` — **无缝大世界基础设施与性能优化（Phase 30 / Phase 38）**：单一连续坐标系下的跨地块零裂缝高度图地形与地表洞穴挖洞（Terrain Holes）、基于 `JobSystem` 的后台异步生成/视向优先调度/预算化上传/内存预算驱逐/滞回卸载、远近树木动态 LOD 切换、可进入双层建筑（石炉旅店+楼梯）、无缝地下水晶矿洞、半透明无尽之海与海底遗迹、+42m 云巅浮空岛、`WaterVolumeComponent` 游泳潜水/氧气条与 `ZoneVolumeComponent` 多区域光照平滑渐变；配合 `CharacterControllerComponent` 的 `Ground` / `Swimming` / `Flying` 三态无缝移动与独立演示 `examples/seamless_world_demo/`（`vx_seamless_world_demo`）。
  - `:game_hud` — **游戏内运行时 HUD**：通过 `vx.ui` 透明叠加层矢量 API 绘制主角/目标头像血条框、底部 1–4 技能栏（含冷却遮罩与 GCD）、施法读条、3D 投影头顶姓名板/血条、上浮飘字伤害及状态横幅，在 `vx_third_person_demo` 与 `vx_editor` PIE 视口内无差异复用。
  - `:particles` — 3D 广告牌粒子发射器（`ParticleEmitterComponent` + `ParticleRenderer`，HDR 叠加发光自动触发 Bloom）。
  - `:async_loader` — 基于 `vx.async` 的多线程异步纹理/网格加载器（后台解码、主线程 GPU 上传）。
  - `:renderer` — `SceneRenderer`（592 B 场景 UBO、多贴图 PBR + 真实 **Split-Sum IBL**、`.hdr`/程序化天空盒、**3 级联 PSSM CSM** `D32_Float` 阴影图集 + 3×3 PCF、**SSAO + 5×5 双边滤波**、HDR `R16G16B16A16_Float` + 半分辨率 Bloom + ACES Filmic 色调映射 + **支持刚体与骨骼运动矢量的 TAA**、**FXAA 3.11 抗锯齿**多 Pass `RenderGraph`）。
  - **`vx.script`**（可插拔后端的热重载脚本系统，默认内置 **Lua 5.4.8**）：定义纯 C++23 `IScriptBackend` 抽象与 `ScriptFunctionDoc` 元数据，严格零 `lua.h` 泄漏，支持自定义 VM 后端注入与 FNV-1a VFS 自动热重载。
  - `:script_api` — 完整引擎脚本 API 绑定（实体/变换/反射属性/输入/物理射线/音频/骨骼动画/粒子/AI 寻路/`ScriptEventBus` 自定义事件队列），并基于 `TypeRegistry` + 函数文档元数据一键生成 VS Code **LuaLS（`---@meta` `vx_api.lua`）** 智能补全定义文件。
  - `:packager` — 项目资产打包、清单（`manifest.json` 含 `GameLaunchConfig` 启动配置）生成/解析、场景路径重写、`.vxpak` 完整性校验/解包及 `export_standalone_release` 一键独立发布；正式工具链已独立移入项目主体：**`tools/cook/`**（`vx_cook`：`pack` / `release` / `list` / `verify` / `unpack` / `--self-test`）、**`runtime/player/`**（`vx_player`：零开发路径依赖，直接挂载同目录 `game.vxpak` 并从归档 `/shaders/` 加载 SPIR-V）及 **`editor/`**（一键导出）。
  - `:hot_reload` — `AssetHotReloader`（基于 FNV-1a 内容哈希的跨平台 VFS 热重载监听，支持纹理/glTF 原位重载、自动刷新 `BindGroup` 缓存及自定义回调）。
  - `:inspector` — `ReflectInspector`（基于 `vx.reflect` 的组件/实体属性快照、字符串实时编辑及 JSON 导出）。
  - `:overlay` — `DebugOverlay`（内置 `160×60` 防渗色 ASCII `8×8` 位图字体图集，复用 `Renderer2D` 绘制实时性能/Profiler HUD 与反射属性检查器面板）。
  - `:editor` — `EditorCamera`、`pick_entity_by_ray`、`TransformGizmo`（平移/旋转/缩放）、`PlaySessionSnapshot`（PIE 运行态快照与精确回滚）、`UndoStack` 与 `EditorLogBuffer`。
  - `:application` — `Application` 主循环与子系统生命周期框架（支持 `set_simulation_paused` 与 `on_pre_render` 钩子；统一整合 `JobSystem` / VFS / 窗口 / RHI / `Scene` / `Schedule` / `SceneRenderer` / `FrameTimer`，Vulkan 后端按构建选项自动桥接或回退 Null）。
  - 主体工程目录（独立于 `VX_BUILD_EXAMPLES`，统一输出至 `build/<preset>/bin/`）：
    - **`editor/`**（`vx_editor`，`VX_BUILD_EDITOR=ON`，拆分为纯 C++23 模块 `vx.editor.app`）：可视化编辑器四联 Docking 工作台（离屏 3D 视口、层级树、射线拾取、3D Gizmo、检查器增删组件与音效试听、实时控制台、带筛选/搜索/拖放的资产浏览器、Prefab 导出/实例化及完整 PIE 快照回滚）。
    - **`tools/cook/`**（`vx_cook`，`VX_BUILD_TOOLS=ON`）：独立资产打包、校验、解包与独立发布 CLI。
    - **`runtime/player/`**（`vx_player`，`VX_BUILD_RUNTIME=ON`）：零开发路径依赖的独立游戏播放器运行时。
    - **`modules/engine/shaders/`**（`vx_engine_shaders`）：由引擎层统一编译导出的 21 个共享 SPIR-V 着色器。
  - 示例目录：`examples/engine_sandbox/`（3D 沙盒）、`examples/arena_game/`（实战 Demo）、`examples/third_person_demo/`（第三人称战斗演示）、`examples/seamless_world_demo/`（无缝大世界演示）、`examples/benchmarks/`（性能基准）。
- **`vx.test`**（零宏单元测试框架）：
  - 静态自动注册、支持 `--filter` / `--list`、`source_location` 失败定位与 `Result<T>` / `Status` 断言（当前共 **28 项** CTest：含核心模块单测、`vx_tools_tests` 全阶段回归及编辑器/演示/打包/播放器无头冒烟验证）。
- **实战 Demo 游戏与基准套件（Phase 13）**：
  - `examples/arena_game/`（`vx_arena_game`，*Crystal Arena*）：串联 PBR/阴影/多点光源、`vx.physics` 刚体/触发器/射线接地检测、`vx.audio` 3D 空间音效、`DebugDraw`、`Renderer2D` 游戏 HUD 与 `DebugOverlay` 实时调试面板；支持 `WASD`/方向键移动、`Space` 跳跃、`R` 重开、`F1`/`F2`/`Tab` 调试面板，以及 `--null`/`--headless`/`--autoplay`/`--frames=<N>` 无头自动验证。
  - `examples/benchmarks/`（`vx_benchmarks`）：零外部依赖测量内存分配器、`SlotMap`、视锥剔除、`JobSystem`、ECS 遍历、物理步进与 3D 软混音器实时倍率（支持 `--quick`）。

完整的 7 阶段路线图与模块依赖图请见 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)。

## 跨平台支持矩阵

| 平台 | 编译器 | `import std;` 标准库 | 构建脚本 / 预设 | 未来图形后端 |
|---|---|---|---|---|
| **Windows**（x64 / arm64） | MSVC 14.36+（VS 2022/2026） | Microsoft STL（`std.ixx`） | `scripts/build.ps1`（`msvc-debug` / `msvc-release`） | Vulkan 1.4 + 静态 GLFW 3.4 + Slang |
| **Linux**（x64 / arm64） | Clang 18+ / GCC 15+ | `libc++` / `libstdc++` | `scripts/build.sh`（`linux-clang-*` / `linux-gcc-*`） | Vulkan 1.4 + 静态 GLFW 3.4 + Slang |
| **macOS**（arm64 / x64） | Homebrew LLVM Clang 18+ | `libc++` | `scripts/build.sh`（`macos-clang-*`） | Vulkan（MoltenVK）+ 静态 GLFW 3.4 + Slang |

## 构建与测试

需要 **CMake 3.30+** 和 **Ninja**。

```powershell
# Windows（PowerShell）
pwsh -NoProfile -File scripts/build.ps1 -Preset msvc-debug -Test -RunDemo
pwsh -NoProfile -File scripts/build.ps1 -Preset msvc-release -Test -RunDemo
```

```bash
# Linux / macOS
bash scripts/build.sh --test --run-demo
bash scripts/build.sh --preset linux-gcc-release --test --run-demo
```

### 高清模型加载与纹理过滤

编辑器默认对自包含的静态 glTF / GLB 模型生成本机缓存。项目模式写入项目的 `Cache/Models`，直接打开工作区时使用 `build/Cache/Models`。控制台显示加载来源、耗时、网格字节数、含 Mipmap 的纹理字节数和缓存大小。资源字节数不含驱动分配开销。

首次导入会生成网格、材质绑定与完整贴图层级。重新打开时按源内容和缓存版本验证，内容不符或校验失败会重新生成。同一资产管理器内直接复用已加载的模型，替换源文件后可重启编辑器重新导入。含外链资源的模型和蒙皮动画模型暂不使用该磁盘缓存。缓存采用未压缩数据，可能比源文件大，关闭编辑器后可删除生成的 `.vxmodel` 文件释放空间。

材质默认使用三线性过滤并请求 8 倍各向异性过滤，实际倍率受 Vulkan 设备限制。不支持各向异性的设备回退到三线性过滤。引擎用户可在首次创建采样器前调用 `AssetManager::set_texture_sampling` 设置倍率和 LOD 偏移。

### 视口抗锯齿

在「环境遮蔽、抗锯齿与大世界画质」中可以关闭抗锯齿，或选择 FXAA、TAA、TAA + FXAA（默认）。建议在相同机位下对比跑跳时的角色轮廓和远处草木。切换模式后会清除上一模式的历史帧。

### 大世界跳跃验证

macOS 使用 Homebrew LLVM 和 Ninja 即可运行 Debug 构建与测试，无需安装 PowerShell。

```bash
bash scripts/build.sh --preset macos-clang-debug --test
```

常规测试中的 `vx_editor_jump_smoke` 使用 Null 后端，创建无缝大世界，从编辑模式进入播放，以 60 Hz 连续起跳两次。它检查起跳高度、相机位移和落地回稳。没有兼容 Vulkan 设备时，硬件用例会标为 `[SKIP]`，可在构建目录的 `Testing/Temporary/LastTest.log` 中核查原因。

在可访问 Metal 的 Mac 上执行以下命令，额外检查真实 Vulkan 渲染并保存第一跳的 60 张连续视口截图。

```bash
bash scripts/build.sh --preset macos-clang-debug --test --capture-jump
```

Windows 使用 `pwsh -NoProfile -File scripts/build.ps1 -Preset msvc-debug -Test -CaptureJump`。截图和日志写入当前预设构建目录下新建的 `jump.*` 文件夹。截图模式要求 Vulkan，无法初始化时返回失败。第一跳的同步回读会改变帧间时序，第二跳不回读。离屏图像可用于检查重影与模型错位，显示器上的横向撕裂仍需在窗口模式下验证。

### 在编辑器中新建场景

选择「文件 → 新建场景…」或在编辑模式按 Ctrl+N。默认打开「通用模板」，其中「基础 3D 场景」包含主相机、点光源和带碰撞的地面，「空白场景」不包含任何实体。「示例场景」提供引擎功能展示、第三人称训练场和无缝大世界。

选择模板后点击「创建」会替换当前场景并清空撤销记录。需要保留修改时，请先按 Ctrl+S 保存。点击「取消」或按 Esc 可返回当前场景。

### 直接载入 FBX 角色

1. 在「布局」的资产浏览器双击 FBX，或拖到视口、层级树。使用 ufbx 直接读取源文件，不启动 Blender。Mixamo 角色应下载 With Skin，例如将 `Walking.fbx` 放在 `editor/assets/animations/`。只有骨骼与动作的 Without Skin 文件请拖到已有角色的「外部动画管理」。
2. 在 AnimatorComponent 中切换内置剪辑。若单动作文件的动画栈名为 `mixamo.com`，会用文件名命名。对名为 Walking、Walk、Running 或 Run 的此类文件，编辑器保留原始位移剪辑，另生成原地版本，并在骨架匹配时补充待机。普通静态附件随所属节点移动。没有动作的可识别人形角色使用默认动作。
3. 在「实体」中选择「将选中实体配置为第三人称主角」，保存后试玩。默认奔跑模式下按 Z 切换步行。
4. 外链贴图放在模型目录或其 `Textures/` 子目录。原生加载支持内嵌与外链基础色、法线及自发光贴图，读取金属度和粗糙度标量。蒙皮采用线性混合，每个顶点保留权重最大的八个骨骼，形态键使用最终目标。自包含文件可复用 `.vxskin` 磁盘缓存。带外链的文件跳过磁盘缓存，更新后重启编辑器刷新内存缓存。
5. 需要打包时，请把角色和贴图置于 `editor/assets/`、项目 `SourceAssets/` 或 `Content/` 内。编辑器会收集已加载角色引用的外链贴图。

### 使用 Blender 批量转换 FBX 并登记角色库

从仓库根目录执行下面的命令，打开或创建独立项目。已有项目会加载 `Content/main.json`。加上 `--play` 可直接试玩。

```powershell
.\build\msvc-debug\bin\vx_editor.exe --project=projects/Local
```

1. 把单骨架 FBX 放进项目的 `SourceAssets/角色名/`，外置 DDS 放到同级 `Textures/`。编辑器也能读取仓库内的素材。导入由 Blender 后台进程处理，已经在 Blender 5.3.1 上验证。配置时查找不到 Blender 可以传入 `"--blender=完整可执行文件路径"`。播放器无需安装 Blender。
2. 在「布局」的资产浏览器点「项目」，进入源文件夹。使用「Blender 批量导入 FBX」处理当前目录。完成后「角色库」显示角色轮廓图，将鼠标移到卡片上可以查看来源、编号和候选依赖数。拖入场景可创建蒙皮实体。
3. 先保存现有工作，再进入「战斗 UI」。选定角色，点「新建战斗训练场」。此操作会替换当前场景。战斗属性可以显示骨架、切换正面视角、指定连招剪辑。在「角色导入与材质」里校正目标骨骼名称、分件基础色、法线、金属度、粗糙度、最大贴图尺寸和减面比例。重新导入后重新打开项目或新建训练场刷新已载入的网格。
4. 按 Ctrl+S 保存。选中主角后可导出角色预制体。武器、敌人和弹簧臂相机是训练场的独立实体，由场景保存。点击「播放」验证角色动作。
5. 「打包」将项目包写到 `Builds/game.vxpak`。收集场景直接引用的项目资源、内置素材、外链 glTF 缓冲与图像，以及必要脚本和着色器。脚本动态拼接的资源路径需另外登记。

用命令行重复导入、保存训练场并验证换武攻击时，可在全新测试项目中执行以下命令。`--save-project-scene` 会覆盖该项目的默认场景和同名主角预制体。

```powershell
.\build\msvc-debug\bin\vx_editor.exe --project=projects/Local --import-fbx=editor/assets/角色名/模型.fbx --battle --save-project-scene --verify-character --frames=20
.\build\msvc-debug\bin\vx_editor.exe --project=projects/Local --pack-project --null --frames=3
.\build\msvc-debug\bin\vx_player.exe --pak=projects/Local/Builds/game.vxpak
```

#### 项目文件与兼容范围

- `game.vxproject` 标记项目格式。每个源路径对应一个 GUID，`Content/<GUID>.meta` 保存源路径和候选 DDS 列表，`<GUID>.import.json` 保存转换设置，`<GUID>.glb` 包含可播放的模型、贴图和动作。同路径重新导入保留编号。移动源文件时同步更新元数据中的源路径，保持编号文件名不变。
- 原始文件和导入配置应分别备份。仓库默认忽略本地测试项目、GLB 和生成缓存。需要多人协作时，应另行管理原始素材和已生成的二进制资源。
- 共享预设按目标骨架的静止姿态和局部坐标烘焙 14 个动作，支持 `bones` 手动映射。导入不读取 FBX 原动画。首版主要适配已有蒙皮的单骨架人形角色，默认启用人形映射。非人形模型可在导入配置里设 `"humanoid": false` 后重新导入。
- CPU 支持 1024 个节点，每个材质组最多使用 256 个有效骨骼，每个顶点最多 8 个权重。带 `_Phy` 后缀的辅助骨使用阻尼弹簧。减面比例作用于导入时生成的单一网格，运行时不会按距离切换多级网格。

### 给已有角色绑定外部行走动画

1. 在「布局」中选择带有 AnimatorComponent 的角色实体。若尚未配置控制器，可用「实体 → 将选中实体配置为第三人称主角」同时设置控制器和跟随相机。
2. 在属性检查器的「外部动画管理」中，将资产浏览器里的 FBX、GLB 或 glTF 拖到「动作路径」输入框。也可以输入虚拟路径，例如 `/workspace/editor/assets/animations/Walking.fbx`。示例动作需自行准备。
3. 点击「导入并预览」。外部动画管理直接读取 FBX 7.x 二进制或 ASCII 的骨骼动画，无需 Blender 和中间文件。单动作使用文件名，多动作使用动画栈名称。推荐使用 Mixamo 导出的单层、逐帧烘焙动作，带或不带蒙皮均可。项目内置 ufbx 0.25.0（见 `third_party/ufbx/LICENSE`），忽略几何数据及内嵌贴图，统一为右手系、Y 轴向上、米制，再将动画栈烘焙为本地变换关键帧。仅需动作时推荐选择 Without Skin。角色网格可直接拖到视口加载。
4. 由控制器负责移动时保留「原地播放」。改变选项后重新导入同一路径即可更新动作。用 AnimatorComponent 下的播放、循环、时间进度和剪辑列表检查姿态。
5. 点击「将当前动作绑定为步行」，角色回到待机。其他状态可在「动画状态机配置」中选择剪辑。保存场景后进入试玩。默认奔跑的 MMO 控制模式下可按 Z 切换步行，再按 W 前进。

场景保存动作库路径、原地播放选项和控制器的剪辑名称。重新加载场景时会重新读取动作文件，请保留引用的 FBX、GLB 或 glTF 及其外部依赖。已有场景仍可引用旧版转换生成的 GLB。

### 在编辑器中配置战斗界面

启动 `vx_editor`，进入顶部「战斗 UI」。从空白项目试用时，先保存当前工作，再点视口上方「新建战斗训练场」。也可运行以下命令直接打开训练场。

```powershell
.\build\msvc-debug\bin\vx_editor.exe --battle
```

1. 在「战斗属性」中添加文本、生命、能量、蓄力或技能控件。拖动控件调整位置，也可以在属性中设置相对锚点、宽高、颜色和可见性。技能按钮通过技能标识关联，删除技能后需重新绑定。
2. 点击技能格编辑名称、类型、消耗、冷却、读条和距离。相同的非空冷却组共用技能冷却。「巨剑替换」指定换武后该格对应的技能。训练场将巨剑的第 1、3 格对调，切回双刀不会刷新冷却。
3. 在底部选择双刀或巨剑，拖动时间线的命中点和取消窗口起点。时间单位为每秒 60 帧，各窗口持续到动作结束。通过「连招动画绑定」选择三个轻击剪辑和重击剪辑，勾选「预览」后拖动帧位检查姿态。武器起手类型在右侧单独设置。
4. 按 Ctrl+S 保存场景。点击「播放」进入试玩，点击「停止」恢复试玩前状态。可用 `--battle --play` 直接试玩训练场。

| 操作 | 默认键位 |
|---|---|
| 面向范围内的敌人进行三段轻击 | J 连按 |
| 蓄力重击 | 按住 K，松开发动 |
| 正面格挡，开始阶段可弹反 | 按住 L |
| 后撤闪避 | U |
| 切换双刀和巨剑 | I |
| 切换目标、释放技能 | Tab、数字 1 到 9 或点击技能格 |

目前工作区编辑场景中的首个角色。控件布局和武器参数跟随场景保存，运行时输入缓存和当前连段不写入场景。编辑器时间线控制两套武器的攻击时序，尚未提供任意节点连招图。

### Windows 独立游戏分发

在编辑器中选择「文件 → 一键导出独立游戏」，再从仓库根目录运行以下命令。

```powershell
pwsh -NoProfile -File scripts/build.ps1 -Preset msvc-release -Test
pwsh -NoProfile -File scripts/package-game.ps1
```

脚本会校验已有的 `build/dist/VitaminXGame/game.vxpak`，检查 Release 播放器的 DLL 依赖，生成 `build/dist/VitaminXGame-win64.zip`。也可用 `-Pak` 指定其他独立游戏资源包。修改场景后请先重新导出资源。

将 ZIP 发给玩家，解压后保持 `VitaminXGame.exe` 与 `game.vxpak` 同目录。MSVC 发布版使用静态运行库（`/MT`），无需另装 VC++ 运行库。图形模式仍需支持 Vulkan 的显卡和驱动。调试版使用 `/MTd`，仅用于本地开发。

单独分发无缝大世界演示时，无需导出编辑器场景。完成 Release 构建后运行 `pwsh -NoProfile -File scripts/package-game.ps1 -SeamlessWorld`。将 `build/dist/vx_seamless_world_demo-win64.zip` 完整解压后启动 `vx_seamless_world_demo.exe`，保留同级 `shaders` 目录。如果本地存在 `editor/assets/bloodelffemale_hd.glb`，脚本会将它放入包内的 `models` 目录，否则使用内置人形。

### 运行可玩 Demo 游戏与基准测试

```powershell
# 完整可玩 3D/2D Demo 游戏（WASD/方向键移动、Space 跳跃、R 重开、F1/F2/Tab 调试面板）
.\build\msvc-release\examples\vx_arena_game.exe

# 无头/自动游玩验证
.\build\msvc-release\examples\vx_arena_game.exe --headless --autoplay --frames=120

# 核心性能基准套件
.\build\msvc-release\examples\vx_benchmarks.exe
```

### 核心性能基准实测（Windows / MSVC Release）

| 基准项 | 总耗时 | 吞吐 / 指标 |
|---|---:|---|
| `LinearAllocator::allocate(32B)` | 9.43 ms | 4.72 ns/op（212.0 M/s） |
| `PoolAllocator::alloc+free(64B)` | 13.86 ms | 6.93 ns/op（144.3 M/s） |
| `SlotMap (insert+get+iter)` | 3.57 ms | 168.15 M ops/s |
| `Frustum::intersects + Mat4*Mat4` | 12.51 ms | 79.94 M checks/s |
| `JobSystem::parallel_for` | 0.49 ms | 4095.00 M items/s |
| `ECS view::each (10000 ents x 100)` | 2.71 ms | 0.027 ms/frame |
| `ECS parallel_each (10000 ents x 100)` | 7.36 ms | 0.074 ms/frame |
| `PhysicsWorld::step+ray (120 bodies)` | 8.49 ms | 0.071 ms/step |
| `SoftwareMixer (16x3D voices, 48kHz)` | 22.44 ms | 190.1x realtime |

## 快速示例

```cpp
import std;
import vx.core;

struct EntityTag {};
using EntityHandle = vx::Handle<EntityTag>;

int main() {
    vx::log::info("你好，{}！", "VitaminX");

    vx::mem::LinearAllocator scratch(vx::kib(64)); // 帧级线性分配器
    vx::mem::PoolAllocator entities(64, 1024);     // 定长对象池

    auto e = EntityHandle::make(1, 1);
    vx::time::FrameTimer timer(1.0 / 60.0);
    vx::time::ScopedProfile prof("frame");         // 作用域耗时统计

    vx::log::info("实体 valid={}, raw={:#x}, scratch 已用={} B",
                  e.is_valid(), e.raw(), scratch.used_bytes());
    return 0;
}
```
