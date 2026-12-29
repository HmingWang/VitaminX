module vx.engine;

import std;
import vx.core;
import vx.text;
import vx.async;
import vx.io;

namespace vx::engine {

AsyncAssetLoader::AsyncAssetLoader(
    async::JobSystem& jobs,
    io::VirtualFileSystem& vfs,
    AssetManager& assets) noexcept
    : jobs_(&jobs), vfs_(&vfs), assets_(&assets) {}

std::shared_ptr<AsyncTextureTicket> AsyncAssetLoader::request_texture(std::string_view virtual_path) {
    auto ticket = std::make_shared<AsyncTextureTicket>();
    ticket->path.assign(virtual_path);

    if (const auto existing = assets_->find_texture(virtual_path); existing.is_valid()) {
        ticket->handle = existing;
        ticket->state.store(AsyncLoadState::Ready, std::memory_order_release);
        return ticket;
    }

    pending_.fetch_add(1, std::memory_order_relaxed);
    std::string path_copy{virtual_path};
    jobs_->submit([this, ticket, path_copy = std::move(path_copy)]() mutable {
        Result<ImageData> decoded = err(ErrorCode::Unsupported, "不支持的纹理格式");
        auto bytes_res = vfs_->read_bytes(path_copy);
        if (!bytes_res) {
            decoded = std::unexpected(bytes_res.error());
        } else {
            const std::string lower = text::to_lower_ascii(path_copy);
            if (lower.ends_with(".tga")) {
                decoded = decode_tga(*bytes_res);
            } else if (lower.ends_with(".bmp")) {
                decoded = decode_bmp(*bytes_res);
            } else if (lower.ends_with(".png")) {
                decoded = decode_png(*bytes_res);
            } else {
                decoded = err(ErrorCode::Unsupported, std::format("不支持的异步纹理扩展名: {}", path_copy));
            }
        }
        std::lock_guard lock(mutex_);
        ready_textures_.push_back(DecodedTexture{ticket, std::move(decoded)});
    });
    return ticket;
}

std::shared_ptr<AsyncMeshTicket> AsyncAssetLoader::request_gltf_mesh(std::string_view virtual_path) {
    auto ticket = std::make_shared<AsyncMeshTicket>();
    ticket->path.assign(virtual_path);

    if (const auto existing = assets_->find_mesh(virtual_path); existing.is_valid()) {
        ticket->handle = existing;
        ticket->state.store(AsyncLoadState::Ready, std::memory_order_release);
        return ticket;
    }

    pending_.fetch_add(1, std::memory_order_relaxed);
    std::string path_copy{virtual_path};
    jobs_->submit([this, ticket, path_copy = std::move(path_copy)]() mutable {
        auto decoded = load_gltf_mesh(*vfs_, path_copy);
        std::lock_guard lock(mutex_);
        ready_meshes_.push_back(DecodedMesh{ticket, std::move(decoded)});
    });
    return ticket;
}

usize AsyncAssetLoader::poll_uploads(usize max_per_frame) {
    usize uploaded = 0;
    const usize limit = std::max<usize>(max_per_frame, 1u);
    while (uploaded < limit) {
        std::optional<DecodedTexture> tex_item;
        std::optional<DecodedMesh> mesh_item;
        {
            std::lock_guard lock(mutex_);
            if (!ready_textures_.empty()) {
                tex_item = std::move(ready_textures_.front());
                ready_textures_.pop_front();
            } else if (!ready_meshes_.empty()) {
                mesh_item = std::move(ready_meshes_.front());
                ready_meshes_.pop_front();
            }
        }
        if (!tex_item && !mesh_item) {
            break;
        }

        if (tex_item) {
            if (!tex_item->image) {
                tex_item->ticket->error_message = tex_item->image.error().format();
                tex_item->ticket->state.store(AsyncLoadState::Failed, std::memory_order_release);
            } else {
                auto handle_res = assets_->get_or_create_texture(
                    tex_item->ticket->path,
                    tex_item->image->width,
                    tex_item->image->height,
                    tex_item->image->as_bytes());
                if (!handle_res) {
                    tex_item->ticket->error_message = handle_res.error().format();
                    tex_item->ticket->state.store(AsyncLoadState::Failed, std::memory_order_release);
                } else {
                    tex_item->ticket->handle = *handle_res;
                    tex_item->ticket->state.store(AsyncLoadState::Ready, std::memory_order_release);
                }
            }
            pending_.fetch_sub(1, std::memory_order_relaxed);
            ++uploaded;
        } else if (mesh_item) {
            if (!mesh_item->mesh) {
                mesh_item->ticket->error_message = mesh_item->mesh.error().format();
                mesh_item->ticket->state.store(AsyncLoadState::Failed, std::memory_order_release);
            } else {
                auto handle_res = assets_->get_or_create_mesh(
                    mesh_item->ticket->path,
                    *mesh_item->mesh);
                if (!handle_res) {
                    mesh_item->ticket->error_message = handle_res.error().format();
                    mesh_item->ticket->state.store(AsyncLoadState::Failed, std::memory_order_release);
                } else {
                    mesh_item->ticket->handle = *handle_res;
                    mesh_item->ticket->state.store(AsyncLoadState::Ready, std::memory_order_release);
                }
            }
            pending_.fetch_sub(1, std::memory_order_relaxed);
            ++uploaded;
        }
    }
    return uploaded;
}

usize AsyncAssetLoader::pending_count() const {
    return pending_.load(std::memory_order_acquire);
}

} // namespace vx::engine
