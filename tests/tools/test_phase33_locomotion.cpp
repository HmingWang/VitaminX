// ============================================================================
// Phase 33 第三人称角色运动优化单元测试
// 覆盖：WoW 冲刺与转弯侧倾、180° 折返检测、高处重落地冲击、下坡贴地吸附、
//       弹簧臂动态 FOV / 防穿墙脱离缓冲 / 软锁敌 / 微震，以及 JSON 持久化往返。
// ============================================================================
import std;
import vx.core;
import vx.math;
import vx.io;
import vx.ecs;
import vx.physics;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

void init_flat_floor(physics::PhysicsWorld& phys) {
    phys.create_body({
        .type = physics::BodyType::Static,
        .shape = physics::ColliderShape::make_box({60.0f, 0.5f, 60.0f}),
        .position = {0.0f, -0.5f, 0.0f},
    });
}

const test::TestRegistrar kWowSprintAndTurnLean{
    "tools", "phase33_wow_sprint_and_turn_lean", [] {
        physics::PhysicsWorld phys;
        init_flat_floor(phys);
        TransformComponent tf{};
        CharacterControllerComponent cc{};
        apply_wow_character_preset(cc);
        cc.sprint_speed = 10.5f;
        cc.enable_turn_lean = true;
        cc.max_lean_angle_deg = 12.0f;

        AnimatorComponent anim{};
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        apply_character_locomotion(anim, cc);

        constexpr f32 kDt = 1.0f / 60.0f;
        for (int i = 0; i < 10; ++i) {
            step_character_controller(tf, cc, &anim, phys, kDt);
        }
        test::expect_true(cc.grounded);

        // 1. 按住冲刺前进并左转：应加速超越 run_speed 逼近 sprint_speed，并产生非零侧倾
        cc.move_input = {0.0f, 1.0f};
        cc.sprint_requested = true;
        cc.turn_input = 1.0f;
        for (int i = 0; i < 30; ++i) {
            step_character_controller(tf, cc, &anim, phys, kDt);
        }
        test::expect_true(cc.horizontal_speed > cc.run_speed + 1.0f);
        test::expect_true(cc.horizontal_speed <= cc.sprint_speed + 0.05f);
        test::expect_true(std::abs(cc.current_lean_rad) > 0.02f);
        test::expect_true(anim.state_machine.get_bool("sprint"));
        test::expect_true(std::abs(anim.state_machine.get_float("lean")) > 0.02f);
        test::expect_true(std::abs(anim.state_machine.get_float("turn_rate")) > 0.5f);

        // 2. 停止转向后侧倾应平滑回正
        cc.turn_input = 0.0f;
        for (int i = 0; i < 40; ++i) {
            step_character_controller(tf, cc, &anim, phys, kDt);
        }
        test::expect_true(std::abs(cc.current_lean_rad) < 0.02f);
    }};

const test::TestRegistrar kPivotAndHardLandingImpact{
    "tools", "phase33_pivot_detection_and_hard_landing_impact", [] {
        physics::PhysicsWorld phys;
        init_flat_floor(phys);
        TransformComponent tf{};
        CharacterControllerComponent cc{};
        apply_wow_character_preset(cc);
        cc.hard_land_speed_threshold = 9.0f;

        AnimatorComponent anim{};
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        apply_character_locomotion(anim, cc);

        constexpr f32 kDt = 1.0f / 60.0f;
        for (int i = 0; i < 10; ++i) {
            step_character_controller(tf, cc, &anim, phys, kDt);
        }

        // 加速向前奔跑
        cc.move_input = {0.0f, 1.0f};
        for (int i = 0; i < 20; ++i) {
            step_character_controller(tf, cc, &anim, phys, kDt);
        }
        test::expect_true(cc.horizontal_speed > 5.0f);

        // 突然反向输入，应触发 pivot 与 is_pivoting
        cc.move_input = {0.0f, -1.0f};
        step_character_controller(tf, cc, &anim, phys, kDt);
        test::expect_true(cc.is_pivoting);
        test::expect_true(anim.state_machine.get_bool("pivoting"));
        test::expect_true(anim.state_machine.triggers.contains("pivot"));

        // 高处坠落验证重落地冲击与衰减
        cc.move_input = {0.0f, 0.0f};
        tf.set_position({0.0f, 6.0f, 0.0f});
        cc.grounded = false;
        cc.velocity = {0.0f, -2.0f, 0.0f};
        cc.air_time = 0.2f;
        bool saw_hard_land = false;
        for (int i = 0; i < 90; ++i) {
            step_character_controller(tf, cc, &anim, phys, kDt);
            if (anim.state_machine.triggers.contains("hard_land")) {
                saw_hard_land = true;
                break;
            }
        }
        test::expect_true(saw_hard_land);
        const f32 peak_impact = cc.landing_impact;
        test::expect_true(peak_impact > 0.35f);

        // 落地持续帧应平滑衰减
        for (int i = 0; i < 30; ++i) {
            step_character_controller(tf, cc, &anim, phys, kDt);
        }
        test::expect_true(cc.landing_impact < peak_impact);
    }};

