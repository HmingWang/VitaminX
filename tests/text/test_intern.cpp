import std;
import vx.core;
import vx.text;
import vx.test;

namespace {

const vx::test::TestRegistrar t_intern{"intern", "dedup_hash_and_multithread", [] {
    vx::text::StringInterner pool;

    vx::test::expect_false(pool.intern("").is_valid());
    vx::test::expect_eq(pool.resolve(vx::text::StringId::invalid()), std::string_view{""});

    const auto id1 = pool.intern("textures/albedo.png");
    const auto id2 = pool.intern("textures/albedo.png");
    const auto id3 = pool.intern("meshes/hero.glb");

    vx::test::expect_true(id1.is_valid());
    vx::test::expect_eq(id1, id2);
    vx::test::expect_ne(id1, id3);
    vx::test::expect_eq(pool.count(), vx::usize{2});
    vx::test::expect_eq(pool.resolve(id1), std::string_view{"textures/albedo.png"});
    vx::test::expect_eq(*pool.find("meshes/hero.glb"), id3);
    vx::test::expect_false(pool.find("missing").has_value());

    std::unordered_map<vx::text::StringId, int> table;
    table.emplace(id1, 1);
    table.emplace(id3, 2);
    vx::test::expect_eq(table.at(id2), 1);

    // 多线程并发驻留压力测试
    std::vector<std::jthread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&pool] {
            for (int i = 0; i < 100; ++i) {
                const auto s = std::format("sym_{}", i % 20);
                const auto id = pool.intern(s);
                vx::test::expect_true(id.is_valid());
                vx::test::expect_eq(pool.resolve(id), std::string_view{s});
            }
        });
    }
    threads.clear();
    vx::test::expect_eq(pool.count(), vx::usize{22});
}};

} // namespace
