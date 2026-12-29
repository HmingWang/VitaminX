module vx.engine;

import std;
import vx.core;
import vx.io;
import vx.event;

namespace vx::engine {

namespace {

u64 hash_bytes_fnv1a64(std::span<const byte> bytes) noexcept {
    const std::string_view view{
        reinterpret_cast<const char*>(bytes.data()),
        bytes.size(),
    };
    return fnv1a_64(view);
}

} // namespace

void AssetHotReloader::upsert_entry(WatchEntry entry, const io::VirtualFileSystem* vfs) {
    if (vfs) {
        if (auto bytes_res = vfs->read_bytes(entry.virtual_path); bytes_res) {
            entry.last_hash = hash_bytes_fnv1a64(*bytes_res);
            entry.has_baseline = true;
        }
    }

    for (auto& existing : entries_) {
        if (existing.virtual_path == entry.virtual_path) {
            existing = std::move(entry);
            return;
        }
    }
    entries_.push_back(std::move(entry));
}

void AssetHotReloader::watch_texture(
    std::string_view virtual_path,
    const io::VirtualFileSystem* vfs) {
    WatchEntry entry{};
    entry.virtual_path = std::string{virtual_path};
    entry.kind = WatchedAssetKind::Texture;
    upsert_entry(std::move(entry), vfs);
}

void AssetHotReloader::watch_gltf_mesh(
    std::string_view virtual_path,
    const io::VirtualFileSystem* vfs) {
    WatchEntry entry{};
    entry.virtual_path = std::string{virtual_path};
    entry.kind = WatchedAssetKind::GltfMesh;
    upsert_entry(std::move(entry), vfs);
}

void AssetHotReloader::watch_custom(
    std::string_view virtual_path,
    std::function<Status(std::span<const byte>)> callback,
    const io::VirtualFileSystem* vfs) {
    WatchEntry entry{};
    entry.virtual_path = std::string{virtual_path};
    entry.kind = WatchedAssetKind::Custom;
    entry.custom_callback = std::move(callback);
    upsert_entry(std::move(entry), vfs);
}

bool AssetHotReloader::unwatch(std::string_view virtual_path) {
    const auto it = std::remove_if(entries_.begin(), entries_.end(), [&](const WatchEntry& e) {
        return e.virtual_path == virtual_path;
    });
    if (it == entries_.end()) {
        return false;
    }
    entries_.erase(it, entries_.end());
    return true;
}

void AssetHotReloader::clear() {
    entries_.clear();
    elapsed_sec_ = 0.0;
}

u32 AssetHotReloader::poll(
    io::VirtualFileSystem& vfs,
    AssetManager& assets,
    event::EventBus* events) {
    u32 reloaded_count = 0;

    for (auto& entry : entries_) {
        auto bytes_res = vfs.read_bytes(entry.virtual_path);
        if (!bytes_res) {
            continue;
        }
        const u64 current_hash = hash_bytes_fnv1a64(*bytes_res);
        if (!entry.has_baseline) {
            entry.last_hash = current_hash;
            entry.has_baseline = true;
            continue;
        }
        if (current_hash == entry.last_hash) {
            continue;
        }

        Status st = ok();
        switch (entry.kind) {
        case WatchedAssetKind::Texture: {
            auto r = assets.reload_texture(entry.virtual_path);
            if (!r) {
                st = std::unexpected(r.error());
            }
            break;
        }
        case WatchedAssetKind::GltfMesh: {
            auto r = assets.reload_gltf_mesh(entry.virtual_path);
            if (!r) {
                st = std::unexpected(r.error());
            }
            break;
        }
        case WatchedAssetKind::Custom: {
            if (entry.custom_callback) {
                st = entry.custom_callback(*bytes_res);
            }
            break;
        }
        }

        entry.last_hash = current_hash;
        if (st) {
            ++reloaded_count;
            if (events) {
                events->publish(AssetReloadedEvent{
                    .virtual_path = entry.virtual_path,
                    .kind = entry.kind,
                    .new_hash = current_hash,
                    .success = true,
                });
            }
        } else {
            log::warn("[HotReload] 资源重载失败 ({}): {}", entry.virtual_path, st.error().format());
            if (events) {
                events->publish(AssetReloadedEvent{
                    .virtual_path = entry.virtual_path,
                    .kind = entry.kind,
                    .new_hash = current_hash,
                    .success = false,
                    .error_message = st.error().message,
                });
            }
        }
    }

    return reloaded_count;
}

u32 AssetHotReloader::poll_if_due(
    f64 dt_sec,
    io::VirtualFileSystem& vfs,
    AssetManager& assets,
    event::EventBus* events) {
    if (entries_.empty()) {
        return 0;
    }
    elapsed_sec_ += std::max(0.0, dt_sec);
    if (poll_interval_sec_ > 0.0 && elapsed_sec_ < poll_interval_sec_) {
        return 0;
    }
    elapsed_sec_ = 0.0;
    return poll(vfs, assets, events);
}

} // namespace vx::engine
