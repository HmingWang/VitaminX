// ============================================================================
// 工具/运行时：vx_player（VitaminX 独立游戏播放器）
// 功能：脱离编辑器与开发目录独立运行打包好的 .vxpak 游戏归档。启动时自动挂载
//       同目录 game.vxpak（或 --pak= 指定路径），校验完整性，读取 manifest.json
//       中的启动配置（标题/分辨率/全屏/物理/音频/HDR 环境/入口场景），并优先
//       直接从归档内 /shaders/ 加载全部 SPIR-V 着色器。
// 用法：
//   vx_player [--pak=<file.vxpak>] [--override-dir=<dir>] [--scene=<vfs_path>]
//             [--headless] [--null] [--frames=<N>] [--fullscreen|--windowed]
//             [--skip-verify] [--esc-quit] [--self-test]
// ============================================================================
import std;
import vx.core;
import vx.text;
import vx.io;
import vx.math;
import vx.ecs;
import vx.audio;
import vx.platform;
import vx.ui;
import vx.rhi;
import vx.engine;

namespace {

struct PlayerOptions {
    std::filesystem::path exe_path{};
    std::filesystem::path pak_path{};
    std::filesystem::path override_dir{};
    std::string scene_override{};
    bool headless{false};
    bool force_null{false};
    bool force_fullscreen{false};
    bool force_windowed{false};
    bool skip_verify{false};
    bool esc_quit{false};
    bool self_test{false};
    vx::u64 max_frames{0};
};

std::string normalize_vfs_path(std::string_view raw) {
    std::string out{raw};
    for (char& c : out) {
        if (c == '\\') c = '/';
    }
    if (out.empty()) {
        return "/";
    }
    if (out.front() != '/') {
        out.insert(out.begin(), '/');
    }
    return out;
}

std::filesystem::path exe_dir_from_argv0(std::string_view argv0) {
    std::error_code ec;
    std::filesystem::path p{argv0};
    if (p.empty()) {
        return std::filesystem::current_path(ec);
    }
    auto abs_p = std::filesystem::weakly_canonical(p, ec);
    if (!ec && abs_p.has_parent_path()) {
        return abs_p.parent_path();
    }
    if (p.has_parent_path()) {
        return p.parent_path();
    }
    return std::filesystem::current_path(ec);
}

std::filesystem::path discover_pak_path(const PlayerOptions& opts) {
    std::error_code ec;
    if (!opts.pak_path.empty()) {
        return opts.pak_path;
    }

    const std::filesystem::path exe_dir = exe_dir_from_argv0(opts.exe_path.string());
    const std::filesystem::path exe_stem = opts.exe_path.stem();

    const std::array<std::filesystem::path, 3> candidates = {
        exe_dir / "game.vxpak",
        exe_dir / (exe_stem.string() + ".vxpak"),
        std::filesystem::current_path(ec) / "game.vxpak",
    };

    for (const auto& c : candidates) {
        if (!c.empty() && std::filesystem::exists(c, ec) && !ec) {
            return c;
        }
        ec.clear();
    }
    return {};
}

class StandalonePlayerApp final : public vx::engine::Application {
public:
    StandalonePlayerApp(
        std::shared_ptr<vx::io::PakMount> pak_mount,
        vx::engine::GameManifest manifest,
        PlayerOptions opts)
        : pak_mount_(std::move(pak_mount)),
          manifest_(std::move(manifest)),
          opts_(std::move(opts)) {}

    std::size_t loaded_entity_count() const noexcept { return loaded_entity_count_; }

protected:
    vx::Status on_mount_vfs(vx::io::VirtualFileSystem& vfs) override {
        if (pak_mount_) {
            if (auto st = vfs.mount("/", pak_mount_, 100); !st) {
                return st;
            }
        }
        if (!opts_.override_dir.empty()) {
            std::error_code ec;
            if (std::filesystem::exists(opts_.override_dir, ec) && !ec) {
                if (auto st = vfs.mount(
                        "/",
                        std::make_shared<vx::io::PhysicalMount>(opts_.override_dir, true),
                        200);
                    !st) {
                    return st;
                }
            }
        }
        return vx::ok();
    }

