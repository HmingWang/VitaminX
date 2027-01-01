// ============================================================================
// 模块分区：vx.engine:application（引擎应用主循环与生命周期）
// 功能：统一托管 JobSystem、VFS、窗口、RHI 设备（自动/Null/Vulkan）、资产管理器、
//       场景、ECS 并行调度器、场景渲染器与固定步长帧计时器，提供可派生扩展的应用框架。
// 核心接口：
//   RendererBackend（Auto/Null/Vulkan）, has_vulkan_backend()
//   EngineConfig, Application（initialize/step_frame/run/request_quit/should_quit/shutdown）
//   生命周期钩子：on_init/on_fixed_update/on_update/on_shutdown
// 用法：
//   import vx.engine;
//   class Sandbox final : public vx::engine::Application {
//       vx::Status on_init() override { return vx::ok(); }
//   };
//   int main() { return Sandbox{}.run({.app_name = "Sandbox", .headless = true, .max_frames = 5}); }
// ============================================================================
export module vx.engine:application;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.async;
import vx.event;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.platform;
import vx.ui;
import vx.script;
import vx.rhi;
import :components;
import :assets;
import :character;
import :scene;
import :combat;
import :rpg;
import :world_streaming;
import :renderer;
import :hot_reload;
import :inspector;
import :overlay;
import :async_loader;
import :script_api;

namespace vx::engine::detail {

// 模块内部后端桥接函数，由 backend_vulkan.cpp 或 backend_stub.cpp 二选一实现
bool has_vulkan_backend_impl() noexcept;
Result<std::unique_ptr<rhi::IDevice>> create_vulkan_backend_device(
    const std::string& app_name,
    platform::IWindow* window,
    bool enable_validation,
    bool vsync);

} // namespace vx::engine::detail

export namespace vx::engine {

// 渲染后端选择策略
enum class RendererBackend : u8 {
    Auto = 0,
    Null,
    Vulkan,
};

// 查询当前构建是否包含 Vulkan C++（Vulkan-Hpp）渲染后端
bool has_vulkan_backend() noexcept;

// 引擎启动配置
struct EngineConfig {
    std::string app_name{"VitaminX Engine"};
    u32 window_width{1280};
    u32 window_height{720};
    bool resizable{true};
    bool fullscreen{false};
    bool headless{false};
    bool vsync{true};
    bool enable_validation{platform::kIsDebug};
    RendererBackend backend{RendererBackend::Auto};
    f64 fixed_time_step{1.0 / 60.0};
    u32 job_threads{0};
    bool enable_physics{true};
    physics::PhysicsWorldConfig physics{};
    bool enable_audio{true};
    audio::AudioConfig audio{};
    bool enable_hot_reload{true};
    f64 hot_reload_interval_sec{0.25};
    bool enable_ui{true};
    f32 ui_font_size{15.0f};
    std::string ui_font_path{}; // 为空时自动加载系统默认中文字体
    OverlayConfig overlay{};
    u64 max_frames{0}; // 0 表示持续运行直到退出请求或关闭窗口
    SceneRendererConfig renderer{};
    bool dark_title_bar{false}; // 请求深色原生标题栏，默认沿用系统外观
};

// 引擎应用基类：封装完整子系统生命周期与固定/可变帧率主循环
class Application : public NonMovable {
public:
    Application() = default;
    virtual ~Application();

    // 按配置初始化全部引擎子系统并触发 on_init()
    Status initialize(const EngineConfig& config = {});

    // 推进单帧（事件轮询、固定步长、ECS 调度、场景渲染与提交）
    Status step_frame();

    // 初始化并持续运行主循环，退出时返回进程退出码
    int run(const EngineConfig& config = {});

    // 请求优雅退出主循环
    void request_quit() noexcept { quit_requested_ = true; }
    bool should_quit() const noexcept;
    bool is_initialized() const noexcept { return initialized_; }

    // 显式关闭并按逆序释放全部子系统
    void shutdown();

