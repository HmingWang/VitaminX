import std;
import vx.core;
import vx.io;
import vx.math;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.platform;
import vx.script;
import vx.rhi;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

const test::TestRegistrar kDefaultMotion{"phase28", "default_motion_retarget", [] {
    auto asset = make_demo_skinned_humanoid();
    asset.clips.front().name = "Original";
    test::expect_false(bind_default_humanoid_clips(asset));
    test::expect_true(asset.clips.front().name == "Original");
    asset.clips.clear();
    auto& joints = asset.skeleton.joints;
    joints[11].name = "mixamorig:LeftUpLeg";
    joints[12].name = "thigh.R";
    joints[5].name = "mixamorigLeftArm";
    joints[6].rest_local.position = {-0.28f, 0, 0};
    joints[1].rest_local.position.y = 1.1f;
    test::expect_true(bind_default_humanoid_clips(asset));
    test::expect_eq(asset.clips.size(), usize{7});
    test::expect_true(resolve_locomotion_clips(asset).has_walk);
    test::expect_near(asset.clips.front().channels.front().positions.front().y, 1.1, 1e-5);
    std::array<math::Mat4, kMaxSkinJoints> palette{}, poses{};
    evaluate_animation_ex(asset.skeleton, asset.clips.front(), 0, palette, &poses);
    test::expect_true(poses[6].cols[3].y < poses[5].cols[3].y - 0.2f);
    asset.clips.clear();
    joints[11].name = "unknown";
    test::expect_false(bind_default_humanoid_clips(asset));
    test::expect_true(asset.clips.empty());
}};

const test::TestRegistrar kDefaultMotionArmsWalkReparent{"phase28", "default_motion_arms_walk_and_reparent", [] {
    auto compute_ibm = [](Skeleton& sk) {
        std::vector<math::Mat4> g(sk.joints.size(), math::Mat4::identity());
        for (usize i = 0; i < sk.joints.size(); ++i) {
            const math::Mat4 local = sk.joints[i].pre_transform * sk.joints[i].rest_local.to_mat4();
            const i32 p = sk.joints[i].parent_index;
            g[i] = (p >= 0 && static_cast<usize>(p) < i) ? (g[static_cast<usize>(p)] * local) : local;
            sk.joints[i].inverse_bind_matrix = g[i].inverse().value_or(math::Mat4::identity());
        }
    };
    auto find_joint = [](const SkeletonAsset& sk, std::string_view name) -> usize {
        for (usize i = 0; i < sk.skeleton.joints.size(); ++i) {
            if (sk.skeleton.joints[i].name == name) return i;
        }
        return sk.skeleton.joints.size();
    };
    auto find_clip = [](const SkeletonAsset& sk, std::string_view name) -> const AnimationClip* {
        for (const auto& c : sk.clips) {
            if (c.name == name) return &c;
        }
        return nullptr;
    };

    // 1. A-Pose（45° 垂臂 + arm_parent 直接挂在 hip 下 + 含 shin/foot）
    for (bool t_pose : {false, true}) {
        SkeletonAsset asset{};
        auto add = [&](std::string name, i32 parent, math::Vec3 pos) {
            Joint j{};
            j.name = std::move(name);
            j.parent_index = parent;
            j.rest_local.position = pos;
            const i32 idx = static_cast<i32>(asset.skeleton.joints.size());
            asset.skeleton.joints.push_back(std::move(j));
            return idx;
        };
        const i32 hips = add("hip", -1, {0.0f, 1.0f, 0.0f});
        const i32 spine = add("spine", hips, {0.0f, 0.1f, 0.0f});
        const i32 chest = add("chest", spine, {0.0f, 0.2f, 0.0f});
        add("head", chest, {0.0f, 0.25f, 0.0f});
        const i32 clav_l = add("clavicle.L", chest, {-0.04f, 0.12f, 0.0f});
        const i32 clav_r = add("clavicle.R", chest, { 0.04f, 0.12f, 0.0f});
        const i32 arm_parent_l = add("arm_parent.L", hips, {-0.14f, 0.42f, 0.0f});
        const i32 ua_l = add("upper_arm.L", arm_parent_l, {0.0f, 0.0f, 0.0f});
        const math::Vec3 arm_vec_l = t_pose ? math::Vec3{-0.26f, 0.0f, 0.0f} : math::Vec3{-0.18f, -0.18f, 0.0f};
        const math::Vec3 arm_vec_r = t_pose ? math::Vec3{ 0.26f, 0.0f, 0.0f} : math::Vec3{ 0.18f, -0.18f, 0.0f};
        const i32 fa_l = add("forearm.L", ua_l, arm_vec_l);
        const i32 hand_l = add("hand.L", fa_l, arm_vec_l);
        const i32 arm_parent_r = add("arm_parent.R", hips, { 0.14f, 0.42f, 0.0f});
        const i32 ua_r = add("upper_arm.R", arm_parent_r, {0.0f, 0.0f, 0.0f});
        const i32 fa_r = add("forearm.R", ua_r, arm_vec_r);
        const i32 hand_r = add("hand.R", fa_r, arm_vec_r);
        const i32 thigh_l = add("thigh.L", hips, {-0.10f, -0.05f, 0.0f});
        const i32 shin_l = add("shin.L", thigh_l, {0.0f, -0.45f, 0.0f});
        const i32 foot_l = add("foot.L", shin_l, {0.0f, -0.45f, 0.0f});
        const i32 thigh_r = add("thigh.R", hips, { 0.10f, -0.05f, 0.0f});
        const i32 shin_r = add("shin.R", thigh_r, {0.0f, -0.45f, 0.0f});
        const i32 foot_r = add("foot.R", shin_r, {0.0f, -0.45f, 0.0f});
        compute_ibm(asset.skeleton);

        test::require_true(bind_default_humanoid_clips(asset));
        // arm_parent 必须已重挂至对应 clavicle
        test::expect_eq(asset.skeleton.joints[static_cast<usize>(arm_parent_l)].parent_index, clav_l);
        test::expect_eq(asset.skeleton.joints[static_cast<usize>(arm_parent_r)].parent_index, clav_r);

        // 重挂后静息姿态 global * IBM 必须近似单位阵
        std::array<math::Mat4, kMaxSkinJoints> pal{}, poses{};
        evaluate_animation_ex(asset.skeleton, {}, 0.0f, pal, &poses);
        f32 max_err = 0.0f;
        for (usize ji = 0; ji < asset.skeleton.joints.size(); ++ji) {
            for (usize c = 0; c < 4; ++c) {
                for (usize r = 0; r < 4; ++r) {
                    max_err = std::max(max_err, std::abs(pal[ji].cols[c][r] - (c == r ? 1.0f : 0.0f)));
                }
            }
        }
        test::expect_true(max_err < 1e-4f);

        // Stand 下双手位于肩外侧（左臂 -X，右臂 +X），绝不内扣穿入躯干
        const auto* stand = find_clip(asset, "Stand");
        test::require_true(stand != nullptr);
        evaluate_animation_ex(asset.skeleton, *stand, 0.0f, pal, &poses);
        test::expect_true(poses[static_cast<usize>(hand_l)].cols[3].x < poses[static_cast<usize>(ua_l)].cols[3].x - 0.04f);
        test::expect_true(poses[static_cast<usize>(hand_r)].cols[3].x > poses[static_cast<usize>(ua_r)].cols[3].x + 0.04f);

        // Walk 必须包含小腿、脚与前臂通道；周期内双臂外展不穿模，膝盖明显后屈，前摆屈肘向前
        const auto* walk = find_clip(asset, "Walk");
        test::require_true(walk != nullptr);
        auto has_ch = [&](i32 jid) {
            for (const auto& ch : walk->channels) {
                if (ch.joint_index == static_cast<u32>(jid)) return true;
            }
            return false;
        };
        test::expect_true(has_ch(shin_l) && has_ch(shin_r));
        test::expect_true(has_ch(foot_l) && has_ch(foot_r));
        test::expect_true(has_ch(fa_l) && has_ch(fa_r));

        f32 max_knee_back_l = 0.0f;
        f32 max_hand_fwd_l = 0.0f;
        f32 min_hand_out_l = 999.0f;
        f32 min_hand_out_r = 999.0f;
        for (int s = 0; s < 16; ++s) {
            const f32 t = walk->duration * (static_cast<f32>(s) / 16.0f);
            evaluate_animation_ex(asset.skeleton, *walk, t, pal, &poses);
            const auto p_ual = poses[static_cast<usize>(ua_l)].cols[3].xyz();
            const auto p_uar = poses[static_cast<usize>(ua_r)].cols[3].xyz();
            const auto p_hdl = poses[static_cast<usize>(hand_l)].cols[3].xyz();
            const auto p_hdr = poses[static_cast<usize>(hand_r)].cols[3].xyz();
            min_hand_out_l = std::min(min_hand_out_l, p_ual.x - p_hdl.x);
            min_hand_out_r = std::min(min_hand_out_r, p_hdr.x - p_uar.x);
            max_hand_fwd_l = std::max(max_hand_fwd_l, p_ual.z - p_hdl.z);
            const auto thigh_dir = math::normalize_safe(
                poses[static_cast<usize>(shin_l)].cols[3].xyz() - poses[static_cast<usize>(thigh_l)].cols[3].xyz(),
                -math::Vec3::up());
            const auto shin_dir = math::normalize_safe(
                poses[static_cast<usize>(foot_l)].cols[3].xyz() - poses[static_cast<usize>(shin_l)].cols[3].xyz(),
                -math::Vec3::up());
            // 膝盖向后屈曲：小腿方向相对于大腿方向更朝 +Z（背后）
            max_knee_back_l = std::max(max_knee_back_l, shin_dir.z - thigh_dir.z);
        }
        test::expect_true(min_hand_out_l > 0.04f);
        test::expect_true(min_hand_out_r > 0.04f);
        test::expect_true(max_hand_fwd_l > 0.12f);
        test::expect_true(max_knee_back_l > 0.4f);

        // 胸腔前倾时，重挂后的肩关节必须跟随移动（不再脱离胸腔固定在 hips 上）
        AnimationClip bend_chest{.name = "BendChest", .duration = 1.0f};
        AnimationChannel ch{};
        ch.joint_index = static_cast<u32>(chest);
        ch.rot_times = {0.0f, 1.0f};
        const auto q_tilt = (asset.skeleton.joints[static_cast<usize>(chest)].rest_local.rotation *
            math::Quat::from_euler_xyz({math::to_radians(-30.0f), 0.0f, 0.0f})).normalize();
        ch.rotations = {q_tilt, q_tilt};
        bend_chest.channels.push_back(std::move(ch));
        std::array<math::Mat4, kMaxSkinJoints> rest_poses{};
        evaluate_animation_ex(asset.skeleton, {}, 0.0f, pal, &rest_poses);
        evaluate_animation_ex(asset.skeleton, bend_chest, 0.0f, pal, &poses);
        const f32 ua_move = math::length(
            poses[static_cast<usize>(ua_l)].cols[3].xyz() - rest_poses[static_cast<usize>(ua_l)].cols[3].xyz());
        test::expect_true(ua_move > 0.04f);
        (void)find_joint;
    }
}};

const test::TestRegistrar kPhase28HumanoidAndFsm{"phase28", "phase28_humanoid_and_locomotion_fsm", [] {
    auto asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
    test::expect_eq(asset->skeleton.joints.size(), usize{13});
    test::expect_eq(asset->clips.size(), usize{7});
    test::expect_true(asset->bounds.is_valid());
    test::expect_near(asset->bounds.min.y, 0.0, 1e-3);

    // 验证静息姿态下全部 13 根骨骼 global * inverse_bind_matrix 近似单位矩阵
    std::array<math::Mat4, kMaxSkinJoints> bind_pal{};
    AnimationClip empty_clip{.name = "Empty", .duration = 1.0f};
    evaluate_animation(asset->skeleton, empty_clip, 0.0f, bind_pal);
    f32 max_err = 0.0f;
    for (usize ji = 0; ji < asset->skeleton.joints.size(); ++ji) {
        for (usize col = 0; col < 4; ++col) {
            for (usize row = 0; row < 4; ++row) {
                const f32 expected = (col == row) ? 1.0f : 0.0f;
                max_err = std::max(max_err, std::abs(bind_pal[ji].cols[col][row] - expected));
            }
        }
    }
    test::expect_true(max_err < 1e-3f);

    const auto bindings = resolve_locomotion_clips(*asset);
    test::expect_eq(bindings.idle_clip, usize{0});
    test::expect_true(bindings.has_walk && bindings.walk_clip == usize{1});
    test::expect_true(bindings.has_run && bindings.run_clip == usize{2});
    test::expect_true(bindings.has_jump && bindings.jump_clip == usize{3});
    test::expect_true(bindings.has_attack && bindings.attack_clip == usize{4});
    test::expect_eq(resolve_socket_bone_name(*asset), std::string{"RightHand"});

    AnimatorComponent anim{};
    anim.asset = asset;
    configure_locomotion_state_machine(anim, bindings, 0.2f, 3.6f);
    test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Idle"});

    // 速度阈值驱动 Idle -> Walk -> Run -> Idle
    anim.state_machine.set_float("speed", 2.0f);
    advance_animator(anim, 0.05f);
    test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Walk"});
    test::expect_true(anim.blending);

    anim.state_machine.set_float("speed", 5.2f);
    advance_animator(anim, 0.05f);
    test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Run"});

    anim.state_machine.set_float("speed", 0.0f);
    advance_animator(anim, 0.05f);
    test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Idle"});

    // Attack 触发并在非循环播完后经 OnClipFinished 自动回归 Idle
    anim.state_machine.fire_trigger("attack");
    advance_animator(anim, 0.05f);
    test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Attack"});
    for (int i = 0; i < 16; ++i) {
        advance_animator(anim, 0.05f);
    }
    test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Idle"});
}};

