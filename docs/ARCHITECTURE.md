# VitaminX 架构设计与路线图

VitaminX 采用自底向上的分层架构，完全基于 **C++23 模块（`import std;`）** 构建。所有模块均遵循无环依赖、零导出宏、显式错误处理与确定性内存管理原则，并从一开始面向 **Windows / macOS / Linux** 跨平台设计。

## 模块依赖图

```mermaid
flowchart TD
    STD["std（C++23 标准库模块）"]

    subgraph P1["Phase 1：基础核心层"]
        CORE["vx.core\n(:types, :platform, :error, :time, :log, :memory)"]
        TEST["vx.test\n（零宏测试框架）"]
    end

    subgraph P2["Phase 2：容器、文本与 IO"]
        CONT["vx.containers\n(SparseSet, SlotMap, SmallVector, RingBuffer, BitSet)"]
        TEXT["vx.text\n(StringUtils, UTF-8, StringInterner)"]
        IO["vx.io\n(Binary, JSON, VFS)"]
    end

    subgraph P3["Phase 3：数学与几何"]
        MATH["vx.math\n(Vec/Mat/Quat, Transform, Bounds, Ray, Frustum, Color, Rng)"]
    end

    subgraph P4["Phase 4：并发、事件与反射"]
        ASYNC["vx.async\n(JobSystem, Work-Stealing, Lock-Free Queues, Channel)"]
        EVENT["vx.event\n(EventBus, Signal, 延迟队列)"]
        REFL["vx.reflect\n(编译期 TypeId 与属性反射)"]
    end

    subgraph P5["Phase 5（当前）：ECS"]
        ECS["vx.ecs\n(Entity, World, View, CommandBuffer, 并行调度)"]
    end

    subgraph P6["Phase 6：平台与渲染硬件接口"]
        PLAT["vx.platform\n（窗口与输入，静态 GLFW 3.4 隔离在实现单元）"]
        RHI["vx.rhi\n（Device, CommandList, Buffer, Pipeline, RenderGraph）"]
        VK["vx.rhi.vulkan\n（Vulkan 1.4 后端 + MoltenVK + Slang/SPIR-V）"]
    end

    subgraph P10["Phase 10–11：物理与空间音频"]
        PHYS["vx.physics\n（SpatialHashGrid、Sphere/Box/Capsule 窄相、刚体求解器、射线拾取）"]
        AUDIO["vx.audio\n（WAV 编解码、程序化合成、多总线 3D 软混音器、Null/miniaudio/WinMM 后端）"]
    end

    subgraph P7["Phase 7–9：通用游戏引擎层"]
        ENGINE["vx.engine\n（内置组件、AssetManager、Loaders、Scene、DebugDraw、Renderer2D、PBR SceneRenderer、Application）"]
    end

    STD --> CORE
    CORE --> TEST

    CORE --> CONT
    CORE --> TEXT
    CONT --> IO
    TEXT --> IO

    CORE --> MATH

    CORE --> ASYNC
    CONT --> ASYNC
    CORE --> EVENT
    CORE --> REFL

    CONT --> ECS
    ASYNC --> ECS
    EVENT --> ECS
    REFL --> ECS

    CORE --> PLAT
    EVENT --> PLAT
    MATH --> RHI
    CORE --> RHI
    RHI --> VK
    PLAT --> VK

    ECS --> PHYS
    EVENT --> PHYS
    MATH --> PHYS
    CORE --> AUDIO
    CONT --> AUDIO
    MATH --> AUDIO
    IO --> AUDIO
    PHYS --> ENGINE
    AUDIO --> ENGINE
    ECS --> ENGINE
    IO --> ENGINE
    MATH --> ENGINE
    VK --> ENGINE
    ASYNC --> ENGINE
    REFL --> ENGINE
```

## 阶段路线图

