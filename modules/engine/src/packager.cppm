// ============================================================================
// 模块分区：vx.engine:packager（项目资产打包、清单生成、独立发布与归档校验）
// 功能：从 VFS 按目录与单文件映射收集场景、预制体、脚本、纹理、音频、网格与
//       着色器资产，支持扩展名白名单过滤、manifest.json（含游戏启动配置）生成
//       与解析、场景资产路径重写、.vxpak 输出/校验/解包，以及一键导出可独立
//       运行的发布目录（可执行文件 + game.vxpak）。
// 核心接口：
//   GameLaunchConfig, GameManifest, PathRewriteRule
//   PackageSourceMapping, PackageFileMapping, ProjectPackageConfig, PackageReport
//   StandaloneReleaseConfig, StandaloneReleaseReport
//   package_project_to_vfs / package_project_to_file / verify_pak_file / unpack_pak_file
//   parse_game_manifest / load_game_manifest_from_vfs
//   rewrite_scene_asset_paths(scene_json, rules)
//   export_standalone_release(src_vfs, config)
// 依赖：vx.core, vx.io
// 用法：
//   import vx.engine;
//   vx::engine::ProjectPackageConfig cfg{
//       .project_name = "MyGame",
//       .entry_scene = "scenes/main.json",
//       .directory_mappings = {{"/assets", "assets"}, {"/shaders", "shaders"}},
//   };
//   auto report = vx::engine::package_project_to_file(vfs, "dist/game.vxpak", cfg);
// ============================================================================
export module vx.engine:packager;

import std;
import vx.core;
import vx.io;

export namespace vx::engine {

// 独立播放器启动参数（序列化于 manifest.json 的 "launch" 字段）
struct GameLaunchConfig {
    std::string window_title{}; // 为空时默认使用 project_name
    u32 window_width{1280};
    u32 window_height{720};
    bool fullscreen{false};
    bool vsync{true};
    bool resizable{true};
    bool enable_physics{true};
    bool enable_audio{true};
    f64 fixed_time_step{1.0 / 60.0};
    std::string environment_hdr{}; // 可选 VFS 全景 HDR 环境图路径（如 "/assets/studio_sunset.hdr"）
};

// 解析后的游戏清单结构体
struct GameManifest {
    std::string project_name{"VitaminXGame"};
    std::string version{"0.1.0"};
    std::string entry_scene{"scenes/main.json"};
    std::vector<std::string> files{};
    GameLaunchConfig launch{};
};

// 场景 JSON 资产路径前缀重写规则
struct PathRewriteRule {
    std::string from_prefix{};
    std::string to_prefix{};
};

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
    GameLaunchConfig launch{};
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

// 独立游戏发布包导出配置（输出目录仅包含独立可执行文件与 game.vxpak）
struct StandaloneReleaseConfig {
    std::filesystem::path output_dir{};
    std::string executable_name{}; // 为空时默认使用 package.project_name（Windows 自动补 .exe）
    std::string pak_filename{"game.vxpak"};
    std::filesystem::path player_executable{};
    ProjectPackageConfig package{};
    bool verify_after_pack{true};
};

// 独立游戏发布包导出报告
struct StandaloneReleaseReport {
    std::filesystem::path output_dir{};
    std::filesystem::path executable_path{};
    std::filesystem::path pak_path{};
    PackageReport package_report{};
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

// 从 JSON 对象解析游戏清单（manifest.json）
Result<GameManifest> parse_game_manifest(const io::JsonValue& json);

// 从 VFS 读取并解析游戏清单文件（默认 "/manifest.json"）
Result<GameManifest> load_game_manifest_from_vfs(
    const io::VirtualFileSystem& vfs,
    std::string_view path = "/manifest.json");

// 递归重写场景 JSON 内匹配指定前缀的资产路径（保留 #sub= / #img= 后缀），返回重写字段数
usize rewrite_scene_asset_paths(
    io::JsonValue& scene_json,
    std::span<const PathRewriteRule> rules);

// 一键导出独立可运行的游戏发布目录（复制 vx_player 可执行文件 + 打包 game.vxpak）
Result<StandaloneReleaseReport> export_standalone_release(
    const io::VirtualFileSystem& src_vfs,
    const StandaloneReleaseConfig& config);

} // namespace vx::engine
