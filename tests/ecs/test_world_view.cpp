import std;
import vx.core;
import vx.async;
import vx.ecs;
import vx.test;

namespace {

// 测试用组件：位置、速度与标签
struct Position {
    vx::f32 x{0.0f};
    vx::f32 y{0.0f};
};

struct Velocity {
    vx::f32 vx{0.0f};
    vx::f32 vy{0.0f};
};

struct TagEnemy {};

// 测试用全局资源
struct GravityConfig {
    vx::f32 g{-9.8f};
};

const vx::test::TestRegistrar t_entity_component{"ecs", "entity_lifecycle_components_and_resources", [] {
    vx::ecs::World world;
    vx::usize created_count = 0;
    vx::usize destroyed_count = 0;

    auto sub_c = world.events().subscribe_scoped<vx::ecs::EntityCreatedEvent>(
        [&](const vx::ecs::EntityCreatedEvent&) { ++created_count; });
    auto sub_d = world.events().subscribe_scoped<vx::ecs::EntityDestroyedEvent>(
        [&](const vx::ecs::EntityDestroyedEvent&) { ++destroyed_count; });

    const auto e1 = world.create();
    const auto e2 = world.create();
    vx::test::expect_true(world.alive(e1));
    vx::test::expect_true(world.alive(e2));
    vx::test::expect_eq(world.entity_count(), vx::usize{2});
    vx::test::expect_eq(created_count, vx::usize{2});

    world.emplace<Position>(e1, 1.0f, 2.0f);
    world.emplace<Velocity>(e1, 3.0f, 4.0f);
    vx::test::expect_true(world.has<Position>(e1));
    vx::test::expect_near(world.get<Position>(e1).x, 1.0);

    // 销毁 e1 后校验组件已清理、旧句柄失效且槽位复用时递增代际
    vx::test::expect_true(world.destroy(e1));
    vx::test::expect_false(world.alive(e1));
    vx::test::expect_false(world.destroy(e1));
    vx::test::expect_true(world.try_get<Position>(e1) == nullptr);
    vx::test::expect_eq(destroyed_count, vx::usize{1});
    vx::test::expect_eq(world.entity_count(), vx::usize{1});

    const auto e3 = world.create();
    vx::test::expect_eq(e3.index(), e1.index());
    vx::test::expect_ne(e3.generation(), e1.generation());
    vx::test::expect_false(world.alive(e1));
    vx::test::expect_false(world.has<Position>(e3));

    // 移除组件
    world.emplace<Position>(e2, 5.0f, 6.0f);
    vx::test::expect_true(world.remove<Position>(e2));
    vx::test::expect_false(world.has<Position>(e2));

    // 全局资源读写
    world.emplace_resource<GravityConfig>(-10.0f);
    vx::test::expect_true(world.has_resource<GravityConfig>());
    vx::test::expect_near(world.resource<GravityConfig>().g, -10.0);
    vx::test::expect_true(world.remove_resource<GravityConfig>());
    vx::test::expect_false(world.has_resource<GravityConfig>());

    world.clear();
    vx::test::expect_eq(world.entity_count(), vx::usize{0});
}};

const vx::test::TestRegistrar t_view{"ecs", "view_min_pool_and_parallel_each", [] {
    vx::ecs::World world;

    // 100 个实体拥有 Position，其中 50 个同时拥有 Velocity，10 个拥有 TagEnemy
    for (int i = 0; i < 100; ++i) {
        const auto e = world.create();
        world.emplace<Position>(e, static_cast<vx::f32>(i), 0.0f);
        if (i % 2 == 0) {
            world.emplace<Velocity>(e, 1.0f, 2.0f);
        }
        if (i < 10) {
            world.emplace<TagEnemy>(e);
        }
    }

    // 缺少某组件池时视图应安全空转而不修改 World
    struct UnusedComp {};
    vx::usize unused_hits = 0;
    world.view<Position, UnusedComp>().each([&](Position&, UnusedComp&) { ++unused_hits; });
    vx::test::expect_eq(unused_hits, vx::usize{0});
    vx::test::expect_true(world.find_pool<UnusedComp>() == nullptr);

    // 验证最小驱动池大小（TagEnemy 只有 10 个）
    auto enemy_view = world.view<Position, Velocity, TagEnemy>();
    vx::test::expect_eq(enemy_view.size_hint(), vx::usize{10});

    // 同时测试 (Entity, Cs&...) 与 (Cs&...) 两种回调签名
    vx::usize enemy_count = 0;
    enemy_view.each([&](vx::ecs::Entity e, Position& p, Velocity& v, TagEnemy&) {
        vx::test::expect_true(world.alive(e));
        p.x += v.vx;
        ++enemy_count;
    });
    vx::test::expect_eq(enemy_count, vx::usize{5});

    vx::async::JobSystem jobs(2);
    std::atomic<vx::usize> moved{0};
    world.view<Position, Velocity>().parallel_each(jobs, 16, [&](Position& p, Velocity& v) {
        p.y += v.vy;
        moved.fetch_add(1, std::memory_order_relaxed);
    });
    vx::test::expect_eq(moved.load(), vx::usize{50});

    vx::usize y_updated = 0;
    world.view<Position, Velocity>().each([&](Position& p, Velocity&) {
        vx::test::expect_near(p.y, 2.0);
        ++y_updated;
    });
    vx::test::expect_eq(y_updated, vx::usize{50});
}};

} // namespace
