module vx.io;

import std;
import vx.core;

namespace vx::io {

namespace {

constexpr usize kLzWindowSize = 4095u;
constexpr usize kLzMinMatch = 3u;
constexpr usize kLzMaxMatch = 18u;
constexpr usize kLzHashBits = 12u;
constexpr usize kLzHashSize = 1u << kLzHashBits;

u32 hash_3bytes(const byte* p) noexcept {
    const u32 v = static_cast<u32>(p[0]) |
                  (static_cast<u32>(p[1]) << 8u) |
                  (static_cast<u32>(p[2]) << 16u);
    return (v * 2654435761u) >> (32u - kLzHashBits);
}

Result<std::string> normalize_pak_rel_path(std::string_view raw, bool allow_empty) {
    std::string cleaned;
    cleaned.reserve(raw.size());
    for (char c : raw) {
        cleaned.push_back(c == '\\' ? '/' : c);
    }

    std::vector<std::string_view> parts;
    usize start = 0;
    while (start <= cleaned.size()) {
        const usize slash = cleaned.find('/', start);
        const usize end = slash == std::string::npos ? cleaned.size() : slash;
        const std::string_view seg{cleaned.data() + start, end - start};
        if (!seg.empty() && seg != ".") {
            if (seg == "..") {
                return err(ErrorCode::InvalidArgument,
                           std::format("归档路径禁止包含 '..': '{}'", raw));
            }
            parts.push_back(seg);
        }
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }

    if (parts.empty()) {
        if (allow_empty) {
            return std::string{};
        }
        return err(ErrorCode::InvalidArgument, "归档相对路径不能为空");
    }

    std::string result;
    for (usize i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            result.push_back('/');
        }
        result.append(parts[i]);
    }
    return result;
}

std::string join_pak_path(std::string_view prefix, std::string_view rel) {
    if (prefix.empty()) {
        return std::string{rel};
    }
    if (rel.empty()) {
        return std::string{prefix};
    }
    std::string out;
    out.reserve(prefix.size() + 1 + rel.size());
    out.append(prefix);
    out.push_back('/');
    out.append(rel);
    return out;
}

Status collect_vfs_recursive(
    const VirtualFileSystem& vfs,
    std::string_view cur_vfs_dir,
    std::string_view cur_pak_prefix,
    bool compress,
    PakBuilder& builder,
    usize& out_count) {
    auto list_res = vfs.list_dir(cur_vfs_dir);
    if (!list_res) {
        return std::unexpected(list_res.error());
    }
    for (const auto& name : *list_res) {
        const std::string child_vfs = (cur_vfs_dir == "/")
                                          ? (std::string{"/"} + name)
                                          : (std::string{cur_vfs_dir} + "/" + name);
        const std::string child_pak = join_pak_path(cur_pak_prefix, name);
        const FileStat st = vfs.stat(child_vfs);
        if (!st.exists) {
            continue;
        }
        if (st.is_directory) {
            if (auto sub_st = collect_vfs_recursive(vfs, child_vfs, child_pak, compress, builder, out_count);
                !sub_st) {
                return sub_st;
            }
        } else {
            auto bytes_res = vfs.read_bytes(child_vfs);
            if (!bytes_res) {
                return std::unexpected(bytes_res.error());
            }
            if (auto add_st = builder.add_file(child_pak, *bytes_res, compress); !add_st) {
                return add_st;
            }
            ++out_count;
        }
    }
    return ok();
}

} // namespace

// ----------------------------------------------------------------------------
// 校验和与纯 C++23 LZ77 编解码
// ----------------------------------------------------------------------------

u64 pak_fnv1a_64(std::span<const byte> data) noexcept {
    u64 h = 14695981039346656037ull;
    for (byte b : data) {
        h ^= static_cast<u8>(b);
        h *= 1099511628211ull;
    }
    return h;
}