const test::TestRegistrar kPhase28CharController{"phase28", "phase28_character_controller_physics_and_animation", [] {
    physics::PhysicsWorld phys;
    phys.create_body({
        .type = physics::BodyType::Static,
        .shape = physics::ColliderShape::make_box({15.0f, 0.5f, 15.0f}),
        .position = {0.0f, -0.5f, 0.0f},
    });
    phys.create_body({
        .type = physics::BodyType::Static,
        .shape = physics::ColliderShape::make_box({4.0f, 2.0f, 0.5f}),
        .position = {0.0f, 2.0f, -5.5f},
    });

    TransformComponent tf{};
    tf.set_position({0.0f, 0.05f, 0.0f});
    CharacterControllerComponent cc{};
    cc.control_mode = CharacterControlMode::ActionOrbit;
    cc.gravity_scale = 1.0f;
    cc.air_control = 0.35f;
    cc.walk_speed = 2.6f;
    cc.run_speed = 5.8f;
    cc.jump_speed = 6.2f;

    AnimatorComponent anim{};
    anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
    configure_locomotion_state_machine(anim, resolve_locomotion_clips(*anim.asset), cc.walk_threshold, cc.run_threshold);

    constexpr f32 kDt = 1.0f / 60.0f;
    // 先落稳在地面
    for (int i = 0; i < 15; ++i) {
        step_character_controller(tf, cc, &anim, phys, kDt);
        advance_animator(anim, kDt);
    }
    test::expect_true(cc.grounded);
    test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Idle"});

    // 步行前进
    cc.move_input = {0.0f, 1.0f};
    cc.sprint_requested = false;
    for (int i = 0; i < 20; ++i) {
        step_character_controller(tf, cc, &anim, phys, kDt);
        advance_animator(anim, kDt);
    }
    test::expect_true(tf.local.position.z < -0.2f);
    test::expect_true(cc.horizontal_speed > 1.5f);
    test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Walk"});

    // 奔跑加速（在开阔区验证高速与 Run 状态）
    cc.sprint_requested = true;
    for (int i = 0; i < 30; ++i) {
        step_character_controller(tf, cc, &anim, phys, kDt);
        advance_animator(anim, kDt);
    }
    test::expect_true(cc.horizontal_speed > 4.0f);
    test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Run"});

    // 继续奔跑撞击北侧墙体（墙面 z=-5.0），验证胶囊体被阻挡无法穿越
    for (int i = 0; i < 40; ++i) {
        step_character_controller(tf, cc, &anim, phys, kDt);
        advance_animator(anim, kDt);
    }
    test::expect_true(tf.local.position.z > -4.70f);

    // 跳跃并切换至 Jump 状态
    cc.move_input = {0.0f, 0.0f};
    cc.jump_requested = true;
    step_character_controller(tf, cc, &anim, phys, kDt);
    advance_animator(anim, kDt);
    test::expect_false(cc.grounded);
    test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Jump"});
}};

const test::TestRegistrar kJumpInterpolation{"phase28", "running_jump_render_interpolation", [] {
    CharacterControllerComponent cc{};
    const math::Vec3 from{0.0f, 0.0f, 2.0f};
    const math::Vec3 to{0.04f, 0.13f, 1.9f};
    cc.sample_height(from.y, to.y, false, 1.0f / 60.0f);
    cc.sample_horizontal(from, to);
    TransformComponent tf{};
    tf.world_matrix = math::Mat4::translation(to);
    for (const float alpha : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        tf.render_offset_xz = cc.horizontal_offset(to, alpha);
        tf.render_offset_y = cc.height_offset(to.y, alpha);
        test::expect_near(math::length(tf.render_matrix()[3].xyz() - math::lerp(from, to, alpha)), 0.0, 1e-5);
    }
    test::expect_true(cc.horizontal_offset({12, to.y, to.z}, 0.5f) == math::Vec2::zero());
}};

const test::TestRegistrar kMultipartHero{"phase28", "multipart_hero_render_interpolation", [] {
    Scene scene;
    const math::Vec3 from{0, 0, 2};
    const math::Vec3 to{0.04f, 0.13f, 1.9f};
    const auto hero = scene.spawn("Hero").with_position(to).with_scale(math::Vec3{0.01f}).entity();
    const auto body = scene.spawn("Body").with_parent(hero).entity();
    const auto head = scene.spawn("Head").with_parent(body).with_position({0, 160, 0}).entity();
    const auto hair = scene.spawn("Hair").with_parent(hero).with_position({0, 160, 0}).entity();
    auto& cc = scene.world().emplace<CharacterControllerComponent>(hero, CharacterControllerComponent{});
    cc.sample_height(from.y, to.y, false, 1.0f / 60.0f);
    cc.sample_horizontal(from, to);
    const auto transform = [&](ecs::Entity e) -> const TransformComponent& {
        return scene.world().get<TransformComponent>(e);
    };
    const math::Vec3 height{0, 1.6f, 0};
    for (const f32 alpha : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        scene.update_render_transforms(alpha);
        scene.update_transforms(); // 暂停或挂点刷新不能重复叠加偏移
        const auto expected = math::lerp(from, to, alpha);
        test::expect_near(math::length(transform(body).render_matrix()[3].xyz() - expected), 0.0, 1e-5);
        for (auto e : {head, hair}) {
            test::expect_near(math::length(transform(e).render_matrix()[3].xyz() - expected - height), 0.0, 1e-5);
            test::expect_near(math::length(transform(e).world_matrix[3].xyz() - to - height), 0.0, 1e-5);
        }
    }
    scene.update_render_transforms(0.5f);
    scene.detach_parent(body);
    scene.update_transforms();
    test::expect_true(transform(head).render_offset() == math::Vec3::zero());
    test::expect_true(transform(hair).render_offset() == transform(hero).render_offset());
    cc.enabled = false;
    scene.update_render_transforms(0.5f);
    test::expect_true(transform(hair).render_offset() == math::Vec3::zero());
}};

const test::TestRegistrar kSpringArmPreviewToPlay{"phase28", "spring_arm_preview_to_play", [] {
    Scene scene;
    physics::PhysicsWorld phys;
    const auto hero = scene.spawn("Hero").with_position(WowLandmarkLayout::kHeroSpawn).entity();
    const auto camera = scene.spawn("MainCamera").with_camera({.primary = true}).entity();
    scene.update_transforms();
    auto& tf = scene.world().get<TransformComponent>(camera);
    SpringArmCameraComponent arm{};
    apply_wow_camera_preset(arm);
    arm.target_entity = hero;
    arm.pitch_deg = -16.0f;
    arm.arm_length = 7.8f;
    test::require_true(preview_spring_arm_camera(scene.world(), tf, arm));
    const auto preview = tf.local.position;
    for (int frame = 0; frame < 60; ++frame) {
        step_spring_arm_camera(scene.world(), phys, camera, tf, arm, 1.0f / 60.0f);
        test::expect_near(math::length(tf.local.position - preview), 0.0, 1e-5);
    }
    arm.add_zoom_delta(1.0f);
    step_spring_arm_camera(scene.world(), phys, camera, tf, arm, 1.0f / 60.0f);
    test::expect_true(arm.current_arm_length < 7.8f && arm.current_arm_length > arm.arm_length);
}};

const test::TestRegistrar kPhase28SpringArm{"phase28", "phase28_spring_arm_camera_anti_clipping", [] {
    Scene scene;
    physics::PhysicsWorld phys;

    const auto hero = scene.spawn("Hero").with_position({0.0f, 0.0f, 0.0f}).entity();
    const auto cam = scene.spawn("Cam").with_position({0.0f, 2.0f, 5.0f}).entity();
    auto& cam_tf = scene.world().get<TransformComponent>(cam);

    // 给主角挂上自身刚体，验证弹簧臂忽略目标自身碰撞
    phys.create_body({
        .type = physics::BodyType::Kinematic,
        .shape = physics::ColliderShape::make_capsule(0.35f, 0.55f),
        .position = {0.0f, 0.9f, 0.0f},
        .user_entity = hero,
    });

    SpringArmCameraComponent arm{};
    arm.target_entity = hero;
    arm.target_offset = {0.0f, 1.4f, 0.0f};
    arm.yaw_deg = 0.0f;
    arm.pitch_deg = 0.0f;
    arm.arm_length = 5.0f;
    arm.probe_radius = 0.25f;

    scene.update_transforms();
    step_spring_arm_camera(scene.world(), phys, cam, cam_tf, arm, 1.0f / 60.0f);
    test::expect_false(arm.collision_hit);
    test::expect_near(arm.current_arm_length, 5.0, 1e-3);

    // 在相机后方 z=2.2 放置厚墙（墙面位于 z=1.95），验证探针防穿墙回缩
    phys.create_body({
        .type = physics::BodyType::Static,
        .shape = physics::ColliderShape::make_box({5.0f, 4.0f, 0.25f}),
        .position = {0.0f, 2.0f, 2.2f},
    });
    for (int i = 0; i < 30; ++i) {
        step_spring_arm_camera(scene.world(), phys, cam, cam_tf, arm, 1.0f / 60.0f);
    }
    test::expect_true(arm.collision_hit);
    test::expect_true(arm.current_arm_length < 2.0f);
    test::expect_true(cam_tf.local.position.z < 1.95f);

    // 偏航角应同步回目标角色的 reference_yaw_rad
    scene.world().emplace<CharacterControllerComponent>(hero, CharacterControllerComponent{});
    arm.yaw_deg = 90.0f;
    step_spring_arm_camera(scene.world(), phys, cam, cam_tf, arm, 1.0f / 60.0f);
    const auto& hero_cc = scene.world().get<CharacterControllerComponent>(hero);
    test::expect_near(hero_cc.reference_yaw_rad, math::to_radians(90.0f), 1e-4);
}};

const test::TestRegistrar kPhase28SocketWeapon{"phase28", "phase28_bone_socket_weapon_and_child_vfx_sync", [] {
    Scene scene;
    const auto hero = scene.spawn("Hero").with_position({1.0f, 0.0f, 2.0f}).entity();
    AnimatorComponent anim{};
    anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
    configure_locomotion_state_machine(anim, resolve_locomotion_clips(*anim.asset));
    scene.world().emplace<AnimatorComponent>(hero, std::move(anim));

    const auto weapon = scene.spawn("Blade").entity();
    scene.world().emplace<BoneSocketComponent>(weapon, BoneSocketComponent{
        .target_entity = hero,
        .target_name = "Hero",
        .bone_name = "RightHand",
        .local_offset = {0.0f, -0.25f, 0.1f},
        .enabled = true,
        .follow_rotation = true,
    });
    const auto tip = scene.spawn("BladeTip").with_parent(weapon).with_position({0.0f, 0.6f, 0.0f}).entity();

    scene.update_transforms();
    sync_bone_sockets(scene);
    const math::Vec3 tip_idle = scene.world().get<TransformComponent>(tip).world_matrix.cols[3].xyz();

    // 触发 Attack 动画并推进完整挥砍前半段，剑尖子实体必须同帧跟随显著位移
    auto& hero_anim = scene.world().get<AnimatorComponent>(hero);
    hero_anim.state_machine.fire_trigger("attack");
    f32 max_moved = 0.0f;
    for (int i = 0; i < 24; ++i) {
        advance_animator(hero_anim, 1.0f / 60.0f);
        sync_bone_sockets(scene);
        const math::Vec3 tip_swing = scene.world().get<TransformComponent>(tip).world_matrix.cols[3].xyz();
        max_moved = std::max(max_moved, math::length(tip_swing - tip_idle));
    }
    auto& actor = scene.world().get<TransformComponent>(hero);
    const auto& blade = scene.world().get<TransformComponent>(weapon);
    const auto position = blade.world_matrix[3].xyz();
    actor.render_offset_xz = {0.04f, -0.03f};
    actor.render_offset_y = -0.1f;
    sync_bone_sockets(scene);
    test::expect_true(blade.world_matrix[3].xyz() == position);
    test::expect_true(scene.world().get<TransformComponent>(tip).render_offset() == actor.render_offset());
    test::expect_near(math::length(blade.render_matrix()[3].xyz() - position - math::Vec3{0.04f,-0.1f,-0.03f}), 0.0, 1e-5);
    test::expect_true(max_moved > 0.25f, std::format("Attack 挥砍最大位移过小: {:.4f} m", max_moved));
}};

