import std;
import vx.core;
import vx.io;
import vx.test;

namespace {

using namespace vx;
using namespace vx::io;

std::vector<byte> make_bytes_from_string(std::string_view sv) {
    const auto* p = reinterpret_cast<const byte*>(sv.data());
    return std::vector<byte>(p, p + sv.size());
}

const test::TestRegistrar kLz77RoundTripAndErrors{"io", "lz77_roundtrip_and_corruption", [] {
    // 1. 空数据
    const std::vector<byte> empty_in;
    auto empty_comp = compress_lz77(empty_in);
    test::expect_true(empty_comp.empty());
    auto empty_dec = decompress_lz77(empty_comp, 0);
    test::expect_ok(empty_dec);
    test::expect_true(empty_dec->empty());

    // 2. 单字节
    const std::vector<byte> one_in{byte{0x5A}};
    auto one_comp = compress_lz77(one_in);
    auto one_dec = decompress_lz77(one_comp, 1);
    test::expect_ok(one_dec);
    test::expect_eq(one_dec->size(), usize{1});
    test::expect_eq(static_cast<u8>((*one_dec)[0]), static_cast<u8>(0x5A));

    // 3. 高重复 JSON 文本应显著压缩
    std::string repeated;
    for (int i = 0; i < 64; ++i) {
        repeated += R"({"name":"Beacon","pos":[1.0,2.0,3.0],"enabled":true})";
    }
    const auto json_in = make_bytes_from_string(repeated);
    auto json_comp = compress_lz77(json_in);
    test::expect_true(json_comp.size() < json_in.size() / 2u);
    auto json_dec = decompress_lz77(json_comp, json_in.size());
    test::expect_ok(json_dec);
    test::expect_true(*json_dec == json_in);

    // 4. 伪随机不可压缩数据回环正确
    std::vector<byte> rnd_in(512);
    u32 seed = 0x12345678u;
    for (auto& b : rnd_in) {
        seed = seed * 1664525u + 1013904223u;
        b = static_cast<byte>((seed >> 24u) & 0xFFu);
    }
    auto rnd_comp = compress_lz77(rnd_in);
    auto rnd_dec = decompress_lz77(rnd_comp, rnd_in.size());
    test::expect_ok(rnd_dec);
    test::expect_true(*rnd_dec == rnd_in);

    // 5. 截断数据报错
    const std::span<const byte> truncated{json_comp.data(), json_comp.size() / 2u};
    auto bad_trunc = decompress_lz77(truncated, json_in.size());
    test::expect_true(!bad_trunc.has_value());

    // 6. 非法回溯偏移（offset=0）报错
    const std::array<byte, 3> bad_offset{byte{0x01}, byte{0x00}, byte{0x00}};
    auto bad_res = decompress_lz77(bad_offset, 10);
    test::expect_true(!bad_res.has_value());
}};

const test::TestRegistrar kPakBuilderAndMount{"io", "pak_builder_mount_verify_and_overlay", [] {
    PakBuilder builder;

    std::string big_text;
    for (int i = 0; i < 40; ++i) {
        big_text += "VitaminX .vxpak archive compression check!\n";
    }
    test::expect_ok(builder.add_text("docs/readme.txt", big_text, true));
    test::expect_ok(builder.add_text("scripts/main.lua", "return 42", true));

    // 不可压缩小随机数据应自动回退 None
    std::vector<byte> noise(128);
    u32 seed = 0x9E3779B9u;
    for (auto& b : noise) {
        seed ^= seed << 13u;
        seed ^= seed >> 17u;
        seed ^= seed << 5u;
        b = static_cast<byte>(seed & 0xFFu);
    }
    test::expect_ok(builder.add_file("data/noise.bin", noise, true));

    // 禁止路径穿越
    test::expect_true(!builder.add_text("../escape.txt", "nope").has_value());

    PakStats build_stats{};
    auto pak_bytes = builder.build_bytes(&build_stats);
    test::expect_ok(pak_bytes);
    test::expect_eq(build_stats.entry_count, usize{3});
    test::expect_true(build_stats.compressed_entry_count >= 1u);
    test::expect_true(build_stats.total_compressed_bytes < build_stats.total_uncompressed_bytes);

    // 内存挂载与 VFS 访问
    auto mount_res = PakMount::open_bytes(*pak_bytes);
    test::expect_ok(mount_res);
    auto mount = *mount_res;
    test::expect_ok(mount->verify_all());

    VirtualFileSystem vfs;
    test::expect_ok(vfs.mount("/game", mount, 0));

    test::expect_true(vfs.exists("/game"));
    test::expect_true(vfs.stat("/game/docs").is_directory);
    test::expect_true(!vfs.stat("/game/docs/readme.txt").is_directory);
    test::expect_eq(vfs.stat("/game/docs/readme.txt").size, big_text.size());

    auto root_list = vfs.list_dir("/game");
    test::expect_ok(root_list);
    test::expect_eq(root_list->size(), usize{3}); // data, docs, scripts

    auto readme = vfs.read_text("/game/docs/readme.txt");
    test::expect_ok(readme);
    test::expect_eq(*readme, big_text);

    auto noise_back = vfs.read_bytes("/game/data/noise.bin");
    test::expect_ok(noise_back);
    test::expect_true(*noise_back == noise);

    // 验证不可压缩条目回退了 None
    bool found_noise_none = false;
    for (const auto& e : mount->entries()) {
        if (e.path == "data/noise.bin" && e.compression == PakCompression::None) {
            found_noise_none = true;
        }
    }
    test::expect_true(found_noise_none);

    // 只读拒绝写入/删除
    test::expect_true(!mount->write_bytes("docs/readme.txt", noise).has_value());
    test::expect_true(!mount->remove("docs/readme.txt").has_value());

    // 优先级热修覆盖：高优先级 MemoryMount 覆盖底层 PakMount
    auto patch_mem = std::make_shared<MemoryMount>();
    test::expect_ok(vfs.mount("/game", patch_mem, 10));
    test::expect_ok(vfs.write_text("/game/scripts/main.lua", "return 99"));
    auto patched = vfs.read_text("/game/scripts/main.lua");
    test::expect_ok(patched);
    test::expect_eq(*patched, std::string{"return 99"});

    // 篡改数据区单字节必须触发 FNV-1a 校验失败
    std::vector<byte> tampered = *pak_bytes;
    tampered[kPakHeaderSize + 4u] = static_cast<byte>(static_cast<u8>(tampered[kPakHeaderSize + 4u]) ^ 0xFFu);
    auto bad_mount = PakMount::open_bytes(std::move(tampered));
    test::expect_ok(bad_mount);
    test::expect_true(!(*bad_mount)->verify_all().has_value());

    // 磁盘往返测试
    std::error_code ec;
    const auto tmp_pak = std::filesystem::temp_directory_path(ec) / "vx_io_test_pak.vxpak";
    std::filesystem::remove(tmp_pak, ec);
    ScopeExit cleanup{[&] {
        std::error_code rm_ec;
        std::filesystem::remove(tmp_pak, rm_ec);
    }};
    auto disk_stats = builder.write_to_file(tmp_pak);
    test::expect_ok(disk_stats);
    auto file_mount = PakMount::open_file(tmp_pak);
    test::expect_ok(file_mount);
    test::expect_ok((*file_mount)->verify_all());
    auto disk_bytes = (*file_mount)->read_bytes("data/noise.bin");
    test::expect_ok(disk_bytes);
    test::expect_true(*disk_bytes == noise);
}};

} // namespace