std::vector<byte> compress_lz77(std::span<const byte> input) {
    std::vector<byte> out;
    if (input.empty()) {
        return out;
    }
    out.reserve(input.size() + (input.size() / 8u) + 8u);

    constexpr u32 kInvalidPos = std::numeric_limits<u32>::max();
    std::array<u32, kLzHashSize> hash_table;
    hash_table.fill(kInvalidPos);

    usize pos = 0;
    const usize n = input.size();

    while (pos < n) {
        const usize ctrl_idx = out.size();
        out.push_back(byte{0});
        u8 ctrl = 0;

        for (u8 bit = 0; bit < 8u && pos < n; ++bit) {
            usize best_len = 0;
            usize best_offset = 0;

            if (pos + kLzMinMatch <= n) {
                const u32 h = hash_3bytes(input.data() + pos);
                const u32 candidate = hash_table[h];
                hash_table[h] = static_cast<u32>(pos);

                if (candidate != kInvalidPos) {
                    const usize dist = pos - static_cast<usize>(candidate);
                    if (dist >= 1u && dist <= kLzWindowSize) {
                        const usize max_len = std::min(kLzMaxMatch, n - pos);
                        usize len = 0;
                        while (len < max_len &&
                               input[static_cast<usize>(candidate) + len] == input[pos + len]) {
                            ++len;
                        }
                        if (len >= kLzMinMatch) {
                            best_len = len;
                            best_offset = dist;
                        }
                    }
                }
            }

            if (best_len >= kLzMinMatch) {
                ctrl |= static_cast<u8>(1u << bit);
                const u16 token = static_cast<u16>(
                    ((best_len - kLzMinMatch) & 0xFu) |
                    ((best_offset & 0xFFFu) << 4u));
                out.push_back(static_cast<byte>(token & 0xFFu));
                out.push_back(static_cast<byte>((token >> 8u) & 0xFFu));

                // 刷新匹配跨度内的哈希项以提升后续压缩率
                for (usize k = 1; k < best_len; ++k) {
                    if (pos + k + kLzMinMatch <= n) {
                        hash_table[hash_3bytes(input.data() + pos + k)] = static_cast<u32>(pos + k);
                    }
                }
                pos += best_len;
            } else {
                out.push_back(input[pos]);
                ++pos;
            }
        }

        out[ctrl_idx] = static_cast<byte>(ctrl);
    }

    return out;
}

Result<std::vector<byte>> decompress_lz77(
    std::span<const byte> compressed,
    usize expected_uncompressed_size) {
    if (expected_uncompressed_size == 0) {
        if (!compressed.empty()) {
            return err(ErrorCode::InvalidArgument, "LZ77 期望解压长度为 0 但输入非空");
        }
        return std::vector<byte>{};
    }

    std::vector<byte> out;
    out.reserve(expected_uncompressed_size);

    usize in_pos = 0;
    while (out.size() < expected_uncompressed_size) {
        if (in_pos >= compressed.size()) {
            return err(ErrorCode::InvalidArgument, "LZ77 压缩流意外截断（缺少控制字节）");
        }
        const u8 ctrl = static_cast<u8>(compressed[in_pos++]);
        for (u8 bit = 0; bit < 8u && out.size() < expected_uncompressed_size; ++bit) {
            if ((ctrl & static_cast<u8>(1u << bit)) != 0u) {
                if (in_pos + 2u > compressed.size()) {
                    return err(ErrorCode::InvalidArgument, "LZ77 压缩流意外截断（缺少匹配令牌）");
                }
                const u16 b0 = static_cast<u8>(compressed[in_pos++]);
                const u16 b1 = static_cast<u8>(compressed[in_pos++]);
                const u16 token = static_cast<u16>(b0 | static_cast<u16>(b1 << 8u));
                const usize match_len = static_cast<usize>(token & 0xFu) + kLzMinMatch;
                const usize offset = static_cast<usize>(token >> 4u);
                if (offset == 0 || offset > out.size()) {
                    return err(ErrorCode::InvalidArgument, "LZ77 回溯偏移越界，数据已损坏");
                }
                if (out.size() + match_len > expected_uncompressed_size) {
                    return err(ErrorCode::InvalidArgument, "LZ77 解压输出超出声明长度");
                }
                for (usize k = 0; k < match_len; ++k) {
                    out.push_back(out[out.size() - offset]);
                }
            } else {
                if (in_pos >= compressed.size()) {
                    return err(ErrorCode::InvalidArgument, "LZ77 压缩流意外截断（缺少字面量字节）");
                }
                out.push_back(compressed[in_pos++]);
            }
        }
    }

    if (out.size() != expected_uncompressed_size) {
        return err(ErrorCode::InvalidArgument, "LZ77 解压长度与预期不一致");
    }
    return out;
}