const test::TestRegistrar kPhase28JsonAndScript{"phase28", "phase28_json_v2_and_script_api_roundtrip", [] {
    auto dev = rhi::create_null_device("NullPhase28Test");
    io::VirtualFileSystem vfs;
    AssetManager assets(*dev, vfs);
    audio::AudioEngine audio_eng;
    test::expect_ok(audio_eng.initialize({.backend = audio::AudioBackend::Null}));

    Scene src;
    const auto hero = src.spawn("Hero").with_position({0.0f, 0.0f, 1.0f}).entity();
    AnimatorComponent anim{};
    anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
    anim.asset_path = "procedural:demo_humanoid";
    configure_locomotion_state_machine(anim, resolve_locomotion_clips(*anim.asset));
    src.world().emplace<AnimatorComponent>(hero, std::move(anim));
    src.world().emplace<CharacterControllerComponent>(hero, CharacterControllerComponent{
        .walk_speed = 3.3f,
        .run_speed = 6.6f,
        .jump_speed = 7.1f,
    });
    const auto cam = src.spawn("MainCam").with_camera({.primary = true}).entity();
    src.world().emplace<SpringArmCameraComponent>(cam, SpringArmCameraComponent{
        .target_name = "Hero",
        .yaw_deg = 35.0f,
        .pitch_deg = -18.0f,
        .arm_length = 4.8f,
    });

    const std::string json_text = io::dump_json(src.to_json(), 2);
    auto parsed = io::parse_json(json_text);
    test::require_true(parsed.has_value());

    Scene dst;
    test::expect_ok(dst.from_json(*parsed, &assets, &audio_eng, &vfs));
    const auto dst_hero = dst.find_by_name("Hero");
    const auto dst_cam = dst.find_by_name("MainCam");
    test::require_true(dst_hero.is_valid() && dst_cam.is_valid());

    const auto* dst_cc = dst.world().try_get<CharacterControllerComponent>(dst_hero);
    const auto* dst_anim = dst.world().try_get<AnimatorComponent>(dst_hero);
    const auto* dst_arm = dst.world().try_get<SpringArmCameraComponent>(dst_cam);
    test::require_true(dst_cc != nullptr && dst_anim != nullptr && dst_arm != nullptr);
    test::expect_near(dst_cc->walk_speed, 3.3, 1e-4);
    test::expect_near(dst_cc->run_speed, 6.6, 1e-4);
    test::expect_eq(dst_anim->asset->skeleton.joints.size(), usize{13});
    test::expect_eq(dst_anim->state_machine.current_state_name(), std::string_view{"Idle"});
    test::expect_eq(dst_arm->target_name, std::string{"Hero"});
    test::expect_near(dst_arm->arm_length, 4.8, 1e-4);

    // 验证 Phase 28 脚本 API 与 LuaLS 补全生成
    script::ScriptEngine scripts;
    test::require_true(scripts.initialize().has_value());
    test::require_true(bind_engine_script_api(scripts, {.scene = &dst}).has_value());

    const std::string lua_code = std::format(R"(
        g_set_ok = vx_char_set_input({}, 0.5, 1.0, true, false)
        g_grounded = vx_char_is_grounded({})
        g_speed = vx_char_get_speed({})
        g_float_ok = vx_anim_set_float({}, "speed", 4.5)
        g_state = vx_anim_get_state({})
        g_arm_ok = vx_spring_arm_set_angles({}, 60.0, -22.0)
        g_arm_dist = vx_spring_arm_get_distance({})
    )", dst_hero.raw(), dst_hero.raw(), dst_hero.raw(), dst_hero.raw(), dst_hero.raw(),
        dst_cam.raw(), dst_cam.raw());
    test::require_true(scripts.execute(lua_code).has_value());
    test::expect_true(*scripts.get_global_bool("g_set_ok"));
    test::expect_true(*scripts.get_global_bool("g_float_ok"));
    test::expect_true(*scripts.get_global_bool("g_arm_ok"));
    test::expect_eq(*scripts.get_global_string("g_state"), std::string{"Idle"});
    test::expect_near(*scripts.get_global_number("g_arm_dist"), 4.8, 1e-3);

    const std::string meta = generate_luals_definitions(scripts);
    test::expect_true(meta.find("function vx_anim_set_float(") != std::string::npos);
    test::expect_true(meta.find("function vx_char_set_input(") != std::string::npos);
    test::expect_true(meta.find("function vx_spring_arm_set_angles(") != std::string::npos);
}};

const test::TestRegistrar kPhase28ScaledFloorAndRb{"phase28", "phase28_scaled_floor_and_same_entity_rigidbody", [] {
    class ScaledFloorApp final : public Application {
    public:
        ecs::Entity hero{ecs::Entity::invalid()};
        ecs::Entity hybrid{ecs::Entity::invalid()};

    protected:
        Status on_init() override {
            // 复现编辑器缩放地板配置：缩放 22x1x22 配局部单位盒碰撞体 {0.5, 0.5, 0.5}
            const auto floor_e = scene().spawn("Floor")
                                     .with_position({0.0f, -0.5f, 0.0f})
                                     .with_scale({22.0f, 1.0f, 22.0f})
                                     .entity();
            scene().world().emplace<RigidBodyComponent>(floor_e, RigidBodyComponent{
                .body_type = physics::BodyType::Static,
                .shape = physics::ColliderShape::make_box({0.5f, 0.5f, 0.5f}),
                .mass = 0.0f,
            });

            // 实体 1：主角出生在 {0, 0.02, 2.2}（超出未缩放 1x1 范围）
            hero = scene().spawn("Hero").with_position({0.0f, 0.02f, 2.2f}).entity();
            scene().world().emplace<CharacterControllerComponent>(hero, CharacterControllerComponent{
                .accept_input = false,
            });

            // 实体 2：同时挂载动态 RigidBody 与 CharacterController，出生在 {-3.6, 0.5, -2.0}
            hybrid = scene().spawn("HybridChar").with_position({-3.6f, 0.5f, -2.0f}).entity();
            scene().world().emplace<RigidBodyComponent>(hybrid, RigidBodyComponent{
                .body_type = physics::BodyType::Dynamic,
                .shape = physics::ColliderShape::make_box({0.4f, 0.9f, 0.4f}),
                .mass = 1.0f,
            });
            scene().world().emplace<CharacterControllerComponent>(hybrid, CharacterControllerComponent{
                .accept_input = false,
            });
            return ok();
        }
    };

    ScaledFloorApp app;
    EngineConfig cfg{};
    cfg.app_name = "Phase28ScaledFloorTest";
    cfg.headless = true;
    cfg.backend = RendererBackend::Null;
    cfg.enable_ui = false;
    cfg.enable_hot_reload = false;
    test::require_true(app.initialize(cfg).has_value());

    for (int i = 0; i < 60; ++i) {
        test::require_true(app.step_frame().has_value());
    }

    ecs::World& w = app.scene().world();
    const auto& hero_tf = w.get<TransformComponent>(app.hero);
    const auto& hero_cc = w.get<CharacterControllerComponent>(app.hero);
    test::expect_true(hero_cc.grounded);
    test::expect_near(hero_tf.local.position.y, 0.0f, 0.08f);

    const auto& hybrid_tf = w.get<TransformComponent>(app.hybrid);
    const auto& hybrid_cc = w.get<CharacterControllerComponent>(app.hybrid);
    test::expect_true(hybrid_cc.grounded);
    test::expect_near(hybrid_tf.local.position.y, 0.0f, 0.08f);
    test::expect_near(hybrid_tf.local.position.x, -3.6f, 0.08f);
    test::expect_near(hybrid_tf.local.position.z, -2.0f, 0.08f);

    app.shutdown();
}};

const test::TestRegistrar kPhase28IndependentSetup{"phase28", "phase28_independent_setup_and_custom_clips", [] {
    // 1. 自定义动作槽位覆写 + apply_character_locomotion()
    auto asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
    CharacterControllerComponent cc{};
    cc.idle_clip_name = "Walk";    // 故意覆写为 Walk 验证精确/大小写覆写生效
    cc.walk_clip_name = "run";     // 小写测试忽略大小写匹配
    cc.run_clip_name = "Attack";
    cc.jump_clip_name = "Stand";
    cc.attack_clip_name = "Jump";
    cc.walk_threshold = 0.5f;
    cc.run_threshold = 4.0f;

    const auto binds = resolve_locomotion_clips(*asset, cc);
    test::expect_eq(binds.idle_clip, usize{1});
    test::expect_eq(binds.walk_clip, usize{2});
    test::expect_eq(binds.run_clip, usize{4});
    test::expect_eq(binds.jump_clip, usize{0});
    test::expect_eq(binds.attack_clip, usize{3});

    AnimatorComponent anim{};
    anim.asset = asset;
    apply_character_locomotion(anim, cc);
    test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Idle"});
    test::expect_eq(anim.clip_index, usize{1});

    // 2. step_character_controller 在状态机为空时应自动懒初始化
    physics::PhysicsWorld phys;
    phys.create_body({
        .type = physics::BodyType::Static,
        .shape = physics::ColliderShape::make_box({10.0f, 0.5f, 10.0f}),
        .position = {0.0f, -0.5f, 0.0f},
    });
    TransformComponent lazy_tf{};
    lazy_tf.set_position({0.0f, 0.02f, 0.0f});
    AnimatorComponent lazy_anim{};
    lazy_anim.asset = asset;
    CharacterControllerComponent lazy_cc{};
    step_character_controller(lazy_tf, lazy_cc, &lazy_anim, phys, 1.0f / 60.0f);
    test::expect_true(!lazy_anim.state_machine.states.empty());
    test::expect_eq(lazy_anim.state_machine.current_state_name(), std::string_view{"Idle"});

    // 3. fit_capsule_to_bounds 包围盒与缩放拟合
    CharacterControllerComponent fit_cc{};
    const bool fitted = fit_capsule_to_bounds(fit_cc, asset->bounds, {1.5f, 1.2f, 1.5f});
    test::expect_true(fitted);
    test::expect_true(fit_cc.capsule_radius >= 0.15f && fit_cc.capsule_radius <= 1.5f);
    test::expect_true(fit_cc.capsule_half_height >= 0.15f && fit_cc.capsule_half_height <= 2.5f);

    // 4. 弹簧臂 target_name 修改后自动重绑 + preview_spring_arm_camera 编辑态预览
    Scene scene;
    const auto hero_a = scene.spawn("HeroA").with_position({0.0f, 0.0f, 0.0f}).entity();
    const auto hero_b = scene.spawn("HeroB").with_position({6.0f, 0.0f, 0.0f}).entity();
    scene.world().emplace<CharacterControllerComponent>(hero_b, CharacterControllerComponent{});
    const auto cam_e = scene.spawn("ArmCam").with_camera({.primary = true}).entity();
    auto& cam_tf = scene.world().get<TransformComponent>(cam_e);

    SpringArmCameraComponent arm{};
    arm.target_entity = hero_a;
    arm.target_name = "HeroA";
    arm.arm_length = 4.0f;
    arm.yaw_deg = 0.0f;
    arm.pitch_deg = 0.0f;
    arm.preview_in_editor = false;
    scene.update_transforms();

    test::expect_eq(resolve_spring_arm_target(scene.world(), arm), hero_a);
    arm.target_name = "HeroB";
    test::expect_eq(resolve_spring_arm_target(scene.world(), arm), hero_b);
    test::expect_true(preview_spring_arm_camera(scene.world(), cam_tf, arm));
    test::expect_near(cam_tf.local.position.x, 6.0f, 1e-3f);
    test::expect_near(cam_tf.local.position.z, 4.0f, 1e-3f);

    // 5. sync_bone_sockets target_name 变更后自动切换目标
    AnimatorComponent anim_a{};
    anim_a.asset = asset;
    advance_animator(anim_a, 0.0f);
    scene.world().emplace<AnimatorComponent>(hero_a, std::move(anim_a));
    AnimatorComponent anim_b{};
    anim_b.asset = asset;
    advance_animator(anim_b, 0.0f);
    scene.world().emplace<AnimatorComponent>(hero_b, std::move(anim_b));
    const auto socket_e = scene.spawn("SocketItem").entity();
    scene.world().emplace<BoneSocketComponent>(socket_e, BoneSocketComponent{
        .target_entity = hero_a,
        .target_name = "HeroB",
        .bone_name = "RightHand",
        .enabled = true,
    });
    scene.update_transforms();
    sync_bone_sockets(scene);
    test::expect_eq(scene.world().get<BoneSocketComponent>(socket_e).target_entity, hero_b);
    test::expect_true(scene.world().get<TransformComponent>(socket_e).local.position.x > 5.0f);

    // 6. 自定义 5 槽位动作与 preview_in_editor 的 JSON/预制体往返 + 新反射属性读写
    auto& hero_b_cc = scene.world().get<CharacterControllerComponent>(hero_b);
    hero_b_cc.idle_clip_name = "Walk";
    hero_b_cc.walk_clip_name = "Run";
    hero_b_cc.run_clip_name = "Attack";
    hero_b_cc.jump_clip_name = "Stand";
    hero_b_cc.attack_clip_name = "Jump";
    scene.world().emplace<SpringArmCameraComponent>(cam_e, std::move(arm));

    register_builtin_components();
    test::expect_ok(ReflectInspector::edit_entity_property(scene, hero_b, "CharacterControllerComponent", "acceleration", "33.5"));
    test::expect_ok(ReflectInspector::edit_entity_property(scene, hero_b, "CharacterControllerComponent", "idle_clip_name", "Walk"));
    test::expect_ok(ReflectInspector::edit_entity_property(scene, cam_e, "SpringArmCameraComponent", "mouse_sensitivity", "0.27"));
    test::expect_near(scene.world().get<CharacterControllerComponent>(hero_b).acceleration, 33.5f, 1e-3f);
    test::expect_near(scene.world().get<SpringArmCameraComponent>(cam_e).mouse_sensitivity, 0.27f, 1e-3f);

    const std::string json_text = io::dump_json(scene.to_json(), 2);
    auto parsed = io::parse_json(json_text);
    test::require_true(parsed.has_value());

    Scene dst;
    test::expect_ok(dst.from_json(*parsed));
    const auto dst_hero = dst.find_by_name("HeroB");
    const auto dst_cam = dst.find_by_name("ArmCam");
    test::require_true(dst_hero.is_valid() && dst_cam.is_valid());
    const auto& dst_cc = dst.world().get<CharacterControllerComponent>(dst_hero);
    test::expect_eq(dst_cc.idle_clip_name, std::string{"Walk"});
    test::expect_eq(dst_cc.walk_clip_name, std::string{"Run"});
    test::expect_eq(dst_cc.run_clip_name, std::string{"Attack"});
    test::expect_eq(dst_cc.jump_clip_name, std::string{"Stand"});
    test::expect_eq(dst_cc.attack_clip_name, std::string{"Jump"});
    test::expect_near(dst_cc.acceleration, 33.5f, 1e-3f);
    const auto& dst_arm = dst.world().get<SpringArmCameraComponent>(dst_cam);
    test::expect_false(dst_arm.preview_in_editor);
    test::expect_near(dst_arm.mouse_sensitivity, 0.27f, 1e-3f);
}};