    vx::Status on_init() override {
        const std::string entry = opts_.scene_override.empty()
                                      ? normalize_vfs_path(manifest_.entry_scene)
                                      : normalize_vfs_path(opts_.scene_override);

        auto scene_text = vfs().read_text(entry);
        if (!scene_text) {
            return vx::err(scene_text.error().code,
                           std::format("读取入口场景失败 '{}': {}", entry, scene_text.error().format()));
        }

        auto json_res = vx::io::parse_json(*scene_text);
        if (!json_res) {
            return vx::err(json_res.error().code,
                           std::format("解析入口场景 JSON 失败 '{}': {}", entry, json_res.error().format()));
        }

        if (auto st = scene().from_json(*json_res, &assets(), &audio(), &vfs()); !st) {
            return vx::err(st.error().code,
                           std::format("加载入口场景实体失败 '{}': {}", entry, st.error().format()));
        }
        loaded_entity_count_ = scene().world().entity_count();

        // 若未包含主相机则自动创建默认相机，避免出现纯黑画面
        bool has_primary_cam = false;
        scene().world().view<vx::engine::CameraComponent>().each(
            [&](const vx::engine::CameraComponent& cam) {
                if (cam.primary) has_primary_cam = true;
            });
        if (!has_primary_cam) {
            auto cam = scene().spawn("DefaultCamera");
            cam.with_position({0.0f, 3.0f, 8.0f})
                .with_rotation(vx::math::Quat::from_euler_xyz({-0.25f, 0.0f, 0.0f}))
                .with_camera({.fov_y_deg = 55.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true});
        }

        // 从归档按需加载环境 HDR（仅 Vulkan 管线生效）
        if (!opts_.force_null && !manifest_.launch.environment_hdr.empty()) {
            const std::string hdr_path = normalize_vfs_path(manifest_.launch.environment_hdr);
            if (vfs().exists(hdr_path)) {
                if (auto st = renderer().load_environment_hdr(device(), vfs(), hdr_path); !st) {
                    vx::log::warn("[Player] 加载 HDR 环境图失败 '{}': {}", hdr_path, st.error().format());
                }
            }
        }

        vx::log::info("[Player] 启动完成: {} v{} | 入口={} | 实体={} | 后端={} | 音频={} | 窗口={}x{} (全屏={})",
                      manifest_.project_name,
                      manifest_.version,
                      entry,
                      loaded_entity_count_,
                      vx::rhi::to_string(device().info().backend),
                      vx::audio::to_string(audio().active_backend()),
                      config().window_width,
                      config().window_height,
                      config().fullscreen);
        return vx::ok();
    }

    void on_update(vx::f64) override {
        auto* win = window();
        if (!win) {
            return;
        }
        const auto& input = win->input();
        if (actions().is_action_pressed(input, "Fullscreen")) {
            win->set_fullscreen(!win->is_fullscreen());
        }
        if (actions().is_action_pressed(input, "Pause")) {
            if (opts_.esc_quit) {
                request_quit();
            } else {
                set_simulation_paused(!is_simulation_paused());
            }
        }
    }