// ----------------------------------------------------------------------------
// PakBuilder
// ----------------------------------------------------------------------------

Status PakBuilder::add_file(std::string_view rel_path, std::span<const byte> data, bool compress) {
    auto norm_res = normalize_pak_rel_path(rel_path, false);
    if (!norm_res) {
        return std::unexpected(norm_res.error());
    }

    StagedEntry staged{};
    staged.uncompressed_size = static_cast<u64>(data.size());
    staged.checksum = pak_fnv1a_64(data);
    staged.compression = PakCompression::None;

    if (compress && !data.empty()) {
        std::vector<byte> comp = compress_lz77(data);
        if (comp.size() < data.size()) {
            staged.payload = std::move(comp);
            staged.compression = PakCompression::Lz77;
        } else {
            staged.payload.assign(data.begin(), data.end());
        }
    } else {
        staged.payload.assign(data.begin(), data.end());
    }

    entries_[std::move(*norm_res)] = std::move(staged);
    return ok();
}

Status PakBuilder::add_text(std::string_view rel_path, std::string_view text, bool compress) {
    const auto* raw = reinterpret_cast<const byte*>(text.data());
    return add_file(rel_path, std::span<const byte>{raw, text.size()}, compress);
}

Result<usize> PakBuilder::add_vfs_tree(
    const VirtualFileSystem& vfs,
    std::string_view vfs_root,
    std::string_view pak_prefix,
    bool compress) {
    auto norm_vfs = normalize_virtual_path(vfs_root);
    if (!norm_vfs) {
        return std::unexpected(norm_vfs.error());
    }
    auto norm_prefix = normalize_pak_rel_path(pak_prefix, true);
    if (!norm_prefix) {
        return std::unexpected(norm_prefix.error());
    }
    const FileStat root_stat = vfs.stat(*norm_vfs);
    if (!root_stat.exists || !root_stat.is_directory) {
        return err(ErrorCode::NotFound,
                   std::format("VFS 目录不存在: '{}'", *norm_vfs));
    }

    usize count = 0;
    if (auto st = collect_vfs_recursive(vfs, *norm_vfs, *norm_prefix, compress, *this, count); !st) {
        return std::unexpected(st.error());
    }
    return count;
}

Result<usize> PakBuilder::add_host_directory(
    const std::filesystem::path& host_dir,
    std::string_view pak_prefix,
    bool compress) {
    std::error_code ec;
    if (!std::filesystem::exists(host_dir, ec) || !std::filesystem::is_directory(host_dir, ec)) {
        return err(ErrorCode::NotFound,
                   std::format("宿主目录不存在: '{}'", host_dir.string()));
    }
    auto norm_prefix = normalize_pak_rel_path(pak_prefix, true);
    if (!norm_prefix) {
        return std::unexpected(norm_prefix.error());
    }

    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(host_dir, ec)) {
        if (ec) {
            return err(ErrorCode::IoError,
                       std::format("遍历目录失败 '{}': {}", host_dir.string(), ec.message()));
        }
        if (entry.is_regular_file(ec)) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());

    usize count = 0;
    for (const auto& full_path : files) {
        const auto rel = std::filesystem::relative(full_path, host_dir, ec);
        if (ec) {
            return err(ErrorCode::IoError,
                       std::format("计算相对路径失败 '{}': {}", full_path.string(), ec.message()));
        }
        const std::string pak_path = join_pak_path(*norm_prefix, rel.generic_string());
        std::ifstream ifs(full_path, std::ios::binary | std::ios::ate);
        if (!ifs) {
            return err(ErrorCode::IoError,
                       std::format("打开文件失败: '{}'", full_path.string()));
        }
        const auto file_size = ifs.tellg();
        if (file_size < 0) {
            return err(ErrorCode::IoError,
                       std::format("读取文件大小失败: '{}'", full_path.string()));
        }
        std::vector<byte> data(static_cast<usize>(file_size));
        ifs.seekg(0, std::ios::beg);
        if (!data.empty() && !ifs.read(reinterpret_cast<char*>(data.data()), file_size)) {
            return err(ErrorCode::IoError,
                       std::format("读取文件内容失败: '{}'", full_path.string()));
        }
        if (auto st = add_file(pak_path, data, compress); !st) {
            return std::unexpected(st.error());
        }
        ++count;
    }
    return count;
}

