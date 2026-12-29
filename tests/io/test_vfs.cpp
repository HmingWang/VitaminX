import std;
import vx.core;
import vx.io;
import vx.test;

namespace {

const vx::test::TestRegistrar t_vfs{"vfs", "normalize_memory_physical_and_priority", [] {
    const auto norm = vx::io::normalize_virtual_path("\\assets\\shaders\\..\\textures\\./a.png");
    vx::test::expect_ok(norm);
    vx::test::expect_eq(*norm, std::string{"/assets/textures/a.png"});
    vx::test::expect_err(vx::io::normalize_virtual_path("/a/../../b"), vx::ErrorCode::InvalidArgument);

    vx::io::VirtualFileSystem vfs;

    // 低优先级基础内存挂载点与高优先级覆盖层挂载点
    auto base = std::make_shared<vx::io::MemoryMount>();
    auto overlay = std::make_shared<vx::io::MemoryMount>();
    vx::test::expect_ok(vfs.mount("/assets", base, 0));
    vx::test::expect_ok(vfs.mount("/assets", overlay, 10));

    vx::test::expect_ok(base->write_bytes("/config.json",
        std::as_bytes(std::span<const char>{"base", 4})));
    vx::test::expect_ok(base->write_bytes("/sub/only_base.txt",
        std::as_bytes(std::span<const char>{"hello", 5})));
    vx::test::expect_ok(overlay->write_bytes("/config.json",
        std::as_bytes(std::span<const char>{"mod", 3})));

    vx::test::expect_eq(*vfs.read_text("/assets/config.json"), std::string{"mod"});
    vx::test::expect_eq(*vfs.read_text("/assets/sub/only_base.txt"), std::string{"hello"});
    vx::test::expect_false(vfs.exists("/assets2/config.json"));

    const auto listing = vfs.list_dir("/assets");
    vx::test::expect_ok(listing);
    vx::test::expect_eq(listing->size(), vx::usize{2});

    // 写入操作应落到优先级最高的挂载点
    vx::test::expect_ok(vfs.write_text("/assets/new.txt", "created"));
    vx::test::expect_true(overlay->exists("/new.txt"));
    vx::test::expect_false(base->exists("/new.txt"));

    // 临时目录中的物理文件系统挂载点测试
    const auto temp_root = std::filesystem::temp_directory_path() / "vitaminx_vfs_test";
    std::error_code ec;
    std::filesystem::remove_all(temp_root, ec);
    std::filesystem::create_directories(temp_root, ec);
    const auto cleanup = vx::make_scope_exit([&] {
        std::error_code rm_ec;
        std::filesystem::remove_all(temp_root, rm_ec);
    });

    auto phys = std::make_shared<vx::io::PhysicalMount>(temp_root);
    vx::test::expect_ok(vfs.mount("/user", phys, 0));
    vx::test::expect_ok(vfs.write_text("/user/saves/slot1.dat", "save-data"));
    vx::test::expect_eq(*vfs.read_text("/user/saves/slot1.dat"), std::string{"save-data"});
    vx::test::expect_true(vfs.stat("/user/saves").is_directory);
    vx::test::expect_eq(vfs.stat("/user/saves/slot1.dat").size, vx::usize{9});
    vx::test::expect_ok(vfs.remove("/user/saves/slot1.dat"));
    vx::test::expect_false(vfs.exists("/user/saves/slot1.dat"));

    vx::test::expect_ok(vfs.unmount("/user"));
    vx::test::expect_err(vfs.read_text("/user/anything"), vx::ErrorCode::NotFound);
}};

} // namespace