const test::TestRegistrar kPhase28YawEstimation{"phase28", "phase28_model_yaw_offset_estimation_and_rotation", [] {
    auto make_lr_asset = [](math::Vec3 left_pos, math::Vec3 right_pos, std::string l_name, std::string r_name) {
        SkeletonAsset asset{};
        Joint root{.name = "Root", .parent_index = -1};
        Joint jl{.name = std::move(l_name), .parent_index = 0};
        jl.rest_local.position = left_pos;
        Joint jr{.name = std::move(r_name), .parent_index = 0};
        jr.rest_local.position = right_pos;
        asset.skeleton.joints.push_back(std::move(root));
        asset.skeleton.joints.push_back(std::move(jl));
        asset.skeleton.joints.push_back(std::move(jr));
        return asset;
    };

    // 标准 +Z 前向（右侧 -X、左侧 +X）-> 0°
    test::expect_near(estimate_model_yaw_offset_deg(make_lr_asset({0.4f, 1.0f, 0.0f}, {-0.4f, 1.0f, 0.0f}, "LeftHand", "RightHand")), 0.0, 1e-3);
    // WoW +X 前向（右侧 +Z、左侧 -Z，驼峰命名 bone_HandL / bone_HandR）-> -90°
    test::expect_near(estimate_model_yaw_offset_deg(make_lr_asset({0.0f, 1.0f, -0.45f}, {0.0f, 1.0f, 0.45f}, "bone_HandL", "bone_HandR")), -90.0, 1e-3);
    // 反向 -Z 前向（右侧 +X、左侧 -X）-> 180°
    test::expect_near(estimate_model_yaw_offset_deg(make_lr_asset({-0.4f, 1.0f, 0.0f}, {0.4f, 1.0f, 0.0f}, "hand_l", "hand_r")), 180.0, 1e-3);
    // 左侧 -X 前向（右侧 -Z、左侧 +Z）-> 90°
    test::expect_near(estimate_model_yaw_offset_deg(make_lr_asset({0.0f, 1.0f, 0.4f}, {0.0f, 1.0f, -0.4f}, "bone_EXP_L1_Eye1", "bone_EXP_R1_Eye1")), 90.0, 1e-3);

    // 无对称左右对时回退到 Head -> Eye 方向（朝 +X）-> -90°
    {
        SkeletonAsset face_only{};
        Joint head{.name = "Head", .parent_index = -1};
        head.rest_local.position = {0.0f, 1.7f, 0.0f};
        Joint eye{.name = "EyeCenter", .parent_index = 0};
        eye.rest_local.position = {0.1f, 0.05f, 0.0f};
        face_only.skeleton.joints.push_back(std::move(head));
        face_only.skeleton.joints.push_back(std::move(eye));
        test::expect_near(estimate_model_yaw_offset_deg(face_only), -90.0, 1e-3);
    }

    // 程序化 13 骨骼人形（LeftHand x=-0.26, RightHand x=+0.26，面朝 -Z）-> 180°
    const auto demo = make_demo_skinned_humanoid();
    test::expect_near(estimate_model_yaw_offset_deg(demo), 180.0, 1e-3);

    // 验证 step_character_controller 在静止与移动下均正确同步 model_yaw_offset_deg = -90°
    physics::PhysicsWorld phys;
    phys.create_body({
        .type = physics::BodyType::Static,
        .shape = physics::ColliderShape::make_box({15.0f, 0.5f, 15.0f}),
        .position = {0.0f, -0.5f, 0.0f},
    });
    TransformComponent tf{};
    tf.set_position({0.0f, 0.05f, 0.0f});
    CharacterControllerComponent cc{};
    cc.control_mode = CharacterControlMode::ActionOrbit;
    cc.gravity_scale = 1.0f;
    cc.air_control = 0.35f;
    cc.model_yaw_offset_deg = -90.0f;
    cc.facing_yaw_rad = math::kPi;
    cc.reference_yaw_rad = 0.0f;
    cc.turn_speed_rad = 30.0f;

    // 静止帧应立即同步旋转，使模型局部前向 (+X) 指向世界 (0, 0, -1)
    step_character_controller(tf, cc, nullptr, phys, 1.0f / 60.0f);
    math::Vec3 fwd = tf.local.rotation.rotate({1.0f, 0.0f, 0.0f});
    test::expect_near(fwd.x, 0.0, 1e-3);
    test::expect_near(fwd.z, -1.0, 1e-3);

    // 向前输入（move_input = {0, 1}, reference_yaw_rad = 0）后仍指向 (0, 0, -1)
    cc.move_input = {0.0f, 1.0f};
    for (int i = 0; i < 10; ++i) {
        step_character_controller(tf, cc, nullptr, phys, 1.0f / 60.0f);
    }
    fwd = tf.local.rotation.rotate({1.0f, 0.0f, 0.0f});
    test::expect_near(fwd.x, 0.0, 1e-3);
    test::expect_near(fwd.z, -1.0, 1e-3);

    // 向右输入（move_input = {1, 0}）充分转向后指向 (+1, 0, 0)
    cc.move_input = {1.0f, 0.0f};
    for (int i = 0; i < 20; ++i) {
        step_character_controller(tf, cc, nullptr, phys, 1.0f / 60.0f);
    }
    fwd = tf.local.rotation.rotate({1.0f, 0.0f, 0.0f});
    test::expect_near(fwd.x, 1.0, 1e-3);
    test::expect_near(fwd.z, 0.0, 1e-3);
}};

const test::TestRegistrar kPhase28WowMmo{"phase28", "phase28_wow_mmo_controller_and_camera", [] {
    constexpr f32 kDt = 1.0f / 60.0f;
    physics::PhysicsWorld phys;
    phys.create_body({
        .type = physics::BodyType::Static,
        .shape = physics::ColliderShape::make_box({40.0f, 0.5f, 40.0f}),
        .position = {0.0f, -0.5f, 0.0f},
    });

    Scene scene;
    const auto hero = scene.spawn("WowHero").with_position({0.0f, 0.0f, 0.0f}).entity();
    // 先创建相机再获取角色变换引用，避免组件池扩容后引用失效。
    const auto cam = scene.spawn("WowCam").with_camera({.primary = true}).entity();
    auto& tf = scene.world().get<TransformComponent>(hero);
    AnimatorComponent anim{};
    anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
    CharacterControllerComponent cc{};
    test::expect_eq(cc.control_mode, CharacterControlMode::WowMmo);
    cc.facing_yaw_rad = math::kPi; // 面朝 -Z
    apply_character_locomotion(anim, cc);
    scene.world().emplace<AnimatorComponent>(hero, std::move(anim));
    scene.world().emplace<CharacterControllerComponent>(hero, cc);

    auto& hero_cc = scene.world().get<CharacterControllerComponent>(hero);
    auto& hero_anim = scene.world().get<AnimatorComponent>(hero);

    // 1. 先落稳接地
    for (int i = 0; i < 10; ++i) {
        step_character_controller(tf, hero_cc, &hero_anim, phys, kDt, hero);
        advance_animator(hero_anim, kDt);
    }
    test::expect_true(hero_cc.grounded);

    // 2. 验证奔跑速度 7.0 m/s、起跳高度 ~1.64 m、腾空时间 ~0.825 s、水平跳距 ~5.78 m
    hero_cc.move_input = {0.0f, 1.0f};
    for (int i = 0; i < 15; ++i) {
        step_character_controller(tf, hero_cc, &hero_anim, phys, kDt, hero);
        advance_animator(hero_anim, kDt);
    }
    test::expect_near(hero_cc.horizontal_speed, 7.0, 0.05);
    test::expect_eq(hero_anim.state_machine.current_state_name(), std::string_view{"Run"});

    const f32 jump_start_z = tf.local.position.z;
    hero_cc.jump_requested = true;
    step_character_controller(tf, hero_cc, &hero_anim, phys, kDt, hero);
    advance_animator(hero_anim, kDt);
    test::expect_false(hero_cc.grounded);

    // 空中松开移动键并向左 A/D 转向，验证惯性锁定（朝向改变但水平速度保持）
    hero_cc.move_input = {0.0f, 0.0f};
    hero_cc.turn_input = 1.0f;
    const f32 launch_yaw = hero_cc.facing_yaw_rad;
    for (int i = 0; i < 100 && !hero_cc.grounded; ++i) {
        step_character_controller(tf, hero_cc, &hero_anim, phys, kDt, hero);
        advance_animator(hero_anim, kDt);
    }
    test::expect_true(hero_cc.grounded);
    test::expect_true(hero_cc.facing_yaw_rad != launch_yaw);
    test::expect_true(hero_cc.last_jump_peak_height >= 1.60f && hero_cc.last_jump_peak_height <= 1.68f,
                      std::format("WoW 跳高超出范围: {:.4f} m", hero_cc.last_jump_peak_height));
    test::expect_true(hero_cc.last_air_duration >= 0.80f && hero_cc.last_air_duration <= 0.86f,
                      std::format("WoW 腾空时间超出范围: {:.4f} s", hero_cc.last_air_duration));
    const f32 jump_dist = std::abs(tf.local.position.z - jump_start_z);
    test::expect_true(jump_dist >= 5.50f && jump_dist <= 6.05f,
                      std::format("WoW 奔跑跳距超出范围: {:.4f} m", jump_dist));

    // 3. 验证步行切换 2.5 m/s、倒退 4.5 m/s（不转身且进入 WalkBack）
    hero_cc.turn_input = 0.0f;
    hero_cc.facing_yaw_rad = math::kPi;
    hero_cc.walk_toggle = true;
    hero_cc.move_input = {0.0f, 1.0f};
    for (int i = 0; i < 15; ++i) {
        step_character_controller(tf, hero_cc, &hero_anim, phys, kDt, hero);
        advance_animator(hero_anim, kDt);
    }
    test::expect_near(hero_cc.horizontal_speed, 2.5, 0.05);
    test::expect_eq(hero_anim.state_machine.current_state_name(), std::string_view{"Walk"});

    hero_cc.walk_toggle = false;
    hero_cc.move_input = {0.0f, -1.0f};
    const f32 back_yaw_before = hero_cc.facing_yaw_rad;
    for (int i = 0; i < 20; ++i) {
        step_character_controller(tf, hero_cc, &hero_anim, phys, kDt, hero);
        advance_animator(hero_anim, kDt);
    }
    test::expect_near(hero_cc.horizontal_speed, 4.5, 0.05);
    test::expect_near(hero_cc.facing_yaw_rad, back_yaw_before, 1e-4);
    test::expect_true(hero_cc.moving_backward);
    test::expect_eq(hero_anim.state_machine.current_state_name(), std::string_view{"WalkBack"});

    // 4. 验证 A/D 180°/s 原地转向与弹簧臂联动（左键环绕 / 自动回正 / 右键转向）
    auto& cam_tf = scene.world().get<TransformComponent>(cam);
    SpringArmCameraComponent arm{};
    arm.target_entity = hero;
    arm.target_name = "WowHero";
    arm.yaw_deg = 0.0f;
    scene.update_transforms();
    step_spring_arm_camera(scene.world(), phys, cam, cam_tf, arm, kDt);

    hero_cc.move_input = {0.0f, 0.0f};
    hero_cc.turn_input = -1.0f; // 向右转 0.5s -> 90°
    for (int i = 0; i < 30; ++i) {
        step_character_controller(tf, hero_cc, &hero_anim, phys, kDt, hero);
        scene.update_transforms();
        step_spring_arm_camera(scene.world(), phys, cam, cam_tf, arm, kDt);
    }
    test::expect_near(math::to_degrees(hero_cc.facing_yaw_rad), 90.0, 2.0);
    test::expect_near(arm.yaw_deg, -90.0, 2.0);

    // 左键环绕不转角色
    hero_cc.turn_input = 0.0f;
    arm.orbit_dragging = true;
    arm.add_look_delta(60.0f, 0.0f);
    const f32 yaw_before_orbit = hero_cc.facing_yaw_rad;
    step_spring_arm_camera(scene.world(), phys, cam, cam_tf, arm, kDt);
    test::expect_near(hero_cc.facing_yaw_rad, yaw_before_orbit, 1e-4);
    test::expect_true(arm.user_orbit_offset_active);

    // 松开左键并移动 -> 相机平滑自动回正至角色正后方 (-90°)
    arm.orbit_dragging = false;
    hero_cc.horizontal_speed = 7.0f;
    for (int i = 0; i < 60; ++i) {
        step_spring_arm_camera(scene.world(), phys, cam, cam_tf, arm, kDt);
    }
    test::expect_near(arm.yaw_deg, -90.0, 2.0);

    // 右键转向立即同步角色面向
    arm.steer_dragging = true;
    arm.yaw_deg = 0.0f;
    step_spring_arm_camera(scene.world(), phys, cam, cam_tf, arm, kDt);
    test::expect_near(std::abs(hero_cc.facing_yaw_rad), math::kPi, 1e-3);

    // 5. 验证 WoW 新增字段 JSON 往返序列化
    scene.world().emplace<SpringArmCameraComponent>(cam, arm);
    const std::string json_text = io::dump_json(scene.to_json(), 2);
    auto parsed = io::parse_json(json_text);
    test::require_true(parsed.has_value());
    Scene dst;
    test::expect_ok(dst.from_json(*parsed));
    const auto dst_h = dst.find_by_name("WowHero");
    const auto dst_c = dst.find_by_name("WowCam");
    test::require_true(dst_h.is_valid() && dst_c.is_valid());
    const auto& dst_cc = dst.world().get<CharacterControllerComponent>(dst_h);
    test::expect_eq(dst_cc.control_mode, CharacterControlMode::WowMmo);
    test::expect_near(dst_cc.run_speed, 7.0, 1e-4);
    test::expect_near(dst_cc.backward_speed, 4.5, 1e-4);
    test::expect_near(dst_cc.gravity_scale, 1.9665, 1e-4);
    test::expect_near(dst_cc.key_turn_speed_deg, 180.0, 1e-4);
    test::expect_true(dst_cc.lock_air_momentum);
    const auto& dst_arm = dst.world().get<SpringArmCameraComponent>(dst_c);
    test::expect_true(dst_arm.wow_camera_mode);
    test::expect_true(dst_arm.auto_follow_behind);
    test::expect_near(dst_arm.auto_follow_speed, 6.5, 1e-4);
    test::expect_near(dst_arm.zoom_smooth_speed, 14.0, 1e-4);
}};