Result<std::vector<byte>> PakBuilder::build_bytes(PakStats* out_stats) const {
    if (entries_.size() > std::numeric_limits<u32>::max()) {
        return err(ErrorCode::OutOfRange, "归档条目数量超出 u32 上限");
    }

    ByteWriter writer{Endian::Little};
    // 预留 32 字节文件头，稍后回填
    writer.write_u32(kPakMagic);
    writer.write_u32(kPakVersion);
    writer.write_u32(0u);
    writer.write_u32(static_cast<u32>(entries_.size()));
    writer.write_u64(0u);
    writer.write_u64(0u);

    std::vector<PakEntryInfo> toc;
    toc.reserve(entries_.size());

    PakStats stats{};
    stats.entry_count = entries_.size();

    for (const auto& [path, staged] : entries_) {
        PakEntryInfo info{};
        info.path = path;
        info.data_offset = static_cast<u64>(writer.size());
        info.compressed_size = static_cast<u64>(staged.payload.size());
        info.uncompressed_size = staged.uncompressed_size;
        info.checksum = staged.checksum;
        info.compression = staged.compression;

        writer.write_bytes(staged.payload);

        stats.total_uncompressed_bytes += info.uncompressed_size;
        stats.total_compressed_bytes += info.compressed_size;
        if (info.compression != PakCompression::None) {
            ++stats.compressed_entry_count;
        }
        toc.push_back(std::move(info));
    }

    const u64 toc_offset = static_cast<u64>(writer.size());
    ByteWriter toc_writer{Endian::Little};
    for (const auto& info : toc) {
        toc_writer.write_string(info.path);
        toc_writer.write_u64(info.data_offset);
        toc_writer.write_u64(info.compressed_size);
        toc_writer.write_u64(info.uncompressed_size);
        toc_writer.write_u64(info.checksum);
        toc_writer.write_u8(static_cast<u8>(info.compression));
    }
    const u64 toc_checksum = pak_fnv1a_64(toc_writer.bytes());
    writer.write_bytes(toc_writer.bytes());

    std::vector<byte> result = writer.take();
    // 回填文件头中的 toc_offset（偏移 16）与 toc_checksum（偏移 24）
    ByteWriter patch{Endian::Little};
    patch.write_u64(toc_offset);
    patch.write_u64(toc_checksum);
    const auto patch_bytes = patch.bytes();
    std::memcpy(result.data() + 16, patch_bytes.data(), patch_bytes.size());

    if (out_stats) {
        *out_stats = stats;
    }
    return result;
}

Result<PakStats> PakBuilder::write_to_file(const std::filesystem::path& output_path) const {
    PakStats stats{};
    auto bytes_res = build_bytes(&stats);
    if (!bytes_res) {
        return std::unexpected(bytes_res.error());
    }

    std::error_code ec;
    if (output_path.has_parent_path()) {
        std::filesystem::create_directories(output_path.parent_path(), ec);
        if (ec) {
            return err(ErrorCode::IoError,
                       std::format("创建输出目录失败 '{}': {}", output_path.parent_path().string(), ec.message()));
        }
    }

    std::ofstream ofs(output_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        return err(ErrorCode::IoError,
                   std::format("无法写入归档文件: '{}'", output_path.string()));
    }
    if (!bytes_res->empty()) {
        ofs.write(reinterpret_cast<const char*>(bytes_res->data()),
                  static_cast<std::streamsize>(bytes_res->size()));
        if (!ofs) {
            return err(ErrorCode::IoError,
                       std::format("写入归档数据失败: '{}'", output_path.string()));
        }
    }
    return stats;
}

Result<PakStats> PakBuilder::write_to_vfs(VirtualFileSystem& vfs, std::string_view virtual_path) const {
    PakStats stats{};
    auto bytes_res = build_bytes(&stats);
    if (!bytes_res) {
        return std::unexpected(bytes_res.error());
    }
    if (auto st = vfs.write_bytes(virtual_path, *bytes_res); !st) {
        return std::unexpected(st.error());
    }
    return stats;
}

