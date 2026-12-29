import std;
import vx.core;
import vx.math;
import vx.test;

namespace {

using namespace vx::math;

const vx::test::TestRegistrar t_geom{"math", "geometry_intersections_and_frustum", [] {
    Aabb box = Aabb::empty();
    vx::test::expect_false(box.is_valid());
    box.expand({-1.0f, -1.0f, -1.0f});
    box.expand({1.0f, 1.0f, 1.0f});
    vx::test::expect_true(box.is_valid());
    vx::test::expect_true(approx_eq(box.center(), Vec3::zero()));
    vx::test::expect_true(box.contains({0.5f, -0.5f, 0.0f}));

    const Aabb moved = box.transformed(Mat4::translation({5.0f, 0.0f, 0.0f}));
    vx::test::expect_true(approx_eq(moved.center(), {5.0f, 0.0f, 0.0f}));
    vx::test::expect_false(box.intersects(moved));

    const Sphere s{{0.0f, 0.0f, 0.0f}, 1.5f};
    vx::test::expect_true(s.intersects(box));

    // 射线与平面/球/AABB/三角形求交测试
    const Ray ray{{0.0f, 0.0f, 5.0f}, Vec3::forward()};
    const auto hit_plane = intersect_ray_plane(ray, Plane::from_point_normal(Vec3::zero(), Vec3::unit_z()));
    vx::test::require_true(hit_plane.has_value());
    vx::test::expect_near(*hit_plane, 5.0, 1e-5);

    const auto hit_sphere = intersect_ray_sphere(ray, Sphere{Vec3::zero(), 1.0f});
    vx::test::require_true(hit_sphere.has_value());
    vx::test::expect_near(*hit_sphere, 4.0, 1e-5);

    const auto hit_aabb = intersect_ray_aabb(ray, box);
    vx::test::require_true(hit_aabb.has_value());
    vx::test::expect_near(*hit_aabb, 4.0, 1e-5);

    const auto hit_tri = intersect_ray_triangle(
        ray, {-2.0f, -1.0f, 0.0f}, {2.0f, -1.0f, 0.0f}, {0.0f, 2.0f, 0.0f});
    vx::test::require_true(hit_tri.has_value());
    vx::test::expect_near(*hit_tri, 5.0, 1e-5);

    const Ray miss_ray{{10.0f, 10.0f, 5.0f}, Vec3::forward()};
    vx::test::expect_false(intersect_ray_sphere(miss_ray, s).has_value());
    vx::test::expect_false(intersect_ray_aabb(miss_ray, box).has_value());

    // 基于 Vulkan [0, 1] VP 矩阵的视锥剔除测试
    const Mat4 vp = Mat4::perspective_rh_zo(to_radians(60.0f), 1.0f, 1.0f, 50.0f) *
                    Mat4::look_at_rh({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f});
    const Frustum frustum = Frustum::from_view_projection_zo(vp);
    vx::test::expect_true(frustum.contains_point({0.0f, 0.0f, -10.0f}));
    vx::test::expect_false(frustum.contains_point({0.0f, 0.0f, -0.5f}));  // 近平面前方
    vx::test::expect_false(frustum.contains_point({0.0f, 0.0f, -60.0f})); // 远平面后方
    vx::test::expect_true(frustum.intersects_sphere({{0.0f, 0.0f, -10.0f}, 1.0f}));
    vx::test::expect_false(frustum.intersects_sphere({{50.0f, 0.0f, -10.0f}, 1.0f}));
    vx::test::expect_true(frustum.intersects_aabb(Aabb::from_center_extents({0.0f, 0.0f, -10.0f}, {1.0f, 1.0f, 1.0f})));
    vx::test::expect_false(frustum.intersects_aabb(Aabb::from_center_extents({0.0f, 0.0f, 10.0f}, {1.0f, 1.0f, 1.0f})));
}};

const vx::test::TestRegistrar t_color_rng{"math", "color_and_pcg32_rng", [] {
    const Color c = Color::from_hex(0xFF8000FFu);
    vx::test::expect_eq(c.to_rgba8(), vx::u32{0xFF8000FFu});

    const Color roundtrip = linear_to_srgb(srgb_to_linear(Color{0.25f, 0.5f, 0.75f, 1.0f}));
    vx::test::expect_near(roundtrip.r, 0.25, 1e-4);
    vx::test::expect_near(roundtrip.g, 0.5, 1e-4);
    vx::test::expect_near(roundtrip.b, 0.75, 1e-4);

    // PCG32 确定性序列校验
    Rng r1(42);
    Rng r2(42);
    for (int i = 0; i < 32; ++i) {
        vx::test::expect_eq(r1.next_u32(), r2.next_u32());
    }

    for (int i = 0; i < 64; ++i) {
        const vx::f32 f = r1.next_f32();
        vx::test::expect_ge(f, 0.0f);
        vx::test::expect_lt(f, 1.0f);

        const vx::i32 k = r1.range_i32(-5, 5);
        vx::test::expect_ge(k, -5);
        vx::test::expect_le(k, 5);

        vx::test::expect_near(length(r1.on_unit_circle()), 1.0, 1e-5);
        vx::test::expect_le(length(r1.in_unit_disk()), 1.0001f);
        vx::test::expect_near(length(r1.on_unit_sphere()), 1.0, 1e-5);
        vx::test::expect_le(length(r1.in_unit_sphere()), 1.0001f);
    }
}};

} // namespace
