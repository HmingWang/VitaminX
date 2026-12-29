import std;
import vx.core;
import vx.math;
import vx.event;
import vx.physics;
import vx.test;

namespace {

using namespace vx;
using namespace vx::physics;

const test::TestRegistrar kGravityBounceAndRest{"physics", "gravity_bounce_and_rest_on_ground", [] {
    PhysicsWorld world;
    world.create_body({
        .type = BodyType::Static,
        .shape = ColliderShape::make_box({10.0f, 0.5f, 10.0f}),
        .material = {.restitution = 0.4f, .friction = 0.5f},
        .position = {0.0f, -0.5f, 0.0f}, // 顶面位于 y = 0
    });

    const auto ball = world.create_body({
        .type = BodyType::Dynamic,
        .shape = ColliderShape::make_sphere(0.5f),
        .material = {.restitution = 0.4f, .friction = 0.5f},
        .position = {0.0f, 3.0f, 0.0f},
        .mass = 1.0f,
    });

    for (int i = 0; i < 180; ++i) {
        (void)world.step(1.0f / 60.0f);
    }

    const auto* state = world.get_body(ball);
    test::require_true(state != nullptr);
    // 稳态时球心应停驻在 y ≈ 0.5 附近，既不穿模也不发散
    test::expect_ge(state->position.y, 0.48f);
    test::expect_le(state->position.y, 0.55f);
}};

const test::TestRegistrar kElasticMomentumConservation{"physics", "elastic_head_on_momentum_conservation", [] {
    PhysicsWorld world({.gravity = math::Vec3::zero()});
    const auto a = world.create_body({
        .type = BodyType::Dynamic,
        .shape = ColliderShape::make_sphere(0.5f),
        .material = {.restitution = 1.0f, .friction = 0.0f},
        .position = {-0.9f, 0.0f, 0.0f},
        .linear_velocity = {4.0f, 0.0f, 0.0f},
        .mass = 1.0f,
        .linear_damping = 0.0f,
        .gravity_scale = 0.0f,
    });
    const auto b = world.create_body({
        .type = BodyType::Dynamic,
        .shape = ColliderShape::make_sphere(0.5f),
        .material = {.restitution = 1.0f, .friction = 0.0f},
        .position = {0.9f, 0.0f, 0.0f},
        .linear_velocity = {-2.0f, 0.0f, 0.0f},
        .mass = 1.0f,
        .linear_damping = 0.0f,
        .gravity_scale = 0.0f,
    });

    const f32 p_before = world.get_body(a)->linear_velocity.x + world.get_body(b)->linear_velocity.x;
    for (int i = 0; i < 30; ++i) {
        (void)world.step(1.0f / 60.0f);
    }
    const f32 p_after = world.get_body(a)->linear_velocity.x + world.get_body(b)->linear_velocity.x;
    test::expect_near(p_after, p_before, 1e-3);
    // 等质量完全弹性正碰应交换速度
    test::expect_near(world.get_body(a)->linear_velocity.x, -2.0, 0.05);
    test::expect_near(world.get_body(b)->linear_velocity.x, 4.0, 0.05);
}};

const test::TestRegistrar kTriggerEventsAndNoImpulse{"physics", "trigger_enter_exit_events_no_impulse", [] {
    PhysicsWorld world({.gravity = math::Vec3::zero()});
    event::EventBus bus;

    u32 enters = 0;
    u32 exits = 0;
    auto c1 = bus.subscribe_scoped<CollisionEnterEvent>([&](const CollisionEnterEvent& e) {
        test::expect_true(e.is_trigger);
        ++enters;
    });
    auto c2 = bus.subscribe_scoped<CollisionExitEvent>([&](const CollisionExitEvent& e) {
        test::expect_true(e.is_trigger);
        ++exits;
    });

    world.create_body({
        .type = BodyType::Static,
        .shape = ColliderShape::make_box({1.0f, 1.0f, 1.0f}),
        .position = {0.0f, 0.0f, 0.0f},
        .is_trigger = true,
    });
    const auto mover = world.create_body({
        .type = BodyType::Dynamic,
        .shape = ColliderShape::make_sphere(0.4f),
        .position = {-2.0f, 0.0f, 0.0f},
        .linear_velocity = {6.0f, 0.0f, 0.0f},
        .linear_damping = 0.0f,
        .gravity_scale = 0.0f,
    });

    for (int i = 0; i < 60; ++i) {
        (void)world.step(1.0f / 60.0f, &bus);
    }

    test::expect_eq(enters, 1u);
    test::expect_eq(exits, 1u);
    // 触发器不应改变物体速度
    test::expect_near(world.get_body(mover)->linear_velocity.x, 6.0, 1e-4);
}};

const test::TestRegistrar kWorldRaycastFiltering{"physics", "world_raycast_layer_and_trigger_filter", [] {
    PhysicsWorld world;
    const auto trig = world.create_body({
        .type = BodyType::Static,
        .shape = ColliderShape::make_sphere(0.5f),
        .position = {0.0f, 0.0f, -2.0f},
        .layer_mask = 1u << 1,
        .is_trigger = true,
    });
    const auto solid = world.create_body({
        .type = BodyType::Static,
        .shape = ColliderShape::make_sphere(0.5f),
        .position = {0.0f, 0.0f, -5.0f},
        .layer_mask = 1u << 0,
    });

    const math::Ray ray{{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}};

    // 默认忽略触发器，命中 solid
    auto h1 = world.raycast(ray, 20.0f, 0xFFFFFFFFu, false);
    test::require_true(h1.has_value());
    test::expect_eq(h1->body, solid);

    // 开启触发器后命中更近的 trig
    auto h2 = world.raycast(ray, 20.0f, 0xFFFFFFFFu, true);
    test::require_true(h2.has_value());
    test::expect_eq(h2->body, trig);

    // 仅查询 layer 0 时忽略 trig
    auto h3 = world.raycast(ray, 20.0f, 1u << 0, true);
    test::require_true(h3.has_value());
    test::expect_eq(h3->body, solid);
}};

const test::TestRegistrar kRaycastAllOverlapAndCapsule{"physics", "raycast_all_overlap_sphere_and_capsule_controller", [] {
    physics::PhysicsWorld world{{.gravity = {0.0f, -9.81f, 0.0f}}};

    // 地面
    physics::BodyState floor{};
    floor.type = physics::BodyType::Static;
    floor.shape = physics::ColliderShape::make_box({10.0f, 0.5f, 10.0f});
    floor.position = {0.0f, -0.5f, 0.0f};
    (void)world.create_body(floor);

    // 前后两个目标（验证 raycast_all 按距离升序返回）
    physics::BodyState near_b{};
    near_b.type = physics::BodyType::Static;
    near_b.shape = physics::ColliderShape::make_sphere(0.5f);
    near_b.position = {0.0f, 1.0f, 2.0f};
    const auto h_near = world.create_body(near_b);

    physics::BodyState far_b{};
    far_b.type = physics::BodyType::Static;
    far_b.shape = physics::ColliderShape::make_box({0.5f, 1.5f, 0.5f});
    far_b.position = {0.0f, 1.5f, 5.0f};
    const auto h_far = world.create_body(far_b);

    const auto hits = world.raycast_all({{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}}, 20.0f);
    test::expect_eq(hits.size(), 2u);
    test::expect_eq(hits[0].body.raw(), h_near.raw());
    test::expect_eq(hits[1].body.raw(), h_far.raw());
    test::expect_true(hits[0].distance < hits[1].distance);

    const auto overlaps = world.overlap_sphere({0.0f, 1.0f, 2.3f}, 0.6f);
    test::expect_eq(overlaps.size(), 1u);
    test::expect_eq(overlaps[0].raw(), h_near.raw());

    // 胶囊体角色控制器：从高处落到地面并撞向 x=0.9 的墙
    physics::BodyState wall{};
    wall.type = physics::BodyType::Static;
    wall.shape = physics::ColliderShape::make_box({0.5f, 2.0f, 5.0f});
    wall.position = {-2.0f, 1.5f, 0.0f};
    (void)world.create_body(wall);

    math::Vec3 pos{-0.8f, 1.0f, 0.0f};
    math::Vec3 vel{0.0f, 0.0f, 0.0f};
    bool grounded = false;
    for (int i = 0; i < 40; ++i) {
        const auto res = world.move_capsule_character(pos, vel, {-4.0f, 0.0f, 1.5f}, 0.4f, 0.6f, 1.0f / 60.0f);
        pos = res.position;
        vel = res.velocity;
        grounded = grounded || res.grounded;
    }
    test::expect_true(grounded);
    // 不能穿透到墙体内部 (wall max x = -1.5, capsule radius = 0.4 -> pos.x >= -1.11)
    test::expect_true(pos.x >= -1.12f);
    // 沿墙面切向 +Z 应顺利滑行前进
    test::expect_true(pos.z > 0.5f);
}};

} // namespace