// ----------------------------------------------------------------------------
// PakMount
// ----------------------------------------------------------------------------

Status PakMount::parse_header_and_toc(
    std::span<const byte> header_bytes,
    u64 total_size,
    std::span<const byte> toc_bytes) {
    if (header_bytes.size() != kPakHeaderSize) {
        return err(ErrorCode::InvalidArgument, ".vxpak 文件头长度不足 32 字节");
    }

    ByteReader hr{header_bytes, Endian::Little};
    auto magic = hr.read_u32();
    auto version = hr.read_u32();
    auto flags = hr.read_u32();
    auto count = hr.read_u32();
    auto toc_offset = hr.read_u64();
    auto toc_checksum = hr.read_u64();
    if (!magic || !version || !flags || !count || !toc_offset || !toc_checksum) {
        return err(ErrorCode::InvalidArgument, ".vxpak 文件头解析失败");
    }
    (void)*flags;

    if (*magic != kPakMagic) {
        return err(ErrorCode::InvalidArgument, "非法 .vxpak 魔数（期望 'VXPK'）");
    }
    if (*version != kPakVersion) {
        return err(ErrorCode::Unsupported,
                   std::format("不支持的 .vxpak 版本: {}", *version));
    }
    if (*toc_offset < kPakHeaderSize || *toc_offset > total_size) {
        return err(ErrorCode::InvalidArgument, ".vxpak 目录表偏移越界");
    }
    if (pak_fnv1a_64(toc_bytes) != *toc_checksum) {
        return err(ErrorCode::InvalidArgument, ".vxpak 目录表校验和不匹配，文件可能已损坏");
    }

    ByteReader tr{toc_bytes, Endian::Little};
    entries_.clear();
    entries_.reserve(*count);
    index_by_path_.clear();
    index_by_path_.reserve(*count);
    stats_ = {};
    stats_.entry_count = *count;

    for (u32 i = 0; i < *count; ++i) {
        auto path_res = tr.read_string();
        auto offset_res = tr.read_u64();
        auto comp_size_res = tr.read_u64();
        auto uncomp_size_res = tr.read_u64();
        auto checksum_res = tr.read_u64();
        auto comp_res = tr.read_u8();
        if (!path_res || !offset_res || !comp_size_res || !uncomp_size_res || !checksum_res || !comp_res) {
            return err(ErrorCode::InvalidArgument, ".vxpak 目录表条目意外截断");
        }
        auto norm_res = normalize_pak_rel_path(*path_res, false);
        if (!norm_res) {
            return std::unexpected(norm_res.error());
        }
        if (*offset_res < kPakHeaderSize || *offset_res > *toc_offset ||
            *comp_size_res > (*toc_offset - *offset_res)) {
            return err(ErrorCode::InvalidArgument,
                       std::format(".vxpak 条目数据越界: '{}'", *norm_res));
        }
        const auto comp = static_cast<PakCompression>(*comp_res);
        if (comp != PakCompression::None && comp != PakCompression::Lz77) {
            return err(ErrorCode::Unsupported,
                       std::format(".vxpak 不支持的压缩类型: {}", static_cast<u32>(*comp_res)));
        }

        PakEntryInfo info{};
        info.path = std::move(*norm_res);
        info.data_offset = *offset_res;
        info.compressed_size = *comp_size_res;
        info.uncompressed_size = *uncomp_size_res;
        info.checksum = *checksum_res;
        info.compression = comp;

        stats_.total_uncompressed_bytes += info.uncompressed_size;
        stats_.total_compressed_bytes += info.compressed_size;
        if (info.compression != PakCompression::None) {
            ++stats_.compressed_entry_count;
        }

        index_by_path_[info.path] = entries_.size();
        entries_.push_back(std::move(info));
    }

    if (!tr.eof()) {
        return err(ErrorCode::InvalidArgument, ".vxpak 目录表末尾包含多余字节");
    }
    return ok();
}

