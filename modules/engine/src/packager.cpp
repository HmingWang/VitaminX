module vx.engine;

import std;
import vx.core;
import vx.io;

namespace vx::engine {

namespace {

std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) {
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string extract_ext_lower(std::string_view path) {
    const usize slash = path.find_last_of("/\\");
    const usize dot = path.rfind('.');
    if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash)) {
        return {};
    }
    return to_lower_ascii(path.substr(dot));
}

std::string join_rel_path(std::string_view prefix, std::string_view name) {
    if (prefix.empty()) {
        return std::string{name};
    }
    std::string out;
    out.reserve(prefix.size() + 1 + name.size());
    out.append(prefix);
    if (out.back() != '/') {
        out.push_back('/');
    }
    out.append(name);
    return out;
}

bool is_extension_allowed(std::string_view path, const std::vector<std::string>& whitelist) {
    if (whitelist.empty()) {
        return true;
    }
    const std::string ext = extract_ext_lower(path);
    for (const auto& allowed : whitelist) {
        if (to_lower_ascii(allowed) == ext) {
            return true;
        }
    }
    return false;
}

Status collect_filtered_vfs_dir(
    const io::VirtualFileSystem& src_vfs,
    std::string_view cur_vfs_dir,
    std::string_view cur_pak_prefix,
    const ProjectPackageConfig& config,
    io::PakBuilder& builder,
    std::vector<std::string>& recorded_files,
    std::vector<std::string>& warnings) {
    auto list_res = src_vfs.list_dir(cur_vfs_dir);
    if (!list_res) {
        warnings.push_back(std::format("无法列举 VFS 目录 '{}': {}", cur_vfs_dir, list_res.error().format()));
        return ok();
    }
    std::sort(list_res->begin(), list_res->end());
    for (const auto& name : *list_res) {
        const std::string child_vfs = (cur_vfs_dir == "/")
                                          ? (std::string{"/"} + name)
                                          : (std::string{cur_vfs_dir} + "/" + name);
        const std::string child_pak = join_rel_path(cur_pak_prefix, name);
        const auto st = src_vfs.stat(child_vfs);
        if (!st.exists) {
            continue;
        }
        if (st.is_directory) {
            if (auto sub_st = collect_filtered_vfs_dir(
                    src_vfs, child_vfs, child_pak, config, builder, recorded_files, warnings);
                !sub_st) {
                return sub_st;
            }
        } else {
            if (!is_extension_allowed(child_vfs, config.allowed_extensions)) {
                continue;
            }
            auto data = src_vfs.read_bytes(child_vfs);
            if (!data) {
                warnings.push_back(std::format("跳过无法读取的文件 '{}': {}", child_vfs, data.error().format()));
                continue;
            }
            if (auto add_st = builder.add_file(child_pak, *data, config.compress); !add_st) {
                return add_st;
            }
            recorded_files.push_back(child_pak);
        }
    }
    return ok();
}

Result<PackageReport> build_package(
    const io::VirtualFileSystem& src_vfs,
    const ProjectPackageConfig& config,
    io::PakBuilder& out_builder) {
    PackageReport report{};
    std::vector<std::string> recorded_files;

    // 1. 收集目录映射
    for (const auto& mapping : config.directory_mappings) {
        const auto st = src_vfs.stat(mapping.vfs_dir);
        if (!st.exists || !st.is_directory) {
            report.warnings.push_back(std::format("忽略不存在的目录映射: '{}'", mapping.vfs_dir));
            continue;
        }
        if (auto col_st = collect_filtered_vfs_dir(
                src_vfs, mapping.vfs_dir, mapping.pak_prefix, config, out_builder, recorded_files, report.warnings);
            !col_st) {
            return std::unexpected(col_st.error());
        }
    }

    // 2. 收集单文件映射
    for (const auto& fm : config.file_mappings) {
        auto data = src_vfs.read_bytes(fm.vfs_path);
        if (!data) {
            report.warnings.push_back(std::format("忽略缺失的文件映射: '{}'", fm.vfs_path));
            continue;
        }
        if (auto add_st = out_builder.add_file(fm.pak_path, *data, config.compress); !add_st) {
            return std::unexpected(add_st.error());
        }
        recorded_files.push_back(fm.pak_path);
    }

    std::sort(recorded_files.begin(), recorded_files.end());
    recorded_files.erase(std::unique(recorded_files.begin(), recorded_files.end()), recorded_files.end());

    // 3. 构建 manifest.json 清单
    io::JsonValue::Object manifest_obj{};
    manifest_obj["project_name"] = config.project_name;
    manifest_obj["version"] = config.version;
    manifest_obj["entry_scene"] = config.entry_scene;
    manifest_obj["file_count"] = static_cast<f64>(recorded_files.size());
    io::JsonValue::Array files_arr{};
    files_arr.reserve(recorded_files.size());
    for (const auto& p : recorded_files) {
        files_arr.emplace_back(p);
    }
    manifest_obj["files"] = std::move(files_arr);
    report.manifest = io::JsonValue{std::move(manifest_obj)};

    if (config.include_manifest) {
        const std::string manifest_text = io::dump_json(report.manifest, 2);
        if (auto st = out_builder.add_text("manifest.json", manifest_text, config.compress); !st) {
            return std::unexpected(st.error());
        }
    }

    report.file_count = out_builder.entry_count();
    return report;
}

} // namespace

