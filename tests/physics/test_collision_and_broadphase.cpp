import std;
import vx.core;
import vx.math;
import vx.physics;
import vx.test;

namespace {

using namespace vx;
using namespace vx::physics;

const test::TestRegistrar kSpatialHashBroadphase{"physics", "spatial_hash_broadphase_and_large_aabb", [] {
    SpatialHashGrid grid{2.0f};
    grid.insert(1, math::Aabb::from_center_extents({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}));
    grid.insert(2, math::Aabb::from_center_extents({1.5f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}));
    grid.insert(3, math::Aabb::from_center_extents({10.0f, 0.0f, 0.0f}, {0.5f, 0.5f, 0.5f}));
    // 超大地面包围盒（自动进入 large_entries_）
    grid.insert(100, math::Aabb::from_center_extents({0.0f, -1.0f, 0.0f}, {50.0f, 0.5f, 50.0f}));

    const auto pairs = grid.compute_pairs();
    // 预期重叠对：(1,2), (1,100), (2,100)
    test::expect_eq(pairs.size(), 3u);

    const auto query = grid.query_aabb(math::Aabb::from_center_extents({10.0f, 0.0f, 0.0f}, {0.2f, 0.2f, 0.2f}));
    test::require_true(query.size() == 1u);
    test::expect_eq(query[0], 3u);
}};

const test::TestRegistrar kNarrowphaseAllPairs{"physics", "narrowphase_all_6_shape_pairs", [] {
    const auto sphere = ColliderShape::make_sphere(1.0f);
    const auto box = ColliderShape::make_box({1.0f, 1.0f, 1.0f});
    const auto capsule = ColliderShape::make_capsule(0.5f, 1.0f);

    // 1. Sphere - Sphere
    {
        auto hit = collide_shapes(sphere, {0, 0, 0}, sphere, {1.5f, 0, 0});
        test::require_true(hit.has_value());
        test::expect_near(hit->normal.x, 1.0, 1e-4);
        test::expect_near(hit->penetration, 0.5, 1e-4);
        test::expect_false(collide_shapes(sphere, {0, 0, 0}, sphere, {3.0f, 0, 0}).has_value());
    }

    // 2. Box - Box
    {
        auto hit = collide_shapes(box, {0, 0, 0}, box, {0, 1.6f, 0});
        test::require_true(hit.has_value());
        test::expect_near(hit->normal.y, 1.0, 1e-4);
        test::expect_near(hit->penetration, 0.4, 1e-4);
        test::expect_false(collide_shapes(box, {0, 0, 0}, box, {2.5f, 0, 0}).has_value());
    }

    // 3. Sphere - Box & Box - Sphere（法线反转对称）
    {
        auto sb = collide_shapes(sphere, {0, 1.8f, 0}, box, {0, 0, 0});
        auto bs = collide_shapes(box, {0, 0, 0}, sphere, {0, 1.8f, 0});
        test::require_true(sb.has_value() && bs.has_value());
        test::expect_near(sb->normal.y, -1.0, 1e-4);
        test::expect_near(bs->normal.y, 1.0, 1e-4);
        test::expect_near(sb->penetration, 0.2, 1e-4);
    }

    // 4. Capsule - Sphere
    {
        auto hit = collide_shapes(capsule, {0, 0, 0}, sphere, {1.2f, 0.8f, 0});
        test::require_true(hit.has_value());
        test::expect_near(hit->normal.x, 1.0, 1e-4);
        test::expect_near(hit->penetration, 0.3, 1e-4);
    }

    // 5. Capsule - Capsule
    {
        auto hit = collide_shapes(capsule, {0, 0, 0}, capsule, {0.8f, 0.5f, 0});
        test::require_true(hit.has_value());
        test::expect_near(hit->normal.x, 1.0, 1e-4);
        test::expect_near(hit->penetration, 0.2, 1e-4);
    }

    // 6. Capsule - Box
    {
        auto hit = collide_shapes(capsule, {0, 2.2f, 0}, box, {0, 0, 0});
        test::require_true(hit.has_value());
        test::expect_near(hit->normal.y, -1.0, 1e-4);
        // capsule 底部 Y = 2.2 - 1.0 - 0.5 = 0.7，box 顶部 Y = 1.0 -> 穿透 0.3
        test::expect_near(hit->penetration, 0.3, 1e-4);
    }
}};

const test::TestRegistrar kRaycastShapes{"physics", "raycast_sphere_box_capsule", [] {
    const math::Ray down{{0.0f, 5.0f, 0.0f}, {0.0f, -1.0f, 0.0f}};

    auto hs = raycast_shape(down, 20.0f, ColliderShape::make_sphere(1.0f), {0, 0, 0});
    test::require_true(hs.has_value());
    test::expect_near(hs->distance, 4.0, 1e-4);
    test::expect_near(hs->normal.y, 1.0, 1e-4);

    auto hb = raycast_shape(down, 20.0f, ColliderShape::make_box({1.0f, 1.5f, 1.0f}), {0, 0, 0});
    test::require_true(hb.has_value());
    test::expect_near(hb->distance, 3.5, 1e-4);
    test::expect_near(hb->normal.y, 1.0, 1e-4);

    auto hc = raycast_shape(down, 20.0f, ColliderShape::make_capsule(0.5f, 1.0f), {0, 0, 0});
    test::require_true(hc.has_value());
    test::expect_near(hc->distance, 3.5, 1e-4);
    test::expect_near(hc->normal.y, 1.0, 1e-4);
}};

} // namespace