const test::TestRegistrar kDownhillSlopeSnapDown{
    "tools", "phase33_downhill_slope_snap_down", [] {
        // 构造向下倾斜的三角网格斜坡（沿 +Z 方向每 1 米下降 0.32 米，坡度约 17.7°）
        std::vector<math::Vec3> verts{
            {-10.0f, 3.2f, -2.0f},
            { 10.0f, 3.2f, -2.0f},
            {-10.0f, 0.0f,  8.0f},
            { 10.0f, 0.0f,  8.0f},
        };
        std::vector<u32> indices{0, 2, 1, 1, 2, 3};
        auto bvh = std::make_shared<physics::TriangleMeshBvh>();
        bvh->build(verts, indices);
        physics::PhysicsWorld phys;
        phys.add_static_mesh(bvh, math::Mat4::identity());

        TransformComponent tf{};
        tf.set_position({0.0f, 2.56f, 0.0f});
        CharacterControllerComponent cc{};
        apply_wow_character_preset(cc);
        cc.enable_slope_snap = true;
        cc.slope_snap_distance = 0.45f;
        cc.facing_yaw_rad = 0.0f; // 面朝 +Z 下坡

        constexpr f32 kDt = 1.0f / 60.0f;
        for (int i = 0; i < 10; ++i) {
            step_character_controller(tf, cc, nullptr, phys, kDt);
        }
        test::expect_true(cc.grounded);

        // 高速冲刺下坡，验证持续贴地且坡度角正确
        cc.move_input = {0.0f, 1.0f};
        cc.sprint_requested = true;
        bool stayed_grounded = true;
        for (int i = 0; i < 30; ++i) {
            step_character_controller(tf, cc, nullptr, phys, kDt);
            if (!cc.grounded) stayed_grounded = false;
        }
        test::expect_true(stayed_grounded);
        test::expect_true(cc.current_slope_deg > 12.0f && cc.current_slope_deg < 24.0f);
        test::expect_true(tf.local.position.z > 1.5f);
    }};

