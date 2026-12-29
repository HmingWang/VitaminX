import std;
import vx.core;
import vx.math;
import vx.ai;
import vx.test;

namespace {

using namespace vx;
using namespace vx::ai;

const test::TestRegistrar kNavGridAstarAndSmoothing{"ai", "nav_grid_astar_and_smoothing", [] {
    NavGrid grid{16, 16, 1.0f, {-8.0f, -8.0f}};

    // 在 x=0 附近构造一堵南北墙（z 从 -6 到 4，留出北侧绕行缺口）
    grid.mark_aabb_obstacle(math::Aabb{{-0.4f, 0.0f, -6.0f}, {0.4f, 2.0f, 4.0f}}, 0.0f);

    const auto raw_path = grid.find_path_world({-4.0f, 0.0f, 0.0f}, {4.0f, 0.0f, 0.0f}, false);
    const auto smooth_path = grid.find_path_world({-4.0f, 0.0f, 0.0f}, {4.0f, 0.0f, 0.0f}, true);
    test::expect_true(!raw_path.empty());
    test::expect_true(!smooth_path.empty());
    // 平滑拉直后的航点数应显著少于原始栅格步长，且总长度更短或持平
    test::expect_true(smooth_path.waypoints.size() <= raw_path.waypoints.size());
    test::expect_true(smooth_path.total_length() <= raw_path.total_length() + 1e-3f);

    // 验证平滑路径每段视线均不穿过障碍
    for (usize i = 1; i < smooth_path.waypoints.size(); ++i) {
        const auto ga = grid.world_to_grid(smooth_path.waypoints[i - 1]);
        const auto gb = grid.world_to_grid(smooth_path.waypoints[i]);
        test::expect_true(grid.has_line_of_sight(ga, gb));
    }

    // 对角切角禁用验证
    NavGrid tiny{4, 4, 1.0f, {0.0f, 0.0f}};
    tiny.set_walkable({1, 0}, false);
    tiny.set_walkable({0, 1}, false);
    test::expect_true(!tiny.has_line_of_sight({0, 0}, {1, 1}));

    // 完全封闭目标应返回空路径
    NavGrid blocked{6, 6, 1.0f, {0.0f, 0.0f}};
    for (i32 y = 0; y < 6; ++y) blocked.set_walkable({3, y}, false);
    const auto unreachable = blocked.find_path_grid({1, 2}, {5, 2});
    test::expect_true(unreachable.empty());
}};

const test::TestRegistrar kSteeringBehaviors{"ai", "steering_seek_flee_arrive_path", [] {
    const auto seek = steer_seek({0, 0, 0}, {10, 0, 0}, 5.0f);
    test::expect_true(!seek.arrived);
    test::expect_near(seek.linear_velocity.x, 5.0, 1e-4);

    const auto flee = steer_flee({0, 0, 0}, {10, 0, 0}, 4.0f);
    test::expect_near(flee.linear_velocity.x, -4.0, 1e-4);

    const auto slow = steer_arrive({0, 0, 0}, {1.0f, 0, 0}, 4.0f, 0.2f, 2.0f);
    test::expect_true(!slow.arrived);
    test::expect_near(slow.linear_velocity.x, 2.0, 1e-4);

    const auto done = steer_arrive({0, 0, 0}, {0.1f, 0, 0}, 4.0f, 0.2f, 2.0f);
    test::expect_true(done.arrived);

    const std::vector<math::Vec3> pts = {{0, 0, 0}, {3, 0, 0}, {3, 0, 3}};
    usize wp = 0;
    const auto f1 = steer_follow_path({0.1f, 0, 0}, pts, wp, 3.0f, 0.4f, 1.0f, false);
    test::expect_eq(wp, 1u);
    test::expect_true(!f1.arrived);
    test::expect_near(f1.linear_velocity.x, 3.0, 0.15);

    usize loop_wp = 2;
    const auto fl = steer_follow_path({3.0f, 0, 3.0f}, pts, loop_wp, 3.0f, 0.4f, 1.0f, true);
    test::expect_eq(loop_wp, 0u);
    test::expect_true(!fl.arrived);
}};

const test::TestRegistrar kBehaviorTreeAndBlackboard{"ai", "behavior_tree_composites_and_blackboard", [] {
    i32 action_calls = 0;
    auto root = bt_selector(
        bt_sequence(
            bt_condition([](const BtContext& ctx) {
                return ctx.blackboard.get<bool>("has_target").value_or(false);
            }),
            bt_wait(0.2f),
            bt_action([&](BtContext& ctx) {
                ++action_calls;
                ctx.blackboard.set<std::string>("last", "attack");
                return BtStatus::Success;
            })
        ),
        bt_action([&](BtContext& ctx) {
            ctx.blackboard.set<std::string>("last", "patrol");
            return BtStatus::Success;
        })
    );

    BehaviorTree tree{std::move(root)};
    tree.blackboard().set<bool>("has_target", false);
    test::expect_eq(static_cast<int>(tree.tick(0.1f)), static_cast<int>(BtStatus::Success));
    test::expect_eq(tree.blackboard().get<std::string>("last").value_or(""), std::string{"patrol"});

    tree.blackboard().set<bool>("has_target", true);
    test::expect_eq(static_cast<int>(tree.tick(0.1f)), static_cast<int>(BtStatus::Running));
    test::expect_eq(action_calls, 0);
    test::expect_eq(static_cast<int>(tree.tick(0.15f)), static_cast<int>(BtStatus::Success));
    test::expect_eq(action_calls, 1);
    test::expect_eq(tree.blackboard().get<std::string>("last").value_or(""), std::string{"attack"});

    // Parallel & Inverter & Repeater
    i32 reps = 0;
    BehaviorTree rep_tree{bt_inverter(bt_repeater(3, bt_action([&](BtContext&) {
        ++reps;
        return BtStatus::Success;
    })))};
    test::expect_eq(static_cast<int>(rep_tree.tick(0.016f)), static_cast<int>(BtStatus::Running));
    test::expect_eq(static_cast<int>(rep_tree.tick(0.016f)), static_cast<int>(BtStatus::Running));
    test::expect_eq(static_cast<int>(rep_tree.tick(0.016f)), static_cast<int>(BtStatus::Failure));
    test::expect_eq(reps, 3);
}};

} // namespace