Result<PackageReport> package_project_to_vfs(
    const io::VirtualFileSystem& src_vfs,
    io::VirtualFileSystem& dst_vfs,
    std::string_view output_pak_vfs_path,
    const ProjectPackageConfig& config) {
    io::PakBuilder builder;
    auto report_res = build_package(src_vfs, config, builder);
    if (!report_res) {
        return std::unexpected(report_res.error());
    }
    auto stats_res = builder.write_to_vfs(dst_vfs, output_pak_vfs_path);
    if (!stats_res) {
        return std::unexpected(stats_res.error());
    }
    report_res->pak_stats = *stats_res;
    return report_res;
}

Result<PackageReport> package_project_to_file(
    const io::VirtualFileSystem& src_vfs,
    const std::filesystem::path& output_pak_path,
    const ProjectPackageConfig& config) {
    io::PakBuilder builder;
    auto report_res = build_package(src_vfs, config, builder);
    if (!report_res) {
        return std::unexpected(report_res.error());
    }
    auto stats_res = builder.write_to_file(output_pak_path);
    if (!stats_res) {
        return std::unexpected(stats_res.error());
    }
    report_res->pak_stats = *stats_res;
    return report_res;
}

Result<io::PakStats> verify_pak_file(const std::filesystem::path& pak_path) {
    auto mount_res = io::PakMount::open_file(pak_path);
    if (!mount_res) {
        return std::unexpected(mount_res.error());
    }
    if (auto st = (*mount_res)->verify_all(); !st) {
        return std::unexpected(st.error());
    }
    return (*mount_res)->stats();
}

Result<usize> unpack_pak_file(
    const std::filesystem::path& pak_path,
    const std::filesystem::path& dest_dir) {
    auto mount_res = io::PakMount::open_file(pak_path);
    if (!mount_res) {
        return std::unexpected(mount_res.error());
    }
    const auto& mount = *mount_res;
    usize unpacked = 0;
    for (const auto& info : mount->entries()) {
        auto data_res = mount->read_bytes(info.path);
        if (!data_res) {
            return std::unexpected(data_res.error());
        }
        const std::filesystem::path target = dest_dir / std::filesystem::path{info.path};
        std::error_code ec;
        if (target.has_parent_path()) {
            std::filesystem::create_directories(target.parent_path(), ec);
            if (ec) {
                return err(ErrorCode::IoError,
                           std::format("创建解包目录失败 '{}': {}", target.parent_path().string(), ec.message()));
            }
        }
        std::ofstream ofs(target, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            return err(ErrorCode::IoError,
                       std::format("写入解包文件失败: '{}'", target.string()));
        }
        if (!data_res->empty()) {
            ofs.write(reinterpret_cast<const char*>(data_res->data()),
                      static_cast<std::streamsize>(data_res->size()));
            if (!ofs) {
                return err(ErrorCode::IoError,
                           std::format("写入解包字节失败: '{}'", target.string()));
            }
        }
        ++unpacked;
    }
    return unpacked;
}

} // namespace vx::engine
