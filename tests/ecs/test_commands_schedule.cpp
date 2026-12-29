import std;
import vx.core;
import vx.async;
import vx.reflect;
import vx.ecs;
import vx.test;

namespace {

struct Pos {
    vx::f32 x{0.0f};
};

struct Vel {
    vx::f32 dx{0.0f};
};

struct Health {
    vx::i32 value{100};
};

struct CleanupEvent {
    vx::ecs::Entity entity{};
};

const vx::test::TestRegistrar t_commands{"ecs", "command_buffer_deferred_and_mt", [] {
    vx::ecs::World world;
    vx::ecs::CommandBuffer cmd;

    // 4 个线程并发录制创建实体命令
    std::vector<std::jthread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t] {
            for (int i = 0; i < 25; ++i) {
                cmd.spawn([t, i](vx::ecs::World& w, vx::ecs::Entity e) {
                    w.emplace<Pos>(e, static_cast<vx::f32>(t * 100 + i));
                });
            }
        });
    }
    threads.clear();

    vx::test::expect_eq(cmd.pending_count(), vx::usize{100});
    vx::test::expect_eq(world.entity_count(), vx::usize{0});

    vx::test::expect_eq(cmd.apply(world), vx::usize{100});
    vx::test::expect_eq(cmd.pending_count(), vx::usize{0});
    vx::test::expect_eq(world.entity_count(), vx::usize{100});

    // 延迟添加/移除组件与销毁实体
    const auto e = world.create();
    cmd.emplace(e, Health{50});
    cmd.apply(world);
    vx::test::expect_eq(world.get<Health>(e).value, vx::i32{50});

    cmd.remove<Health>(e);
    cmd.destroy(e);
    cmd.apply(world);
    vx::test::expect_false(world.alive(e));
}};

const vx::test::TestRegistrar t_schedule{"ecs", "schedule_waves_and_frame_loop", [] {
    // 校验冲突检测规则
    vx::ecs::AccessSet r_pos;
    r_pos.reads.push_back(vx::reflect::type_id<Pos>());
    vx::ecs::AccessSet w_pos;
    w_pos.writes.push_back(vx::reflect::type_id<Pos>());
    vx::ecs::AccessSet w_hp;
    w_hp.writes.push_back(vx::reflect::type_id<Health>());
    vx::ecs::AccessSet excl;
    excl.exclusive = true;

    vx::test::expect_false(r_pos.conflicts_with(r_pos));
    vx::test::expect_false(w_pos.conflicts_with(w_hp));
    vx::test::expect_true(w_pos.conflicts_with(r_pos));
    vx::test::expect_true(w_pos.conflicts_with(w_pos));
    vx::test::expect_true(excl.conflicts_with(r_pos));

    vx::ecs::World world;
    for (int i = 0; i < 4; ++i) {
        const auto e = world.create();
        world.emplace<Pos>(e, 0.0f);
        world.emplace<Vel>(e, 10.0f);
        world.emplace<Health>(e, i == 0 ? 0 : 100);
    }

    vx::usize cleanup_events = 0;
    auto sub = world.events().subscribe_scoped<CleanupEvent>(
        [&](const CleanupEvent&) { ++cleanup_events; });

    vx::ecs::Schedule schedule;
    std::vector<int> order;
    std::mutex order_mutex;

    // 移动系统（写 Pos，读 Vel）与生命检查系统（写 Health）无冲突，可同波次并行
    schedule.add_system(vx::ecs::Stage::Update, "integrate", [](vx::ecs::SystemContext& ctx) {
        ctx.world.view<Pos, Vel>().each([&](Pos& p, Vel& v) {
            p.x += v.dx * static_cast<vx::f32>(ctx.dt);
        });
    }).writes<Pos>().reads<Vel>();

    schedule.add_system(vx::ecs::Stage::Update, "health_check", [](vx::ecs::SystemContext& ctx) {
        ctx.world.view<Health>().each([&](vx::ecs::Entity e, Health& h) {
            if (h.value <= 0) {
                ctx.commands.destroy(e);
                ctx.world.events().enqueue(CleanupEvent{e});
            }
        });
    }).writes<Health>();

    // 读取 Pos 的系统与前面写 Pos 的系统冲突，必须排到下一波次，能看到更新后的位置
    schedule.add_system(vx::ecs::Stage::Update, "record_after_move", [&](vx::ecs::SystemContext& ctx) {
        std::lock_guard lock(order_mutex);
        ctx.world.view<Pos>().each([&](Pos& p) {
            order.push_back(static_cast<int>(p.x));
        });
    }).reads<Pos>();

    vx::async::JobSystem jobs(2);
    schedule.run_frame(world, 0.5, &jobs);

    // 死亡实体已在阶段末尾被销毁，事件已分发，所有位置已按 dt=0.5 推进至 5.0
    vx::test::expect_eq(world.entity_count(), vx::usize{3});
    vx::test::expect_eq(cleanup_events, vx::usize{1});
    vx::test::require_true(order.size() == 4, "记录阶段应在销毁命令提交前看到 4 个实体");
    for (int x : order) {
        vx::test::expect_eq(x, 5);
    }
}};

} // namespace