| 阶段 | 模块 | 核心交付物 | 状态 |
|---|---|---|---|
| **Phase 1** | `vx.core`, `vx.test` | 基础类型/句柄/标志/哈希、平台检测与宿主目录、`Result<T>` 错误处理、单调计时与性能剖析、多 Sink 日志、`System`/`Linear`/`Pool`/`FreeList` 分配器、零宏微测框架 | 已完成 |
| **Phase 2** | `vx.containers`, `vx.text`, `vx.io` | `SparseSet`、`SlotMap`、`SmallVector`、`RingBuffer`、`BitSet`、字符串工具、严格 UTF-8、`StringInterner`、字节序 `ByteReader`/`ByteWriter`、RFC 8259 JSON、`VirtualFileSystem` | 已完成 |
| **Phase 3** | `vx.math` | 右手 Y-up 列主序 `Vec`/`Mat`/`Quat`/`Transform`、Vulkan `[0, 1]` 投影（含 Reversed-Z）、AABB/Sphere/Plane/Ray/Frustum 求交、`Color`（sRGB/线性）、PCG32 `Rng` | 已完成 |
| **Phase 4** | `vx.async`, `vx.event`, `vx.reflect` | 缓存行对齐无锁 SPSC/MPMC 队列、支持 DAG 与 `parallel_for` 的工作窃取 `JobSystem`、`Channel`、可重入 `Signal` 与 `EventBus`、编译期 `TypeId` 与 `TypeRegistry` | 已完成 |
| **Phase 5** | `vx.ecs` | 代际实体句柄、基于 `SparseSet` 的紧凑组件池、全局资源、最小驱动池多组件 `View`（支持并行遍历）、线程安全延迟 `CommandBuffer`、读写冲突波次并行 `Schedule` | 已完成 |
| **Phase 6** | `vx.platform`, `vx.rhi`, `vx.rhi.vulkan` | 窗口与输入抽象（静态 GLFW 3.4 隔离在 `.cpp` 实现单元内）、零头文件泄漏 RHI 与 `RenderGraph`、基于官方 `vulkan.cppm` 模块（`vk::raii::*`）的现代动态渲染 Vulkan 后端及三角形示例 | 已完成 |
| **Phase 7** | `vx.engine` | 通用 3D/2D 引擎层：内置 ECS 组件与反射注册、程序化几何体与 `AssetManager`、`Scene` 层级变换传播与 JSON 序列化、带视锥剔除与 `RenderGraph` 的 `SceneRenderer`、`Application` 主循环框架及 `vx_engine_sandbox` 示例 | 已完成 |
| **Phase 8** | `vx.rhi` / `vx.rhi.vulkan` / `vx.engine` | 真深度缓冲（`D32_Float`）、纹理与采样器（Staging 上传）、Uniform Buffer 与 `BindGroup`、纯 C++23 TGA/BMP 编解码与 glTF 2.0 加载器 | 已完成 |
| **Phase 9** | `vx.rhi` / `vx.rhi.vulkan` / `vx.engine` | Cook-Torrance GGX PBR + 多点光源、离屏方向光阴影贴图（3×3 PCF 软阴影）、`DebugDraw` 3D 线框绘制、`Renderer2D` 精灵批渲染与 3-Pass `RenderGraph`（`shadow_map` → `scene_main` → `overlay`） | 已完成 |
| **Phase 10** | `vx.physics` / `vx.engine` | **纯 C++23 轻量物理与碰撞模块**：`SpatialHashGrid` 宽相、6 组形状窄相（Sphere/Box/Capsule）、迭代冲量与摩擦刚体求解器、触发器/碰撞事件、射线拾取及 `RigidBodyComponent` ECS 自动同步 | 已完成 |
| **Phase 11** | `vx.audio` / `vx.engine` | **纯 C++23 空间音频模块（无外部窗口库耦合）**：WAV 8/16/24-bit 与 float32 解码、16-bit WAV 编码、程序化正弦/方波/碰撞音效、多总线 3D 软混音器（`tanh` 软限幅）、`Null`/可选 `miniaudio`/Windows 原生 `WinMM` 后端及 `AudioListenerComponent`/`AudioSourceComponent` 自动同步 | 已完成 |
| **Phase 12** | `vx.engine` 工具链 | **内置工具链层**：跨平台 VFS 内容哈希资产热重载器（`:hot_reload` + `AssetManager` 原位重载与 `BindGroup` 缓存刷新）、`vx.reflect` 实时属性检查/编辑/JSON 导出器（`:inspector`）、纯 C++23 内嵌 `160×60` 防渗色 ASCII `8×8` 位图字体与实时 `Profiler`/检查器 HUD（`:overlay`） | 已完成 |
| **Phase 13** | 实战 Demo / 基准 | **收官阶段**：完整可玩 3D/2D 实战 Demo 游戏 `vx_arena_game`（*Crystal Arena*，支持 `--null`/`--headless`/`--autoplay`）、核心子系统性能基准套件 `vx_benchmarks`、共享 `vx_engine_shaders` 目标与三平台 CI 冒烟集成 | 已完成 |
| **Phase 14** | `vx.ui` / `vx.platform` / `vx.engine` | **交互式 UI 与纯 C++23 TrueType 中文字体系统**：UTF-8 输入法回调支持、零第三方依赖 `.ttf`/`.ttc` 解析（`cmap` 4/12、简单/复合字形、4× 垂直超采样抗锯齿、`1024×1024` 动态图集与系统 CJK 字体自动探测）、栈式行列布局、即时模式交互控件、交互式中文反射检查器 `ReflectInspector::draw_ui()` 及升级版 `vx_engine_sandbox` / `vx_arena_game` | 已完成 |
| **Phase 15** | `vx.ui` / `vx.engine` | **现代 SDF UI 升级**：单 Quad 硬件抗锯齿圆角/垂直渐变/阴影/图标与 HiDPI 字体光栅化（历史演进，已于 Phase 16 替换为 Dear ImGui） | 已完成 |
| **Phase 16** | `third_party/imgui` / `vx.ui` / `vx.engine` | **Dear ImGui (`v1.93.1-docking`) 模块化集成**：在 `.cpp` 实现单元严格隔离 `imgui.h`，对外保持纯 C++23 模块接口（`:draw_data` / `:context`）；支持 Docking、键盘导航、`RendererHasTextures` 动态中文字体图集、`imgui.{vert,frag}` sRGB 颜色准确转换、双缓冲 RHI 原生 `UiRenderer` 与编辑器级反射检查器 | 已完成 |
| **Phase 17** | `vx.ui` / `vx.engine` / `vx_editor` | **可视化引擎编辑器工作台**：离屏 `SceneRenderer` 3D 视口纹理自适应缩放与外部纹理注册、自由漫游 `EditorCamera`、世界 AABB 射线拾取、3D `TransformGizmo`（平移/旋转/缩放 + 层级局部空间换算）、增强场景 JSON 序列化（网格/光源/刚体）、可增删组件检查器、实时日志控制台、VFS 资产浏览器、四联 ImGui Docking 布局及 Play/Pause/Stop 场景快照还原 | 已完成 |
| **Phase 18** | `vx.rhi` / `vx.rhi.vulkan` / `vx.engine` | **现代 3D 渲染画质升级**：`R16G16B16A16_Float` HDR 目标 + `BlendMode::Additive`、纯 C++23 PNG 编解码器（完整 RFC 1950/1951 Inflate + 5 种滤波）与程序化斜切法线贴图、多贴图 PBR（`normal`/`mr`/`emissive`）+ 屏幕空间切线架 + IBL 天空反射近似、程序化物理天空盒与半分辨率 Bloom + ACES Filmic 色调映射多 Pass `RenderGraph` | 已完成 |
| **Phase 19** | `vx.engine` | **骨骼动画、3D 粒子与异步资产加载**：64 骨骼 `SkeletonAsset` / `AnimatorComponent` 与 GPU 蒙皮着色器（`skinned_mesh3d.vert`）、程序化三节摆动灯塔与 glTF 蒙皮加载接口；HDR 叠加发光 3D 广告牌粒子系统（`ParticleEmitterComponent` + `ParticleRenderer`）；基于 `vx.async` 线程池的 `AsyncAssetLoader` 多线程解码 + 主线程 GPU 上传 | 已完成 |
| **Phase 20** | `third_party/lua` / `vx.script` / `vx.engine` / `vx_editor` | **Lua 5.4.8 脚本热更与编辑器进阶**：C++23 模块化 `vx.script`（PIMPL 零 `lua.h` 泄漏 + FNV-1a VFS 热重载 + 原生 ECS/反射绑定）、编辑器 `UndoStack`（`Ctrl+Z/Y`）、层级树拖拽改父节点、环境/后处理实时调参面板、内置 `Profiler` 耗时图表、`.gitignore` 与全套单元测试（共 **21 项** CTest） | 已完成 |
| **Phase 21** | `third_party/miniaudio` / `vx.audio` / `vx.engine` / `vx_editor` | **编辑器工作流闭环**：集成官方 **miniaudio 0.11.26** 跨平台真实音频输出与编辑器内试听；场景 **JSON v2 全组件序列化**（含法线贴图、音源、听者、粒子、骨骼动画、脚本与包围盒）；一等 **Prefab（`.vxprefab.json`）导出与实例化**；精确 **Play-In-Editor 状态快照回滚**（`PlaySessionSnapshot`，含选中实体与后处理参数）；升级**资产浏览器**（面包屑、分类筛选、搜索、卡片网格、双击打开/试听/实例化，以及跨视口/层级树/检查器的 `VX_ASSET_PATH` 拖放绑定）与内置示例资产 | 已完成 |
| **Phase 22** | `vx.rhi` / `vx.rhi.vulkan` / `vx.engine` / `vx_editor` | **现代渲染画质进阶**：RHI 多格式纹理上传（`format_bytes_per_pixel` 支持 `RGBA16F`）；纯 C++23 Radiance `.hdr`（RGBE/RLE）编解码与 fp16 打包；**Split-Sum 真实 HDR IBL** 预计算（`vx.engine:ibl`：Irradiance 卷积、4 档粗糙度 GGX Prefiltered 图集与 Hammersley BRDF LUT）；**3 级联 PSSM CSM 阴影图集**（纹素对齐防抖动 + 级联调试着色）；**半分辨率深度重构 SSAO + 5×5 双边滤波**；**FXAA 3.11 抗锯齿**与编辑器环境面板实时调参（内置 `studio_sunset.hdr`） | 已完成 |
| **Phase 23** | `vx.ai` / `vx.physics` / `vx.engine` / `vx_editor` | **动画状态机、物理控制器与游戏 AI 套件**：独立纯 C++23 **`vx.ai` 模块**（8 方向防切角 A* `NavGrid` + Bresenham 视线平滑、Seek/Flee/Arrive/FollowPath 转向、`Blackboard` + 完整 `BehaviorTree`）；`vx.physics` 新增 `raycast_all`、`overlap_sphere` 与 **胶囊体角色控制器**（`move_capsule_character`）；`vx.engine:animation` 升级为 **双剪辑交叉融合（Crossfade）、轻量 `AnimationStateMachine`、时间轴事件与骨骼姿态导出**；新增 `BoneSocketComponent` 与 `NavAgentComponent` 并接入编辑器调试可视化与检查器控制（共 **22 项** CTest） | 已完成 |
| **Phase 24** | `vx.script` / `vx.engine` / `vx_editor` | **脚本体验与工具链完善**：`vx.script` 解耦出纯 C++23 可插拔 **`IScriptBackend` 抽象**与 `ScriptFunctionDoc` 元数据（默认 `LuaScriptBackend`，保留 100% 兼容性）；新增 **`vx.engine:script_api`** 将实体、变换、全 13 种反射组件属性、键名输入、物理射线、音频播放、骨骼动画、粒子、AI 寻路与 `ScriptEventBus` 自定义事件队列全部暴露给脚本；提供基于 `TypeRegistry` 与函数文档的 **LuaLS（`---@meta` `vx_api.lua`）智能补全定义生成器**并在 `vx_editor` 菜单一键导出 | 已完成 |
| **Phase 25** | `vx.io` / `vx.engine` / `vx_cook` / `vx_editor` | **资产归档打包与独立发布管线**：`vx.io:pak` 实现零第三方依赖 **LZ77 压缩/解压、FNV-1a 64 位完整性校验、`.vxpak` 构建器（`PakBuilder`）与只读 `PakMount`**（透明接入 VFS、支持子目录列举与优先级热修覆盖）；`vx.engine:packager` 实现项目目录/文件映射收集、扩展名白名单、`manifest.json` 生成与完整性校验/解包；新增独立命令行工具 **`vx_cook`**（`pack`/`list`/`verify`/`unpack`/`--self-test`）与 `vx_editor` 一键导出（共 **23 项** CTest） | 已完成 |
| **Phase 26** | `vx.engine` / `vx_editor` / `shaders` | **完整 glTF 2.0 多部件与骨骼动画管线**：`loaders` 升级选择性高速 JSON 解析、节点层级变换烘焙、共享大缓冲顶点压缩与内嵌 PNG/BMP/TGA 按需解码（`load_gltf_scene`）；`mesh3d.frag` 增加 Alpha Cutout；`animation` 骨骼上限升至 **`256`**（16 KB `SkinUBO`），支持 `Joint::pre_transform` 兼容非骨骼 Pivot 父节点、记忆化任意拓扑求值、二分关键帧采样、多材质 `SkinnedSubMesh` 与高速流式 `animations` 解析；`SceneRenderer` 升级独立 `SkinUBO` 槽池与子网格 PBR 贴图蒙皮绘制；`ReflectInspector` 与 `vx_editor` 支持数百段动画搜索浏览器与时间轴实时预览 | 已完成 |
| **Phase 27** | `vx.platform` / `vx.engine` / `vx_player` / `vx_cook` / `vx_editor` | **一键发布独立游戏闭环与跨设备输入**：`vx.platform` 新增 `:actions`（`InputActionMap`）、GLFW 3.4 原生手柄轮询与全屏/窗口无缝切换；`vx.engine:packager` 新增 `GameLaunchConfig`/`GameManifest`、场景路径重写与 `export_standalone_release`；`renderer` 新增统一着色器前缀加载辅助 `apply_default_shader_paths`；`script_api` 新增动作/轴查询函数；新增独立播放器 **`vx_player`**（零开发路径依赖，直接挂载同目录 `game.vxpak` 并从归档 `/shaders/` 读取 SPIR-V）、`vx_cook release` 与编辑器一键导出菜单（共 **24 项** CTest） | 已完成 |
| **Phase 28** | `vx.platform` / `vx.engine` / `vx_third_person_demo` / `vx_editor` | **第三人称角色控制与骨骼动画实战联动**：`vx.platform:actions` 新增 `Sprint`/`Attack`/`LookX`/`LookY` 默认绑定；`vx.engine:animation` 状态机升级浮点阈值（`FloatGreater`/`FloatLess`/`FloatGreaterEqual`/`FloatLessEqual`）与 `OnClipFinished` 转移；新增 **`vx.engine:character`**（胶囊体 `CharacterControllerComponent`、5 射线探针防穿墙 `SpringArmCameraComponent`、13 骨骼程序化人形资产 `make_demo_skinned_humanoid()` 及动作剪辑/挂点骨骼智能适配）；打通 JSON v2、反射检查器、7 个新 Lua API 与主循环系统；新增独立演示 **`vx_third_person_demo`**（兼容 `bloodelffemale_hd.glb`）与编辑器第三人称 PIE 模板（共 **25 项** CTest） | 已完成 |
| **Phase 29** | `vx.ui` / `vx.engine` / `vx_third_person_demo` / `vx_editor` | **WoW 风格目标锁定、战斗技能、AI 敌怪闭环、三段跳跃动画与运行时 HUD**：`vx.ui:context` 新增透明无输入叠加层与矩形/文字测量矢量 API；`vx.engine:character` 新增 10 动作 `make_demo_combat_humanoid()`、三段跳（`JumpStart -> Jump -> JumpEnd`）及 `Cast`/`Hit`/`Death` 战斗状态机（死亡态锁输入与动画）；新增 **`vx.engine:combat`**（阵营敌对、Tab/射线选目标、GCD/冷却、瞬发/读条与移动打断、近战/AOE/治疗/追踪弹道、护甲暴击、AI 敌怪巡逻→警戒→追击→攻击→回巢→复活闭环、飘字与事件派发）与 **`vx.engine:game_hud`**（头像/目标框、1–4 技能栏、施法条、3D 投影头顶姓名板与飘字）；全面打通 `Application` 主循环、反射、JSON v2、检查器与 7 个 `vx_combat_*` Lua API，并升级 `vx_third_person_demo` 与编辑器 PIE 战斗体验 | 已完成 |
| **工程主体化** | `editor/` / `tools/cook/` / `runtime/player/` / `modules/engine/shaders/` | **工具链与编辑器移入项目主体并模块化拆分**：`examples/editor`、`examples/cook_tool`、`examples/player` 与共享着色器 `examples/engine_sandbox/shaders` 全部迁入顶层主体目录，新增独立 CMake 选项 `VX_BUILD_EDITOR` / `VX_BUILD_TOOLS` / `VX_BUILD_RUNTIME`，主体产物统一输出至 `build/<preset>/bin/`；原 2491 行 `editor/main.cpp` 拆分为纯 C++23 模块 **`vx.editor.app`**（`editor_app.cppm` + `editor_app.cpp` + `editor_scenes.cpp` + `editor_assets.cpp` + `editor_panels.cpp` + `main.cpp`） | 已完成 |
| **Phase 30** | `vx.physics:bvh` / `vx.engine:world_streaming` / `vx_seamless_world_demo` / `vx_editor` | **魔兽世界风格无缝大世界引擎基础设施（上天 / 入地 / 下海 / 进建筑 / 进洞穴零加载）**：新增 **`vx.physics:bvh`**（`TriangleMeshBvh`、双面 Möller–Trumbore 射线求交、球/胶囊与三角形精确碰撞、`move_capsule_character` `step_height` 自动上台阶及 `move_capsule_free_3d`）；`SceneRenderer` 新增双面不写深度 Alpha 混合半透明水面管线；新增 `MeshColliderComponent`、`WaterVolumeComponent`、`ZoneVolumeComponent` 与 `CharacterControllerComponent` 三态移动（`Ground` / `Swimming` 3D 潜水+氧气条 / `Flying` 自由飞行）；新增 **`vx.engine:world_streaming`**（连续跨地块高度图+地表洞穴挖洞、`JobSystem` 后台异步生成/预算化上传/滞回卸载、双层石炉旅店+楼梯、地下水晶矿洞、半透明无尽之海+海底遗迹、+42m 云巅浮空岛、多区域光照平滑过渡与 `setup_wow_seamless_world`） | 已完成 |
| **Phase 32** | `vx.engine:animation` / `vx_editor` | **动画管理器、Blend Space、可视化状态机与动画分层**：独立动画编辑器、1D/2D Blend Space 步态相位同步、支持退出时间/优先级/中断保护/Root Motion 的可视化状态机节点画布、骨骼遮罩（自动保护物理骨）、`Override`/`Additive` 多层动画混合与 JSON 持久化 | 已完成 |
| **Phase 33** | `vx.engine:character` / `vx.engine:animation` / `vx.audio` | **第三人称角色运动优化**：WoW 疾跑、程序化转弯侧倾、180° 急停转身、下坡贴地吸附、重落地冲击与脚部 IK 屈膝缓冲、弹簧臂动态 FOV/障碍回弹缓冲/软锁定/镜头震动、脚步事件 3D 空间音效联动 | 已完成 |
| **Phase 34** | `vx.engine:animation` | **头发、衣物与角色物理升级**：材质预设（顺滑发丝/厚重布料/轻盈飘带/水下）、空间相位阵风湍流、世界空间运动惯性、水下径向浮力（消除垂直死点）与高流体阻尼、地面防穿插及一次性冲量衰减联动 | 已完成 |
| **Phase 35** | `vx.engine:components` / `vx.engine:renderer` / `vx.engine:animation` / `shaders` | **角色渲染与画质提升**：布料着色模型（Charlie 超细纤维 Sheen BRDF）、Skin/Hair/Cloth Fresnel 轮廓光、受击闪白（`trigger_animator_hit_flash`）、7 套面部表情预设平滑混合与战斗自动表情联动 | 已完成 |
| **Phase 36** | `vx.engine:combat` / `vx.engine:game_hud` | **战斗系统与打击感**：Hitstop 顿帧与子弹时间缩放、解析指数阻尼方向击退、受击方向角同步、韧性破防硬直、D–SSS 连击评级与 HUD 徽章、完美闪避/弹反反馈及武器刀光拖尾 | 已完成 |
| **Phase 37** | `vx.engine:rpg` / `vx.engine:combat` / `vx.engine:game_hud` | **RPG 装备、背包、消耗品、技能成长与战利品系统**：`ItemDatabase`（10 种内置道具）、7 槽位装备与裸属性基准重算防漂移、`attack_power` 伤害加成、消耗品回血/回能/冷却/上半身动画层联动、经验升级与 `RpgLevelUpEvent`、技能升阶、`LootTableComponent` 自动掉落结算、JSON v2 往返、检查器面板与 HUD 经验条 | 已完成 |
| **Phase 38** | `vx.engine:animation` / `vx.engine:world_streaming` / `vx.engine:renderer` | **大世界与性能优化**：骨骼动画距离分级 LOD（60Hz/30Hz/15Hz/休眠，跳过远景 IK 与弹簧物理）、流式地块按距离与视向前向优先级调度、内存预算驱逐（保护核心 3×3 区块）、远近松树动态滞回 LOD、渲染器蒙皮视锥剔除、可选中小物体距离剔除及不透明聚簇排序与绑定状态去重（共 **28 项** CTest） | 已完成（当前） |