// 辅助：构建最小化 GLB 文件（JSON + BIN）
std::vector<byte> pack_test_glb(std::string json_str, std::vector<byte> bin_data) {
    while (json_str.size() % 4u != 0u) json_str.push_back(' ');
    while (bin_data.size() % 4u != 0u) bin_data.push_back(byte{0});
    const u32 total_len = static_cast<u32>(12u + 8u + json_str.size() + 8u + bin_data.size());
    std::vector<byte> out;
    out.reserve(total_len);
    auto push_u32 = [&](u32 v) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<byte>((v >> (i * 8)) & 0xFFu));
    };
    push_u32(0x46546C67u);
    push_u32(2u);
    push_u32(total_len);
    push_u32(static_cast<u32>(json_str.size()));
    push_u32(0x4E4F534Au);
    for (char c : json_str) out.push_back(static_cast<byte>(c));
    push_u32(static_cast<u32>(bin_data.size()));
    push_u32(0x004E4942u);
    out.insert(out.end(), bin_data.begin(), bin_data.end());
    return out;
}

const test::TestRegistrar kExternalMocapRetarget{"phase28", "external_mocap_retarget_and_library", [] {
    // 构造无 mesh、仅含人形节点与 1.0s 动画（刻意放大 2 倍身高并旋转朝向）的合成动捕 GLB
    std::vector<byte> bin;
    auto push_f32 = [&](f32 v) {
        u32 u = std::bit_cast<u32>(v);
        for (int i = 0; i < 4; ++i) bin.push_back(static_cast<byte>((u >> (i * 8)) & 0xFFu));
    };
    // acc0: times [0.0, 0.5, 1.0] (offset 0, len 12)
    push_f32(0.0f); push_f32(0.5f); push_f32(1.0f);
    // acc1: hips positions (offset 12, len 36) -> 垂直弹跳 +0.2m（2 倍身高）
    push_f32(0.0f); push_f32(1.84f); push_f32(0.0f);
    push_f32(0.0f); push_f32(2.04f); push_f32(0.0f);
    push_f32(0.0f); push_f32(1.84f); push_f32(2.0f);
    // acc2: left_upper_arm rotations (offset 48, len 48) -> 绕 X 摆动 30°
    const math::Quat q0 = math::Quat::identity();
    const math::Quat q1 = math::Quat::from_axis_angle({1.0f, 0.0f, 0.0f}, math::to_radians(30.0f));
    for (const auto& q : {q0, q1, q0}) {
        push_f32(q.x); push_f32(q.y); push_f32(q.z); push_f32(q.w);
    }

    const std::string json = std::format(R"({{
        "asset": {{"version": "2.0"}},
        "buffers": [{{"byteLength": {}}}],
        "bufferViews": [
            {{"buffer": 0, "byteOffset": 0, "byteLength": 12}},
            {{"buffer": 0, "byteOffset": 12, "byteLength": 36}},
            {{"buffer": 0, "byteOffset": 48, "byteLength": 48}}
        ],
        "accessors": [
            {{"bufferView": 0, "componentType": 5126, "count": 3, "type": "SCALAR", "min": [0.0], "max": [1.0]}},
            {{"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"}},
            {{"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC4"}}
        ],
        "nodes": [
            {{"name": "mixamorig:Hips", "translation": [0, 1.84, 0], "children": [1, 4, 5]}},
            {{"name": "mixamorig:Spine", "translation": [0, 0.4, 0], "children": [2, 3]}},
            {{"name": "mixamorig:LeftArm", "translation": [-0.36, 0.8, 0]}},
            {{"name": "mixamorig:RightArm", "translation": [0.36, 0.8, 0]}},
            {{"name": "mixamorig:LeftUpLeg", "translation": [-0.2, 0, 0]}},
            {{"name": "mixamorig:RightUpLeg", "translation": [0.2, 0, 0]}}
        ],
        "animations": [{{
            "name": "MocapStep",
            "samplers": [
                {{"input": 0, "output": 1}},
                {{"input": 0, "output": 2}}
            ],
            "channels": [
                {{"sampler": 0, "target": {{"node": 0, "path": "translation"}}}},
                {{"sampler": 1, "target": {{"node": 2, "path": "rotation"}}}}
            ]
        }}]
    }})", bin.size());

    io::VirtualFileSystem vfs;
    vfs.mount("/assets", std::make_unique<io::MemoryMount>());
    test::expect_ok(vfs.write_bytes("/assets/mocap.glb", pack_test_glb(json, bin)));

    auto lib_res = load_gltf_animation_library(vfs, "/assets/mocap.glb");
    test::require_true(lib_res.has_value());
    test::expect_eq(lib_res->clips.size(), 1u);
    test::expect_eq(lib_res->clips[0].name, std::string{"MocapStep"});

    SkeletonAsset target = make_demo_skinned_humanoid();
    const usize orig_clips = target.clips.size();
    const usize added = retarget_humanoid_clips(*lib_res, target);
    test::expect_eq(added, 1u);
    test::expect_eq(target.clips.size(), orig_clips + 1u);

    // overwrite_existing=false 时不得重复覆盖
    const usize added_again = retarget_humanoid_clips(*lib_res, target, {.overwrite_existing = false});
    test::expect_eq(added_again, 0u);
    const usize overwritten = retarget_humanoid_clips(*lib_res, target, {.overwrite_existing = true});
    test::expect_eq(overwritten, 1u);

    // 目标 Hips 垂直弹跳应按身高比 (~0.92 / 1.84 = 0.5) 缩放到 ~+0.10m
    std::array<math::Mat4, kMaxSkinJoints> pal{}, poses{};
    evaluate_animation_ex(target.skeleton, target.clips.back(), 0.5f, pal, &poses);
    test::expect_near(poses[1].cols[3].y - 0.92f, 0.10, 0.02);
    for (usize i = 0; i < target.skeleton.joints.size(); ++i) {
        test::expect_true(std::isfinite(poses[i].cols[3].x) &&
                          std::isfinite(poses[i].cols[3].y) &&
                          std::isfinite(poses[i].cols[3].z));
    }

    // 验证 retarget_gltf_clips_into 便捷入口
    auto via_path = retarget_gltf_clips_into(vfs, "/assets/mocap.glb", target, {.name_prefix = "Ext_"});
    test::require_true(via_path.has_value());
    test::expect_eq(*via_path, 1u);
    test::expect_eq(target.clips.back().name, std::string{"Ext_MocapStep"});

    Scene scene;
    const auto entity = scene.spawn("MotionHero").entity();
    auto& anim = scene.world().emplace<AnimatorComponent>(entity);
    auto original = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
    anim.asset = original;
    anim.asset_path = "procedural:demo_humanoid";
    auto idx = attach_motion_library(vfs, anim, {"/assets/mocap.glb", false});
    test::require_true(idx.has_value());
    test::expect_true(anim.asset != original);
    test::expect_eq(anim.asset->clips.size(), original->clips.size() + 1);
    const auto& clip = anim.asset->clips[*idx];
    evaluate_animation_ex(anim.asset->skeleton, clip, 0.99999f, pal, &poses);
    const auto end = poses[1].cols[3].xyz();
    test::expect_false(attach_motion_library(vfs, anim, {"/assets/missing.glb", true}).has_value());
    test::expect_false(anim.motion_libraries.front().in_place);
    auto again = attach_motion_library(vfs, anim, {"/assets/mocap.glb", true});
    test::require_true(again && *again == *idx);
    test::expect_eq(anim.motion_libraries.size(), usize{1});
    evaluate_animation_ex(anim.asset->skeleton, anim.asset->clips[*idx], 0.99999f, pal, &poses);
    test::expect_true(math::length(end - poses[1].cols[3].xyz()) > 0.5f);
    const auto fixed = poses[1].cols[3].xyz();
    evaluate_animation_ex(anim.asset->skeleton, anim.asset->clips[*idx], 0.0f, pal, &poses);
    test::expect_near(math::length(fixed - poses[1].cols[3].xyz()), 0.0, 0.001);
    // 骨盆的静止旋转不能把水平运动变成垂直跳动。
    auto rotated = *lib_res;
    rotated.skeleton.joints[0].rest_local.rotation =
        math::Quat::from_axis_angle({1, 0, 0}, math::to_radians(90.0f));
    auto rig = make_demo_skinned_humanoid();
    test::require_true(retarget_humanoid_clips(rotated, rig, {.in_place = true}) == 1);
    evaluate_animation_ex(rig.skeleton, rig.clips.back(), 0.99999f, pal, &poses);
    test::expect_near(math::length(fixed - poses[1].cols[3].xyz()), 0.0, 0.001);

    auto& cc = scene.world().emplace<CharacterControllerComponent>(entity);
    cc.walk_clip_name = anim.asset->clips[*idx].name;
    Scene restored;
    test::expect_ok(restored.from_json(scene.to_json(), nullptr, nullptr, &vfs));
    auto& loaded = restored.world().get<AnimatorComponent>(restored.find_by_name("MotionHero"));
    test::require_true(loaded.motion_libraries.size() == 1 && loaded.motion_libraries.front().in_place);
    loaded.state_machine.set_float("speed", 1.0f);
    advance_animator(loaded, 0.1f);
    test::expect_eq(loaded.asset->clips[loaded.clip_index].name, cc.walk_clip_name);
}};

