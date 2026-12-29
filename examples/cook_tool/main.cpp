// ============================================================================
// 工具：vx_cook（VitaminX 独立命令行资产打包与校验工具）
// 功能：支持将项目资产目录打包为带 LZ77 压缩与 FNV-1a 校验的 .vxpak 归档，
//       查看归档目录清单、执行全量完整性校验、解包还原以及运行闭环自检。
// 用法：
//   vx_cook pack --input <dir> --output <file.vxpak> [--name <name>] [--scene <entry>] [--no-compress]
//   vx_cook list <file.vxpak>
//   vx_cook verify <file.vxpak>
//   vx_cook unpack <file.vxpak> --output <dir>
//   vx_cook --self-test
// ============================================================================
import std;
import vx.core;
import vx.io;
import vx.engine;

namespace {

void print_usage() {
    vx::log::info("用法:");
    vx::log::info("  vx_cook pack --input <dir> --output <file.vxpak> [--name <project>] [--scene <entry>] [--no-compress]");
    vx::log::info("  vx_cook list <file.vxpak>");
    vx::log::info("  vx_cook verify <file.vxpak>");
    vx::log::info("  vx_cook unpack <file.vxpak> --output <dir>");
    vx::log::info("  vx_cook --self-test");
}

int cmd_pack(int argc, char** argv) {
    std::string input_dir;
    std::string output_pak;
    std::string project_name = "VitaminXGame";
    std::string entry_scene = "scenes/main.json";
    bool compress = true;

    for (int i = 2; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--input" && i + 1 < argc) {
            input_dir = argv[++i];
        } else if (arg == "--output" && i + 1 < argc) {
            output_pak = argv[++i];
        } else if (arg == "--name" && i + 1 < argc) {
            project_name = argv[++i];
        } else if (arg == "--scene" && i + 1 < argc) {
            entry_scene = argv[++i];
        } else if (arg == "--no-compress") {
            compress = false;
        } else {
            vx::log::error("[vx_cook] 未知参数: {}", arg);
            print_usage();
            return 1;
        }
    }

    if (input_dir.empty() || output_pak.empty()) {
        vx::log::error("[vx_cook] pack 子命令必须指定 --input 和 --output");
        print_usage();
        return 1;
    }

    vx::io::VirtualFileSystem src_vfs;
    if (auto st = src_vfs.mount("/input", std::make_shared<vx::io::PhysicalMount>(input_dir, true)); !st) {
        vx::log::error("[vx_cook] 挂载输入目录失败: {}", st.error().format());
        return 1;
    }

    vx::engine::ProjectPackageConfig cfg{
        .project_name = project_name,
        .version = "0.1.0",
        .entry_scene = entry_scene,
        .compress = compress,
        .include_manifest = true,
        .directory_mappings = {{"/input", ""}},
    };

    auto report_res = vx::engine::package_project_to_file(src_vfs, output_pak, cfg);
    if (!report_res) {
        vx::log::error("[vx_cook] 打包失败: {}", report_res.error().format());
        return 1;
    }

    const auto& st = report_res->pak_stats;
    vx::log::info("[vx_cook] 打包完成: {} | 条目={} | 原始={} B | 压缩后={} B | 体积比={:.1f}%",
                  output_pak,
                  st.entry_count,
                  st.total_uncompressed_bytes,
                  st.total_compressed_bytes,
                  st.compression_ratio() * 100.0);
    for (const auto& w : report_res->warnings) {
        vx::log::warn("[vx_cook] {}", w);
    }
    return 0;
}

int cmd_list(std::string_view pak_path) {
    auto mount_res = vx::io::PakMount::open_file(std::filesystem::path{pak_path});
    if (!mount_res) {
        vx::log::error("[vx_cook] 打开归档失败: {}", mount_res.error().format());
        return 1;
    }
    const auto& mount = *mount_res;
    const auto& st = mount->stats();
    vx::log::info("[vx_cook] {} | 条目={} | 原始={} B | 压缩后={} B | 压缩条目={}",
                  pak_path,
                  st.entry_count,
                  st.total_uncompressed_bytes,
                  st.total_compressed_bytes,
                  st.compressed_entry_count);
    for (const auto& info : mount->entries()) {
        const char* algo = (info.compression == vx::io::PakCompression::Lz77) ? "LZ77" : "NONE";
        vx::log::info("  [{}] {:>8} / {:>8} B  {}",
                      algo, info.compressed_size, info.uncompressed_size, info.path);
    }
    return 0;
}

int cmd_verify(std::string_view pak_path) {
    auto stats_res = vx::engine::verify_pak_file(std::filesystem::path{pak_path});
    if (!stats_res) {
        vx::log::error("[vx_cook] 校验失败: {}", stats_res.error().format());
        return 1;
    }
    vx::log::info("[vx_cook] 校验通过: {} | 条目={} | 原始={} B | 压缩后={} B | 体积比={:.1f}%",
                  pak_path,
                  stats_res->entry_count,
                  stats_res->total_uncompressed_bytes,
                  stats_res->total_compressed_bytes,
                  stats_res->compression_ratio() * 100.0);
    return 0;
}

