import std;
import vx.core;
import vx.math;
import vx.test;

namespace {

using namespace vx::math;

const vx::test::TestRegistrar t_mat{"math", "mat3_mat4_inverse_and_vulkan_proj", [] {
    const Mat3 m3{
        {2.0f, 1.0f, 0.0f},
        {0.0f, 3.0f, 1.0f},
        {1.0f, 0.0f, 2.0f},
    };
    const auto m3_inv = m3.inverse();
    vx::test::expect_ok(m3_inv);
    vx::test::expect_true(approx_eq(m3 * (*m3_inv), Mat3::identity(), 1e-5f));
    vx::test::expect_err(Mat3::zero().inverse(), vx::ErrorCode::InvalidArgument);

    const Mat4 model = Mat4::translation({3.0f, -2.0f, 5.0f}) *
                       Mat4::rotation_axis_angle({1.0f, 2.0f, 3.0f}, to_radians(37.0f)) *
                       Mat4::scale({2.0f, 0.5f, 1.5f});
    const auto model_inv = model.inverse();
    vx::test::expect_ok(model_inv);
    vx::test::expect_true(approx_eq(model * (*model_inv), Mat4::identity(), 1e-4f));
    vx::test::expect_err(Mat4::zero().inverse(), vx::ErrorCode::InvalidArgument);

    // Vulkan 标准 [0, 1] 透视投影校验：近平面 -> Z=0，远平面 -> Z=1
    const Mat4 proj = Mat4::perspective_rh_zo(to_radians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
    vx::test::expect_near(proj.transform_point({0.0f, 0.0f, -0.1f}).z, 0.0, 1e-5);
    vx::test::expect_near(proj.transform_point({0.0f, 0.0f, -100.0f}).z, 1.0, 1e-5);

    // Vulkan 反向 Z（Reversed-Z）透视投影校验：近平面 -> Z=1，远平面 -> Z=0
    const Mat4 proj_rev = Mat4::perspective_rh_zo_reversed(to_radians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
    vx::test::expect_near(proj_rev.transform_point({0.0f, 0.0f, -0.1f}).z, 1.0, 1e-5);
    vx::test::expect_near(proj_rev.transform_point({0.0f, 0.0f, -100.0f}).z, 0.0, 1e-5);

    // Vulkan 正交投影 [0, 1] 校验
    const Mat4 ortho = Mat4::ortho_rh_zo(-10.0f, 10.0f, -5.0f, 5.0f, 1.0f, 21.0f);
    vx::test::expect_near(ortho.transform_point({0.0f, 0.0f, -1.0f}).z, 0.0, 1e-5);
    vx::test::expect_near(ortho.transform_point({0.0f, 0.0f, -21.0f}).z, 1.0, 1e-5);

    // look_at_rh 应将前方目标映射至 -Z 方向
    const Mat4 view = Mat4::look_at_rh({0.0f, 0.0f, 5.0f}, {0.0f, 0.0f, 0.0f});
    vx::test::expect_true(approx_eq(view.transform_point({0.0f, 0.0f, 0.0f}), {0.0f, 0.0f, -5.0f}, 1e-5f));
}};

const vx::test::TestRegistrar t_quat_tf{"math", "quat_conversions_slerp_and_transform", [] {
    const Quat q = Quat::from_axis_angle(Vec3::up(), kHalfPi);
    const Vec3 rotated = q.rotate(Vec3::forward());
    const Vec3 rotated_mat = Mat4::rotation_y(kHalfPi).transform_vector(Vec3::forward());
    vx::test::expect_true(approx_eq(rotated, Vec3::left(), 1e-5f));
    vx::test::expect_true(approx_eq(rotated, rotated_mat, 1e-5f));

    // 在多种欧拉角组合下校验 Mat3 -> Quat -> Mat3 往返转换
    const Quat euler_q = Quat::from_euler_xyz({to_radians(25.0f), to_radians(-40.0f), to_radians(15.0f)});
    const Quat roundtrip = Quat::from_mat3(euler_q.to_mat3());
    vx::test::expect_true(same_rotation(euler_q, roundtrip, 1e-4f));

    // 半球翻转（-q 与 q 表示同一旋转）下的最短弧 slerp 插值
    const Quat q_neg{-q.x, -q.y, -q.z, -q.w};
    const Quat mid = slerp(Quat::identity(), q_neg, 0.5f);
    vx::test::expect_true(same_rotation(mid, Quat::from_axis_angle(Vec3::up(), kHalfPi * 0.5f), 1e-4f));

    // Transform 与矩阵变换等价性及逆变换校验
    const Transform tf{
        .position = {1.0f, 2.0f, -3.0f},
        .rotation = euler_q,
        .scale = {2.0f, 2.0f, 2.0f},
    };
    const Vec3 local_pt{0.5f, -1.0f, 2.0f};
    vx::test::expect_true(approx_eq(tf.transform_point(local_pt), tf.to_mat4().transform_point(local_pt), 1e-4f));

    const Transform inv = tf.inverse();
    const Vec3 world_pt = tf.transform_point(local_pt);
    vx::test::expect_true(approx_eq(inv.transform_point(world_pt), local_pt, 1e-4f));

    const Transform parent{.position = {10.0f, 0.0f, 0.0f}, .rotation = q, .scale = Vec3::one()};
    const Transform child{.position = {0.0f, 0.0f, -2.0f}, .rotation = Quat::identity(), .scale = Vec3::one()};
    const Transform world = Transform::combine(parent, child);
    vx::test::expect_true(approx_eq(world.position, {8.0f, 0.0f, 0.0f}, 1e-5f));
}};

} // namespace