const test::TestRegistrar kCharacterIk{"phase28", "character_foot_and_look_at_ik", [] {
    // 构造包含小腿/脚踝/颈部/眼球的人形骨架以完整测试 Foot IK 与 Look-At IK
    auto asset = std::make_shared<SkeletonAsset>();
    auto add_j = [&](std::string name, i32 parent, math::Vec3 pos) {
        Joint j{};
        j.name = std::move(name);
        j.parent_index = parent;
        j.rest_local.position = pos;
        const i32 id = static_cast<i32>(asset->skeleton.joints.size());
        asset->skeleton.joints.push_back(std::move(j));
        return id;
    };
    const i32 hips = add_j("Hips", -1, {0.0f, 0.95f, 0.0f});
    const i32 spine = add_j("Spine", hips, {0.0f, 0.25f, 0.0f});
    const i32 neck = add_j("Neck", spine, {0.0f, 0.30f, 0.0f});
    const i32 head = add_j("Head", neck, {0.0f, 0.12f, 0.0f});
    const i32 eye_l = add_j("eye.L", head, {-0.03f, 0.05f, 0.08f});
    const i32 eye_r = add_j("eye.R", head, {0.03f, 0.05f, 0.08f});
    add_j("LeftUpperArm", spine, {-0.20f, 0.22f, 0.0f});
    add_j("RightUpperArm", spine, {0.20f, 0.22f, 0.0f});
    const i32 th_l = add_j("thigh.L", hips, {-0.10f, 0.0f, 0.0f});
    const i32 sh_l = add_j("shin.L", th_l, {0.0f, -0.45f, 0.0f});
    const i32 ft_l = add_j("foot.L", sh_l, {0.0f, -0.45f, 0.0f});
    const i32 th_r = add_j("thigh.R", hips, {0.10f, 0.0f, 0.0f});
    const i32 sh_r = add_j("shin.R", th_r, {0.0f, -0.45f, 0.0f});
    const i32 ft_r = add_j("foot.R", sh_r, {0.0f, -0.45f, 0.0f});
    asset->bounds = {.min = {-0.3f, 0.0f, -0.2f}, .max = {0.3f, 1.75f, 0.2f}};
    asset->clips.push_back(AnimationClip{.name = "Idle", .duration = 1.0f});

    // 左右台阶高度不同：左脚高 (y=+0.08)，右脚低 (y=-0.12)
    physics::PhysicsWorld phys;
    phys.create_body({
        .type = physics::BodyType::Static,
        .shape = physics::ColliderShape::make_box({0.25f, 0.5f, 0.5f}),
        .position = {-0.25f, -0.42f, 0.0f}, // 顶面 y = +0.08
    });
    phys.create_body({
        .type = physics::BodyType::Static,
        .shape = physics::ColliderShape::make_box({0.25f, 0.5f, 0.5f}),
        .position = {0.25f, -0.62f, 0.0f}, // 顶面 y = -0.12
    });

    TransformComponent tf{};
    tf.world_matrix = math::Mat4::identity();
    AnimatorComponent anim{};
    anim.asset = asset;
    anim.foot_ik.enabled = true;
    anim.foot_ik.foot_height_offset = 0.05f;
    anim.foot_ik.smooth_speed = 40.0f;
    anim.look_at_ik.enabled = true;
    anim.look_at_ik.target_world = {1.5f, 2.0f, -2.0f}; // 右前上方目标（该合成骨架面向 -Z）
    anim.look_at_ik.max_yaw_deg = 45.0f;
    anim.look_at_ik.max_pitch_deg = 30.0f;
    anim.look_at_ik.smooth_speed = 40.0f;

    for (int i = 0; i < 30; ++i) {
        advance_animator(anim, 1.0f / 60.0f);
        apply_character_ik(anim, tf, &phys, 1.0f / 60.0f, ecs::Entity::invalid(), true);
    }

    test::expect_true(anim.foot_ik.left_grounded);
    test::expect_true(anim.foot_ik.right_grounded);
    test::expect_true(anim.foot_ik.smoothed_pelvis_offset < -0.05f);
    test::expect_true(anim.global_bone_poses[ft_l].cols[3].y > anim.global_bone_poses[ft_r].cols[3].y + 0.12f);

    // 验证头部与左右眼球均朝右前上方目标偏转，且不超过最大偏航/俯仰角
    const math::Vec3 head_fwd = math::normalize_safe(-anim.global_bone_poses[head].cols[2].xyz(), {0.0f, 0.0f, -1.0f});
    test::expect_true(head_fwd.x > 0.15f);
    test::expect_true(head_fwd.y > 0.05f);
    test::expect_true(std::abs(math::to_degrees(std::atan2(head_fwd.x, -head_fwd.z))) <= 46.0f);
    test::expect_true(std::isfinite(anim.global_bone_poses[eye_l].cols[2].x));
    test::expect_true(std::isfinite(anim.global_bone_poses[eye_r].cols[2].x));

    // 目标移至正后方时权重衰减回正
    anim.look_at_ik.target_world = {0.0f, 1.6f, 4.0f};
    anim.look_at_ik.has_smoothed = false;
    advance_animator(anim, 1.0f / 60.0f);
    apply_character_ik(anim, tf, &phys, 1.0f / 60.0f, ecs::Entity::invalid(), true);
    const math::Vec3 head_back = math::normalize_safe(-anim.global_bone_poses[head].cols[2].xyz(), {0.0f, 0.0f, -1.0f});
    test::expect_near(head_back.z, -1.0, 0.05);
}};

const test::TestRegistrar kDynamicFacialMorph{"phase28", "dynamic_facial_morph_blink_and_expression", [] {
    // 构造带稀疏 BlinkL/BlinkR/SmileL 形态键的最小蒙皮 GLB
    std::vector<byte> bin;
    auto push_f32 = [&](f32 v) {
        u32 u = std::bit_cast<u32>(v);
        for (int i = 0; i < 4; ++i) bin.push_back(static_cast<byte>((u >> (i * 8)) & 0xFFu));
    };
    auto push_u16 = [&](u16 v) {
        bin.push_back(static_cast<byte>(v & 0xFFu));
        bin.push_back(static_cast<byte>((v >> 8) & 0xFFu));
    };
    // acc0: pos 3 verts (offset 0, len 36)
    push_f32(0.0f); push_f32(0.0f); push_f32(0.0f);
    push_f32(1.0f); push_f32(0.0f); push_f32(0.0f);
    push_f32(0.0f); push_f32(1.0f); push_f32(0.0f);
    // acc1: norm 3 verts (offset 36, len 36)
    for (int i = 0; i < 3; ++i) { push_f32(0.0f); push_f32(0.0f); push_f32(1.0f); }
    // acc2: indices u16 x3 (offset 72, len 6, pad to 78 -> 80)
    push_u16(0); push_u16(1); push_u16(2); push_u16(0);
    // acc3: joints u8 x4 x3 (offset 80, len 12)
    for (int i = 0; i < 12; ++i) bin.push_back(byte{0});
    // acc4: weights f32 x4 x3 (offset 92, len 48)
    for (int i = 0; i < 3; ++i) { push_f32(1.0f); push_f32(0.0f); push_f32(0.0f); push_f32(0.0f); }
    // acc5: sparse idx u16 [1] (offset 140, len 4)
    push_u16(1); push_u16(0);
    // acc6: blink delta vec3 (0, -0.1, 0) (offset 144, len 12)
    push_f32(0.0f); push_f32(-0.1f); push_f32(0.0f);
    // acc7: smile delta vec3 (0, 0.2, 0) (offset 156, len 12)
    push_f32(0.0f); push_f32(0.2f); push_f32(0.0f);

    const std::string json = std::format(R"({{
        "asset": {{"version": "2.0"}},
        "scene": 0,
        "scenes": [{{"nodes": [0, 1]}}],
        "buffers": [{{"byteLength": {}}}],
        "bufferViews": [
            {{"buffer": 0, "byteOffset": 0, "byteLength": 36}},
            {{"buffer": 0, "byteOffset": 36, "byteLength": 36}},
            {{"buffer": 0, "byteOffset": 72, "byteLength": 6}},
            {{"buffer": 0, "byteOffset": 80, "byteLength": 12}},
            {{"buffer": 0, "byteOffset": 92, "byteLength": 48}},
            {{"buffer": 0, "byteOffset": 140, "byteLength": 2}},
            {{"buffer": 0, "byteOffset": 144, "byteLength": 12}},
            {{"buffer": 0, "byteOffset": 156, "byteLength": 12}}
        ],
        "accessors": [
            {{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0,0,0], "max": [1,1,0]}},
            {{"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"}},
            {{"bufferView": 2, "componentType": 5123, "count": 3, "type": "SCALAR"}},
            {{"bufferView": 3, "componentType": 5121, "count": 3, "type": "VEC4"}},
            {{"bufferView": 4, "componentType": 5126, "count": 3, "type": "VEC4"}},
            {{"componentType": 5126, "count": 3, "type": "VEC3", "sparse": {{"count": 1, "indices": {{"bufferView": 5, "componentType": 5123}}, "values": {{"bufferView": 6}}}}}},
            {{"componentType": 5126, "count": 3, "type": "VEC3", "sparse": {{"count": 1, "indices": {{"bufferView": 5, "componentType": 5123}}, "values": {{"bufferView": 6}}}}}},
            {{"componentType": 5126, "count": 3, "type": "VEC3", "sparse": {{"count": 1, "indices": {{"bufferView": 5, "componentType": 5123}}, "values": {{"bufferView": 7}}}}}}
        ],
        "skins": [{{"joints": [0]}}],
        "meshes": [{{
            "name": "Face",
            "extras": {{"targetNames": ["facs_bs_EyeBlinkLeft", "facs_bs_EyeBlinkRight", "facs_bs_MouthSmileLeft"]}},
            "primitives": [{{
                "attributes": {{"POSITION": 0, "NORMAL": 1, "JOINTS_0": 3, "WEIGHTS_0": 4}},
                "indices": 2,
                "targets": [{{"POSITION": 5}}, {{"POSITION": 6}}, {{"POSITION": 7}}]
            }}]
        }}],
        "nodes": [
            {{"name": "Head"}},
            {{"name": "FaceMesh", "mesh": 0, "skin": 0}}
        ]
    }})", bin.size());

    io::VirtualFileSystem vfs;
    vfs.mount("/assets", std::make_unique<io::MemoryMount>());
    test::expect_ok(vfs.write_bytes("/assets/face.glb", pack_test_glb(json, bin)));

    auto sk_res = load_gltf_skinned_asset(vfs, "/assets/face.glb");
    test::require_true(sk_res.has_value());
    test::expect_eq(sk_res->morph_targets.size(), 3u);

    AnimatorComponent anim{};
    anim.asset = std::make_shared<SkeletonAsset>(*sk_res);
    anim.facial.auto_blink = true;
    anim.facial.blink_timer = 0.05f;
    anim.facial.blink_duration = 0.20f;

    // 触发眨眼峰值
    advance_animator(anim, 0.06f);
    advance_animator(anim, 0.08f);
    test::expect_true(anim.facial.current_blink_weight > 0.5f);
    test::expect_true(anim.facial.gpu_dirty);
    test::require_true(anim.facial.morphed_vertices.size() >= 3u);
    test::expect_true(anim.facial.morphed_vertices[1].position.y < -0.05f);

    // 眨眼结束回到 0
    anim.facial.gpu_dirty = false;
    advance_animator(anim, 0.20f);
    test::expect_near(anim.facial.current_blink_weight, 0.0, 1e-4);
    test::expect_near(anim.facial.morphed_vertices[1].position.y, 0.0, 1e-4);

    // 微笑表情位移验证与零变化帧不置脏
    anim.facial.auto_blink = false;
    anim.facial.gpu_dirty = false;
    anim.facial.smile = 1.0f;
    update_facial_morphs(anim, 0.016f);
    test::expect_true(anim.facial.gpu_dirty);
    test::expect_near(anim.facial.morphed_vertices[1].position.y, 0.2, 1e-4);

    anim.facial.gpu_dirty = false;
    update_facial_morphs(anim, 0.016f);
    test::expect_false(anim.facial.gpu_dirty);
}};