    void on_ui(vx::ui::UiContext& ui_ctx) override {
        if (!window()) return;
        const auto sz = window()->size();
        if (!is_simulation_paused()) {
            auto hero = vx::ecs::Entity::invalid();
            scene().world().view<vx::engine::CombatantComponent>().each(
                [&](vx::ecs::Entity e, const vx::engine::CombatantComponent& cb) {
                    if (!hero.is_valid() && cb.faction == vx::engine::CombatFaction::Player) hero = e;
                });
            if (hero.is_valid()) {
                const auto hud = vx::engine::render_wow_combat_hud(ui_ctx, scene(), hero, combat_state(), {},
                    {static_cast<float>(sz.x), static_cast<float>(sz.y)});
                if (hud.clicked_slot >= 0)
                    (void)vx::engine::try_cast_skill(scene(), hero, static_cast<vx::usize>(hud.clicked_slot),
                                                     &combat_state(), &audio());
            }
            return;
        }
        const vx::f32 w = 260.0f;
        const vx::f32 h = 160.0f;
        const vx::math::Vec2 pos{
            (static_cast<vx::f32>(sz.x) - w) * 0.5f,
            (static_cast<vx::f32>(sz.y) - h) * 0.5f,
        };
        if (ui_ctx.begin_window("已暂停", pos, {w, h})) {
            ui_ctx.label(manifest_.project_name);
            ui_ctx.separator();
            if (ui_ctx.button("继续游戏", {-1.0f, 30.0f})) {
                set_simulation_paused(false);
            }
            const bool is_fs = window()->is_fullscreen();
            if (ui_ctx.button(is_fs ? "切换为窗口模式 (F11)" : "切换为全屏 (F11)", {-1.0f, 30.0f})) {
                window()->set_fullscreen(!is_fs);
            }
            if (ui_ctx.button("退出游戏", {-1.0f, 30.0f})) {
                request_quit();
            }
        }
        ui_ctx.end_window();
    }

private:
    std::shared_ptr<vx::io::PakMount> pak_mount_{};
    vx::engine::GameManifest manifest_{};
    PlayerOptions opts_{};
    std::size_t loaded_entity_count_{0};
};

int run_player_with_pak(const std::filesystem::path& pak_path, const PlayerOptions& opts) {
    auto pak_res = vx::io::PakMount::open_file(pak_path);
    if (!pak_res) {
        vx::log::error("[Player] 打开资源归档失败 '{}': {}", pak_path.string(), pak_res.error().format());
        return 1;
    }
    auto pak_mount = std::shared_ptr<vx::io::PakMount>{std::move(*pak_res)};

    if (!opts.skip_verify) {
        if (auto ver_st = pak_mount->verify_all(); !ver_st) {
            vx::log::error("[Player] 资源归档完整性校验失败 '{}': {}", pak_path.string(), ver_st.error().format());
            return 1;
        }
    }

    vx::io::VirtualFileSystem probe_vfs;
    if (auto st = probe_vfs.mount("/", pak_mount, 100); !st) {
        vx::log::error("[Player] 挂载资源归档失败: {}", st.error().format());
        return 1;
    }
    if (!opts.override_dir.empty()) {
        std::error_code ec;
        if (std::filesystem::exists(opts.override_dir, ec) && !ec) {
            (void)probe_vfs.mount("/", std::make_shared<vx::io::PhysicalMount>(opts.override_dir, true), 200);
        }
    }

    vx::engine::GameManifest manifest{};
    if (probe_vfs.exists("/manifest.json")) {
        auto man_res = vx::engine::load_game_manifest_from_vfs(probe_vfs, "/manifest.json");
        if (!man_res) {
            vx::log::error("[Player] 解析 manifest.json 失败: {}", man_res.error().format());
            return 1;
        }
        manifest = std::move(*man_res);
    }

    vx::engine::EngineConfig cfg{};
    cfg.app_name = manifest.launch.window_title.empty()
                       ? manifest.project_name
                       : manifest.launch.window_title;
    cfg.window_width = manifest.launch.window_width;
    cfg.window_height = manifest.launch.window_height;
    cfg.fullscreen = manifest.launch.fullscreen;
    cfg.vsync = manifest.launch.vsync;
    cfg.resizable = manifest.launch.resizable;
    cfg.enable_physics = manifest.launch.enable_physics;
    cfg.enable_audio = manifest.launch.enable_audio;
    cfg.fixed_time_step = manifest.launch.fixed_time_step;
    cfg.enable_hot_reload = false;
    cfg.overlay.show_perf_hud = false;
    cfg.overlay.show_inspector_hud = false;

    if (opts.force_fullscreen) cfg.fullscreen = true;
    if (opts.force_windowed) cfg.fullscreen = false;
    if (opts.headless) cfg.headless = true;
    if (opts.force_null) {
        cfg.headless = true;
        cfg.backend = vx::engine::RendererBackend::Null;
    } else {
        cfg.backend = vx::engine::RendererBackend::Auto;
    }
    if (opts.max_frames > 0) {
        cfg.max_frames = opts.max_frames;
    }

    // 优先直接从 .vxpak 内 /shaders/ 加载全部 SPIR-V 着色器（彻底脱离开发目录）
    if (cfg.backend != vx::engine::RendererBackend::Null &&
        vx::engine::has_vulkan_backend() &&
        probe_vfs.exists("/shaders/mesh3d.vert.spv")) {
        vx::engine::apply_default_shader_paths(cfg.renderer, "/shaders");
    }

    StandalonePlayerApp app{std::move(pak_mount), std::move(manifest), opts};
    return app.run(cfg);
}

int run_self_test() {
    std::error_code ec;
    const auto temp_dir = std::filesystem::temp_directory_path(ec) / "vx_player_selftest";
    std::filesystem::remove_all(temp_dir, ec);
    vx::ScopeExit cleanup{[&] {
        std::error_code rm_ec;
        std::filesystem::remove_all(temp_dir, rm_ec);
    }};
    std::filesystem::create_directories(temp_dir, ec);

    vx::engine::Scene sample_scene;
    sample_scene.spawn("MainCamera")
        .with_position({0.0f, 2.5f, 6.0f})
        .with_camera({.fov_y_deg = 55.0f, .near_plane = 0.1f, .far_plane = 100.0f, .primary = true});
    sample_scene.spawn("PlayerBox")
        .with_position({0.0f, 0.5f, 0.0f})
        .with<vx::engine::MeshRendererComponent>(vx::engine::MeshRendererComponent{.mesh_asset = "cube"});
    const std::string scene_json = vx::io::dump_json(sample_scene.to_json(), 2);

    vx::io::VirtualFileSystem src_vfs;
    auto mem = std::make_shared<vx::io::MemoryMount>();
    if (!src_vfs.mount("/stage", mem)) {
        vx::log::error("[Player] 自检挂载内存 VFS 失败");
        return 1;
    }
    if (!src_vfs.write_text("/stage/scenes/main.json", scene_json)) {
        vx::log::error("[Player] 自检写入场景失败");
        return 1;
    }

    const auto pak_path = temp_dir / "game.vxpak";
    vx::engine::ProjectPackageConfig pkg_cfg{
        .project_name = "PlayerSelfTest",
        .version = "1.0.0",
        .entry_scene = "scenes/main.json",
        .compress = true,
        .include_manifest = true,
        .launch = {
            .window_title = "Player Self Test",
            .window_width = 640,
            .window_height = 360,
            .fullscreen = false,
            .vsync = true,
            .enable_physics = true,
            .enable_audio = false,
        },
        .file_mappings = {
            {"/stage/scenes/main.json", "scenes/main.json"},
        },
    };
    auto pack_res = vx::engine::package_project_to_file(src_vfs, pak_path, pkg_cfg);
    if (!pack_res) {
        vx::log::error("[Player] 自检打包失败: {}", pack_res.error().format());
        return 1;
    }

    PlayerOptions opts{};
    opts.pak_path = pak_path;
    opts.headless = true;
    opts.force_null = true;
    opts.max_frames = 10;

    const int rc = run_player_with_pak(pak_path, opts);
    if (rc != 0) {
        vx::log::error("[Player] 自检运行失败，退出码={}", rc);
        return rc;
    }
    vx::log::info("[Player] 自检通过: 成功挂载 game.vxpak、解析 manifest.json 并步进 10 帧");
    return 0;
}

void print_usage() {
    vx::log::info("用法:");
    vx::log::info("  vx_player [--pak=<file.vxpak>] [--override-dir=<dir>] [--scene=<vfs_path>]");
    vx::log::info("            [--headless] [--null] [--frames=<N>] [--fullscreen|--windowed]");
    vx::log::info("            [--skip-verify] [--esc-quit] [--self-test]");
}

} // namespace

