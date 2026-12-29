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

} // namespace