const test::TestRegistrar kSkinnedModelDiskCache{"phase28", "skinned_model_disk_cache_roundtrip", [] {
    // 构造含骨骼、动画、关键帧、材质贴图与稀疏 Morph Target 的合成 GLB
    std::vector<byte> bin;
    auto push_f32 = [&](f32 v) {
        u32 u = std::bit_cast<u32>(v);
        for (int i = 0; i < 4; ++i) bin.push_back(static_cast<byte>((u >> (i * 8)) & 0xFFu));
    };
    auto push_u16 = [&](u16 v) {
        bin.push_back(static_cast<byte>(v & 0xFFu));
        bin.push_back(static_cast<byte>((v >> 8) & 0xFFu));
    };
    // acc0: pos 3 verts (0, 36)
    push_f32(0.0f); push_f32(0.0f); push_f32(0.0f);
    push_f32(1.0f); push_f32(0.0f); push_f32(0.0f);
    push_f32(0.0f); push_f32(1.0f); push_f32(0.0f);
    // acc1: norm 3 verts (36, 36)
    for (int i = 0; i < 3; ++i) { push_f32(0.0f); push_f32(0.0f); push_f32(1.0f); }
    // acc2: indices u16 x3 (72, 6, pad to 80)
    push_u16(0); push_u16(1); push_u16(2); push_u16(0);
    // acc3: joints u8 x4 x3 (80, 12)
    for (int i = 0; i < 12; ++i) bin.push_back(byte{0});
    // acc4: weights f32 x4 x3 (92, 48)
    for (int i = 0; i < 3; ++i) { push_f32(1.0f); push_f32(0.0f); push_f32(0.0f); push_f32(0.0f); }
    // acc5: times [0, 1] (140, 8)
    push_f32(0.0f); push_f32(1.0f);
    // acc6: translations (148, 24)
    push_f32(0.0f); push_f32(0.0f); push_f32(0.0f);
    push_f32(0.0f); push_f32(0.5f); push_f32(0.0f);
    // acc7: sparse idx u16 [2] (172, 2, pad to 176)
    push_u16(2); push_u16(0);
    // acc8: sparse delta (0, 0.25, 0) (176, 12)
    push_f32(0.0f); push_f32(0.25f); push_f32(0.0f);
    // img0: 2x2 PNG (188, png_bytes.size())
    auto img = make_solid_image(2, 2, {0.2f, 0.6f, 1.0f, 1.0f});
    auto png_res = encode_png(img);
    test::require_true(png_res.has_value());
    const usize img_off = bin.size();
    bin.insert(bin.end(), png_res->begin(), png_res->end());
    const usize img_len = png_res->size();

    const std::string json = std::format(R"({{
        "asset": {{"version": "2.0"}},
        "scene": 0,
        "scenes": [{{"nodes": [0, 1]}}],
        "buffers": [{{"byteLength": {}}}],
        "bufferViews": [
            {{"buffer": 0, "byteOffset": 0, "byteLength": 36}},
            {{"buffer": 0, "byteOffset": 36, "byteLength": 36}},
            {{"buffer": 0, "byteOffset": 72, "byteLength": 6}},
            {{"buffer": 0, "byteOffset": 80, "byteLength": 12}},
            {{"buffer": 0, "byteOffset": 92, "byteLength": 48}},
            {{"buffer": 0, "byteOffset": 140, "byteLength": 8}},
            {{"buffer": 0, "byteOffset": 148, "byteLength": 24}},
            {{"buffer": 0, "byteOffset": 172, "byteLength": 2}},
            {{"buffer": 0, "byteOffset": 176, "byteLength": 12}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}}
        ],
        "accessors": [
            {{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0,0,0], "max": [1,1,0]}},
            {{"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"}},
            {{"bufferView": 2, "componentType": 5123, "count": 3, "type": "SCALAR"}},
            {{"bufferView": 3, "componentType": 5121, "count": 3, "type": "VEC4"}},
            {{"bufferView": 4, "componentType": 5126, "count": 3, "type": "VEC4"}},
            {{"bufferView": 5, "componentType": 5126, "count": 2, "type": "SCALAR", "min": [0], "max": [1]}},
            {{"bufferView": 6, "componentType": 5126, "count": 2, "type": "VEC3"}},
            {{"componentType": 5126, "count": 3, "type": "VEC3", "sparse": {{"count": 1, "indices": {{"bufferView": 7, "componentType": 5123}}, "values": {{"bufferView": 8}}}}}}
        ],
        "images": [{{"bufferView": 9, "mimeType": "image/png"}}],
        "textures": [{{"source": 0}}],
        "materials": [{{"name": "SkinBody", "pbrMetallicRoughness": {{"baseColorTexture": {{"index": 0}}, "metallicFactor": 0.1, "roughnessFactor": 0.4}}}}],
        "skins": [{{"joints": [0]}}],
        "meshes": [{{
            "name": "HeroMesh",
            "extras": {{"targetNames": ["facs_bs_MouthSmileLeft"]}},
            "primitives": [{{
                "attributes": {{"POSITION": 0, "NORMAL": 1, "JOINTS_0": 3, "WEIGHTS_0": 4}},
                "indices": 2,
                "material": 0,
                "targets": [{{"POSITION": 7}}]
            }}]
        }}],
        "nodes": [
            {{"name": "Root"}},
            {{"name": "HeroNode", "mesh": 0, "skin": 0}}
        ],
        "animations": [{{
            "name": "Bounce",
            "samplers": [{{"input": 5, "output": 6}}],
            "channels": [{{"sampler": 0, "target": {{"node": 0, "path": "translation"}}}}]
        }}]
    }})", bin.size(), img_off, img_len);

    io::VirtualFileSystem vfs;
    vfs.mount("/assets", std::make_unique<io::MemoryMount>());
    vfs.mount("/cache", std::make_unique<io::MemoryMount>());
    test::expect_ok(vfs.write_bytes("/assets/cache_hero.glb", pack_test_glb(json, bin)));

    // 1. 首次加载：未命中缓存并自动写入 .vxskin
    auto first = load_gltf_skinned_asset_cached(vfs, "/assets/cache_hero.glb", "/cache");
    test::require_true(first.has_value());
    test::expect_false(first->disk_hit);
    test::expect_true(first->cache_bytes > 0u);

    // 2. 二次加载：命中缓存且字段完全一致
    auto second = load_gltf_skinned_asset_cached(vfs, "/assets/cache_hero.glb", "/cache");
    test::require_true(second.has_value());
    test::expect_true(second->disk_hit);
    test::expect_eq(second->cache_bytes, first->cache_bytes);
    test::expect_eq(second->asset.vertices.size(), first->asset.vertices.size());
    test::expect_eq(second->asset.indices.size(), first->asset.indices.size());
    test::expect_eq(second->asset.skeleton.joints.size(), first->asset.skeleton.joints.size());
    test::expect_eq(second->asset.clips.size(), first->asset.clips.size());
    test::expect_eq(second->asset.clips[0].name, first->asset.clips[0].name);
    test::expect_near(second->asset.clips[0].duration, first->asset.clips[0].duration, 1e-5);
    test::expect_eq(second->asset.submeshes.size(), first->asset.submeshes.size());
    test::expect_eq(second->asset.images.size(), first->asset.images.size());
    test::expect_true(second->asset.images[0].is_valid());
    test::expect_eq(second->asset.images[0].rgba8.size(), first->asset.images[0].rgba8.size());
    test::expect_eq(second->asset.morph_targets.size(), first->asset.morph_targets.size());
    test::expect_eq(second->asset.morph_targets[0].name, first->asset.morph_targets[0].name);
    test::expect_near(second->asset.morph_targets[0].deltas[0].position_delta.y, 0.25, 1e-5);

    // 3. 只读版本应直接命中缓存
    const io::VirtualFileSystem& cvfs = vfs;
    auto ro = load_gltf_skinned_asset_cached_readonly(cvfs, "/assets/cache_hero.glb", "/cache");
    test::require_true(ro.has_value());
    test::expect_true(ro->disk_hit);

    // 4. 篡改缓存文件尾部字节 -> 校验失败回退重解析并自动重写
    const std::string cache_path = std::format("/cache/{:016x}.vxskin", fnv1a_64("/assets/cache_hero.glb"));
    auto raw_cache = vfs.read_bytes(cache_path);
    test::require_true(raw_cache.has_value() && !raw_cache->empty());
    (*raw_cache)[raw_cache->size() - 1] ^= byte{0xFF};
    test::expect_ok(vfs.write_bytes(cache_path, *raw_cache));

    auto repaired = load_gltf_skinned_asset_cached(vfs, "/assets/cache_hero.glb", "/cache");
    test::require_true(repaired.has_value());
    test::expect_false(repaired->disk_hit);
    test::expect_true(repaired->cache_bytes > 0u);

    auto after_repair = load_gltf_skinned_asset_cached(vfs, "/assets/cache_hero.glb", "/cache");
    test::require_true(after_repair.has_value());
    test::expect_true(after_repair->disk_hit);
}};

const test::TestRegistrar kDebugCapsuleAndSpringConfig{"phase28", "debug_draw_capsule_and_spring_physics_tuning", [] {
    // 1. 验证 DebugDraw::capsule 正常与退化情况
    DebugDraw dbg;
    dbg.capsule({0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.2f, {0.2f, 0.9f, 0.7f, 1.0f}, 12);
    const usize cap_verts = dbg.vertex_count();
    test::expect_true(cap_verts >= 60u && (cap_verts % 2u == 0u));
    dbg.capsule({1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, 0.15f, {1.0f, 0.5f, 0.1f, 1.0f}, 12);
    test::expect_true(dbg.vertex_count() > cap_verts);
    for (const auto& v : dbg.vertices()) {
        test::expect_true(std::isfinite(v.position.x) && std::isfinite(v.position.y) && std::isfinite(v.position.z));
    }

    // 2. 验证 SpringPhysicsConfig 开关与倍率、draw_animator_spring_debug
    auto rig = std::make_shared<SkeletonAsset>();
    auto add = [&](std::string name, i32 parent, math::Vec3 pos) {
        Joint j{};
        j.name = std::move(name);
        j.parent_index = parent;
        j.rest_local.position = pos;
        const i32 id = static_cast<i32>(rig->skeleton.joints.size());
        rig->skeleton.joints.push_back(std::move(j));
        return id;
    };
    const i32 hips = add("hip", -1, {0.0f, 1.0f, 0.0f});
    const i32 thigh = add("thigh.L", hips, {0.0f, 0.0f, 0.0f});
    const i32 shin = add("shin.L", thigh, {0.0f, -0.45f, 0.0f});
    add("foot.L", shin, {0.0f, -0.45f, 0.0f});
    const i32 spo = add("L_SkirtA_Spo", hips, {0.0f, 0.0f, -0.14f});
    const i32 sa = add("L_SkirtA_a_Phy", spo, {0.0f, 0.0f, 0.0f});
    const i32 sb = add("L_SkirtA_b_Phy", sa, {0.0f, -0.10f, 0.0f});
    add("L_SkirtA_c_Phy", sb, {0.0f, -0.10f, 0.0f});

    std::vector<math::Mat4> g(rig->skeleton.joints.size(), math::Mat4::identity());
    for (usize i = 0; i < rig->skeleton.joints.size(); ++i) {
        const math::Mat4 local = rig->skeleton.joints[i].pre_transform * rig->skeleton.joints[i].rest_local.to_mat4();
        const i32 p = rig->skeleton.joints[i].parent_index;
        g[i] = (p >= 0) ? (g[static_cast<usize>(p)] * local) : local;
        if (auto inv = g[i].inverse()) rig->skeleton.joints[i].inverse_bind_matrix = *inv;
    }
    AnimationClip swing{};
    swing.name = "Swing";
    swing.duration = 0.6f;
    AnimationChannel ch{};
    ch.joint_index = static_cast<u32>(thigh);
    ch.rot_times = {0.0f, 0.3f, 0.6f};
    ch.rotations = {
        math::Quat::identity(),
        math::Quat::from_axis_angle({1.0f, 0.0f, 0.0f}, math::to_radians(-40.0f)),
        math::Quat::identity(),
    };
    swing.channels.push_back(std::move(ch));
    rig->clips.push_back(std::move(swing));

    AnimatorComponent anim{};
    anim.asset = rig;
    anim.playing = true;
    anim.looping = true;
    advance_animator(anim, 1.0f / 60.0f);
    test::require_true(!anim.springs.empty());
    test::require_true(!anim.spring_colliders.empty());

    // 禁用弹簧时速度清零且位置贴合静息目标
    anim.spring_config.enabled = false;
    advance_animator(anim, 1.0f / 60.0f);
    for (const auto& sp : anim.springs) {
        test::expect_near(math::length(sp.velocity), 0.0, 1e-5);
    }

    // 开启弹簧并缩放参数无 NaN
    anim.spring_config.enabled = true;
    anim.spring_config.stiffness_scale = 1.5f;
    anim.spring_config.damping_scale = 1.2f;
    anim.spring_config.follow_scale = 0.8f;
    anim.spring_config.max_angle_scale = 1.3f;
    anim.spring_config.collider_radius_scale = 1.25f;
    for (int f = 0; f < 15; ++f) {
        advance_animator(anim, 1.0f / 60.0f);
    }
    for (const auto& sp : anim.springs) {
        test::expect_true(std::isfinite(sp.position.x) && std::isfinite(sp.position.y) && std::isfinite(sp.position.z));
    }

    // 验证调试线框响应开关
    DebugDraw dbg2;
    draw_animator_spring_debug(anim, math::Mat4::identity(), dbg2, false, false);
    test::expect_eq(dbg2.vertex_count(), 0u);
    draw_animator_spring_debug(anim, math::Mat4::identity(), dbg2, true, false);
    const usize only_springs = dbg2.vertex_count();
    test::expect_true(only_springs > 0u);
    draw_animator_spring_debug(anim, math::Mat4::identity(), dbg2, false, true);
    test::expect_true(dbg2.vertex_count() > only_springs);
}};

} // namespace

static const vx::test::TestRegistrar kFbxMotion{"phase28", "fbx_ascii_motion", [] {
    using namespace vx;
    using namespace vx::engine;
    io::VirtualFileSystem vfs;
    test::expect_ok(vfs.mount("/assets", std::make_unique<io::MemoryMount>()));
    // 无网格的双动作库，分轴关键帧使用厘米与 FBX 时间单位。
    constexpr std::string_view data = R"(; FBX 7.4.0 project file
FBXHeaderExtension: {
    FBXVersion: 7400
}
GlobalSettings: {
    Properties70: {
        P: "UnitScaleFactor", "double", "Number", "",1
    }
}
Objects: {
    Model: 1, "Model::mixamorig:Hips", "LimbNode" {
        Properties70: {
            P: "Lcl Translation", "Lcl Translation", "", "A",0,100,0
        }
    }
    Model: 2, "Model::mixamorig:Spine", "LimbNode"
    Model: 3, "Model::mixamorig:LeftArm", "LimbNode"
    Model: 4, "Model::mixamorig:RightArm", "LimbNode"
    Model: 5, "Model::mixamorig:LeftUpLeg", "LimbNode"
    Model: 6, "Model::mixamorig:RightUpLeg", "LimbNode"
    AnimationStack: 10, "AnimStack::Go", ""
    AnimationStack: 11, "AnimStack::Back", ""
    AnimationLayer: 20, "AnimLayer::Base", ""
    AnimationLayer: 21, "AnimLayer::Next", ""
    AnimationCurveNode: 30, "AnimCurveNode::T", ""
    AnimationCurveNode: 31, "AnimCurveNode::T", ""
    AnimationCurve: 40, "", "" {
        KeyTime: *2 { a: 0,46186158000 }
        KeyValueFloat: *2 { a: 0,150 }
        KeyAttrFlags: *1 { a: 4 }
        KeyAttrDataFloat: *4 { a: 0,0,0,0 }
        KeyAttrRefCount: *1 { a: 2 }
    }
    AnimationCurve: 41, "", "" {
        KeyTime: *2 { a: 0,23093079000 }
        KeyValueFloat: *2 { a: 0,-75 }
        KeyAttrFlags: *1 { a: 4 }
        KeyAttrDataFloat: *4 { a: 0,0,0,0 }
        KeyAttrRefCount: *1 { a: 2 }
    }
}
Connections: {
    C: "OO",2,1
    C: "OO",3,2
    C: "OO",4,2
    C: "OO",5,1
    C: "OO",6,1
    C: "OO",20,10
    C: "OO",21,11
    C: "OO",30,20
    C: "OO",31,21
    C: "OP",30,1,"Lcl Translation"
    C: "OP",31,1,"Lcl Translation"
    C: "OP",40,30,"d|Z"
    C: "OP",41,31,"d|Z"
}
)";
    constexpr std::string_view path = "/assets/steps.FBX";
    test::expect_ok(vfs.write_text(path, data));
    test::expect_false(load_fbx_skinned_asset(vfs, path).has_value());
    auto lib = load_fbx_animation_library(vfs, path);
    if (!lib) std::println("{}", lib.error().format());
    test::require_true(lib && lib->clips.size() == 2);
    test::expect_eq(lib->clips[0].name, std::string{"Go"});
    test::expect_near(lib->clips[0].channels.front().positions.back().z, 1.5, 0.001);
    test::expect_near(lib->clips[1].duration, 0.5, 0.001);
    test::expect_near(lib->clips[1].channels.front().positions.back().z, -0.75, 0.001);
    Scene scene;
    const auto e = scene.spawn("FbxHero").entity();
    auto& anim = scene.world().emplace<AnimatorComponent>(e);
    anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
    anim.asset_path = "procedural:demo_humanoid";
    auto idx = attach_motion_library(vfs, anim, {std::string{path}, true});
    test::require_true(idx.has_value());
    auto& cc = scene.world().emplace<CharacterControllerComponent>(e);
    cc.walk_clip_name = anim.asset->clips[*idx].name;
    Scene restored;
    test::expect_ok(restored.from_json(scene.to_json(), nullptr, nullptr, &vfs));
    auto& loaded = restored.world().get<AnimatorComponent>(restored.find_by_name("FbxHero"));
    loaded.state_machine.set_float("speed", 1.0f);
    advance_animator(loaded, 0.1f);
    test::expect_eq(loaded.asset->clips[loaded.clip_index].name, cc.walk_clip_name);
    test::expect_ok(vfs.write_text(path, "Kaydara FBX Binary  1234567890"));
    test::expect_false(load_fbx_animation_library(vfs, path).has_value());
    test::expect_ok(vfs.write_text(path, data.substr(0, data.size()/2)));
    test::expect_false(load_fbx_animation_library(vfs, path).has_value());
}};