## 跨平台策略（Windows / macOS / Linux）

| 层级 | Windows | macOS | Linux |
|---|---|---|---|
| **构建与工具链** | CMake 3.30+ / Ninja / MSVC 14.36+（`scripts/build.ps1`） | CMake 3.30+ / Ninja / Homebrew LLVM Clang 18+（`scripts/build.sh`） | CMake 3.30+ / Ninja / Clang 18+（`libc++`）或 GCC 15+（`scripts/build.sh`） |
| **基础层（`vx.core`–`vx.ecs`）** | 纯 C++23 `import std;`，`_dupenv_s` 隔离在 `platform.cpp` 全局模块片段 | 纯 C++23 `import std;`，Apple Silicon 128 B 缓存行，`~/Library/*` 目录 | 纯 C++23 `import std;`，XDG 配置/缓存目录，`Threads::Threads` |
| **窗口与输入（Phase 6 `vx.platform`）** | 静态 GLFW 3.4（Win32，隔离在 `.cpp` 实现单元） | 静态 GLFW 3.4（Cocoa/Metal Surface） | 静态 GLFW 3.4（Wayland/X11） |
| **空间音频（Phase 11 `vx.audio`）** | 纯 C++23 软混音器 + `WinMM` 原生回退 / 可选 `miniaudio` | 纯 C++23 软混音器 + 可选 `miniaudio`（CoreAudio）/ `Null` | 纯 C++23 软混音器 + 可选 `miniaudio`（PipeWire/ALSA）/ `Null` |
| **图形与着色器（Phase 6 `vx.rhi.vulkan`）** | Vulkan 1.4 + Slang → SPIR-V | Vulkan（MoltenVK/Metal）+ Slang → SPIR-V/MSL | Vulkan 1.4 + Slang → SPIR-V |
| **CI 矩阵** | `windows-latest`（`msvc-debug`, `msvc-release`） | `macos-latest`（`macos-clang-debug`, `macos-clang-release`） | `ubuntu-latest`（`linux-clang-debug`, `linux-clang-release`） |

