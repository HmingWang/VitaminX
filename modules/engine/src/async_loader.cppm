// ============================================================================
// 模块分区：vx.engine:async_loader（多线程异步资产加载器）
// 功能：复用 vx.async 工作窃取线程池在后台线程完成 VFS 文件读取与纹理
//       （TGA/BMP/PNG）/ glTF 2.0 网格解码，再由主线程调用 poll_uploads()
//       安全提交到 GPU AssetManager，避免主线程加载大资产时卡顿。
// 核心接口：
//   AsyncLoadState（Pending/Ready/Failed）, AsyncTextureTicket, AsyncMeshTicket
//   AsyncAssetLoader（request_texture/request_gltf_mesh/poll_uploads/pending_count）
// 依赖：vx.core, vx.async, vx.io, :components, :assets, :loaders
// 用法：
//   import vx.engine;
//   vx::engine::AsyncAssetLoader loader{jobs, vfs, assets};
//   auto ticket = loader.request_texture("/assets/albedo.png");
//   loader.poll_uploads(4);
// ============================================================================
export module vx.engine:async_loader;

import std;
import vx.core;
import vx.async;
import vx.io;
import :components;
import :assets;
import :loaders;

export namespace vx::engine {

enum class AsyncLoadState : u8 {
    Pending = 0,
    Ready,
    Failed,
};

struct AsyncTextureTicket {
    std::string path{};
    std::atomic<AsyncLoadState> state{AsyncLoadState::Pending};
    TextureAssetHandle handle{TextureAssetHandle::invalid()};
    std::string error_message{};

    bool is_ready() const noexcept { return state.load(std::memory_order_acquire) == AsyncLoadState::Ready; }
    bool is_failed() const noexcept { return state.load(std::memory_order_acquire) == AsyncLoadState::Failed; }
};

struct AsyncMeshTicket {
    std::string path{};
    std::atomic<AsyncLoadState> state{AsyncLoadState::Pending};
    MeshHandle handle{MeshHandle::invalid()};
    std::string error_message{};

    bool is_ready() const noexcept { return state.load(std::memory_order_acquire) == AsyncLoadState::Ready; }
    bool is_failed() const noexcept { return state.load(std::memory_order_acquire) == AsyncLoadState::Failed; }
};

// 多线程异步资产加载器
class AsyncAssetLoader : public NonMovable {
public:
    AsyncAssetLoader(async::JobSystem& jobs, io::VirtualFileSystem& vfs, AssetManager& assets) noexcept;

    std::shared_ptr<AsyncTextureTicket> request_texture(std::string_view virtual_path);
    std::shared_ptr<AsyncMeshTicket> request_gltf_mesh(std::string_view virtual_path);

    // 主线程调用：将已解码完成的资产上传至 GPU，返回本帧上传完成数量
    usize poll_uploads(usize max_per_frame = 8);

    usize pending_count() const;

private:
    struct DecodedTexture {
        std::shared_ptr<AsyncTextureTicket> ticket{};
        Result<ImageData> image{err(ErrorCode::InternalError, "")};
    };

    struct DecodedMesh {
        std::shared_ptr<AsyncMeshTicket> ticket{};
        Result<MeshData> mesh{err(ErrorCode::InternalError, "")};
    };

    async::JobSystem* jobs_{nullptr};
    io::VirtualFileSystem* vfs_{nullptr};
    AssetManager* assets_{nullptr};

    mutable std::mutex mutex_;
    std::atomic<usize> pending_{0};
    std::deque<DecodedTexture> ready_textures_{};
    std::deque<DecodedMesh> ready_meshes_{};
};

} // namespace vx::engine
