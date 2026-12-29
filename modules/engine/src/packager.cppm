// ============================================================================
// 模块分区：vx.engine:packager（项目资产打包、清单生成与归档校验管线）
// 功能：从 VFS 按目录与单文件映射收集场景、预制体、脚本、纹理、音频、网格与
//       着色器资产，支持扩展名白名单过滤、manifest.json 清单生成、.vxpak
//       输出到 VFS 或本地磁盘，以及归档完整性校验与解包还原。
// 核心接口：
//   PackageSourceMapping, PackageFileMapping, ProjectPackageConfig, PackageReport
//   package_project_to_vfs(src_vfs, dst_vfs, output_pak_vfs_path, config)
//   package_project_to_file(src_vfs, output_pak_path, config)
//   verify_pak_file(pak_path)
//   unpack_pak_file(pak_path, dest_dir)
// 依赖：vx.core, vx.io
// 用法：
//   import vx.engine;
//   vx::engine::ProjectPackageConfig cfg{
//       .project_name = "MyGame",
//       .entry_scene = "scenes/main.json",
//       .directory_mappings = {{"/assets", "assets"}},
//   };
//   auto report = vx::engine::package_project_to_file(vfs, "dist/game.vxpak", cfg);
// ============================================================================
export module vx.engine:packager;

import std;
import vx.core;
import vx.io;

export namespace vx::engine {

// VFS 目录到归档内部前缀的映射
struct PackageSourceMapping {
    std::string vfs_dir{};
    std::string pak_prefix{};
};

// 单个 VFS 文件到归档内部路径的映射
struct PackageFileMapping {
    std::string vfs_path{};
    std::string pak_path{};
};

// 项目发布打包配置
struct ProjectPackageConfig {
    std::string project_name{"VitaminXGame"};
    std::string version{"0.1.0"};
    std::string entry_scene{"scenes/main.json"};
    bool compress{true};
    bool include_manifest{true};
    std::vector<PackageSourceMapping> directory_mappings{};
    std::vector<PackageFileMapping> file_mappings{};
    // 可选扩展名白名单（如 ".json"、".lua"、".wav"、".png"、".hdr"、".spv"）；为空表示全部打包
    std::vector<std::string> allowed_extensions{};
};

// 打包结果报告
struct PackageReport {
    io::PakStats pak_stats{};
    usize file_count{0};
    std::vector<std::string> warnings{};
    io::JsonValue manifest{};
};

// 从 src_vfs 收集资产并打包写入 dst_vfs 中的 .vxpak 文件
Result<PackageReport> package_project_to_vfs(
    const io::VirtualFileSystem& src_vfs,
    io::VirtualFileSystem& dst_vfs,
    std::string_view output_pak_vfs_path,
    const ProjectPackageConfig& config);

// 从 src_vfs 收集资产并打包写入本地磁盘 .vxpak 文件
Result<PackageReport> package_project_to_file(
    const io::VirtualFileSystem& src_vfs,
    const std::filesystem::path& output_pak_path,
    const ProjectPackageConfig& config);

// 校验本地磁盘 .vxpak 文件的魔数、TOC 校验和与全部条目 FNV-1a 完整性
Result<io::PakStats> verify_pak_file(const std::filesystem::path& pak_path);

// 将本地磁盘 .vxpak 归档完整解包至目标目录，返回解包文件数
Result<usize> unpack_pak_file(
    const std::filesystem::path& pak_path,
    const std::filesystem::path& dest_dir);

} // namespace vx::engine