    // 访问各核心子系统
    const EngineConfig& config() const noexcept { return config_; }
    async::JobSystem& jobs() noexcept { return *jobs_; }
    io::VirtualFileSystem& vfs() noexcept { return vfs_; }
    platform::IWindow* window() noexcept { return window_.get(); }
    rhi::IDevice& device() noexcept { return *device_; }
    AssetManager& assets() noexcept { return *assets_; }
    Scene& scene() noexcept { return scene_; }
    ecs::Schedule& schedule() noexcept { return schedule_; }
    physics::PhysicsWorld& physics() noexcept { return *physics_; }
    const physics::PhysicsWorld& physics() const noexcept { return *physics_; }
    audio::AudioEngine& audio() noexcept { return *audio_; }
    const audio::AudioEngine& audio() const noexcept { return *audio_; }
    SceneRenderer& renderer() noexcept { return renderer_; }
    AssetHotReloader& hot_reloader() noexcept { return hot_reloader_; }
    const AssetHotReloader& hot_reloader() const noexcept { return hot_reloader_; }
    DebugOverlay& overlay() noexcept { return overlay_; }
    const DebugOverlay& overlay() const noexcept { return overlay_; }
    ui::UiContext& ui() noexcept { return *ui_; }
    const ui::UiContext& ui() const noexcept { return *ui_; }
    script::ScriptEngine& scripts() noexcept { return *scripts_; }
    const script::ScriptEngine& scripts() const noexcept { return *scripts_; }
    ScriptEventBus& script_events() noexcept { return script_events_; }
    const ScriptEventBus& script_events() const noexcept { return script_events_; }
    platform::InputActionMap& actions() noexcept { return actions_; }
    const platform::InputActionMap& actions() const noexcept { return actions_; }
    CombatSystemState& combat_state() noexcept { return combat_state_; }
    const CombatSystemState& combat_state() const noexcept { return combat_state_; }
    ItemDatabase& rpg_items() noexcept { return rpg_items_; }
    const ItemDatabase& rpg_items() const noexcept { return rpg_items_; }
    SeamlessWorldManager& seamless_world() noexcept { return seamless_world_; }
    const SeamlessWorldManager& seamless_world() const noexcept { return seamless_world_; }
    AsyncAssetLoader& async_loader() noexcept { return *async_loader_; }
    void set_inspected_entity(ecs::Entity entity) noexcept { inspected_entity_ = entity; }
    ecs::Entity inspected_entity() const noexcept { return inspected_entity_; }
    void set_simulation_paused(bool paused) noexcept { simulation_paused_ = paused; }
    bool is_simulation_paused() const noexcept { return simulation_paused_; }
    void set_gameplay_mouse_allowed(bool allowed) noexcept { gameplay_mouse_allowed_override_ = allowed; }
    bool is_gameplay_mouse_allowed() const noexcept { return gameplay_mouse_allowed_override_; }
    const OverlayStats& last_overlay_stats() const noexcept { return last_overlay_stats_; }
    time::FrameTimer& timer() noexcept { return timer_; }
    const RenderStats& last_render_stats() const noexcept { return last_stats_; }
    u64 frame_index() const noexcept { return frame_index_; }

protected:
    // 派生类可重写的生命周期钩子
    virtual Status on_init() { return ok(); }
    virtual void on_fixed_update(f64 fixed_dt) { (void)fixed_dt; }
    virtual void on_update(f64 dt) { (void)dt; }
    virtual void on_ui(ui::UiContext& ui) { (void)ui; }
    virtual void on_pre_render() {}
    virtual void on_shutdown() {}

    // 挂载资产或准备着色器前调用，便于派生类在初始化 SceneRenderer 前挂载 VFS 目录
    virtual Status on_mount_vfs(io::VirtualFileSystem& vfs) {
        (void)vfs;
        return ok();
    }

private:
    void register_builtin_systems();

    EngineConfig config_{};
    std::unique_ptr<async::JobSystem> jobs_{};
    io::VirtualFileSystem vfs_{};
    std::unique_ptr<platform::IWindow> window_{};
    std::unique_ptr<rhi::IDevice> device_{};
    std::unique_ptr<AssetManager> assets_{};
    Scene scene_{};
    ecs::Schedule schedule_{};
    std::unique_ptr<physics::PhysicsWorld> physics_{};
    std::unique_ptr<audio::AudioEngine> audio_{};
    SceneRenderer renderer_{};
    AssetHotReloader hot_reloader_{};
    DebugOverlay overlay_{};
    std::unique_ptr<ui::UiContext> ui_{};
    std::unique_ptr<script::ScriptEngine> scripts_{};
    ScriptEventBus script_events_{};
    platform::InputActionMap actions_{};
    CombatSystemState combat_state_{};
    ItemDatabase rpg_items_{make_default_rpg_item_database()};
    u32 rpg_rng_{0x517cc1b7u};
    SeamlessWorldManager seamless_world_{};
    std::unique_ptr<AsyncAssetLoader> async_loader_{};
    ecs::Entity inspected_entity_{ecs::Entity::invalid()};
    OverlayStats last_overlay_stats_{};
    time::FrameTimer timer_{1.0 / 60.0};
    event::ScopedConnection resize_conn_{};
    RenderStats last_stats_{};
    u64 frame_index_{0};
    bool initialized_{false};
    bool quit_requested_{false};
    bool simulation_paused_{false};
    bool gameplay_mouse_allowed_override_{false};
};

} // namespace vx::engine