static const vx::test::TestRegistrar kBinaryMotion{"phase28", "fbx_binary_motion", [] {
    using namespace vx;
    io::VirtualFileSystem vfs;
    test::expect_ok(vfs.mount("/assets", std::make_unique<io::MemoryMount>()));
    // 用同一份无网格骨盆轨道验证两种节点头宽度和压缩数组。
    for (const usize width : {4u, 8u}) {
        auto number = [](u64 value, usize size) {
            std::string bytes(size, '\0');
            for (usize i = 0; i < size; ++i) bytes[i] = static_cast<char>((value >> (8*i)) & 255u);
            return bytes;
        };
        auto str = [&](std::string_view s) { return "S" + number(s.size(), 4) + std::string{s}; };
        auto id = [&](u64 value) { return "L" + number(value, 8); };
        std::string data{"Kaydara FBX Binary  \0\x1a\0", 23};
        data += number(width == 4 ? 7400 : 7700, 4);
        std::vector<usize> offsets;
        auto begin = [&](std::string_view key, usize count, const std::string& props) {
            offsets.push_back(data.size());
            data += number(0, width) + number(count, width) + number(props.size(), width);
            data += static_cast<char>(key.size());
            data += key;
            data += props;
        };
        auto end = [&] {
            data.replace(offsets.back(), width, number(data.size(), width));
            offsets.pop_back();
        };
        auto end_group = [&] {
            data.append(width * 3 + 1, '\0');
            end();
        };
        begin("FBXHeaderExtension", 0, {});
        begin("FBXVersion", 1, "I" + number(width == 4 ? 7400 : 7700, 4)); end();
        end_group();
        begin("Objects", 0, {});
        begin("Model", 3, id(1)+str("Hips")+str("LimbNode")); end();
        begin("AnimationStack", 3, id(2)+str("Test")+str("")); end();
        begin("AnimationLayer", 3, id(3)+str("Base")+str("")); end();
        begin("AnimationCurveNode", 3, id(4)+str("T")+str("")); end();
        begin("AnimationCurve", 3, id(5)+str("")+str(""));
        // 压缩前分别为两个时间戳（0、1 秒）和两个浮点值（0、150 厘米）。
        auto array = [&](std::string_view key, char type, std::initializer_list<u8> compressed) {
            std::string props = type + number(2,4) + number(1,4) + number(compressed.size(),4);
            for (auto b : compressed) props += static_cast<char>(b);
            begin(key, 1, props); end();
        };
        array("KeyTime", 'l', {120,156,99,96,128,128,13,215,95,28,224,2,210,0,20,201,3,58});
        array("KeyValueFloat", 'f', {120,156,99,96,0,1,49,103,0,0,119,0,90});
        // 两个线性关键帧共用一组插值属性。
        const auto int_header = "i" + number(1,4) + number(0,4) + number(4,4);
        begin("KeyAttrFlags", 1, int_header + number(4,4)); end();
        begin("KeyAttrDataFloat", 1, "f" + number(4,4) + number(0,4) + number(16,4) + std::string(16, '\0')); end();
        begin("KeyAttrRefCount", 1, int_header + number(2,4)); end();
        end_group();
        end_group();
        begin("Connections", 0, {});
        begin("C", 3, str("OO")+id(1)+id(0)); end();
        begin("C", 3, str("OO")+id(3)+id(2)); end();
        begin("C", 3, str("OO")+id(4)+id(3)); end();
        begin("C", 4, str("OP")+id(4)+id(1)+str("Lcl Translation")); end();
        begin("C", 4, str("OP")+id(5)+id(4)+str("d|Z")); end();
        end_group();
        data.append(width*3 + 1 + 160, '\0');
        test::expect_ok(vfs.write_bytes("/assets/Test.fbx", std::as_bytes(std::span{data})));
        auto lib = engine::load_fbx_animation_library(vfs, "/assets/Test.fbx");
        if (!lib) std::println("{}", lib.error().format());
        test::require_true(lib && lib->clips.size() == 1);
        test::expect_near(lib->clips.front().duration, 1.0, 0.001);
        test::expect_near(lib->clips.front().channels.front().positions.back().z, 1.5, 0.001);
    }
}};

static const vx::test::TestRegistrar kFbxModel{"phase28", "fbx_character_geometry", [] {
    using namespace vx;
    using namespace vx::engine;
    io::VirtualFileSystem vfs;
    test::expect_ok(vfs.mount("/assets", std::make_unique<io::MemoryMount>()));
    // 厘米制四边形，绑定单骨骼，两个控制点含形态键偏移。
    constexpr std::string_view source = R"(; FBX 7.4.0 project file
FBXHeaderExtension: {
    FBXVersion: 7400
}
GlobalSettings: {
    Properties70: {
        P: "UnitScaleFactor", "double", "Number", "",1
    }
}
Objects: {
    Model: 1, "Model::Hips", "LimbNode" {}
    Model: 2, "Model::Body", "Mesh" {}
    Geometry: 3, "Geometry::Body", "Mesh" {
        Vertices: *12 { a: 0,0,0,100,0,0,100,200,0,0,200,0 }
        PolygonVertexIndex: *4 { a: 0,1,2,-4 }
        LayerElementUV: 0 {
            MappingInformationType: "ByPolygonVertex"
            ReferenceInformationType: "Direct"
            UV: *8 { a: 0,0,1,0,1,1,0,1 }
        }
    }
    Deformer: 4, "Deformer::Skin", "Skin" {}
    Deformer: 5, "SubDeformer::Hips", "Cluster" {
        Indexes: *4 { a: 0,1,2,3 }
        Weights: *4 { a: 0.2,1,0.8,1 }
        Transform: *16 { a: 1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1 }
        TransformLink: *16 { a: 1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1 }
    }
    Deformer: 6, "Deformer::Face", "BlendShape" {}
    Deformer: 7, "SubDeformer::Smile", "BlendShapeChannel" {
        FullWeights: *1 { a: 100 }
    }
    Geometry: 8, "Geometry::Smile", "Shape" {
        Indexes: *2 { a: 2,3 }
        Vertices: *6 { a: 0,10,0,0,10,0 }
    }
    Material: 9, "Material::Body", "" {
        ShadingModel: "phong"
        Properties70: {
            P: "DiffuseColor", "Color", "", "A",0.7,0.5,0.2
        }
    }
}
Connections: {
    C: "OO",1,0
    C: "OO",2,0
    C: "OO",3,2
    C: "OO",4,3
    C: "OO",5,4
    C: "OO",1,5
    C: "OO",6,3
    C: "OO",7,6
    C: "OO",8,7
    C: "OO",9,2
}
)";
    constexpr std::string_view path = "/assets/Hero.FBX";
    test::expect_ok(vfs.write_text(path, source));
    auto loaded = load_gltf_skinned_asset_cached(vfs, path, "/assets/Cache");
    if (!loaded) std::println("{}", loaded.error().format());
    test::require_true(loaded && !loaded->disk_hit);
    auto& a = loaded->asset;
    test::require_true(a.indices.size() == 6 && a.vertices.size() == 4 && a.submeshes.size() == 1);
    test::expect_near(a.bounds.size().y, 2.0, 0.001);
    test::expect_near(a.submeshes[0].base_color.r, 0.7, 0.001);
    test::require_true(a.submeshes[0].palette.size() == 1);
    test::expect_eq(a.skeleton.joints[a.submeshes[0].palette.front()].name, std::string{"Hips"});
    for (const auto& v : a.vertices) {
        test::expect_near(v.joint_weights.x, 1.0, 0.001);
        test::expect_near(v.uv.y, 1.f - v.position.y * 0.5f, 0.001);
    }
    test::require_true(a.morph_targets.size() == 1 && a.morph_targets[0].deltas.size() == 2);
    test::expect_near(a.morph_targets[0].deltas[0].position_delta.y, 0.1, 0.001);
    auto hit = load_gltf_skinned_asset_cached_readonly(vfs, path, "/assets/Cache");
    test::require_true(hit && hit->disk_hit && hit->asset.morph_targets.size() == 1);

    Scene scene;
    auto entity = scene.spawn("FbxCharacter").entity();
    auto& anim = scene.world().emplace<AnimatorComponent>(entity);
    anim.asset_path = path;
    anim.asset = std::make_shared<SkeletonAsset>(std::move(a));
    Scene restored;
    test::expect_ok(restored.from_json(scene.to_json(), nullptr, nullptr, &vfs));
    const auto& saved = restored.world().get<AnimatorComponent>(restored.find_by_name("FbxCharacter"));
    test::require_true(saved.asset && saved.asset->indices.size() == 6);

    // 外部贴图发生变化时，不能复用仅由 FBX 源内容决定的旧缓存。
    std::string textured{source};
    textured.insert(textured.find("    Material:"), R"(    Texture: 10, "Texture::Body", "" {
        Type: "TextureVideoClip"
        FileName: "body.png"
        RelativeFilename: "body.png"
    }
)");
    textured.insert(textured.find("    C: "), "    C: \"OP\",10,9,\"DiffuseColor\"\n");
    test::expect_ok(vfs.write_text(path, textured));
    auto png = encode_png(ImageData{1, 1, {20, 30, 40, 255}});
    test::require_true(png.has_value());
    test::expect_ok(vfs.write_bytes("/assets/body.png", *png));
    auto mapped = load_gltf_skinned_asset_cached(vfs, path, "/assets/Cache");
    test::require_true(mapped && !mapped->disk_hit && mapped->cache_bytes == 0);
    test::require_true(mapped->asset.images.size() == 1 && mapped->asset.submeshes[0].albedo_image == 0);
    test::require_true(mapped->asset.external_images.size() == 1);
    test::expect_eq(mapped->asset.external_images.front(), std::string{"/assets/body.png"});
}};
