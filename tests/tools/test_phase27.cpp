import std;
import vx.core;
import vx.io;
import vx.math;
import vx.platform;
import vx.script;
import vx.engine;
import vx.test;

namespace {

const vx::test::TestRegistrar t_manifest_roundtrip{"phase27", "game_manifest_and_launch_roundtrip", [] {
    vx::io::VirtualFileSystem src_vfs;
    vx::test::require_true(src_vfs.mount("/proj", std::make_shared<vx::io::MemoryMount>()).has_value());
    vx::test::require_true(src_vfs.write_text("/proj/scenes/entry.json", R"({"version":2,"entities":[]})").has_value());

    vx::engine::ProjectPackageConfig cfg{
        .project_name = "StarDemo",
        .version = "2.1.0",
        .entry_scene = "scenes/entry.json",
        .compress = true,
        .include_manifest = true,
        .launch = {
            .window_title = "Star Demo Title",
            .window_width = 1600,
            .window_height = 900,
            .fullscreen = true,
            .vsync = false,
            .resizable = false,
            .enable_physics = true,
            .enable_audio = false,
            .fixed_time_step = 1.0 / 120.0,
            .environment_hdr = "/assets/sky.hdr",
        },
        .file_mappings = {
            {"/proj/scenes/entry.json", "scenes/entry.json"},
        },
    };

    auto pkg_res = vx::engine::package_project_to_vfs(src_vfs, src_vfs, "/proj/game.vxpak", cfg);
    vx::test::require_true(pkg_res.has_value());

    auto raw_pak = src_vfs.read_bytes("/proj/game.vxpak");
    vx::test::require_true(raw_pak.has_value());
    auto mount_res = vx::io::PakMount::open_bytes(std::move(*raw_pak));
    vx::test::require_true(mount_res.has_value());

    vx::io::VirtualFileSystem dst_vfs;
    vx::test::require_true(dst_vfs.mount("/", std::shared_ptr<vx::io::PakMount>{std::move(*mount_res)}).has_value());

    auto manifest_res = vx::engine::load_game_manifest_from_vfs(dst_vfs, "/manifest.json");
    vx::test::require_true(manifest_res.has_value());
    vx::test::expect_eq(manifest_res->project_name, std::string{"StarDemo"});
    vx::test::expect_eq(manifest_res->version, std::string{"2.1.0"});
    vx::test::expect_eq(manifest_res->entry_scene, std::string{"scenes/entry.json"});
    vx::test::expect_eq(manifest_res->launch.window_title, std::string{"Star Demo Title"});
    vx::test::expect_eq(manifest_res->launch.window_width, vx::u32{1600});
    vx::test::expect_eq(manifest_res->launch.window_height, vx::u32{900});
    vx::test::expect_true(manifest_res->launch.fullscreen);
    vx::test::expect_false(manifest_res->launch.vsync);
    vx::test::expect_false(manifest_res->launch.resizable);
    vx::test::expect_false(manifest_res->launch.enable_audio);
    vx::test::expect_near(manifest_res->launch.fixed_time_step, 1.0 / 120.0, 1e-6);
    vx::test::expect_eq(manifest_res->launch.environment_hdr, std::string{"/assets/sky.hdr"});
}};

const vx::test::TestRegistrar t_path_rewrite{"phase27", "rewrite_scene_asset_paths_preserves_fragments", [] {
    const std::string raw = R"({
        "version": 2,
        "entities": [
            {
                "name": "Hero",
                "mesh_renderer": {
                    "mesh_asset": "/workspace/examples/editor/assets/hero.glb#sub=0",
                    "albedo_asset": "/workspace/examples/editor/assets/hero.glb#img=2"
                },
                "script": {
                    "script_path": "/workspace/examples/editor/demo_pulse.lua"
                }
            },
            {
                "name": "Floor",
                "mesh_renderer": {
                    "mesh_asset": "cube"
                }
            }
        ]
    })";
    auto json_res = vx::io::parse_json(raw);
    vx::test::require_true(json_res.has_value());

    const std::array<vx::engine::PathRewriteRule, 2> rules = {{
        {"/workspace/examples/editor/assets/", "/assets/"},
        {"/workspace/examples/editor/", "/scripts/"},
    }};
    const vx::usize rewritten = vx::engine::rewrite_scene_asset_paths(*json_res, rules);
    vx::test::expect_eq(rewritten, vx::usize{3});

    const auto* ents = json_res->find("entities");
    vx::test::require_true(ents != nullptr && ents->is_array());
    const auto* arr = ents->as_array();
    vx::test::require_true(arr != nullptr && arr->size() == 2);

    const auto* hero_mr = (*arr)[0].find("mesh_renderer");
    vx::test::require_true(hero_mr != nullptr);
    vx::test::expect_eq(std::string{*hero_mr->find("mesh_asset")->as_string()},
                        std::string{"/assets/hero.glb#sub=0"});
    vx::test::expect_eq(std::string{*hero_mr->find("albedo_asset")->as_string()},
                        std::string{"/assets/hero.glb#img=2"});
    vx::test::expect_eq(std::string{*(*arr)[0].find("script")->find("script_path")->as_string()},
                        std::string{"/scripts/demo_pulse.lua"});
    vx::test::expect_eq(std::string{*(*arr)[1].find("mesh_renderer")->find("mesh_asset")->as_string()},
                        std::string{"cube"});
}};

