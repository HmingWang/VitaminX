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

    // 3. 构建 manifest.json 清单（含独立播放器启动配置）
    io::JsonValue::Object launch_obj{};
    launch_obj["window_title"] = config.launch.window_title.empty()
                                     ? config.project_name
                                     : config.launch.window_title;
    launch_obj["window_width"] = static_cast<f64>(config.launch.window_width);
    launch_obj["window_height"] = static_cast<f64>(config.launch.window_height);
    launch_obj["fullscreen"] = config.launch.fullscreen;
    launch_obj["vsync"] = config.launch.vsync;
    launch_obj["resizable"] = config.launch.resizable;
    launch_obj["enable_physics"] = config.launch.enable_physics;
    launch_obj["enable_audio"] = config.launch.enable_audio;
    launch_obj["fixed_time_step"] = config.launch.fixed_time_step;
    if (!config.launch.environment_hdr.empty()) {
        launch_obj["environment_hdr"] = config.launch.environment_hdr;
    }

    io::JsonValue::Object manifest_obj{};
    manifest_obj["project_name"] = config.project_name;
    manifest_obj["version"] = config.version;
    manifest_obj["entry_scene"] = config.entry_scene;
    manifest_obj["file_count"] = static_cast<f64>(recorded_files.size());
    manifest_obj["launch"] = io::JsonValue{std::move(launch_obj)};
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

Result<GameManifest> parse_game_manifest(const io::JsonValue& json) {
    if (!json.is_object()) {
        return err(ErrorCode::InvalidArgument, "manifest.json 根节点必须是 JSON 对象");
    }
    GameManifest out{};
    if (const auto* pn = json.find("project_name")) {
        if (auto s = pn->as_string()) out.project_name = std::string{*s};
    }
    if (const auto* ver = json.find("version")) {
        if (auto s = ver->as_string()) out.version = std::string{*s};
    }
    if (const auto* es = json.find("entry_scene")) {
        if (auto s = es->as_string()) out.entry_scene = std::string{*s};
    }
    if (const auto* files = json.find("files"); files && files->is_array()) {
        if (const auto* arr = files->as_array()) {
            out.files.reserve(arr->size());
            for (const auto& item : *arr) {
                if (auto s = item.as_string()) {
                    out.files.emplace_back(*s);
                }
            }
        }
    }
    out.launch.window_title = out.project_name;
    if (const auto* launch = json.find("launch"); launch && launch->is_object()) {
        if (const auto* v = launch->find("window_title")) {
            if (auto s = v->as_string(); s && !s->empty()) out.launch.window_title = std::string{*s};
        }
        if (const auto* v = launch->find("window_width")) {
            if (auto n = v->as_f64(); n && *n >= 16.0) out.launch.window_width = static_cast<u32>(*n);
        }
        if (const auto* v = launch->find("window_height")) {
            if (auto n = v->as_f64(); n && *n >= 16.0) out.launch.window_height = static_cast<u32>(*n);
        }
        if (const auto* v = launch->find("fullscreen")) {
            if (auto b = v->as_bool()) out.launch.fullscreen = *b;
        }
        if (const auto* v = launch->find("vsync")) {
            if (auto b = v->as_bool()) out.launch.vsync = *b;
        }
        if (const auto* v = launch->find("resizable")) {
            if (auto b = v->as_bool()) out.launch.resizable = *b;
        }
        if (const auto* v = launch->find("enable_physics")) {
            if (auto b = v->as_bool()) out.launch.enable_physics = *b;
        }
        if (const auto* v = launch->find("enable_audio")) {
            if (auto b = v->as_bool()) out.launch.enable_audio = *b;
        }
        if (const auto* v = launch->find("fixed_time_step")) {
            if (auto n = v->as_f64(); n && *n > 0.0) out.launch.fixed_time_step = *n;
        }
        if (const auto* v = launch->find("environment_hdr")) {
            if (auto s = v->as_string()) out.launch.environment_hdr = std::string{*s};
        }
    }
    return out;
}

Result<GameManifest> load_game_manifest_from_vfs(
    const io::VirtualFileSystem& vfs,
    std::string_view path) {
    auto text_res = vfs.read_text(path);
    if (!text_res) {
        return std::unexpected(text_res.error());
    }
    auto json_res = io::parse_json(*text_res);
    if (!json_res) {
        return std::unexpected(json_res.error());
    }
    return parse_game_manifest(*json_res);
}

