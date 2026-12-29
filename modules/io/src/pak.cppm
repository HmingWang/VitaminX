// ============================================================================
// 模块分区：vx.io:pak（.vxpak 资产归档、零依赖 LZ77 压缩与 VFS 挂载点）
// 功能：提供纯 C++23 快速 LZ77 编解码、FNV-1a 64 位完整性校验、小端序 .vxpak
//       二进制资产归档构建器（PakBuilder），以及可按需从磁盘或内存读取并透明
//       挂载进 VirtualFileSystem 的只读 PakMount（支持子目录推导与列举）。
// 核心接口：
//   kPakMagic, kPakVersion, PakCompression, PakEntryInfo, PakStats
//   pak_fnv1a_64(), compress_lz77(), decompress_lz77()
//   PakBuilder（add_file/add_text/add_vfs_tree/add_host_directory/build_bytes/write_to_*）
//   PakMount（open_file/open_bytes/entries/stats/verify_all + IMountPoint）
// 用法：
//   import vx.io;
//   vx::io::PakBuilder builder;
//   builder.add_text("hello.txt", "你好 VitaminX");
//   auto bytes = builder.build_bytes();
//   auto mount = vx::io::PakMount::open_bytes(std::move(*bytes));
//   vx::io::VirtualFileSystem vfs;
//   vfs.mount("/game", *mount);
// ============================================================================
export module vx.io:pak;

import std;
import vx.core;
import :vfs;

export namespace vx::io {

// .vxpak 文件魔数与版本号（小端序 "VXPK"）
inline constexpr u32 kPakMagic = 0x4B505856u;
inline constexpr u32 kPakVersion = 1u;
inline constexpr usize kPakHeaderSize = 32u;

// 条目压缩算法
enum class PakCompression : u8 {
    None = 0,
    Lz77 = 1,
};

// 单个归档条目元数据
struct PakEntryInfo {
    std::string path{};
    u64 data_offset{0};
    u64 compressed_size{0};
    u64 uncompressed_size{0};
    u64 checksum{0};
    PakCompression compression{PakCompression::None};
};

// 归档统计信息
struct PakStats {
    usize entry_count{0};
    u64 total_uncompressed_bytes{0};
    u64 total_compressed_bytes{0};
    usize compressed_entry_count{0};

    // 计算压缩后体积占原始体积的比例（0.0–1.0；空归档返回 1.0）
    f64 compression_ratio() const noexcept {
        if (total_uncompressed_bytes == 0) {
            return 1.0;
        }
        return static_cast<f64>(total_compressed_bytes) / static_cast<f64>(total_uncompressed_bytes);
    }
};

// 计算字节序列的 FNV-1a 64 位完整性校验和
u64 pak_fnv1a_64(std::span<const byte> data) noexcept;

// 纯 C++23 快速 LZ77 压缩与解压（12 位滑动窗口 4095B，匹配长度 3–18B）
std::vector<byte> compress_lz77(std::span<const byte> input);
Result<std::vector<byte>> decompress_lz77(
    std::span<const byte> compressed,
    usize expected_uncompressed_size);

// .vxpak 资产归档构建器
class PakBuilder {
public:
    PakBuilder() = default;

    // 添加二进制文件（若 compress=true 且压缩结果严格更小则启用 LZ77，否则自动回退 None）
    Status add_file(std::string_view rel_path, std::span<const byte> data, bool compress = true);

    // 添加 UTF-8 文本文件
    Status add_text(std::string_view rel_path, std::string_view text, bool compress = true);

    // 递归收集 VFS 目录下全部文件并加入归档，返回添加的文件数
    Result<usize> add_vfs_tree(
        const VirtualFileSystem& vfs,
        std::string_view vfs_root,
        std::string_view pak_prefix = {},
        bool compress = true);

    // 递归收集本地宿主目录下全部文件并加入归档，返回添加的文件数
    Result<usize> add_host_directory(
        const std::filesystem::path& host_dir,
        std::string_view pak_prefix = {},
        bool compress = true);

    usize entry_count() const noexcept { return entries_.size(); }
    void clear() noexcept { entries_.clear(); }

    // 构建完整 .vxpak 二进制字节流
    Result<std::vector<byte>> build_bytes(PakStats* out_stats = nullptr) const;

    // 写入到本地文件（自动创建父目录）
    Result<PakStats> write_to_file(const std::filesystem::path& output_path) const;

    // 写入到 VFS 虚拟路径
    Result<PakStats> write_to_vfs(VirtualFileSystem& vfs, std::string_view virtual_path) const;

private:
    struct StagedEntry {
        std::vector<byte> payload{};
        u64 uncompressed_size{0};
        u64 checksum{0};
        PakCompression compression{PakCompression::None};
    };

    std::map<std::string, StagedEntry> entries_{};
};

// 只读 .vxpak 归档挂载点：支持从磁盘或内存按需读取、自动解压与 FNV-1a 校验
class PakMount final : public IMountPoint, public NonMovable {
public:
    static Result<std::shared_ptr<PakMount>> open_file(const std::filesystem::path& pak_path);
    static Result<std::shared_ptr<PakMount>> open_bytes(std::vector<byte> pak_bytes);

    bool exists(std::string_view rel_path) const override;
    FileStat stat(std::string_view rel_path) const override;
    Result<std::vector<byte>> read_bytes(std::string_view rel_path) const override;
    Status write_bytes(std::string_view rel_path, std::span<const byte> data) override;
    Result<std::vector<std::string>> list_dir(std::string_view rel_path) const override;
    Status remove(std::string_view rel_path) override;

    std::span<const PakEntryInfo> entries() const noexcept { return entries_; }
    const PakStats& stats() const noexcept { return stats_; }

    // 逐条读取、解压并校验包内全部条目的 FNV-1a 校验和
    Status verify_all() const;

private:
    PakMount() = default;

    Status parse_header_and_toc(std::span<const byte> header_bytes, u64 total_size, std::span<const byte> toc_bytes);
    Result<std::vector<byte>> read_raw_slice(u64 offset, u64 size) const;
    Result<std::vector<byte>> decode_entry(const PakEntryInfo& info) const;
    bool is_virtual_directory(std::string_view norm_rel) const noexcept;

    std::vector<PakEntryInfo> entries_{};
    std::unordered_map<std::string, usize> index_by_path_{};
    PakStats stats_{};

    // 磁盘或内存底层数据源（二者之一有效）
    bool from_file_{false};
    std::filesystem::path file_path_{};
    std::vector<byte> memory_bytes_{};
    mutable std::mutex io_mutex_{};
};

} // namespace vx::io