int main(int argc, char** argv) {
    vx::log::default_logger().set_level(vx::log::Level::Info);

    PlayerOptions opts{};
    if (argc > 0 && argv[0]) {
        opts.exe_path = std::filesystem::path{argv[0]};
    }

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--help" || arg == "-h") {
            print_usage();
            return 0;
        } else if (arg == "--self-test") {
            opts.self_test = true;
        } else if (arg == "--headless") {
            opts.headless = true;
        } else if (arg == "--null") {
            opts.force_null = true;
        } else if (arg == "--fullscreen") {
            opts.force_fullscreen = true;
        } else if (arg == "--windowed") {
            opts.force_windowed = true;
        } else if (arg == "--skip-verify") {
            opts.skip_verify = true;
        } else if (arg == "--esc-quit") {
            opts.esc_quit = true;
        } else if (arg.starts_with("--pak=")) {
            opts.pak_path = std::filesystem::path{arg.substr(6)};
        } else if (arg.starts_with("--override-dir=")) {
            opts.override_dir = std::filesystem::path{arg.substr(15)};
        } else if (arg.starts_with("--scene=")) {
            opts.scene_override = std::string{arg.substr(8)};
        } else if (arg.starts_with("--frames=")) {
            if (auto parsed = vx::text::parse_u64(arg.substr(9)); parsed) {
                opts.max_frames = *parsed;
            }
        } else {
            vx::log::error("[Player] 未知参数: {}", arg);
            print_usage();
            return 1;
        }
    }

    if (opts.self_test) {
        return run_self_test();
    }

    const std::filesystem::path pak_path = discover_pak_path(opts);
    if (pak_path.empty()) {
        vx::log::error("[Player] 未找到 game.vxpak；请将 .vxpak 放在可执行文件同目录或使用 --pak=<路径> 指定");
        return 1;
    }

    return run_player_with_pak(pak_path, opts);
}
