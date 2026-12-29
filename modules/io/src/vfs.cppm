// ============================================================================
// 模块分区：vx.io:vfs（虚拟文件系统）
// 功能：统一抽象多源资源路径（虚拟路径归一化、按优先级叠加挂载），
//       内置本地物理目录挂载（PhysicalMount）与线程安全内存挂载（MemoryMount）。
// 核心接口：
//   normalize_virtual_path(), FileStat, IMountPoint
//   PhysicalMount, MemoryMount
//   VirtualFileSystem（mount/unmount/exists/stat/read_bytes/read_text/write_*/list_dir/remove）
// 用法：
//   import vx.io;
//   vx::io::VirtualFileSystem vfs;
//   vfs.mount("/assets", std::make_shared<vx::io::PhysicalMount>("assets", true));
//   auto text = vfs.read_text("/assets/config.json");
// ============================================================================
export module vx.io:vfs;

import std;
import vx.core;

export namespace vx::io {

Result<std::string> normalize_virtual_path(std::string_view path);

struct FileStat {
    bool exists{false};
    bool is_directory{false};
    usize size{0};
};

class IMountPoint {
public:
    virtual ~IMountPoint() = default;

    virtual bool exists(std::string_view rel_path) const = 0;
    virtual FileStat stat(std::string_view rel_path) const = 0;
    virtual Result<std::vector<byte>> read_bytes(std::string_view rel_path) const = 0;
    virtual Status write_bytes(std::string_view rel_path, std::span<const byte> data) = 0;
    virtual Result<std::vector<std::string>> list_dir(std::string_view rel_path) const = 0;
    virtual Status remove(std::string_view rel_path) = 0;
};

class PhysicalMount final : public IMountPoint {
public:
    explicit PhysicalMount(std::filesystem::path root, bool read_only = false);

    bool exists(std::string_view rel_path) const override;
    FileStat stat(std::string_view rel_path) const override;
    Result<std::vector<byte>> read_bytes(std::string_view rel_path) const override;
    Status write_bytes(std::string_view rel_path, std::span<const byte> data) override;
    Result<std::vector<std::string>> list_dir(std::string_view rel_path) const override;
    Status remove(std::string_view rel_path) override;

private:
    Result<std::filesystem::path> resolve(std::string_view rel_path) const;

    std::filesystem::path root_;
    bool read_only_;
};

class MemoryMount final : public IMountPoint, public NonMovable {
public:
    MemoryMount() = default;

    bool exists(std::string_view rel_path) const override;
    FileStat stat(std::string_view rel_path) const override;
    Result<std::vector<byte>> read_bytes(std::string_view rel_path) const override;
    Status write_bytes(std::string_view rel_path, std::span<const byte> data) override;
    Result<std::vector<std::string>> list_dir(std::string_view rel_path) const override;
    Status remove(std::string_view rel_path) override;

private:
    mutable std::shared_mutex mutex_;
    std::map<std::string, std::vector<byte>, std::less<>> files_;
};

class VirtualFileSystem : public NonMovable {
public:
    VirtualFileSystem() = default;

    Status mount(std::string_view mount_path, std::shared_ptr<IMountPoint> mount_point, i32 priority = 0);
    Status unmount(std::string_view mount_path);

    bool exists(std::string_view virtual_path) const;
    FileStat stat(std::string_view virtual_path) const;
    Result<std::vector<byte>> read_bytes(std::string_view virtual_path) const;
    Result<std::string> read_text(std::string_view virtual_path) const;
    Status write_bytes(std::string_view virtual_path, std::span<const byte> data);
    Status write_text(std::string_view virtual_path, std::string_view text);
    Result<std::vector<std::string>> list_dir(std::string_view virtual_path) const;
    Status remove(std::string_view virtual_path);

private:
    struct MountEntry {
        std::string prefix;
        std::shared_ptr<IMountPoint> point;
        i32 priority{0};
    };

    struct ResolvedMount {
        std::shared_ptr<IMountPoint> point;
        std::string relative_path;
    };

    std::vector<ResolvedMount> resolve_matches(std::string_view norm_path) const;

    mutable std::shared_mutex mutex_;
    std::vector<MountEntry> mounts_;
};

} // namespace vx::io
