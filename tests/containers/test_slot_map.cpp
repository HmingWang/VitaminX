import std;
import vx.core;
import vx.containers;
import vx.test;

namespace {

struct ActorTag {};

const vx::test::TestRegistrar t_basic{"slot_map", "handles_generation_and_iteration", [] {
    vx::SlotMap<std::string, ActorTag> map;
    vx::test::expect_true(map.empty());

    const auto h1 = map.emplace("alice");
    const auto h2 = map.insert(std::string{"bob"});
    const auto h3 = map.emplace("charlie");

    vx::test::expect_eq(map.size(), vx::usize{3});
    vx::test::expect_true(map.contains(h1));
    vx::test::expect_eq(*map.get(h2), std::string{"bob"});

    // 删除 h1，校验旧句柄失效且槽位复用时会递增代际号
    vx::test::expect_true(map.erase(h1));
    vx::test::expect_false(map.contains(h1));
    vx::test::expect_true(map.get(h1) == nullptr);
    vx::test::expect_false(map.erase(h1));

    const auto h4 = map.emplace("dave");
    vx::test::expect_eq(h4.index(), h1.index());
    vx::test::expect_ne(h4.generation(), h1.generation());
    vx::test::expect_false(map.contains(h1));
    vx::test::expect_true(map.contains(h4));
    vx::test::expect_eq(*map.get(h4), std::string{"dave"});
    vx::test::expect_eq(*map.get(h3), std::string{"charlie"});

    vx::usize visited = 0;
    map.for_each([&](vx::Handle<ActorTag> h, std::string& name) {
        vx::test::expect_true(map.contains(h));
        vx::test::expect_false(name.empty());
        ++visited;
    });
    vx::test::expect_eq(visited, vx::usize{3});

    map.clear();
    vx::test::expect_true(map.empty());
    vx::test::expect_false(map.contains(h2));
    vx::test::expect_false(map.contains(h4));
}};

} // namespace