## 设计原则

1. **纯 C++23 模块（`import std;`）** — 基础层模块零导出宏；所有平台/GPU 第三方头文件（Vulkan、GLFW 等）均严格隔离在后端 `.cpp` 实现单元的全局模块片段（Global Module Fragment）内。
2. **显式错误处理** — 可恢复错误统一返回 `vx::Result<T>`（`std::expected<T, vx::Error>`），携带 `ErrorCode`、上下文信息与 `std::source_location`；不变量违规统一经由 `vx::ensure` / `vx::panic` 处理。
3. **确定性内存管理** — 核心子系统均可通过 `vx::mem::IAllocator&` 接入帧级线性分配器、定长对象池或双向合并空闲链表，并提供完整的分配与峰值统计。
4. **严格警告卫生** — 所有 VitaminX 目标均通过 `VitaminX::ProjectOptions` 开启 `/W4 /WX`（MSVC）或 `-Wall -Wextra -Wpedantic -Werror`（Clang/GCC），并与 CMake 自动生成的 `std.ixx` 目标隔离。
5. **无环分层依赖** — 下层模块永不反向依赖上层模块；`vx.core` 仅依赖 C++23 标准库模块 `std`。
6. **全中文注释与文档** — 所有模块接口、实现注释与项目文档统一使用中文维护。
