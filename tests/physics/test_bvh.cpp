import std;
import vx.core;
import vx.math;
import vx.ecs;
import vx.physics;
import vx.test;

namespace {

using namespace vx;
using namespace vx::physics;

// 生成一块水平平面三角网格（中心原点，size x size）
std::shared_ptr<TriangleMeshBvh> make_floor_bvh(f32 size, f32 y = 0.0f) {
    const f32 h = size * 0.5f;
    const std::vector<math::Vec3> verts{
        {-h, y, -h}, {h, y, -h}, {h, y, h}, {-h, y, h},
    };
    const std::vector<u32> idx{0, 2, 1, 0, 3, 2};
    auto bvh = std::make_shared<TriangleMeshBvh>();
    bvh->build(verts, idx);
    return bvh;
}

// 生成单级台阶盒网格（x in [min_x, max_x], y in [0, h], z in [-2, 2]）
std::shared_ptr<TriangleMeshBvh> make_step_box_bvh(f32 min_x, f32 max_x, f32 height) {
    const std::vector<math::Vec3> v{
        {min_x, 0.0f, -2.0f}, {max_x, 0.0f, -2.0f}, {max_x, height, -2.0f}, {min_x, height, -2.0f},
        {min_x, 0.0f,  2.0f}, {max_x, 0.0f,  2.0f}, {max_x, height,  2.0f}, {min_x, height,  2.0f},
    };
    const std::vector<u32> idx{
        // 顶面
        3, 7, 6, 3, 6, 2,
        // 左面 (-X)
        0, 4, 7, 0, 7, 3,
        // 右面 (+X)
        1, 2, 6, 1, 6, 5,
        // 前面 (+Z)
        4, 5, 6, 4, 6, 7,
        // 后面 (-Z)
        0, 3, 2, 0, 2, 1,
    };
    auto bvh = std::make_shared<TriangleMeshBvh>();
    bvh->build(v, idx);
    return bvh;
}

const test::TestRegistrar kBvhBuildAndRaycast{
    "physics_bvh", "bvh_build_degenerate_and_double_sided_raycast", [] {
        // 退化三角形应被安全过滤
        const std::vector<math::Vec3> degen_v{{0, 0, 0}, {1, 0, 0}, {2, 0, 0}};
        const std::vector<u32> degen_i{0, 1, 2};
        TriangleMeshBvh empty_bvh;
        empty_bvh.build(degen_v, degen_i);
        test::expect_true(empty_bvh.empty());

        auto floor = make_floor_bvh(10.0f, 0.0f);
        test::expect_eq(floor->triangle_count(), usize{2});
        test::expect_false(floor->empty());

        // 从上方命中
        const auto h_top = floor->raycast({{0.0f, 5.0f, 0.0f}, {0.0f, -1.0f, 0.0f}}, 20.0f);
        test::expect_true(h_top.has_value());
        test::expect_near(h_top->distance, 5.0f, 1e-3f);
        test::expect_true(h_top->normal.y > 0.9f);

        // 从下方双面命中（法线应翻向射线来向 -Y）
        const auto h_bot = floor->raycast({{0.0f, -4.0f, 0.0f}, {0.0f, 1.0f, 0.0f}}, 20.0f);
        test::expect_true(h_bot.has_value());
        test::expect_near(h_bot->distance, 4.0f, 1e-3f);
        test::expect_true(h_bot->normal.y < -0.9f);
    }};

const test::TestRegistrar kBvhWorldLifecycleAndTransform{
    "physics_bvh", "bvh_world_static_mesh_lifecycle_and_transform", [] {
        PhysicsWorld world;
        auto floor = make_floor_bvh(8.0f, 0.0f);
        const math::Mat4 xform = math::Transform{.position = {10.0f, 3.0f, -5.0f}}.to_mat4();
        const auto h = world.add_static_mesh(floor, xform, 0xFFFFFFFFu, ecs::Entity::invalid());
        test::expect_true(h.is_valid());
        test::expect_eq(world.static_mesh_count(), usize{1});

        const auto hit = world.raycast({{10.0f, 10.0f, -5.0f}, {0.0f, -1.0f, 0.0f}}, 20.0f);
        test::expect_true(hit.has_value());
        test::expect_near(hit->point.y, 3.0f, 1e-3f);

        // 动态平移后应命中新位置
        test::expect_true(world.update_static_mesh(h, math::Transform{.position = {0.0f, 6.0f, 0.0f}}.to_mat4()));
        const auto hit2 = world.raycast({{0.0f, 10.0f, 0.0f}, {0.0f, -1.0f, 0.0f}}, 20.0f);
        test::expect_true(hit2.has_value());
        test::expect_near(hit2->point.y, 6.0f, 1e-3f);

        test::expect_true(world.remove_static_mesh(h));
        test::expect_eq(world.static_mesh_count(), usize{0});
    }};

const test::TestRegistrar kBvhCapsuleStepUpAndFree3D{
    "physics_bvh", "bvh_capsule_step_up_and_free_3d_collision", [] {
        PhysicsWorld world;
        (void)world.add_static_mesh(make_floor_bvh(20.0f, 0.0f));
        (void)world.add_static_mesh(make_step_box_bvh(0.6f, 3.0f, 0.30f));

        // 胶囊半径 0.35, 半高 0.55 => 中心偏移 0.90
        math::Vec3 pos{0.0f, 0.90f, 0.0f};
        math::Vec3 vel = math::Vec3::zero();
        for (int i = 0; i < 40; ++i) {
            const auto res = world.move_capsule_character(
                pos, vel, {3.0f, 0.0f, 0.0f}, 0.35f, 0.55f, 1.0f / 60.0f,
                0xFFFFFFFFu, 0.65f, ecs::Entity::invalid(), 1.0f, 0.42f);
            pos = res.position;
            vel = res.velocity;
        }
        // 应自动跨上 0.30m 台阶并继续前进
        test::expect_true(pos.x > 0.9f);
        test::expect_near(pos.y, 0.90f + 0.30f, 0.06f);

        // 3D 自由移动向下压入地板时应被阻挡在地面上方（不穿模）
        math::Vec3 fly_pos{0.0f, 1.5f, 5.0f};
        for (int i = 0; i < 60; ++i) {
            const auto res = world.move_capsule_free_3d(
                fly_pos, {0.0f, -6.0f, 0.0f}, 0.35f, 0.55f, 1.0f / 60.0f);
            fly_pos = res.position;
        }
        test::expect_true(fly_pos.y >= 0.88f);
    }};

} // namespace
