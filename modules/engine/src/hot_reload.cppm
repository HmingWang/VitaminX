// ============================================================================
// 模块分区：vx.engine:hot_reload（跨平台 VFS 资产热重载器）
// 功能：通过 64 位 FNV-1a 内容哈希轮询监听 VirtualFileSystem 中的资源文件
//       （同时兼容 PhysicalMount 与 MemoryMount），在内容变更时自动执行纹理
//       （.tga/.bmp）或 glTF 网格的原位热重载，或触发自定义重载回调并发布
//       AssetReloadedEvent 事件。
// 核心接口：
//   WatchedAssetKind（Texture/GltfMesh/Custom）
//   AssetReloadedEvent
//   AssetHotReloader（watch_texture/watch_gltf_mesh/watch_custom/unwatch/poll/poll_if_due）
// 依赖：vx.core, vx.io, vx.event, :assets
// 用法：
//   import vx.engine;
//   vx::engine::AssetHotReloader reloader;
//   reloader.watch_texture("/assets/wall.tga", &vfs);
//   reloader.poll(vfs, assets, &scene.world().events());
// ============================================================================
export module vx.engine:hot_reload;

import std;
import vx.core;
import vx.io;
import vx.event;
import :assets;

export namespace vx::engine {

// 被监听资产类型
enum class WatchedAssetKind : u8 {
    Texture = 0,
    GltfMesh,
    Custom,
};

// 资产热重载结果事件（经由 EventBus 发布）
struct AssetReloadedEvent {
    std::string virtual_path{};
    WatchedAssetKind kind{WatchedAssetKind::Custom};
    u64 new_hash{0};
    bool success{true};
    std::string error_message{};
};

// 跨平台内容哈希资产热重载器
class AssetHotReloader : public NonMovable {
public:
    AssetHotReloader() = default;

    // 监听纹理资产（可选传入 vfs 以在注册时立即记录基线哈希）
    void watch_texture(
        std::string_view virtual_path,
        const io::VirtualFileSystem* vfs = nullptr);

    // 监听 glTF 网格资产（.gltf / .glb）
    void watch_gltf_mesh(
        std::string_view virtual_path,
        const io::VirtualFileSystem* vfs = nullptr);

    // 监听任意 VFS 资源文件并绑定自定义重载回调
    void watch_custom(
        std::string_view virtual_path,
        std::function<Status(std::span<const byte>)> callback,
        const io::VirtualFileSystem* vfs = nullptr);

    bool unwatch(std::string_view virtual_path);
    void clear();
    usize watched_count() const noexcept { return entries_.size(); }

    void set_poll_interval(f64 seconds) noexcept {
        poll_interval_sec_ = std::max(0.0, seconds);
    }
    f64 poll_interval() const noexcept { return poll_interval_sec_; }

    // 立即轮询全部监听项，返回成功重载的资产数量
    u32 poll(
        io::VirtualFileSystem& vfs,
        AssetManager& assets,
        event::EventBus* events = nullptr);

    // 按 poll_interval_sec_ 节流轮询，返回本次成功重载的数量
    u32 poll_if_due(
        f64 dt_sec,
        io::VirtualFileSystem& vfs,
        AssetManager& assets,
        event::EventBus* events = nullptr);

private:
    struct WatchEntry {
        std::string virtual_path{};
        WatchedAssetKind kind{WatchedAssetKind::Custom};
        std::function<Status(std::span<const byte>)> custom_callback{};
        u64 last_hash{0};
        bool has_baseline{false};
    };

    void upsert_entry(WatchEntry entry, const io::VirtualFileSystem* vfs);

    std::vector<WatchEntry> entries_{};
    f64 poll_interval_sec_{0.25};
    f64 elapsed_sec_{0.0};
};

} // namespace vx::engine