Result<std::shared_ptr<PakMount>> PakMount::open_file(const std::filesystem::path& pak_path) {
    std::ifstream ifs(pak_path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        return err(ErrorCode::NotFound,
                   std::format("无法打开 .vxpak 文件: '{}'", pak_path.string()));
    }
    const auto end_pos = ifs.tellg();
    if (end_pos < static_cast<std::streamoff>(kPakHeaderSize)) {
        return err(ErrorCode::InvalidArgument, ".vxpak 文件过小");
    }
    const u64 file_size = static_cast<u64>(end_pos);

    std::array<byte, kPakHeaderSize> header{};
    ifs.seekg(0, std::ios::beg);
    if (!ifs.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(kPakHeaderSize))) {
        return err(ErrorCode::IoError, "读取 .vxpak 文件头失败");
    }

    ByteReader hr{header, Endian::Little};
    (void)hr.skip(16);
    auto toc_offset = hr.read_u64();
    if (!toc_offset || *toc_offset < kPakHeaderSize || *toc_offset > file_size) {
        return err(ErrorCode::InvalidArgument, ".vxpak 目录表偏移无效");
    }

    const usize toc_size = static_cast<usize>(file_size - *toc_offset);
    std::vector<byte> toc_bytes(toc_size);
    if (toc_size > 0) {
        ifs.seekg(static_cast<std::streamoff>(*toc_offset), std::ios::beg);
        if (!ifs.read(reinterpret_cast<char*>(toc_bytes.data()), static_cast<std::streamsize>(toc_size))) {
            return err(ErrorCode::IoError, "读取 .vxpak 目录表失败");
        }
    }

    auto mount = std::shared_ptr<PakMount>(new PakMount());
    mount->from_file_ = true;
    mount->file_path_ = pak_path;
    if (auto st = mount->parse_header_and_toc(header, file_size, toc_bytes); !st) {
        return std::unexpected(st.error());
    }
    return mount;
}

Result<std::shared_ptr<PakMount>> PakMount::open_bytes(std::vector<byte> pak_bytes) {
    if (pak_bytes.size() < kPakHeaderSize) {
        return err(ErrorCode::InvalidArgument, ".vxpak 内存数据过小");
    }
    const std::span<const byte> header{pak_bytes.data(), kPakHeaderSize};
    ByteReader hr{header, Endian::Little};
    (void)hr.skip(16);
    auto toc_offset = hr.read_u64();
    if (!toc_offset || *toc_offset < kPakHeaderSize || *toc_offset > pak_bytes.size()) {
        return err(ErrorCode::InvalidArgument, ".vxpak 目录表偏移无效");
    }

    const usize toc_size = pak_bytes.size() - static_cast<usize>(*toc_offset);
    const std::span<const byte> toc{pak_bytes.data() + *toc_offset, toc_size};

    auto mount = std::shared_ptr<PakMount>(new PakMount());
    mount->from_file_ = false;
    mount->memory_bytes_ = std::move(pak_bytes);
    if (auto st = mount->parse_header_and_toc(header, mount->memory_bytes_.size(), toc); !st) {
        return std::unexpected(st.error());
    }
    return mount;
}

Result<std::vector<byte>> PakMount::read_raw_slice(u64 offset, u64 size) const {
    if (size == 0) {
        return std::vector<byte>{};
    }
    if (!from_file_) {
        if (offset > memory_bytes_.size() || size > (memory_bytes_.size() - offset)) {
            return err(ErrorCode::InvalidArgument, ".vxpak 内存切片越界");
        }
        const auto* begin = memory_bytes_.data() + static_cast<usize>(offset);
        return std::vector<byte>(begin, begin + static_cast<usize>(size));
    }

    std::lock_guard<std::mutex> lock(io_mutex_);
    std::ifstream ifs(file_path_, std::ios::binary);
    if (!ifs) {
        return err(ErrorCode::IoError,
                   std::format("无法打开归档文件进行读取: '{}'", file_path_.string()));
    }
    ifs.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    std::vector<byte> buf(static_cast<usize>(size));
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(size))) {
        return err(ErrorCode::IoError,
                   std::format("读取归档数据切片失败: '{}'", file_path_.string()));
    }
    return buf;
}