const vx::test::TestRegistrar t_export_release{"phase27", "export_standalone_release_and_scene_load", [] {
    std::error_code ec;
    const auto temp_root = std::filesystem::temp_directory_path(ec) / "vx_phase27_release_test";
    std::filesystem::remove_all(temp_root, ec);
    vx::ScopeExit cleanup{[&] {
        std::error_code rm_ec;
        std::filesystem::remove_all(temp_root, rm_ec);
    }};
    std::filesystem::create_directories(temp_root, ec);

    // 创建一个模拟的播放器可执行文件
    const auto stub_player = temp_root / "stub_player.bin";
    {
        std::ofstream ofs(stub_player, std::ios::binary | std::ios::trunc);
        ofs << "VX_PLAYER_DUMMY_BINARY";
    }

    vx::engine::Scene src_scene;
    src_scene.spawn("Camera")
        .with_position({0.0f, 2.0f, 6.0f})
        .with_camera({.fov_y_deg = 55.0f, .near_plane = 0.1f, .far_plane = 100.0f, .primary = true});
    src_scene.spawn("Hero")
        .with_position({1.0f, 0.5f, 0.0f})
        .with<vx::engine::MeshRendererComponent>(vx::engine::MeshRendererComponent{.mesh_asset = "cube"});

    vx::io::VirtualFileSystem src_vfs;
    vx::test::require_true(src_vfs.mount("/stage", std::make_shared<vx::io::MemoryMount>()).has_value());
    vx::test::require_true(src_vfs.write_text("/stage/scenes/main.json", vx::io::dump_json(src_scene.to_json(), 2)).has_value());

    const auto dist_dir = temp_root / "dist";
    auto rel_res = vx::engine::export_standalone_release(src_vfs, {
        .output_dir = dist_dir,
        .executable_name = "MyRelease",
        .pak_filename = "game.vxpak",
        .player_executable = stub_player,
        .package = {
            .project_name = "MyRelease",
            .version = "0.2.0",
            .entry_scene = "scenes/main.json",
            .compress = true,
            .include_manifest = true,
            .launch = {.window_width = 1024, .window_height = 576},
            .file_mappings = {{"/stage/scenes/main.json", "scenes/main.json"}},
        },
        .verify_after_pack = true,
    });
    vx::test::require_true(rel_res.has_value());
    vx::test::expect_true(std::filesystem::exists(rel_res->executable_path));
    vx::test::expect_true(std::filesystem::exists(rel_res->pak_path));

    // 从导出的 game.vxpak 挂载并还原场景
    auto pak_mount_res = vx::io::PakMount::open_file(rel_res->pak_path);
    vx::test::require_true(pak_mount_res.has_value());
    vx::io::VirtualFileSystem run_vfs;
    vx::test::require_true(run_vfs.mount("/", std::shared_ptr<vx::io::PakMount>{std::move(*pak_mount_res)}).has_value());
    auto loaded_scene_text = run_vfs.read_text("/scenes/main.json");
    vx::test::require_true(loaded_scene_text.has_value());
    auto parsed = vx::io::parse_json(*loaded_scene_text);
    vx::test::require_true(parsed.has_value());
    vx::engine::Scene restored;
    vx::test::require_true(restored.from_json(*parsed).has_value());
    vx::test::expect_eq(restored.world().entity_count(), vx::usize{2});
}};

const vx::test::TestRegistrar t_script_action_api{"phase27", "script_action_api_and_luals_docs", [] {
    auto win = vx::platform::create_headless_window({.width = 640, .height = 360});
    vx::platform::InputActionMap actions;
    actions.register_default_bindings();

    vx::script::ScriptEngine scripts;
    vx::test::require_true(scripts.initialize().has_value());
    vx::test::require_true(vx::engine::bind_engine_script_api(scripts, {
        .window = win.get(),
        .actions = &actions,
    }).has_value());

    win->input().begin_frame();
    win->input().on_key(vx::platform::KeyCode::Space, true);
    win->input().on_key(vx::platform::KeyCode::D, true);

    vx::test::require_true(scripts.execute(R"(
        g_jump_pressed = vx_is_action_pressed("Jump")
        g_jump_down = vx_is_action_down("Jump")
        g_move_x = vx_get_axis("MoveX")
    )").has_value());

    auto jp = scripts.get_global_bool("g_jump_pressed");
    auto jd = scripts.get_global_bool("g_jump_down");
    auto mx = scripts.get_global_number("g_move_x");
    vx::test::require_true(jp.has_value());
    vx::test::require_true(jd.has_value());
    vx::test::require_true(mx.has_value());
    vx::test::expect_true(*jp);
    vx::test::expect_true(*jd);
    vx::test::expect_near(*mx, 1.0, 1e-5);

    const std::string meta = vx::engine::generate_luals_definitions(scripts);
    vx::test::expect_true(meta.find("function vx_is_action_down(") != std::string::npos);
    vx::test::expect_true(meta.find("function vx_is_action_pressed(") != std::string::npos);
    vx::test::expect_true(meta.find("function vx_get_axis(") != std::string::npos);
}};

} // namespace
