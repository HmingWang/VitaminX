// ============================================================================
// 程序入口：vx_editor（VitaminX 可视化引擎编辑器工作台）
// 功能：解析命令行参数、配置默认 SPIR-V 着色器路径并启动 VitaminXEditorApp 主循环。
// ============================================================================
import std;
import vx.core;
import vx.text;
import vx.engine;
import vx.editor.app;

int main(int argc, char** argv) {
    vx::engine::EngineConfig cfg{};
    cfg.app_name = "VitaminX - Visual Editor";
    cfg.window_width = 1280;
    cfg.window_height = 720;
    cfg.ui_font_size = 11.0f;
    cfg.dark_title_bar = true;
    cfg.backend = vx::engine::RendererBackend::Auto;
    cfg.overlay.show_perf_hud = false;
    cfg.overlay.show_inspector_hud = false;

    vx::editor_app::EditorOptions opts{};
    bool verify_jump = false;
    std::filesystem::path jump_output;
#if defined(VX_BLENDER_PATH)
    opts.blender = VX_BLENDER_PATH;
#endif
    if (argc > 0 && argv[0]) {
        std::error_code ec;
        const auto abs_exe = std::filesystem::weakly_canonical(std::filesystem::path{argv[0]}, ec);
        opts.exe_dir = (!ec && abs_exe.has_parent_path())
                           ? abs_exe.parent_path()
                           : std::filesystem::path{argv[0]}.parent_path();
    }
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg.starts_with("--blender=")) {
            opts.blender = arg.substr(10);
        } else if (arg.starts_with("--project=")) {
            opts.project = arg.substr(10);
        } else if (arg.starts_with("--import-fbx=")) {
            opts.source = arg.substr(13);
        } else if (arg.starts_with("--character=")) {
            opts.character = arg.substr(12);
            opts.battle_workspace = true;
        } else if (arg == "--verify-jump") {
            verify_jump = true;
        } else if (arg.starts_with("--capture-jump=")) {
            verify_jump = true;
            jump_output = arg.substr(15);
            if (jump_output.empty()) return 2;
        } else if (arg == "--verify-character") {
            opts.verify_character = opts.headless = cfg.headless = opts.start_playing = true;
            if (!cfg.max_frames) cfg.max_frames = 30;
        } else if (arg == "--pack-project") {
            opts.package_scene = true;
        } else if (arg == "--save-project-scene") {
            opts.save_project_scene = true;
        } else if (arg == "--play") {
            opts.start_playing = true;
        } else if (arg == "--battle") {
            opts.battle_workspace = true;
        } else if (arg == "--anim") {
            opts.anim_workspace = true;
        } else if (arg == "--no-hdr") {
            opts.disable_hdr = true;
        } else if (arg.starts_with("--capture-ui=")) {
            opts.capture_ui = arg.substr(13);
            cfg.headless = opts.headless = true;
            if (!cfg.max_frames) cfg.max_frames = 5;
        } else if (arg == "--headless") {
            cfg.headless = true;
            opts.headless = true;
        } else if (arg == "--null") {
            cfg.headless = true;
            opts.headless = true;
            cfg.backend = vx::engine::RendererBackend::Null;
        } else if (arg.starts_with("--frames=")) {
            if (auto parsed = vx::text::parse_u64(arg.substr(9)); parsed) {
                cfg.max_frames = *parsed;
            }
        }
    }

    if (verify_jump) {
        if (!opts.project.empty() || !opts.source.empty() || !opts.character.empty() ||
            opts.battle_workspace || opts.anim_workspace || opts.start_playing || opts.package_scene || !opts.capture_ui.empty() ||
            (!jump_output.empty() && cfg.backend == vx::engine::RendererBackend::Null)) {
            std::println(std::cerr, "跳跃验证使用独立场景，连续截图需要 Vulkan 后端");
            return 2;
        }
        opts.headless = cfg.headless = true;
        if (cfg.backend == vx::engine::RendererBackend::Auto) cfg.backend = vx::engine::RendererBackend::Vulkan;
    }

#if defined(VX_ENGINE_SHADER_DIR)
    if ((verify_jump || cfg.backend != vx::engine::RendererBackend::Null) && vx::engine::has_vulkan_backend()) {
        vx::engine::apply_default_shader_paths(cfg.renderer, "/shaders");
    }
#endif

    vx::log::default_logger().set_level(vx::log::Level::Info);
    if ((!opts.source.empty() || !opts.character.empty()) && opts.project.empty()) opts.project = "projects/Local";
    vx::editor_app::VitaminXEditorApp app{std::move(opts)};
    if (verify_jump) {
        if (auto status = app.initialize(cfg); !status) {
            std::println(std::cerr, "跳跃验证初始化失败，{}", status.error().format());
            return 1;
        }
        const bool passed = app.verify_world_jump(jump_output);
        app.shutdown();
        return passed ? 0 : 2;
    }
    const int code = app.run(cfg);
    return code == 0 && !app.capture_ok() ? 2 : code;
}