Result<std::vector<byte>> PakMount::decode_entry(const PakEntryInfo& info) const {
    auto raw_res = read_raw_slice(info.data_offset, info.compressed_size);
    if (!raw_res) {
        return std::unexpected(raw_res.error());
    }

    std::vector<byte> plain;
    if (info.compression == PakCompression::None) {
        plain = std::move(*raw_res);
    } else if (info.compression == PakCompression::Lz77) {
        auto dec_res = decompress_lz77(*raw_res, static_cast<usize>(info.uncompressed_size));
        if (!dec_res) {
            return std::unexpected(dec_res.error());
        }
        plain = std::move(*dec_res);
    } else {
        return err(ErrorCode::Unsupported, "未知归档压缩算法");
    }

    if (plain.size() != static_cast<usize>(info.uncompressed_size)) {
        return err(ErrorCode::InvalidArgument,
                   std::format("归档条目 '{}' 解压长度不匹配", info.path));
    }
    if (pak_fnv1a_64(plain) != info.checksum) {
        return err(ErrorCode::InvalidArgument,
                   std::format("归档条目 '{}' FNV-1a 校验失败，数据已损坏", info.path));
    }
    return plain;
}

bool PakMount::is_virtual_directory(std::string_view norm_rel) const noexcept {
    if (norm_rel.empty()) {
        return true;
    }
    for (const auto& info : entries_) {
        if (info.path.size() > norm_rel.size() &&
            info.path.starts_with(norm_rel) &&
            info.path[norm_rel.size()] == '/') {
            return true;
        }
    }
    return false;
}

bool PakMount::exists(std::string_view rel_path) const {
    auto norm = normalize_pak_rel_path(rel_path, true);
    if (!norm) {
        return false;
    }
    if (norm->empty()) {
        return true;
    }
    return index_by_path_.contains(*norm) || is_virtual_directory(*norm);
}

FileStat PakMount::stat(std::string_view rel_path) const {
    auto norm = normalize_pak_rel_path(rel_path, true);
    if (!norm) {
        return {};
    }
    if (norm->empty()) {
        return FileStat{.exists = true, .is_directory = true, .size = 0};
    }
    if (auto it = index_by_path_.find(*norm); it != index_by_path_.end()) {
        return FileStat{
            .exists = true,
            .is_directory = false,
            .size = static_cast<usize>(entries_[it->second].uncompressed_size),
        };
    }
    if (is_virtual_directory(*norm)) {
        return FileStat{.exists = true, .is_directory = true, .size = 0};
    }
    return {};
}

Result<std::vector<byte>> PakMount::read_bytes(std::string_view rel_path) const {
    auto norm = normalize_pak_rel_path(rel_path, false);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    const auto it = index_by_path_.find(*norm);
    if (it == index_by_path_.end()) {
        return err(ErrorCode::NotFound,
                   std::format(".vxpak 中未找到条目: '{}'", *norm));
    }
    return decode_entry(entries_[it->second]);
}

Status PakMount::write_bytes(std::string_view rel_path, std::span<const byte> data) {
    (void)rel_path;
    (void)data;
    return err(ErrorCode::Unsupported, "PakMount 为只读资产归档，禁止写入");
}

Result<std::vector<std::string>> PakMount::list_dir(std::string_view rel_path) const {
    auto norm = normalize_pak_rel_path(rel_path, true);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    if (!norm->empty() && !is_virtual_directory(*norm)) {
        return err(ErrorCode::NotFound,
                   std::format(".vxpak 中未找到目录: '{}'", *norm));
    }

    std::set<std::string> unique_names;
    const usize prefix_len = norm->empty() ? 0u : (norm->size() + 1u);

    for (const auto& info : entries_) {
        if (!norm->empty()) {
            if (info.path.size() <= norm->size() ||
                !info.path.starts_with(*norm) ||
                info.path[norm->size()] != '/') {
                continue;
            }
        }
        const std::string_view remainder{info.path.data() + prefix_len, info.path.size() - prefix_len};
        const usize slash = remainder.find('/');
        if (slash == std::string_view::npos) {
            unique_names.emplace(remainder);
        } else {
            unique_names.emplace(remainder.substr(0, slash));
        }
    }

    return std::vector<std::string>(unique_names.begin(), unique_names.end());
}

Status PakMount::remove(std::string_view rel_path) {
    (void)rel_path;
    return err(ErrorCode::Unsupported, "PakMount 为只读资产归档，禁止删除");
}

Status PakMount::verify_all() const {
    for (const auto& info : entries_) {
        auto data = decode_entry(info);
        if (!data) {
            return std::unexpected(data.error());
        }
    }
    return ok();
}

} // namespace vx::io