int cmd_unpack(int argc, char** argv) {
    if (argc < 3) {
        print_usage();
        return 1;
    }
    const std::string_view pak_path{argv[2]};
    std::string output_dir;
    for (int i = 3; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--output" && i + 1 < argc) {
            output_dir = argv[++i];
        } else {
            vx::log::error("[vx_cook] 未知参数: {}", arg);
            print_usage();
            return 1;
        }
    }
    if (output_dir.empty()) {
        vx::log::error("[vx_cook] unpack 子命令必须指定 --output");
        return 1;
    }

    auto count_res = vx::engine::unpack_pak_file(
        std::filesystem::path{pak_path}, std::filesystem::path{output_dir});
    if (!count_res) {
        vx::log::error("[vx_cook] 解包失败: {}", count_res.error().format());
        return 1;
    }
    vx::log::info("[vx_cook] 解包完成: 共还原 {} 个文件 -> {}", *count_res, output_dir);
    return 0;
}

int cmd_self_test() {
    std::error_code ec;
    const auto temp_root = std::filesystem::temp_directory_path(ec) / "vx_cook_selftest";
    std::filesystem::remove_all(temp_root, ec);
    vx::ScopeExit cleanup{[&] {
        std::error_code rm_ec;
        std::filesystem::remove_all(temp_root, rm_ec);
    }};

    const auto src_dir = temp_root / "src";
    const auto out_dir = temp_root / "unpacked";
    const auto pak_path = temp_root / "bundle.vxpak";

    vx::io::VirtualFileSystem src_vfs;
    if (auto st = src_vfs.mount("/src", std::make_shared<vx::io::PhysicalMount>(src_dir, false)); !st) {
        vx::log::error("[vx_cook] 自检挂载失败: {}", st.error().format());
        return 1;
    }
    std::filesystem::create_directories(src_dir / "scenes", ec);
    std::filesystem::create_directories(src_dir / "scripts", ec);

    std::string repeated_json = R"({"version":2,"entities":[)";
    for (int i = 0; i < 40; ++i) {
        if (i > 0) repeated_json += ",";
        repeated_json += R"({"name":"Crystal","position":[0.0,1.0,2.0]})";
    }
    repeated_json += "]}";

    if (!src_vfs.write_text("/src/scenes/main.json", repeated_json) ||
        !src_vfs.write_text("/src/scripts/init.lua", "function on_update(id, dt) end")) {
        vx::log::error("[vx_cook] 自检写入源文件失败");
        return 1;
    }

    vx::engine::ProjectPackageConfig cfg{
        .project_name = "SelfTest",
        .version = "1.0.0",
        .entry_scene = "scenes/main.json",
        .compress = true,
        .include_manifest = true,
        .directory_mappings = {{"/src", ""}},
    };

    auto pack_res = vx::engine::package_project_to_file(src_vfs, pak_path, cfg);
    if (!pack_res) {
        vx::log::error("[vx_cook] 自检打包失败: {}", pack_res.error().format());
        return 1;
    }
    if (pack_res->pak_stats.total_compressed_bytes >= pack_res->pak_stats.total_uncompressed_bytes) {
        vx::log::error("[vx_cook] 自检压缩未生效");
        return 1;
    }

    if (auto ver_res = vx::engine::verify_pak_file(pak_path); !ver_res) {
        vx::log::error("[vx_cook] 自检校验失败: {}", ver_res.error().format());
        return 1;
    }

    auto unpack_res = vx::engine::unpack_pak_file(pak_path, out_dir);
    if (!unpack_res || *unpack_res != 3u) {
        vx::log::error("[vx_cook] 自检解包文件数不匹配");
        return 1;
    }

    vx::io::VirtualFileSystem out_vfs;
    if (!out_vfs.mount("/out", std::make_shared<vx::io::PhysicalMount>(out_dir, true))) {
        vx::log::error("[vx_cook] 自检挂载解包目录失败");
        return 1;
    }
    auto roundtrip = out_vfs.read_text("/out/scenes/main.json");
    if (!roundtrip || *roundtrip != repeated_json) {
        vx::log::error("[vx_cook] 自检还原内容不一致");
        return 1;
    }

    vx::log::info("[vx_cook] 自检通过: {} 条目 | 原始={} B | 压缩后={} B | 体积比={:.1f}%",
                  pack_res->pak_stats.entry_count,
                  pack_res->pak_stats.total_uncompressed_bytes,
                  pack_res->pak_stats.total_compressed_bytes,
                  pack_res->pak_stats.compression_ratio() * 100.0);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage();
        return 1;
    }
    const std::string_view cmd{argv[1]};
    if (cmd == "--help" || cmd == "-h") {
        print_usage();
        return 0;
    }
    if (cmd == "--self-test") {
        return cmd_self_test();
    }
    if (cmd == "pack") {
        return cmd_pack(argc, argv);
    }
    if (cmd == "list") {
        if (argc < 3) {
            print_usage();
            return 1;
        }
        return cmd_list(argv[2]);
    }
    if (cmd == "verify") {
        if (argc < 3) {
            print_usage();
            return 1;
        }
        return cmd_verify(argv[2]);
    }
    if (cmd == "unpack") {
        return cmd_unpack(argc, argv);
    }

    vx::log::error("[vx_cook] 未知子命令: {}", cmd);
    print_usage();
    return 1;
}
