module vx.io;

import std;
import vx.core;
import :vfs;

namespace vx::io {

namespace {

std::optional<std::string> match_mount_prefix(std::string_view norm_path, std::string_view prefix) {
    if (prefix == "/") {
        return std::string{norm_path};
    }
    if (norm_path == prefix) {
        return std::string{"/"};
    }
    if (norm_path.starts_with(prefix) && norm_path.size() > prefix.size() && norm_path[prefix.size()] == '/') {
        return std::string{norm_path.substr(prefix.size())};
    }
    return std::nullopt;
}

std::string strip_leading_slash(std::string_view rel_path) {
    while (!rel_path.empty() && rel_path.front() == '/') {
        rel_path.remove_prefix(1);
    }
    return std::string{rel_path};
}

} // namespace

Result<std::string> normalize_virtual_path(std::string_view path) {
    if (path.empty()) {
        return std::string{"/"};
    }

    std::string unified{path};
    for (char& c : unified) {
        if (c == '\\') {
            c = '/';
        }
    }

    std::vector<std::string_view> segments;
    usize start = 0;
    while (start <= unified.size()) {
        const usize pos = unified.find('/', start);
        const std::string_view part = (pos == std::string::npos)
                                          ? std::string_view{unified}.substr(start)
                                          : std::string_view{unified}.substr(start, pos - start);
        if (!part.empty() && part != ".") {
            if (part == "..") {
                if (segments.empty()) {
                    return err(ErrorCode::InvalidArgument,
                               std::format("virtual path escapes root: '{}'", path));
                }
                segments.pop_back();
            } else {
                segments.push_back(part);
            }
        }
        if (pos == std::string::npos) {
            break;
        }
        start = pos + 1;
    }

    if (segments.empty()) {
        return std::string{"/"};
    }

    std::string out;
    for (std::string_view seg : segments) {
        out.push_back('/');
        out.append(seg);
    }
    return out;
}

// ---------------------------------------------------------------------------
// PhysicalMount
// ---------------------------------------------------------------------------

PhysicalMount::PhysicalMount(std::filesystem::path root, bool read_only)
    : root_(std::filesystem::weakly_canonical(root)), read_only_(read_only) {}

Result<std::filesystem::path> PhysicalMount::resolve(std::string_view rel_path) const {
    const auto norm = normalize_virtual_path(rel_path);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    const std::string stripped = strip_leading_slash(*norm);
    const std::filesystem::path candidate = stripped.empty()
                                                ? root_
                                                : (root_ / std::filesystem::path{stripped}).lexically_normal();

    const std::string root_str = root_.lexically_normal().generic_string();
    const std::string cand_str = candidate.generic_string();
    const bool inside = (cand_str == root_str) ||
                        (cand_str.starts_with(root_str) &&
                         (root_str.back() == '/' ||
                          (cand_str.size() > root_str.size() && cand_str[root_str.size()] == '/')));
    if (!inside) {
        return err(ErrorCode::InvalidArgument, "PhysicalMount path escapes mount root");
    }
    return candidate;
}

bool PhysicalMount::exists(std::string_view rel_path) const {
    const auto path = resolve(rel_path);
    if (!path) {
        return false;
    }
    std::error_code ec;
    return std::filesystem::exists(*path, ec);
}

FileStat PhysicalMount::stat(std::string_view rel_path) const {
    const auto path = resolve(rel_path);
    if (!path) {
        return {};
    }
    std::error_code ec;
    if (!std::filesystem::exists(*path, ec)) {
        return {};
    }
    FileStat st;
    st.exists = true;
    st.is_directory = std::filesystem::is_directory(*path, ec);
    if (!st.is_directory) {
        st.size = static_cast<usize>(std::filesystem::file_size(*path, ec));
    }
    return st;
}

Result<std::vector<byte>> PhysicalMount::read_bytes(std::string_view rel_path) const {
    const auto path = resolve(rel_path);
    if (!path) {
        return std::unexpected(path.error());
    }
    std::ifstream file(*path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return err(ErrorCode::NotFound, std::format("file not found: '{}'", path->string()));
    }
    const auto end_pos = file.tellg();
    if (end_pos < 0) {
        return err(ErrorCode::IoError, std::format("failed to query size of '{}'", path->string()));
    }
    std::vector<byte> data(static_cast<usize>(end_pos));
    file.seekg(0, std::ios::beg);
    if (!data.empty() && !file.read(reinterpret_cast<char*>(data.data()), end_pos)) {
        return err(ErrorCode::IoError, std::format("failed to read file '{}'", path->string()));
    }
    return data;
}

Status PhysicalMount::write_bytes(std::string_view rel_path, std::span<const byte> data) {
    if (read_only_) {
        return err(ErrorCode::Unsupported, "PhysicalMount is read-only");
    }
    const auto path = resolve(rel_path);
    if (!path) {
        return std::unexpected(path.error());
    }
    std::error_code ec;
    if (path->has_parent_path()) {
        std::filesystem::create_directories(path->parent_path(), ec);
        if (ec) {
            return err(ErrorCode::IoError, std::format("failed to create parent directory: {}", ec.message()));
        }
    }
    std::ofstream file(*path, std::ios::binary | std::ios::trunc);
    if (!file.is_open()) {
        return err(ErrorCode::IoError, std::format("failed to open file for write: '{}'", path->string()));
    }
    if (!data.empty()) {
        file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
    if (!file.good()) {
        return err(ErrorCode::IoError, std::format("failed to write file '{}'", path->string()));
    }
    return ok();
}

Result<std::vector<std::string>> PhysicalMount::list_dir(std::string_view rel_path) const {
    const auto path = resolve(rel_path);
    if (!path) {
        return std::unexpected(path.error());
    }
    std::error_code ec;
    if (!std::filesystem::is_directory(*path, ec)) {
        return err(ErrorCode::NotFound, std::format("directory not found: '{}'", path->string()));
    }
    std::vector<std::string> entries;
    for (const auto& entry : std::filesystem::directory_iterator(*path, ec)) {
        if (ec) {
            return err(ErrorCode::IoError, std::format("failed to iterate directory: {}", ec.message()));
        }
        entries.push_back(entry.path().filename().string());
    }
    std::sort(entries.begin(), entries.end());
    return entries;
}

Status PhysicalMount::remove(std::string_view rel_path) {
    if (read_only_) {
        return err(ErrorCode::Unsupported, "PhysicalMount is read-only");
    }
    const auto path = resolve(rel_path);
    if (!path) {
        return std::unexpected(path.error());
    }
    std::error_code ec;
    if (!std::filesystem::remove(*path, ec)) {
        if (ec) {
            return err(ErrorCode::IoError, std::format("failed to remove '{}': {}", path->string(), ec.message()));
        }
        return err(ErrorCode::NotFound, std::format("path not found: '{}'", path->string()));
    }
    return ok();
}

// ---------------------------------------------------------------------------
// MemoryMount
// ---------------------------------------------------------------------------

bool MemoryMount::exists(std::string_view rel_path) const {
    return stat(rel_path).exists;
}

FileStat MemoryMount::stat(std::string_view rel_path) const {
    const auto norm = normalize_virtual_path(rel_path);
    if (!norm) {
        return {};
    }
    std::shared_lock lock(mutex_);
    if (*norm == "/") {
        return FileStat{true, true, 0};
    }
    if (const auto it = files_.find(*norm); it != files_.end()) {
        return FileStat{true, false, it->second.size()};
    }
    const std::string dir_prefix = *norm + "/";
    for (const auto& [k, v] : files_) {
        if (k.starts_with(dir_prefix)) {
            return FileStat{true, true, 0};
        }
    }
    return {};
}

Result<std::vector<byte>> MemoryMount::read_bytes(std::string_view rel_path) const {
    const auto norm = normalize_virtual_path(rel_path);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    std::shared_lock lock(mutex_);
    const auto it = files_.find(*norm);
    if (it == files_.end()) {
        return err(ErrorCode::NotFound, std::format("memory file not found: '{}'", *norm));
    }
    return it->second;
}

Status MemoryMount::write_bytes(std::string_view rel_path, std::span<const byte> data) {
    const auto norm = normalize_virtual_path(rel_path);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    if (*norm == "/") {
        return err(ErrorCode::InvalidArgument, "cannot write to root directory '/'");
    }
    std::unique_lock lock(mutex_);
    files_.insert_or_assign(*norm, std::vector<byte>(data.begin(), data.end()));
    return ok();
}

Result<std::vector<std::string>> MemoryMount::list_dir(std::string_view rel_path) const {
    const auto norm = normalize_virtual_path(rel_path);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    const std::string prefix = (*norm == "/") ? "/" : (*norm + "/");
    std::set<std::string> unique;

    std::shared_lock lock(mutex_);
    bool found_dir = (*norm == "/");
    for (const auto& [key, val] : files_) {
        if (key.starts_with(prefix)) {
            found_dir = true;
            const std::string_view rest = std::string_view{key}.substr(prefix.size());
            const usize slash = rest.find('/');
            unique.emplace(slash == std::string_view::npos ? rest : rest.substr(0, slash));
        }
    }
    if (!found_dir) {
        return err(ErrorCode::NotFound, std::format("memory directory not found: '{}'", *norm));
    }
    return std::vector<std::string>(unique.begin(), unique.end());
}

Status MemoryMount::remove(std::string_view rel_path) {
    const auto norm = normalize_virtual_path(rel_path);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    std::unique_lock lock(mutex_);
    if (files_.erase(*norm) == 0) {
        return err(ErrorCode::NotFound, std::format("memory file not found: '{}'", *norm));
    }
    return ok();
}

// ---------------------------------------------------------------------------
// VirtualFileSystem
// ---------------------------------------------------------------------------

Status VirtualFileSystem::mount(std::string_view mount_path, std::shared_ptr<IMountPoint> mount_point, i32 priority) {
    if (!mount_point) {
        return err(ErrorCode::InvalidArgument, "mount point must not be null");
    }
    const auto norm = normalize_virtual_path(mount_path);
    if (!norm) {
        return std::unexpected(norm.error());
    }

    std::unique_lock lock(mutex_);
    mounts_.push_back(MountEntry{*norm, std::move(mount_point), priority});
    std::stable_sort(mounts_.begin(), mounts_.end(), [](const MountEntry& a, const MountEntry& b) {
        if (a.prefix.size() != b.prefix.size()) {
            return a.prefix.size() > b.prefix.size();
        }
        return a.priority > b.priority;
    });
    return ok();
}

Status VirtualFileSystem::unmount(std::string_view mount_path) {
    const auto norm = normalize_virtual_path(mount_path);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    std::unique_lock lock(mutex_);
    const auto removed = std::erase_if(mounts_, [&](const MountEntry& entry) {
        return entry.prefix == *norm;
    });
    if (removed == 0) {
        return err(ErrorCode::NotFound, std::format("no mount registered at '{}'", *norm));
    }
    return ok();
}

std::vector<VirtualFileSystem::ResolvedMount> VirtualFileSystem::resolve_matches(std::string_view norm_path) const {
    std::shared_lock lock(mutex_);
    std::vector<ResolvedMount> matches;
    for (const auto& entry : mounts_) {
        if (auto rel = match_mount_prefix(norm_path, entry.prefix)) {
            matches.push_back(ResolvedMount{entry.point, std::move(*rel)});
        }
    }
    return matches;
}

bool VirtualFileSystem::exists(std::string_view virtual_path) const {
    const auto norm = normalize_virtual_path(virtual_path);
    if (!norm) {
        return false;
    }
    for (const auto& m : resolve_matches(*norm)) {
        if (m.point->exists(m.relative_path)) {
            return true;
        }
    }
    return false;
}

FileStat VirtualFileSystem::stat(std::string_view virtual_path) const {
    const auto norm = normalize_virtual_path(virtual_path);
    if (!norm) {
        return {};
    }
    for (const auto& m : resolve_matches(*norm)) {
        if (const FileStat st = m.point->stat(m.relative_path); st.exists) {
            return st;
        }
    }
    return {};
}

Result<std::vector<byte>> VirtualFileSystem::read_bytes(std::string_view virtual_path) const {
    const auto norm = normalize_virtual_path(virtual_path);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    for (const auto& m : resolve_matches(*norm)) {
        if (m.point->exists(m.relative_path)) {
            return m.point->read_bytes(m.relative_path);
        }
    }
    return err(ErrorCode::NotFound, std::format("VFS file not found: '{}'", *norm));
}

Result<std::string> VirtualFileSystem::read_text(std::string_view virtual_path) const {
    const auto data = read_bytes(virtual_path);
    if (!data) {
        return std::unexpected(data.error());
    }
    std::string out;
    out.resize(data->size());
    if (!data->empty()) {
        std::memcpy(out.data(), data->data(), data->size());
    }
    return out;
}

Status VirtualFileSystem::write_bytes(std::string_view virtual_path, std::span<const byte> data) {
    const auto norm = normalize_virtual_path(virtual_path);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    const auto matches = resolve_matches(*norm);
    if (matches.empty()) {
        return err(ErrorCode::NotFound, std::format("no mount matches '{}'", *norm));
    }
    return matches.front().point->write_bytes(matches.front().relative_path, data);
}

Status VirtualFileSystem::write_text(std::string_view virtual_path, std::string_view text) {
    return write_bytes(virtual_path, std::as_bytes(std::span<const char>{text.data(), text.size()}));
}

Result<std::vector<std::string>> VirtualFileSystem::list_dir(std::string_view virtual_path) const {
    const auto norm = normalize_virtual_path(virtual_path);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    std::set<std::string> merged;
    bool found_any = false;
    for (const auto& m : resolve_matches(*norm)) {
        if (const auto items = m.point->list_dir(m.relative_path); items) {
            found_any = true;
            for (const auto& name : *items) {
                merged.insert(name);
            }
        }
    }
    if (!found_any) {
        return err(ErrorCode::NotFound, std::format("VFS directory not found: '{}'", *norm));
    }
    return std::vector<std::string>(merged.begin(), merged.end());
}

Status VirtualFileSystem::remove(std::string_view virtual_path) {
    const auto norm = normalize_virtual_path(virtual_path);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    for (const auto& m : resolve_matches(*norm)) {
        if (m.point->exists(m.relative_path)) {
            return m.point->remove(m.relative_path);
        }
    }
    return err(ErrorCode::NotFound, std::format("VFS file not found: '{}'", *norm));
}

} // namespace vx::io
