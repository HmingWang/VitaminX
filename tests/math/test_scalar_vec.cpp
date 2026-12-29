import std;
import vx.core;
import vx.math;
import vx.test;

namespace {

using namespace vx::math;

static_assert(sizeof(Vec2) == 8 && sizeof(Vec3) == 12 && sizeof(Vec4) == 16);
static_assert(sizeof(Mat3) == 36 && sizeof(Mat4) == 64 && sizeof(Quat) == 16);
static_assert(approx_eq(clamp(5.0f, 0.0f, 1.0f), 1.0f));
static_assert(approx_eq(lerp(10.0f, 20.0f, 0.25f), 12.5f));
static_assert(approx_eq(remap(5.0f, 0.0f, 10.0f, 100.0f, 200.0f), 150.0f));
static_assert(approx_eq(dot(Vec3::unit_x(), Vec3::unit_y()), 0.0f));
static_assert(approx_eq(cross(Vec3::right(), Vec3::up()), Vec3::backward()));

const vx::test::TestRegistrar t_scalar{"math", "scalar_and_easing", [] {
    vx::test::expect_near(to_radians(180.0f), kPi, 1e-5);
    vx::test::expect_near(to_degrees(kHalfPi), 90.0, 1e-4);
    vx::test::expect_near(smoothstep(0.0f, 1.0f, 0.5f), 0.5);
    vx::test::expect_near(smootherstep(0.0f, 1.0f, 0.0f), 0.0);
    vx::test::expect_near(smootherstep(0.0f, 1.0f, 1.0f), 1.0);
    vx::test::expect_near(fract(2.75f), 0.75);
    vx::test::expect_near(sign(-3.0f), -1.0);
    vx::test::expect_near(ease::in_out_cubic(0.5f), 0.5);
    vx::test::expect_near(ease::out_quad(1.0f), 1.0);
    vx::test::expect_gt(ease::out_back(0.75f), 1.0f);
}};

const vx::test::TestRegistrar t_vec{"math", "vec_ops_and_projections", [] {
    const Vec3 a{3.0f, 4.0f, 0.0f};
    vx::test::expect_near(length(a), 5.0);
    vx::test::expect_near(length(normalize(a)), 1.0);
    vx::test::expect_true(approx_eq(normalize_safe(Vec3::zero()), Vec3::zero()));

    // 右手坐标系基向量校验：forward x up == right
    vx::test::expect_true(approx_eq(cross(Vec3::forward(), Vec3::up()), Vec3::right()));

    // 测试向量相对于 +Y 平面的反射
    const Vec3 inc{1.0f, -1.0f, 0.0f};
    vx::test::expect_true(approx_eq(reflect(inc, Vec3::up()), Vec3{1.0f, 1.0f, 0.0f}));

    // 向 X 轴投影
    vx::test::expect_true(approx_eq(project(Vec3{3.0f, 7.0f, -2.0f}, Vec3::unit_x()), Vec3{3.0f, 0.0f, 0.0f}));

    const Vec4 v4{Vec3{1.0f, 2.0f, 3.0f}, 4.0f};
    vx::test::expect_true(approx_eq(v4.xyz(), Vec3{1.0f, 2.0f, 3.0f}));

    vx::test::expect_eq(Vec2i{1, 2} + Vec2i{3, 4}, Vec2i{4, 6});
    vx::test::expect_eq(Vec2u{2, 3} * 4u, Vec2u{8, 12});
}};

} // namespace
