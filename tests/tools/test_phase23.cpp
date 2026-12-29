import std;
import vx.core;
import vx.io;
import vx.math;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.ai;
import vx.rhi;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

const test::TestRegistrar kPhase23AnimationBlendFsmEvents{"tools", "phase23_animation_blend_fsm_and_events", [] {
    auto asset = std::make_shared<SkeletonAsset>(make_demo_skinned_beacon());
    test::expect_eq(asset->clips.size(), 2u);

    std::array<math::Mat4, kMaxSkinJoints> p_a{}, p_b{}, p_mid{};
    evaluate_animation(asset->skeleton, asset->clips[0], 0.6f, p_a);
    evaluate_animation(asset->skeleton, asset->clips[1], 0.45f, p_b);
    evaluate_blended_animation(asset->skeleton, asset->clips[0], 0.6f, asset->clips[1], 0.45f, 0.5f, p_mid);

    const f32 diff_a = std::abs(p_mid[2].cols[0].x - p_a[2].cols[0].x) +
                       std::abs(p_mid[2].cols[1].x - p_a[2].cols[1].x);
    const f32 diff_b = std::abs(p_mid[2].cols[0].x - p_b[2].cols[0].x) +
                       std::abs(p_mid[2].cols[1].x - p_b[2].cols[1].x);
    test::expect_true(diff_a > 0.005f && diff_b > 0.005f);

    // 验证状态机 bool 切换 + Crossfade + 关键帧事件触发
    AnimatorComponent anim{};
    anim.asset = asset;
    anim.state_machine.add_state({"Idle", 0, 1.0f, true});
    anim.state_machine.add_state({"Alert", 1, 1.0f, true});
    anim.state_machine.add_transition({"Idle", "Alert", "alert", true, false, 0.3f});
    anim.state_machine.add_transition({"Alert", "Idle", "alert", false, false, 0.3f});
    anim.state_machine.set_bool("alert", false);

    advance_animator(anim, 0.55f);
    test::expect_true(anim.fired_events.empty());
    advance_animator(anim, 0.1f); // 跨过 0.6s 触发 sway_apex
    test::expect_eq(anim.fired_events.size(), 1u);
    test::expect_eq(anim.fired_events[0], std::string{"sway_apex"});

    anim.state_machine.set_bool("alert", true);
    advance_animator(anim, 0.1f);
    test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Alert"});
    test::expect_true(anim.blending);
    advance_animator(anim, 0.35f);
    test::expect_true(!anim.blending);
    test::expect_true(anim.find_bone_pose("Crown").has_value());
}};

const test::TestRegistrar kPhase23BoneSocketAndNavAgent{"tools", "phase23_bone_socket_and_nav_agent_roundtrip", [] {
    auto dev = rhi::create_null_device("NullPhase23Test");
    io::VirtualFileSystem vfs;
    AssetManager assets(*dev, vfs);
    audio::AudioEngine audio_eng;
    test::expect_ok(audio_eng.initialize({.backend = audio::AudioBackend::Null}));

    Scene scene;
    const auto beacon = scene.spawn("Beacon").with_position({-2.0f, 0.0f, 1.0f}).entity();
    AnimatorComponent anim{};
    anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_beacon());
    anim.asset_path = "procedural:demo_beacon";
    advance_animator(anim, 0.6f);
    scene.world().emplace<AnimatorComponent>(beacon, std::move(anim));

    const auto socket_e = scene.spawn("CrownCrystal").entity();
    scene.world().emplace<BoneSocketComponent>(socket_e, BoneSocketComponent{
        .target_entity = beacon,
        .target_name = "Beacon",
        .bone_name = "Crown",
        .local_offset = {0.0f, 0.7f, 0.0f},
        .enabled = true,
    });

    const auto agent_e = scene.spawn("Sentry").with_position({-4.0f, 0.5f, 0.0f}).entity();
    scene.world().emplace<NavAgentComponent>(agent_e, NavAgentComponent{
        .enabled = true,
        .move_speed = 3.0f,
        .arrival_radius = 0.4f,
        .loop_patrol = true,
        .target_position = {4.0f, 0.5f, 0.0f},
        .repath_requested = true,
    });

    // 放置中央障碍物，验证 NavGrid 自动避障烘焙
    scene.spawn("Wall")
        .with_position({0.0f, 1.0f, 0.0f})
        .with_scale({1.0f, 2.0f, 5.0f})
        .with<RigidBodyComponent>(RigidBodyComponent{
            .body_type = physics::BodyType::Static,
            .shape = physics::ColliderShape::make_box({0.5f, 0.5f, 0.5f}),
        });

    scene.update_transforms();
    sync_bone_sockets(scene);
    const auto& crystal_tf = scene.world().get<TransformComponent>(socket_e);
    test::expect_true(crystal_tf.local.position.y > 1.8f);

    scene.rebuild_nav_grid_from_static_bodies(0.35f);
    test::expect_true(!scene.nav_grid().is_walkable(scene.nav_grid().world_to_grid({0.0f, 0.0f, 0.0f})));

    // JSON v2 往返验证
    const std::string text = io::dump_json(scene.to_json(), 2);
    auto parsed = io::parse_json(text);
    test::expect_ok(parsed);

    Scene dst;
    test::expect_ok(dst.from_json(*parsed, &assets, &audio_eng, &vfs));
    const auto dst_socket = dst.find_by_name("CrownCrystal");
    const auto dst_agent = dst.find_by_name("Sentry");
    test::expect_true(dst_socket.is_valid() && dst_agent.is_valid());
    const auto* bs = dst.world().try_get<BoneSocketComponent>(dst_socket);
    test::expect_true(bs != nullptr && bs->bone_name == "Crown" && bs->target_name == "Beacon");
    const auto* nav = dst.world().try_get<NavAgentComponent>(dst_agent);
    test::expect_true(nav != nullptr && nav->loop_patrol);
    test::expect_near(nav->target_position.x, 4.0, 1e-4);
}};

} // namespace
