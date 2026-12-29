import std;
import vx.core;
import vx.math;
import vx.io;
import vx.audio;
import vx.script;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

const test::TestRegistrar kPhase25EndToEndPak{"tools", "phase25_package_mount_and_runtime_load", [] {
    // 1. 构建源 VFS，放入场景 JSON v2、Lua 脚本、WAV 音频与 PNG 纹理
    io::VirtualFileSystem src_vfs;
    auto src_mem = std::make_shared<io::MemoryMount>();
    test::expect_ok(src_vfs.mount("/proj", src_mem));

    Scene src_scene;
    const auto hero = src_scene.spawn("PackedHero").with_position({2.0f, 3.0f, -1.0f}).entity();
    src_scene.world().emplace<PointLightComponent>(hero, PointLightComponent{
        .color = {1.0f, 0.8f, 0.5f, 1.0f},
        .intensity = 6.5f,
        .range = 12.0f,
        .enabled = true,
    });
    const std::string scene_text = io::dump_json(src_scene.to_json(), 2);
    test::expect_ok(src_vfs.write_text("/proj/scenes/main.json", scene_text));
    test::expect_ok(src_vfs.write_text("/proj/scripts/game.lua", "function greet(x) return x * 3 end"));

    const auto chime = audio::make_sine_wave(523.25f, 0.05f, 22050, 0.5f);
    auto wav_bytes = audio::encode_wav(chime);
    test::expect_ok(wav_bytes);
    test::expect_ok(src_vfs.write_bytes("/proj/assets/chime.wav", *wav_bytes));

    const auto checker = make_checkerboard_image(16, 16, 4, math::Color::white(), math::Color::black());
    auto png_bytes = encode_png(checker);
    test::expect_ok(png_bytes);
    test::expect_ok(src_vfs.write_bytes("/proj/assets/checker.png", *png_bytes));

    // 应被扩展名白名单忽略的临时文件
    test::expect_ok(src_vfs.write_text("/proj/assets/ignore_me.tmp", "junk"));

    // 2. 打包为单一 .vxpak 写入 dst_vfs
    io::VirtualFileSystem dst_vfs;
    auto dst_mem = std::make_shared<io::MemoryMount>();
    test::expect_ok(dst_vfs.mount("/dist", dst_mem));

    ProjectPackageConfig cfg{
        .project_name = "Phase25Demo",
        .version = "2.5.0",
        .entry_scene = "scenes/main.json",
        .compress = true,
        .include_manifest = true,
        .directory_mappings = {{"/proj", ""}},
        .allowed_extensions = {".json", ".lua", ".wav", ".png"},
    };
    auto report = package_project_to_vfs(src_vfs, dst_vfs, "/dist/game.vxpak", cfg);
    test::expect_ok(report);
    // 4 个有效资产 + 1 个 manifest.json = 5
    test::expect_eq(report->file_count, usize{5});
    test::expect_true(report->warnings.empty());

    // 3. 在全新 runtime VFS 中挂载该 .vxpak 并校验全部引擎子系统加载
    auto pak_bytes = dst_vfs.read_bytes("/dist/game.vxpak");
    test::expect_ok(pak_bytes);
    auto pak_mount_res = io::PakMount::open_bytes(std::move(*pak_bytes));
    test::expect_ok(pak_mount_res);
    test::expect_ok((*pak_mount_res)->verify_all());

    io::VirtualFileSystem runtime_vfs;
    test::expect_ok(runtime_vfs.mount("/game", *pak_mount_res));
    test::expect_true(!runtime_vfs.exists("/game/assets/ignore_me.tmp"));

    // 验证 manifest.json
    auto manifest_text = runtime_vfs.read_text("/game/manifest.json");
    test::expect_ok(manifest_text);
    auto manifest_doc = io::parse_json(*manifest_text);
    test::expect_ok(manifest_doc);
    test::expect_eq(*manifest_doc->find("project_name")->as_string(), std::string_view{"Phase25Demo"});
    test::expect_eq(*manifest_doc->find("entry_scene")->as_string(), std::string_view{"scenes/main.json"});

    // 从 .vxpak 加载场景 JSON v2
    auto rt_scene_text = runtime_vfs.read_text("/game/scenes/main.json");
    test::expect_ok(rt_scene_text);
    auto rt_scene_doc = io::parse_json(*rt_scene_text);
    test::expect_ok(rt_scene_doc);
    Scene rt_scene;
    test::expect_ok(rt_scene.from_json(*rt_scene_doc));
    const auto loaded_hero = rt_scene.find_by_name("PackedHero");
    test::expect_true(loaded_hero.is_valid());
    const auto* pl = rt_scene.world().try_get<PointLightComponent>(loaded_hero);
    test::expect_true(pl != nullptr);
    test::expect_near(pl->intensity, 6.5f, 1e-3f);

    // 从 .vxpak 加载 Lua 脚本并执行
    script::ScriptEngine vm;
    test::expect_ok(vm.initialize());
    test::expect_ok(vm.load_vfs_script(runtime_vfs, "/game/scripts/game.lua"));
    const std::array<script::ScriptValue, 1> args{script::ScriptValue{7.0}};
    auto r = vm.call_global("greet", args);
    test::expect_ok(r);
    test::expect_near(std::get<f64>(*r), 21.0, 1e-6);

    // 从 .vxpak 加载 WAV 音频
    audio::AudioEngine aud;
    test::expect_ok(aud.initialize({.backend = audio::AudioBackend::Null}));
    auto clip = aud.load_wav(runtime_vfs, "/game/assets/chime.wav");
    test::expect_ok(clip);
    test::expect_true(clip->is_valid());
    aud.shutdown();

    // 从 .vxpak 加载并解码 PNG 纹理
    auto rt_png = runtime_vfs.read_bytes("/game/assets/checker.png");
    test::expect_ok(rt_png);
    auto img = decode_png(*rt_png);
    test::expect_ok(img);
    test::expect_eq(img->width, u32{16});
    test::expect_eq(img->height, u32{16});

    // 4. 磁盘打包 -> 校验 -> 解包闭环测试
    std::error_code ec;
    const auto tmp_dir = std::filesystem::temp_directory_path(ec) / "vx_phase25_pack_test";
    std::filesystem::remove_all(tmp_dir, ec);
    ScopeExit cleanup{[&] {
        std::error_code rm_ec;
        std::filesystem::remove_all(tmp_dir, rm_ec);
    }};
    const auto pak_file = tmp_dir / "release.vxpak";
    const auto unpack_dir = tmp_dir / "unpacked";

    auto file_rep = package_project_to_file(src_vfs, pak_file, cfg);
    test::expect_ok(file_rep);
    auto ver_stats = verify_pak_file(pak_file);
    test::expect_ok(ver_stats);
    test::expect_eq(ver_stats->entry_count, usize{5});

    auto unpacked = unpack_pak_file(pak_file, unpack_dir);
    test::expect_ok(unpacked);
    test::expect_eq(*unpacked, usize{5});

    io::VirtualFileSystem disk_vfs;
    test::expect_ok(disk_vfs.mount("/unpacked", std::make_shared<io::PhysicalMount>(unpack_dir, true)));
    auto lua_back = disk_vfs.read_text("/unpacked/scripts/game.lua");
    test::expect_ok(lua_back);
    test::expect_eq(*lua_back, std::string{"function greet(x) return x * 3 end"});
}};

} // namespace