const test::TestRegistrar kSpringArmDynamicFovHoldAndLockOn{
    "tools", "phase33_spring_arm_dynamic_fov_collision_hold_and_lock_on", [] {
        Scene scene;
        physics::PhysicsWorld phys;
        const auto hero = scene.spawn("Hero").with_position({0.0f, 0.0f, 0.0f}).entity();
        const auto enemy = scene.spawn("Enemy").with_position({8.0f, 0.0f, 0.0f}).entity();
        const auto cam = scene.spawn("Cam")
                             .with_position({0.0f, 2.0f, 6.0f})
                             .with_camera({.fov_y_deg = 58.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true})
                             .entity();

        CharacterControllerComponent cc{};
        apply_wow_character_preset(cc);
        cc.sprint_speed = 11.0f;
        cc.horizontal_speed = 11.0f;
        cc.facing_yaw_rad = math::kPi; // 角色面向 -Z，背后墙位于 +Z
        scene.world().emplace<CharacterControllerComponent>(hero, cc);

        SpringArmCameraComponent arm{};
        arm.target_entity = hero;
        arm.arm_length = 6.0f;
        arm.enable_dynamic_fov = true;
        arm.sprint_fov_bonus_deg = 8.0f;
        arm.min_collision_hold_sec = 0.25f;
        arm.lock_on_target = enemy;
        arm.camera_shake_trauma = 0.5f;

        scene.update_transforms();
        auto& cam_tf = scene.world().get<TransformComponent>(cam);

        // 1. 在后方放置障碍墙使弹簧臂回缩（先测防穿墙与动态 FOV）
        const auto wall = phys.create_body({
            .type = physics::BodyType::Static,
            .shape = physics::ColliderShape::make_box({4.0f, 4.0f, 0.2f}),
            .position = {0.0f, 1.5f, 2.2f},
        });
        constexpr f32 kDt = 1.0f / 60.0f;
        arm.lock_on_target = ecs::Entity::invalid();
        for (int i = 0; i < 30; ++i) {
            step_spring_arm_camera(scene.world(), phys, cam, cam_tf, arm, kDt);
        }
        test::expect_true(arm.collision_hit);
        const f32 retracted_len = arm.current_arm_length;
        test::expect_true(retracted_len < 3.0f);

        // 动态 FOV 应已拉宽并同步至 CameraComponent
        const auto& cam_comp = scene.world().get<CameraComponent>(cam);
        test::expect_true(cam_comp.fov_y_deg > 64.0f);
        // 震屏能量应随时间衰减
        test::expect_true(arm.camera_shake_trauma < 0.05f);

        // 2. 移除障碍墙后前几帧受 min_collision_hold_sec 缓冲保护不立即猛弹
        phys.destroy_body(wall);
        step_spring_arm_camera(scene.world(), phys, cam, cam_tf, arm, kDt);
        test::expect_false(arm.collision_hit);
        test::expect_true(arm.current_arm_length < retracted_len + 0.15f);

        // 3. 软锁敌应将 yaw_deg 平滑转向 +X 方向敌人（约 -90°）
        arm.lock_on_target = enemy;
        for (int i = 0; i < 45; ++i) {
            step_spring_arm_camera(scene.world(), phys, cam, cam_tf, arm, kDt);
        }
        test::expect_true(std::abs(arm.yaw_deg + 90.0f) < 15.0f);
    }};

const test::TestRegistrar kPhase33JsonRoundtrip{
    "tools", "phase33_locomotion_and_camera_json_roundtrip", [] {
        Scene src;
        const auto hero = src.spawn("P33Hero").entity();
        CharacterControllerComponent cc{};
        cc.enable_turn_lean = false;
        cc.max_lean_angle_deg = 16.5f;
        cc.lean_smooth_speed = 14.0f;
        cc.enable_slope_snap = false;
        cc.slope_snap_distance = 0.52f;
        cc.hard_land_speed_threshold = 12.5f;
        src.world().emplace<CharacterControllerComponent>(hero, cc);

        const auto cam = src.spawn("P33Cam").entity();
        SpringArmCameraComponent arm{};
        arm.enable_dynamic_fov = false;
        arm.base_fov_deg = 62.0f;
        arm.sprint_fov_bonus_deg = 11.0f;
        arm.min_collision_hold_sec = 0.22f;
        src.world().emplace<SpringArmCameraComponent>(cam, arm);

        const std::string text = io::dump_json(src.to_json(), 2);
        auto parsed = io::parse_json(text);
        test::require_true(parsed.has_value());

        Scene dst;
        test::expect_ok(dst.from_json(*parsed));
        const auto r_hero = dst.find_by_name("P33Hero");
        const auto r_cam = dst.find_by_name("P33Cam");
        test::require_true(r_hero.is_valid() && r_cam.is_valid());
        const auto& rcc = dst.world().get<CharacterControllerComponent>(r_hero);
        const auto& rarm = dst.world().get<SpringArmCameraComponent>(r_cam);
        test::expect_false(rcc.enable_turn_lean);
        test::expect_near(rcc.max_lean_angle_deg, 16.5f, 1e-4f);
        test::expect_near(rcc.lean_smooth_speed, 14.0f, 1e-4f);
        test::expect_false(rcc.enable_slope_snap);
        test::expect_near(rcc.slope_snap_distance, 0.52f, 1e-4f);
        test::expect_near(rcc.hard_land_speed_threshold, 12.5f, 1e-4f);
        test::expect_false(rarm.enable_dynamic_fov);
        test::expect_near(rarm.base_fov_deg, 62.0f, 1e-4f);
        test::expect_near(rarm.sprint_fov_bonus_deg, 11.0f, 1e-4f);
        test::expect_near(rarm.min_collision_hold_sec, 0.22f, 1e-4f);
    }};

} // namespace
