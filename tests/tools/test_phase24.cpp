import std;
import vx.core;
import vx.math;
import vx.io;
import vx.reflect;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.platform;
import vx.script;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

const test::TestRegistrar kPhase24KeyNames{"tools", "phase24_parse_key_name", [] {
    test::expect_true(parse_key_name("W") == platform::KeyCode::W);
    test::expect_true(parse_key_name("w") == platform::KeyCode::W);
    test::expect_true(parse_key_name("Space") == platform::KeyCode::Space);
    test::expect_true(parse_key_name("esc") == platform::KeyCode::Escape);
    test::expect_true(parse_key_name("F12") == platform::KeyCode::F12);
    test::expect_true(parse_key_name("9") == platform::KeyCode::Num9);
    test::expect_true(parse_key_name("num3") == platform::KeyCode::Num3);
    test::expect_true(parse_key_name("LeftShift") == platform::KeyCode::LeftShift);
    test::expect_true(parse_key_name("PgDn") == platform::KeyCode::PageDown);
    test::expect_true(!parse_key_name("NonExistentKey").has_value());
    test::expect_true(!parse_key_name("").has_value());
}};

const test::TestRegistrar kPhase24FullScriptApi{"tools", "phase24_full_engine_script_api_and_luals", [] {
    reflect::TypeRegistry reg;
    register_builtin_components(reg);

    Scene scene;
    physics::PhysicsWorld physics;
    audio::AudioEngine audio;
    test::expect_ok(audio.initialize({.backend = audio::AudioBackend::Null}));

    io::VirtualFileSystem vfs;
    auto mem = std::make_shared<io::MemoryMount>();
    test::expect_ok(vfs.mount("/scripts", mem));

    ScriptEventBus ev_bus;
    script::ScriptEngine scripts;
    test::expect_ok(scripts.initialize());
    test::expect_ok(bind_engine_script_api(scripts, ScriptApiContext{
        .scene = &scene,
        .physics = &physics,
        .audio = &audio,
        .vfs = &vfs,
        .assets = nullptr,
        .window = nullptr,
        .script_events = &ev_bus,
        .registry = &reg,
    }));

    // 1. 准备带刚体、灯光、粒子、动画与寻路的实体
    const ecs::Entity target_e = scene.spawn("TargetBox").with_position({0.0f, 1.0f, 0.0f}).entity();
    physics::BodyState box_body{};
    box_body.type = physics::BodyType::Static;
    box_body.shape = physics::ColliderShape::make_box({1.0f, 1.0f, 1.0f});
    box_body.position = {0.0f, 1.0f, 0.0f};
    box_body.user_entity = target_e;
    const auto bh = physics.create_body(box_body);
    scene.world().emplace<RigidBodyComponent>(target_e, RigidBodyComponent{
        .body_type = physics::BodyType::Static,
        .shape = box_body.shape,
        .handle = bh,
    });
    scene.world().emplace<PointLightComponent>(target_e, PointLightComponent{
        .color = {1.0f, 1.0f, 1.0f, 1.0f},
        .intensity = 3.0f,
        .range = 8.0f,
        .enabled = true,
    });
    scene.world().emplace<ParticleEmitterComponent>(target_e, ParticleEmitterComponent{
        .enabled = true,
        .emit_rate = 10.0f,
    });
    AnimatorComponent anim{};
    anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_beacon());
    anim.state_machine.add_state({"Idle", 0, 1.0f, true});
    anim.state_machine.add_state({"Alert", 1, 1.0f, true});
    anim.state_machine.add_transition({"Idle", "Alert", "alert", true, false, 0.3f});
    scene.world().emplace<AnimatorComponent>(target_e, std::move(anim));
    scene.world().emplace<NavAgentComponent>(target_e, NavAgentComponent{});

    // 2. 通过真实 Lua 脚本端到端调用全部绑定 API
    constexpr std::string_view kLua = R"(
        local parent_id = vx_spawn_entity("ParentNode", 1, 2, 3)
        local child_id = vx_spawn_entity("ChildNode", 0, 0, 0)
        assert(vx_entity_alive(parent_id))
        assert(vx_find_entity("ParentNode") == parent_id)
        assert(vx_entity_count() == 3)
        assert(vx_set_parent(child_id, parent_id))
        assert(vx_set_pos(child_id, { x = 4, y = 5, z = 6 }))
        cp = vx_get_pos(child_id)
        assert(cp.x == 4 and cp.y == 5 and cp.z == 6)
        assert(vx_set_scale(child_id, 2, 3, 4))
        cs = vx_get_scale(child_id)
        assert(cs.x == 2 and cs.y == 3 and cs.z == 4)
        assert(vx_set_euler_deg(child_id, 0, 90, 0))
        assert(vx_set_parent(child_id, 0))
        assert(vx_destroy_entity(child_id))
        assert(not vx_entity_alive(child_id))
        assert(vx_destroy_entity(parent_id))

        local t_id = vx_find_entity("TargetBox")
        assert(t_id ~= nil)
        assert(vx_set_prop(t_id, "PointLightComponent", "intensity", 9.5))
        light_intensity = vx_get_prop(t_id, "PointLightComponent", "intensity")
        assert(vx_set_prop(t_id, "vx::engine::ParticleEmitterComponent", "emit_rate", 42))
        pe_rate = vx_get_prop(t_id, "ParticleEmitterComponent", "emit_rate")

        key_down_headless = vx_is_key_down("Space")
        key_pressed_headless = vx_is_key_pressed("E")

        hit_pos = vx_raycast(0, 5, 0, 0, -1, 0, 20)
        assert(hit_pos ~= nil)
        hit_ent = vx_raycast_entity(0, 5, 0, 0, -1, 0, 20)
        assert(hit_ent == t_id)

        audio_ok = vx_play_audio("procedural:chime", 0.5, 1, 2, 3)
        assert(audio_ok)
        vx_stop_all_audio()

        assert(vx_anim_set_bool(t_id, "alert", true))
        assert(vx_anim_trigger(t_id, "pulse"))
        assert(vx_anim_crossfade(t_id, 1, 0.4))

        assert(vx_particle_set_enabled(t_id, false))
        assert(vx_particle_set_rate(t_id, 55.0))

        assert(vx_nav_rebuild_grid(0.35))
        assert(vx_nav_set_target(t_id, 6, 0, -4))

        vx_emit_event("score", "100")
        vx_emit_event("score", "250")
        ev1 = vx_poll_event("score")
        ev2 = vx_poll_event("score")
        ev3 = vx_poll_event("score")
        assert(ev1 == "100" and ev2 == "250" and ev3 == nil)
    )";
    test::expect_ok(scripts.execute(kLua, "test_phase24.lua"));

    test::expect_near(*scripts.get_global_number("light_intensity"), 9.5, 1e-3);
    test::expect_near(*scripts.get_global_number("pe_rate"), 42.0, 1e-3);
    test::expect_true(!(*scripts.get_global_bool("key_down_headless")));
    test::expect_true(!(*scripts.get_global_bool("key_pressed_headless")));
    test::expect_true(*scripts.get_global_bool("audio_ok"));
    test::expect_eq(audio.stats().active_voices, usize{0});

    const auto* pe = scene.world().try_get<ParticleEmitterComponent>(target_e);
    test::expect_true(pe != nullptr && !pe->enabled);
    test::expect_near(pe->emit_rate, 55.0f, 1e-3f);

    const auto* nav = scene.world().try_get<NavAgentComponent>(target_e);
    test::expect_true(nav != nullptr && nav->repath_requested);
    test::expect_near(nav->target_position.x, 6.0f, 1e-3f);
    test::expect_near(nav->target_position.z, -4.0f, 1e-3f);

    const auto* anim_after = scene.world().try_get<AnimatorComponent>(target_e);
    test::expect_true(anim_after != nullptr && anim_after->blending);
    test::expect_eq(anim_after->clip_index, usize{1});
    test::expect_true(anim_after->state_machine.get_bool("alert"));

    // 3. 验证 ReflectInspector 已覆盖全部新组件
    auto insp = ReflectInspector::inspect_entity(scene, target_e, reg);
    test::expect_ok(insp);
    bool has_pe = false;
    bool has_nav = false;
    for (const auto& c : insp->components) {
        if (c.type_name == "vx::engine::ParticleEmitterComponent") has_pe = true;
        if (c.type_name == "vx::engine::NavAgentComponent") has_nav = true;
    }
    test::expect_true(has_pe && has_nav);

    // 4. 验证 LuaLS (vx_api.lua) 自动生成与 VFS 导出
    const std::string dts = generate_luals_definitions(scripts, reg);
    test::expect_true(dts.find("---@meta") != std::string::npos);
    test::expect_true(dts.find("---@class VxVec3") != std::string::npos);
    test::expect_true(dts.find("---@alias VxKeyName") != std::string::npos);
    test::expect_true(dts.find("---@class PointLightComponent") != std::string::npos);
    test::expect_true(dts.find("---@class NavAgentComponent") != std::string::npos);
    test::expect_true(dts.find("function vx_spawn_entity(") != std::string::npos);
    test::expect_true(dts.find("function vx_raycast(") != std::string::npos);
    test::expect_true(dts.find("function vx_nav_set_target(") != std::string::npos);
    test::expect_true(dts.find("function vx_emit_event(") != std::string::npos);

    test::expect_ok(export_luals_definitions(scripts, vfs, "/scripts/vx_api.lua", reg));
    auto read_back = vfs.read_text("/scripts/vx_api.lua");
    test::expect_ok(read_back);
    test::expect_eq(*read_back, dts);

    audio.shutdown();
}};

} // namespace