namespace {

usize rewrite_json_recursive(io::JsonValue& node, std::span<const PathRewriteRule> rules) {
    usize count = 0;
    if (node.is_string()) {
        if (auto s = node.as_string()) {
            const std::string_view sv = *s;
            for (const auto& rule : rules) {
                if (!rule.from_prefix.empty() && sv.starts_with(rule.from_prefix)) {
                    std::string replaced;
                    replaced.reserve(rule.to_prefix.size() + sv.size() - rule.from_prefix.size());
                    replaced.append(rule.to_prefix);
                    replaced.append(sv.substr(rule.from_prefix.size()));
                    node = io::JsonValue{std::move(replaced)};
                    ++count;
                    break;
                }
            }
        }
        return count;
    }
    if (auto* arr = node.as_array()) {
        for (auto& item : *arr) {
            count += rewrite_json_recursive(item, rules);
        }
        return count;
    }
    if (auto* obj = node.as_object()) {
        for (auto& [key, val] : *obj) {
            (void)key;
            count += rewrite_json_recursive(val, rules);
        }
    }
    return count;
}

} // namespace

usize rewrite_scene_asset_paths(
    io::JsonValue& scene_json,
    std::span<const PathRewriteRule> rules) {
    if (rules.empty()) {
        return 0;
    }
    return rewrite_json_recursive(scene_json, rules);
}

Result<StandaloneReleaseReport> export_standalone_release(
    const io::VirtualFileSystem& src_vfs,
    const StandaloneReleaseConfig& config) {
    if (config.output_dir.empty()) {
        return err(ErrorCode::InvalidArgument, "输出目录 output_dir 不能为空");
    }
    if (config.player_executable.empty()) {
        return err(ErrorCode::InvalidArgument, "未指定独立播放器可执行文件 player_executable");
    }
    std::error_code ec;
    if (!std::filesystem::exists(config.player_executable, ec) || ec) {
        return err(ErrorCode::NotFound,
                   std::format("找不到独立播放器可执行文件: '{}'", config.player_executable.string()));
    }

    std::filesystem::create_directories(config.output_dir, ec);
    if (ec) {
        return err(ErrorCode::IoError,
                   std::format("创建发布目录失败 '{}': {}", config.output_dir.string(), ec.message()));
    }

    std::string exe_name = config.executable_name.empty()
                               ? config.package.project_name
                               : config.executable_name;
    if (exe_name.empty()) {
        exe_name = "VitaminXGame";
    }
#if defined(_WIN32)
    if (!to_lower_ascii(exe_name).ends_with(".exe")) {
        exe_name += ".exe";
    }
#endif

    const std::string pak_name = config.pak_filename.empty() ? "game.vxpak" : config.pak_filename;
    const std::filesystem::path pak_path = config.output_dir / pak_name;
    const std::filesystem::path exe_path = config.output_dir / exe_name;

    // 1. 打包资产归档 game.vxpak
    auto pack_res = package_project_to_file(src_vfs, pak_path, config.package);
    if (!pack_res) {
        return std::unexpected(pack_res.error());
    }

    // 2. 按需校验归档完整性
    if (config.verify_after_pack) {
        if (auto ver_res = verify_pak_file(pak_path); !ver_res) {
            return std::unexpected(ver_res.error());
        }
    }

    // 3. 复制独立播放器可执行文件至发布目录
    std::filesystem::copy_file(
        config.player_executable,
        exe_path,
        std::filesystem::copy_options::overwrite_existing,
        ec);
    if (ec) {
        return err(ErrorCode::IoError,
                   std::format("复制播放器可执行文件失败 '{}' -> '{}': {}",
                               config.player_executable.string(),
                               exe_path.string(),
                               ec.message()));
    }

#if !defined(_WIN32)
    const auto src_perms = std::filesystem::status(config.player_executable, ec).permissions();
    if (!ec) {
        std::filesystem::permissions(exe_path, src_perms, std::filesystem::perm_options::replace, ec);
    }
#endif

    return StandaloneReleaseReport{
        .output_dir = config.output_dir,
        .executable_path = exe_path,
        .pak_path = pak_path,
        .package_report = std::move(*pack_res),
    };
}

} // namespace vx::engine
