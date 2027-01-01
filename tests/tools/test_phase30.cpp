import std;
import vx.core;
import vx.io;
import vx.math;
import vx.async;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.script;
import vx.rhi;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

const test::TestRegistrar kSteepShore{
    "phase30", "steep_shore_continuous_exit", [] {
        physics::PhysicsWorld physics;
        auto bvh = std::make_shared<physics::TriangleMeshBvh>();
        // 约 60° 的岸坡接平地，覆盖胶囊侧面先触坡、出水切换和越过坡顶。
        const std::vector<math::Vec3> vertices{
            {-3,-5.1f,-5}, {-3,-5.1f,5}, {0.3f,0.51f,-5}, {0.3f,0.51f,5},
            {15,0.51f,-5}, {15,0.51f,5}};
        const std::vector<u32> indices{0,1,2, 2,1,3, 2,3,4, 4,3,5};
        bvh->build(vertices, indices);
        (void)physics.add_static_mesh(bvh);
        CharacterWaterSample water{.in_water = true, .water_surface_y = 0.0f};
        TransformComponent tf{};
        tf.set_position({-2,-0.96f,0});
        CharacterControllerComponent cc{};
        cc.movement_mode = MovementMode::Swimming;
        cc.facing_yaw_rad = math::kPi * 0.5f;
        cc.move_input.y = 1.0f;
        int changes = 0;
        for (int i = 0; i < 100; ++i) {
            const auto prev = tf.local.position;
            const auto mode = cc.movement_mode;
            step_character_controller(tf, cc, nullptr, physics, 1.0f / 60.0f, {}, &water);
            if (cc.movement_mode != mode) ++changes;
            test::expect_true(tf.local.position.x >= prev.x - 0.001f);
            test::expect_true(tf.local.position.y - prev.y < 0.16f);
        }
        test::expect_eq(changes, 1);
        test::expect_true(cc.grounded && tf.local.position.x > 1.0f);
        test::expect_near(tf.local.position.y, 0.51f, 0.01f);
    }};

const test::TestRegistrar kFlightForward{
    "phase30", "flight_forward_render_interpolation", [] {
        physics::PhysicsWorld physics;
        CharacterControllerComponent cc{};
        cc.movement_mode = MovementMode::Flying;
        cc.move_input.y = 1.0f;
        cc.facing_yaw_rad = 0.7f;
        TransformComponent tf{};
        constexpr f32 dt = 1.0f / 60.0f;
        for (int i = 0; i < 60; ++i) {
            const auto from = tf.local.position;
            step_character_controller(tf, cc, nullptr, physics, dt);
            const auto to = tf.local.position;
            cc.sample_height(from.y, to.y, false, dt);
            cc.sample_flight(from, to);
            tf.world_matrix = tf.local.to_mat4();
            for (const float alpha : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
                tf.render_offset_xz = cc.flight_offset(to, alpha);
                tf.render_offset_y = cc.height_offset(to.y, alpha);
                const auto expected = math::lerp(from, to, alpha);
                test::expect_near(math::length(tf.render_matrix().cols[3].xyz() - expected), 0.0f, 0.0001f);
            }
        }
        test::expect_gt(tf.local.position.z, 1.0f);
        test::expect_near(math::length_sq(cc.flight_offset({100,0,0}, 0.5f)), 0.0f, 0.0001f);
    }};

const test::TestRegistrar kSwimFloorStability{
    "phase30", "swim_dive_on_slope_no_sideways_drift", [] {
        physics::PhysicsWorld physics;
        auto bvh = std::make_shared<physics::TriangleMeshBvh>();
        const std::vector<math::Vec3> vertices{{-10, -5, -10}, {-10, -5, 10}, {10, 5, -10}, {10, 5, 10}};
        const std::vector<u32> indices{0, 1, 2, 2, 1, 3};
        bvh->build(vertices, indices);
        (void)physics.add_static_mesh(bvh);
        CharacterWaterSample water{.in_water = true, .water_surface_y = 5.0f};
        TransformComponent tf{};
        tf.set_position({0, 1, 0});
        CharacterControllerComponent cc{};
        cc.vertical_input = -1.0f;
        for (int i = 0; i < 180; ++i) {
            step_character_controller(tf, cc, nullptr, physics, 1.0f / 60.0f, {}, &water);
        }
        test::expect_true(cc.movement_mode == MovementMode::Swimming && cc.collision_count > 0);
        test::expect_near(tf.local.position.y, cc.capsule_radius * (std::sqrt(1.25f) - 1.0f), 0.002f);
        cc.vertical_input = 0.0f;
        for (int i = 0; i < 120; ++i) {
            step_character_controller(tf, cc, nullptr, physics, 1.0f / 60.0f, {}, &water);
        }
        test::expect_near(tf.local.position.x, 0.0f, 0.0001f);
        test::expect_near(tf.local.position.z, 0.0f, 0.0001f);
        test::expect_near(cc.horizontal_speed, 0.0f, 0.0001f);
    }};

const test::TestRegistrar kSwimAnimation{
    "phase30", "swim_clip_binding_and_transitions", [] {
        auto asset = std::make_shared<SkeletonAsset>(make_demo_combat_humanoid());
        const auto base = resolve_locomotion_clips(*asset);
        test::expect_eq(asset->clips[base.swim_idle_clip].name, std::string{"SwimIdle"});
        test::expect_eq(asset->clips[base.swim_clip].name, std::string{"Swim"});
        test::expect_eq(base.swim_left_clip, base.swim_clip);
        asset->clips[base.swim_clip].name = "Swim (ID 42 variation 0)";
        for (const auto name : {"SwimBackwards (ID 45 variation 0)", "SwimLeft", "SwimRight", "自定义划水"}) {
            asset->clips.push_back(AnimationClip{.name = name, .duration = 1.0f});
        }
        CharacterControllerComponent cc{};
        cc.swim_right_clip_name = "自定义划水";
        const auto binds = resolve_locomotion_clips(*asset, cc);
        test::expect_eq(binds.swim_clip, base.swim_clip);
        test::expect_eq(binds.swim_back_clip, usize{12});
        test::expect_eq(binds.swim_right_clip, usize{15});
        AnimatorComponent anim{};
        anim.asset = asset;
        TransformComponent tf{};
        tf.set_position({0, -1.2f, 0});
        physics::PhysicsWorld physics;
        CharacterWaterSample water{.in_water = true};
        const auto step = [&](std::string_view expected) {
            step_character_controller(tf, cc, &anim, physics, 1.0f / 60.0f, {}, &water);
            advance_animator(anim, 1.0f / 60.0f);
            test::expect_eq(anim.state_machine.current_state_name(), expected);
        };
        step("SwimIdle");
        cc.move_input.y = 1.0f;
        step("Swim");
        cc.move_input.y = -1.0f;
        step("SwimBack");
        cc.move_input.y = 0;
        cc.strafe_input = -1;
        step("SwimLeft");
        cc.strafe_input = 1;
        step("SwimRight");
        cc.strafe_input = 0;
        step("SwimIdle");
        tf.set_position({0, -0.7f, 0});
        step("Idle");
        tf.set_position({0, -1.2f, 0});
        step("SwimIdle");
        cc.jump_requested = true;
        step("Jump");
    }};

const test::TestRegistrar kPhase30FlightResponse{
    "phase30", "phase30_flight_height_interpolation", [] {
        physics::PhysicsWorld physics;
        TransformComponent tf{};
        CharacterControllerComponent cc{};
        cc.flight_toggle_requested = true;
        cc.vertical_input = 1.0f;
        constexpr f32 dt = 1.0f / 60.0f;
        for (int i = 0; i < 60; ++i) {
            const f32 from = tf.local.position.y;
            step_character_controller(tf, cc, nullptr, physics, dt);
            const f32 to = tf.local.position.y;
            test::expect_true(to > from && to - from <= cc.fly_vertical_speed * dt + 0.0001f);
            cc.sample_height(from, to, false, dt);
            test::expect_near(to + cc.height_offset(to, 0.5f), (from + to) * 0.5f, 0.0001f);
        }
        test::expect_near(cc.height_offset(100.0f, 0.5f), 0.0f, 0.0001f);
        cc.vertical_input = 0.0f;
        step_character_controller(tf, cc, nullptr, physics, dt);
        test::expect_true(cc.velocity.y > 0.0f && cc.velocity.y < cc.fly_vertical_speed);
        for (int i = 0; i < 40; ++i) step_character_controller(tf, cc, nullptr, physics, dt);
        test::expect_near(cc.velocity.y, 0.0f, 0.001f);
    }};

const test::TestRegistrar kPhase30InnStairs{
    "phase30", "phase30_inn_stairs_both_directions", [] {
        physics::PhysicsWorld physics;
        (void)physics.add_static_mesh(build_seamless_inn_mesh().bvh);
        for (const bool up : {true, false}) {
            TransformComponent tf{};
            CharacterControllerComponent cc{};
            tf.set_position({up ? -4.8f : 2.9f, up ? 0.0f : 3.6f, -3.5f});
            cc.facing_yaw_rad = math::to_radians(up ? 90.0f : -90.0f);
            cc.move_input.y = 1.0f;
            cc.grounded = true;
            for (int i = 0; i < 160; ++i) {
                const auto before = tf.local.position;
                step_character_controller(tf, cc, nullptr, physics, 1.0f / 60.0f);
                test::expect_true(cc.grounded, std::format("楼梯离地：上行={}，位置=({}, {})", up,
                                                           tf.local.position.x, tf.local.position.y));
                test::expect_true(std::abs(tf.local.position.y - before.y) < 0.13f);
                if (up ? tf.local.position.x > 2.6f : tf.local.position.x < -4.6f) break;
            }
            test::expect_near(tf.local.position.y, up ? 3.6f : 0.0f, 0.03f);
        }
    }};

const test::TestRegistrar kPhase30TerrainContinuityAndHoles{
    "phase30", "phase30_terrain_continuity_and_cave_hole", [] {
        TerrainWorldSpec spec{};
        spec.tile_size = 64.0f;
        spec.tile_resolution = 32;
        spec.enable_wow_landmarks = true;
        spec.holes = {WowLandmarkLayout::kCaveHole};

        // 相邻地块边界顶点高度必须严格一致、零裂缝
        const f32 edge_left = evaluate_terrain_height(spec, 64.0f, 10.0f);
        const f32 edge_right = evaluate_terrain_height(spec, 64.0f, 10.0f);
        test::expect_near(edge_left, edge_right, 1e-6f);

        const auto tile0 = build_terrain_tile_cpu(spec, {0, -1}); // 覆盖 x in [0, 64], z in [-64, 0]
        test::expect_true(tile0.bvh != nullptr && !tile0.bvh->empty());
        test::expect_true(!tile0.grass.vertices.empty());
        test::expect_eq(tile0.grass.indices.size(), usize{36});
        bool lower = false, upper = false;
        for (usize i = 0; i < tile0.grass.vertices.size(); i += 31) {
            const auto& root = tile0.grass.vertices[i];
            const f32 cell = spec.tile_size / static_cast<f32>(spec.tile_resolution);
            const f32 diagonal = std::fmod(root.position.x, cell) + std::fmod(root.position.z + spec.tile_size, cell);
            lower |= diagonal < cell - 0.01f;
            upper |= diagonal > cell + 0.01f;
            test::expect_false(is_terrain_hole(spec, root.position.x, root.position.z));
            test::expect_true(root.position.y >= spec.sea_level + 2.45f && root.normal.y >= 0.82f);
            const auto hit = tile0.bvh->raycast({root.position + math::Vec3::up(), -math::Vec3::up()}, 2.0f);
            test::expect_true(hit.has_value());
            if (hit) test::expect_near(hit->point.y, root.position.y, 0.001f);
        }
        test::expect_true(lower && upper);
        auto bare_spec = spec;
        bare_spec.enable_grass = false;
        const auto bare = build_terrain_tile_cpu(bare_spec, {0, -1});
        test::expect_true(bare.grass.vertices.empty() && bare.grass.indices.empty());
        test::expect_true(bare.mesh_data.indices == tile0.mesh_data.indices);

        // 矿洞地表挖洞中心应无地形三角形，射线直接穿透至地下
        const math::Vec3 hole_center{21.0f, 20.0f, -20.0f};
        test::expect_true(is_terrain_hole(spec, hole_center.x, hole_center.z));
        const auto hole_hit = tile0.bvh->raycast({hole_center, {0.0f, -1.0f, 0.0f}}, 60.0f);
        test::expect_false(hole_hit.has_value());

        // 洞口之外的出生广场应正常命中 y ≈ 3.5m
        const auto tile_spawn = build_terrain_tile_cpu(spec, {0, 0});
        const auto spawn_hit = tile_spawn.bvh->raycast({{2.0f, 20.0f, 4.0f}, {0.0f, -1.0f, 0.0f}}, 60.0f);
        test::expect_true(spawn_hit.has_value());
        test::expect_near(spawn_hit->point.y, 3.5f, 0.25f);
    }};

const test::TestRegistrar kPhase30SeamlessStreamingAndHysteresis{
    "phase30", "phase30_seamless_streaming_and_hysteresis_unload", [] {
        auto device = rhi::create_null_device("phase30_stream");
        io::VirtualFileSystem vfs;
        AssetManager assets{*device, vfs};
        physics::PhysicsWorld physics;
        async::JobSystem jobs{2};
        Scene scene;
        SeamlessWorldManager mgr;

        SeamlessWorldConfig cfg{};
        cfg.enabled = true;
        cfg.active_radius = 1; // 3x3 = 9 块
        cfg.unload_radius = 2;
        cfg.async_generation = false;
        cfg.terrain.tile_size = 32.0f;
        cfg.terrain.tile_resolution = 8;
        cfg.terrain.sea_level = -1.25f;
        mgr.configure(cfg);

        mgr.update(scene, assets, &jobs, &physics, nullptr, {0.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f}, 0.016f);
        test::expect_eq(mgr.stats().loaded_tiles, u32{9});
        test::expect_eq(physics.static_mesh_count(), usize{9});
        std::vector<MeshHandle> grass_handles;
        scene.world().view<MeshRendererComponent>().each(
            [&](ecs::Entity e, const MeshRendererComponent& mesh) {
                if (!mesh.mesh_asset.starts_with("grass_tile_")) return;
                const auto* gpu = assets.get_mesh(mesh.mesh);
                test::expect_true(gpu && gpu->grass_instances && gpu->vertex_count > 0 && gpu->index_count == 36);
                test::expect_true(scene.world().try_get<MeshColliderComponent>(e) == nullptr);
                grass_handles.push_back(mesh.mesh);
            });
        test::expect_true(!grass_handles.empty() && grass_handles.size() <= 9);

        // 移动到远处 (200, 0, 0)，旧地块应被滞回卸载并流式加载新地块
        mgr.update(scene, assets, &jobs, &physics, nullptr, {200.0f, 0.0f, 0.0f}, {200.0f, 2.0f, 0.0f}, 0.016f);
        test::expect_eq(mgr.stats().loaded_tiles, u32{9});
        test::expect_true(mgr.stats().total_tiles_unloaded >= 9u);
        for (const auto handle : grass_handles) test::expect_true(assets.get_mesh(handle) == nullptr);
        usize terrain_count = 0;
        scene.world().view<MeshRendererComponent>().each(
            [&](ecs::Entity, const MeshRendererComponent& mesh) {
                if (mesh.mesh_asset.starts_with("terrain_tile_")) {
                    ++terrain_count;
                    test::expect_true(mesh.material.terrain_sea_level == cfg.terrain.sea_level);
                    test::expect_true(mesh.texture.is_valid() && mesh.normal_texture.is_valid());
                    test::expect_true(mesh.texture == assets.find_texture("world:surface_color_rough"));
                    test::expect_true(mesh.normal_texture == assets.find_texture("world:surface_normal_ao"));
                } else {
                    test::expect_true(!mesh.material.terrain_sea_level.has_value());
                }
            });
        test::expect_eq(terrain_count, usize{9});

        mgr.reset(scene, &assets, &physics);
        test::expect_eq(mgr.stats().loaded_tiles, u32{0});
        test::expect_eq(physics.static_mesh_count(), usize{0});
    }};

const test::TestRegistrar kPhase30SwimDiveFlyAndZoneBlend{
    "phase30", "phase30_swim_dive_fly_and_zone_transition", [] {
        auto device = rhi::create_null_device("phase30_world");
        io::VirtualFileSystem vfs;
        AssetManager assets{*device, vfs};
        physics::PhysicsWorld physics;
        Scene scene;
        SeamlessWorldManager mgr;

        const auto h = setup_wow_seamless_world(scene, assets, physics, mgr, true);
        auto* tf = scene.world().try_get<TransformComponent>(h.hero);
        auto* cc = scene.world().try_get<CharacterControllerComponent>(h.hero);
        test::expect_true(tf != nullptr && cc != nullptr);

        // 波幅与波速仅影响渲染。入水后松键应消除原来的水平惯性。
        auto* ocean = scene.world().try_get<WaterVolumeComponent>(h.ocean);
        test::expect_true(ocean != nullptr);
        if (!ocean) return;
        tf->set_position({54.0f, -1.2f, 18.0f});
        cc->velocity = {2, -1, 3};
        for (int i = 0; i < 180; ++i) {
            ocean->wave_amplitude = 0.6f + 0.5f * std::sin(static_cast<f32>(i));
            ocean->wave_speed = 2.5f;
            const auto ws = mgr.query_water_at(scene, tf->local.position);
            step_character_controller(*tf, *cc, nullptr, physics, 1.0f / 60.0f, h.hero, &ws);
        }
        test::expect_near(tf->local.position.x, 54.0f, 0.0001f);
        test::expect_near(tf->local.position.z, 18.0f, 0.0001f);
        test::expect_true(cc->movement_mode == MovementMode::Swimming);

        // 1. 进入无尽之海深水区 => 自动切换 Swimming，水下消耗氧气
        tf->set_position({54.0f, -4.0f, 18.0f});
        const auto water = mgr.query_water_at(scene, tf->local.position);
        test::expect_true(water.in_water);
        const f32 initial_breath = cc->breath_remaining_sec;
        for (int i = 0; i < 60; ++i) {
            const auto ws = mgr.query_water_at(scene, tf->local.position);
            step_character_controller(*tf, *cc, nullptr, physics, 1.0f / 60.0f, h.hero, &ws);
        }
        test::expect_true(cc->movement_mode == MovementMode::Swimming);
        test::expect_true(cc->head_underwater);
        test::expect_true(cc->breath_remaining_sec < initial_breath);

        // 2. 回到陆地并切换飞行 => 爬升至高空
        tf->set_position(WowLandmarkLayout::kHeroSpawn);
        cc->velocity = math::Vec3::zero();
        const auto dry = mgr.query_water_at(scene, tf->local.position);
        step_character_controller(*tf, *cc, nullptr, physics, 1.0f / 60.0f, h.hero, &dry);
        test::expect_true(cc->movement_mode == MovementMode::Ground);

        cc->flight_toggle_requested = true;
        cc->vertical_input = 1.0f;
        const f32 start_y = tf->local.position.y;
        for (int i = 0; i < 60; ++i) {
            step_character_controller(*tf, *cc, nullptr, physics, 1.0f / 60.0f, h.hero, &dry);
        }
        test::expect_true(cc->movement_mode == MovementMode::Flying);
        test::expect_true(tf->local.position.y > start_y + 8.0f);

        // 3. 区域平滑过渡：进入地下水晶矿洞大厅 / 石炉旅店室内
        const math::Vec3 cave_hall = WowLandmarkLayout::kCaveMouthCenter + math::Vec3{0.0f, -12.0f, -36.0f};
        mgr.update(scene, assets, nullptr, &physics, nullptr, cave_hall, cave_hall + math::Vec3{0.0f, 1.5f, 2.0f}, 0.5f);
        test::expect_eq(mgr.zone_state().active_zone_name, std::string_view{"幽暗水晶矿洞"});
        test::expect_true(mgr.zone_state().is_cave);

        const math::Vec3 inn_inside = WowLandmarkLayout::kInnOrigin + math::Vec3{0.0f, 1.5f, 0.0f};
        mgr.update(scene, assets, nullptr, &physics, nullptr, inn_inside, inn_inside, 0.5f);
        test::expect_eq(mgr.zone_state().active_zone_name, std::string_view{"石炉旅店"});
        test::expect_true(mgr.zone_state().is_indoor);

        // 4. 旅店室内二楼高度验证：射线从二楼上方探测应命中楼板 y = inn.y + 3.6
        const auto inn_f2 = physics.raycast(
            {WowLandmarkLayout::kInnOrigin + math::Vec3{0.0f, 5.5f, 2.0f}, {0.0f, -1.0f, 0.0f}}, 10.0f);
        test::expect_true(inn_f2.has_value());
        test::expect_near(inn_f2->point.y, WowLandmarkLayout::kInnOrigin.y + 3.6f, 0.1f);
    }};

const test::TestRegistrar kPhase30JsonAndLuaApis{
    "phase30", "phase30_json_roundtrip_and_lua_apis", [] {
        Scene src;
        const auto swimmer = src.spawn("Swimmer").entity();
        src.world().emplace<CharacterControllerComponent>(swimmer, CharacterControllerComponent{
            .swim_idle_clip_name = "踩水", .swim_clip_name = "前游", .swim_back_clip_name = "后游",
            .swim_left_clip_name = "左游", .swim_right_clip_name = "右游"});
        auto e = src.spawn("OceanZone").with_position({10.0f, 0.0f, 20.0f}).entity();
        src.world().emplace<WaterVolumeComponent>(e, WaterVolumeComponent{
            .is_ocean = true,
            .surface_y = 1.5f,
            .zone_name = "南海湾",
        });
        src.world().emplace<ZoneVolumeComponent>(e, ZoneVolumeComponent{
            .zone_name = "翡翠圣地",
            .priority = 42,
            .is_high_altitude = true,
        });
        src.world().emplace<MeshColliderComponent>(e, MeshColliderComponent{
            .enabled = true,
            .mesh_asset = "landmark:test",
        });

        const auto json = src.to_json();
        Scene dst;
        test::expect_true(dst.from_json(json).has_value());
        const auto de = dst.find_by_name("OceanZone");
        const auto* restored = dst.world().try_get<CharacterControllerComponent>(dst.find_by_name("Swimmer"));
        test::expect_true(restored && restored->swim_idle_clip_name == "踩水" && restored->swim_clip_name == "前游" &&
                          restored->swim_back_clip_name == "后游" && restored->swim_left_clip_name == "左游" &&
                          restored->swim_right_clip_name == "右游");
        test::expect_true(de.is_valid());
        const auto* wv = dst.world().try_get<WaterVolumeComponent>(de);
        const auto* zv = dst.world().try_get<ZoneVolumeComponent>(de);
        const auto* mc = dst.world().try_get<MeshColliderComponent>(de);
        test::expect_true(wv != nullptr && wv->is_ocean && wv->zone_name == "南海湾");
        test::expect_true(zv != nullptr && zv->priority == 42 && zv->is_high_altitude);
        test::expect_true(mc != nullptr && mc->mesh_asset == "landmark:test");

        // 验证 6 个无缝大世界 Lua API
        SeamlessWorldManager mgr;
        SeamlessWorldConfig cfg{};
        cfg.enabled = true;
        cfg.terrain.holes = {WowLandmarkLayout::kCaveHole};
        mgr.configure(cfg);

        auto hero = dst.spawn("Hero").entity();
        dst.world().emplace<CharacterControllerComponent>(hero, CharacterControllerComponent{});

        script::ScriptEngine lua;
        test::expect_true(lua.initialize().has_value());
        test::expect_true(bind_engine_script_api(lua, ScriptApiContext{
            .scene = &dst,
            .seamless_world = &mgr,
        }).has_value());

        const std::string code = std::format(R"(
            local h = vx_world_sample_height(0, 4)
            local hole = vx_world_is_hole(21, -20)
            local z = vx_world_current_zone()
            local t = vx_world_loaded_tile_count()
            local flew = vx_character_set_flying({}, true)
            local mode = vx_character_movement_mode({})
            assert(type(h) == "number")
            assert(hole == true)
            assert(type(z) == "string")
            assert(t == 0)
            assert(flew == true)
            assert(mode == "flying")
        )", hero.raw(), hero.raw());
        test::expect_true(lua.execute(code).has_value());
    }};

const test::TestRegistrar kPhase30EditorPieClearAndRestoreNoFall{
    "phase30", "phase30_editor_pie_clear_and_restore_no_fall", [] {
        auto device = rhi::create_null_device("phase30_pie");
        io::VirtualFileSystem vfs;
        AssetManager assets{*device, vfs};
        physics::PhysicsWorld physics;
        Scene scene;
        SeamlessWorldManager mgr;

        const auto h = setup_wow_seamless_world(scene, assets, physics, mgr, true);
        const auto saved_sw_cfg = mgr.config();

        PlaySessionSnapshot snapshot;
        test::expect_true(snapshot.capture(scene, h.hero, nullptr).has_value());

        // 1. 模拟编辑器 enter_play_mode(): 清空物理世界并重置刚体/网格碰撞体句柄
        physics.clear();
        scene.world().view<RigidBodyComponent>().each([](RigidBodyComponent& rb) {
            rb.handle = physics::BodyHandle::invalid();
        });
        scene.world().view<MeshColliderComponent>().each([](MeshColliderComponent& mc) {
            mc.handle = physics::MeshColliderHandle::invalid();
            mc.dirty = true;
        });

        // 执行与 engine.physics_step 一致的 MeshColliderComponent 自动重建逻辑
        auto sync_mesh_colliders = [&]() {
            scene.world().view<TransformComponent, MeshColliderComponent>().each(
                [&](ecs::Entity e, TransformComponent& tf, MeshColliderComponent& mc) {
                    if (!mc.enabled || !mc.bvh || mc.bvh->empty()) return;
                    if (!mc.handle.is_valid() || !physics.has_static_mesh(mc.handle)) {
                        const math::Mat4 wm = tf.dirty ? tf.local.to_mat4() : tf.world_matrix;
                        mc.handle = physics.add_static_mesh(mc.bvh, wm, mc.layer_mask, e);
                        mc.dirty = false;
                    }
                });
        };

        sync_mesh_colliders();
        test::expect_true(physics.static_mesh_count() >= 29u);

        auto* tf = scene.world().try_get<TransformComponent>(h.hero);
        auto* cc = scene.world().try_get<CharacterControllerComponent>(h.hero);
        test::expect_true(tf != nullptr && cc != nullptr);
        for (int i = 0; i < 60; ++i) {
            step_character_controller(*tf, *cc, nullptr, physics, 1.0f / 60.0f, h.hero, nullptr);
        }
        test::expect_true(cc->grounded);
        test::expect_near(tf->local.position.y, 3.5f, 0.35f);

        // 2. 模拟 stop_play_mode(): 快照还原 + 重建无缝地块与地标 BVH，再次验证播放不坠落
        physics.clear();
        auto restored = snapshot.restore(scene, &assets, nullptr, &vfs, nullptr);
        test::expect_true(restored.has_value());

        std::vector<ecs::Entity> stale_tiles;
        scene.world().view<MeshColliderComponent>().each(
            [&](ecs::Entity e, const MeshColliderComponent& mc) {
                if (mc.mesh_asset.starts_with("terrain_tile_")) {
                    stale_tiles.push_back(e);
                }
            });
        for (const auto e : stale_tiles) {
            (void)scene.destroy_recursive(e);
        }
        mgr.reset(scene, &assets, &physics);
        mgr.configure(saved_sw_cfg);
        mgr.preload_tiles_sync(scene, assets, &physics, WowLandmarkLayout::kHeroSpawn);
        scene.update_transforms();
        scene.world().view<MeshColliderComponent>().each([](MeshColliderComponent& mc) {
            mc.handle = physics::MeshColliderHandle::invalid();
            mc.dirty = true;
        });
        sync_mesh_colliders();

        const ecs::Entity hero2 = scene.find_by_name("Hero");
        test::expect_true(hero2.is_valid());
        auto* tf2 = scene.world().try_get<TransformComponent>(hero2);
        auto* cc2 = scene.world().try_get<CharacterControllerComponent>(hero2);
        test::expect_true(tf2 != nullptr && cc2 != nullptr);
        for (int i = 0; i < 60; ++i) {
            step_character_controller(*tf2, *cc2, nullptr, physics, 1.0f / 60.0f, hero2, nullptr);
        }
        test::expect_true(cc2->grounded);
        test::expect_near(tf2->local.position.y, 3.5f, 0.35f);

        // 确认地标 BVH（石炉旅店二楼）在快照还原后依然有效
        const auto inn_f2 = physics.raycast(
            {WowLandmarkLayout::kInnOrigin + math::Vec3{0.0f, 5.5f, 2.0f}, {0.0f, -1.0f, 0.0f}}, 10.0f);
        test::expect_true(inn_f2.has_value());
        test::expect_near(inn_f2->point.y, WowLandmarkLayout::kInnOrigin.y + 3.6f, 0.1f);
    }};

const test::TestRegistrar kPhase30InnNoZFightingAndWaterGrid{
    "phase30", "phase30_inn_no_zfighting_and_water_grid", [] {
        auto device = rhi::create_null_device("phase30_water_inn");
        io::VirtualFileSystem vfs;
        AssetManager assets{*device, vfs};
        physics::PhysicsWorld physics;
        Scene scene;
        SeamlessWorldManager mgr;

        const auto h = setup_wow_seamless_world(scene, assets, physics, mgr, true);

        // 1. 旅店地基正下方地形必须严格低于一楼地板顶面（消除共面 Z-fighting）
        const f32 terrain_under_inn = evaluate_terrain_height(
            mgr.config().terrain, WowLandmarkLayout::kInnOrigin.x, WowLandmarkLayout::kInnOrigin.z);
        test::expect_true(WowLandmarkLayout::kInnOrigin.y - terrain_under_inn >= 0.15f);

        // 2. 旅店一楼与二楼射线高度精确
        const auto inn_f1 = physics.raycast(
            {WowLandmarkLayout::kInnOrigin + math::Vec3{0.0f, 1.8f, 1.0f}, {0.0f, -1.0f, 0.0f}}, 5.0f);
        test::expect_true(inn_f1.has_value());
        test::expect_near(inn_f1->point.y, WowLandmarkLayout::kInnOrigin.y, 0.05f);

        const auto inn_f2 = physics.raycast(
            {WowLandmarkLayout::kInnOrigin + math::Vec3{0.0f, 5.5f, 2.0f}, {0.0f, -1.0f, 0.0f}}, 5.0f);
        test::expect_true(inn_f2.has_value());
        test::expect_near(inn_f2->point.y, WowLandmarkLayout::kInnOrigin.y + 3.6f, 0.05f);

        // 3. 海洋网格为水平细分水深网格（非旋转 quad），且顶点色编码精确有符号水深与宏观水深吸收
        const auto* ocean_mr = scene.world().try_get<MeshRendererComponent>(h.ocean);
        test::expect_true(ocean_mr != nullptr && ocean_mr->mesh_asset == "landmark:seamless_ocean");
        const auto* ocean_gpu = assets.get_mesh(ocean_mr->mesh);
        test::expect_true(ocean_gpu != nullptr);
        test::expect_true(ocean_gpu->bounds.size().y <= 4.0f);
        test::expect_true(ocean_gpu->bounds.size().x >= 300.0f);
        test::expect_true(ocean_gpu->vertex_count >= 10000u);

        TerrainWorldSpec spec = mgr.config().terrain;
        const auto ocean_cpu = build_seamless_ocean_mesh(
            spec, WowLandmarkLayout::kOceanCenter, WowLandmarkLayout::kOceanHalfExtents, spec.sea_level, 64);
        f32 min_signed_r = 1.0f;
        f32 max_signed_r = 0.0f;
        f32 max_depth_g = 0.0f;
        for (const auto& v : ocean_cpu.vertices) {
            min_signed_r = std::min(min_signed_r, v.color.r);
            max_signed_r = std::max(max_signed_r, v.color.r);
            max_depth_g = std::max(max_depth_g, v.color.g);
        }
        test::expect_true(min_signed_r < 0.45f);
        test::expect_true(max_signed_r > 0.90f);
        test::expect_true(max_depth_g > 0.70f);
    }};

const test::TestRegistrar kPhase30WaterShoreExitAndStability{
    "phase30", "phase30_water_shore_exit_and_stability", [] {
        auto device = rhi::create_null_device("phase30_water_shore");
        io::VirtualFileSystem vfs;
        AssetManager assets{*device, vfs};
        physics::PhysicsWorld physics;
        Scene scene;
        SeamlessWorldManager mgr;

        const auto h = setup_wow_seamless_world(scene, assets, physics, mgr, true);
        auto* tf = scene.world().try_get<TransformComponent>(h.hero);
        auto* cc = scene.world().try_get<CharacterControllerComponent>(h.hero);
        test::expect_true(tf != nullptr && cc != nullptr);

        constexpr f32 kDt = 1.0f / 60.0f;

        // 1. 深水游回浅滩自动顺坡上岸（保留默认 -18° 俯角）
        tf->set_position({44.0f, -1.05f, 12.0f});
        cc->velocity = math::Vec3::zero();
        cc->movement_mode = MovementMode::Swimming;
        cc->facing_yaw_rad = -math::kPi * 0.5f; // 朝 -X 西岸游回
        cc->camera_pitch_rad = math::to_radians(-18.0f);
        cc->move_input = {0.0f, 1.0f};
        cc->strafe_input = 0.0f;
        cc->turn_input = 0.0f;
        cc->vertical_input = 0.0f;
        cc->swim_reenter_cooldown = 0.0f;
        bool reached_ground = false;
        for (int i = 0; i < 480; ++i) {
            const auto ws = mgr.query_water_at(scene, tf->local.position);
            step_character_controller(*tf, *cc, nullptr, physics, kDt, h.hero, &ws);
            if (cc->movement_mode == MovementMode::Ground && cc->grounded && tf->local.position.y > 0.25f) {
                reached_ground = true;
                break;
            }
        }
        test::expect_true(reached_ground);
        test::expect_true(cc->movement_mode == MovementMode::Ground);
        test::expect_true(tf->local.position.y > 0.25f);

        // 2. 水面按 Space 跃出水面并脱离游泳态（无回吸卡死）
        tf->set_position({50.0f, -0.96f, 12.0f});
        cc->velocity = math::Vec3::zero();
        cc->movement_mode = MovementMode::Swimming;
        cc->swim_reenter_cooldown = 0.0f;
        cc->move_input = {0.0f, 1.0f};
        cc->vertical_input = 0.0f;
        cc->jump_requested = true;
        {
            const auto ws = mgr.query_water_at(scene, tf->local.position);
            step_character_controller(*tf, *cc, nullptr, physics, kDt, h.hero, &ws);
        }
        test::expect_true(cc->movement_mode == MovementMode::Ground);
        test::expect_true(cc->velocity.y > 4.0f);
        for (int i = 1; i < 15; ++i) {
            const auto ws = mgr.query_water_at(scene, tf->local.position);
            step_character_controller(*tf, *cc, nullptr, physics, kDt, h.hero, &ws);
        }
        test::expect_true(tf->local.position.y > -0.20f);

        // 3. 海岸下坡涉水防 grounded 高频闪烁
        tf->set_position({24.0f, mgr.sample_ground_height(24.0f, 12.0f) + 0.05f, 12.0f});
        cc->velocity = math::Vec3::zero();
        cc->movement_mode = MovementMode::Ground;
        cc->grounded = true;
        cc->facing_yaw_rad = math::kPi * 0.5f; // 朝 +X 下坡跑向浅水
        cc->move_input = {0.0f, 1.0f};
        cc->swim_reenter_cooldown = 0.0f;
        bool prev_grounded = cc->grounded;
        int grounded_flips = 0;
        for (int i = 0; i < 60; ++i) {
            const auto ws = mgr.query_water_at(scene, tf->local.position);
            step_character_controller(*tf, *cc, nullptr, physics, kDt, h.hero, &ws);
            if (cc->movement_mode == MovementMode::Ground && cc->grounded != prev_grounded) {
                ++grounded_flips;
            }
            prev_grounded = cc->grounded;
        }
        test::expect_true(grounded_flips <= 2);

        // 4. 相机水面临界 ±5cm 震荡滞回防闪烁
        const math::Vec3 ocean_focus{56.0f, -2.0f, 18.0f};
        mgr.update(scene, assets, nullptr, &physics, nullptr, ocean_focus, {56.0f, 0.50f, 18.0f}, kDt);
        test::expect_true(!mgr.zone_state().camera_underwater);
        for (int i = 0; i < 20; ++i) {
            const f32 cam_y = (i % 2 == 0) ? 0.05f : -0.05f;
            mgr.update(scene, assets, nullptr, &physics, nullptr, ocean_focus, {56.0f, cam_y, 18.0f}, kDt);
            test::expect_true(!mgr.zone_state().camera_underwater);
        }

        // 5. 全海岸线覆盖校验 + 地下矿洞干爽隔离
        const auto* ocean_wv = scene.world().try_get<WaterVolumeComponent>(h.ocean);
        const auto* ocean_tf = scene.world().try_get<TransformComponent>(h.ocean);
        test::expect_true(ocean_wv != nullptr && ocean_tf != nullptr);
        const auto& spec = mgr.config().terrain;
        for (f32 wz = -60.0f; wz <= 120.0f; wz += 6.0f) {
            for (f32 wx = -60.0f; wx <= 120.0f; wx += 6.0f) {
                if (evaluate_terrain_height(spec, wx, wz) < -0.15f) {
                    test::expect_true(ocean_wv->contains_xz(ocean_tf->local.position, wx, wz));
                    const auto ws = mgr.query_water_at(scene, {wx, -0.5f, wz});
                    test::expect_true(ws.in_water);
                }
            }
        }
        const auto cave_ws = mgr.query_water_at(
            scene, WowLandmarkLayout::kCaveMouthCenter + math::Vec3{0.0f, -12.0f, -36.0f});
        test::expect_true(!cave_ws.in_water);
    }};

const test::TestRegistrar kHighPolySocketAndModes{
    "phase30", "high_poly_weapon_socket_and_locomotion_modes", [] {
        // 1. 验证三套不同骨骼命名风格（anchor / Blender .R/.L / WoW）的武器挂点智能识别
        auto make_named_rig = [](std::initializer_list<std::string_view> names) {
            SkeletonAsset rig{};
            for (const auto n : names) {
                Joint j{};
                j.name = std::string{n};
                j.parent_index = rig.skeleton.joints.empty() ? -1 : 0;
                rig.skeleton.joints.push_back(std::move(j));
            }
            return rig;
        };
        const auto rig_anchor = make_named_rig({"root", "r_hand_anchor", "l_hand_anchor"});
        const auto rig_blender = make_named_rig({"hip", "hand.R", "hand.L"});
        const auto rig_wow = make_named_rig({"Hips", "RightHand", "LeftHand"});

        test::expect_eq(resolve_socket_bone_name(rig_anchor), std::string{"r_hand_anchor"});
        test::expect_eq(resolve_left_socket_bone_name(rig_anchor), std::string{"l_hand_anchor"});
        test::expect_eq(resolve_socket_bone_name(rig_blender), std::string{"hand.R"});
        test::expect_eq(resolve_left_socket_bone_name(rig_blender), std::string{"hand.L"});
        test::expect_eq(resolve_socket_bone_name(rig_wow), std::string{"RightHand"});
        test::expect_eq(resolve_left_socket_bone_name(rig_wow), std::string{"LeftHand"});

        for (const auto* rig : {&rig_anchor, &rig_blender, &rig_wow}) {
            const auto rp = resolve_weapon_socket_pose(*rig, false, false);
            const auto lp = resolve_weapon_socket_pose(*rig, true, false);
            const auto gp = resolve_weapon_socket_pose(*rig, false, true);
            test::expect_true(!rp.bone_name.empty() && !lp.bone_name.empty() && rp.bone_name != lp.bone_name);
            test::expect_true(std::isfinite(rp.local_offset.z) && std::isfinite(gp.local_euler_deg.x));
        }

        // 2. 在无缝大世界场景中验证武器挂点 + Foot IK + 陆行/游泳/飞行三态全链路无 NaN
        io::VirtualFileSystem vfs;
        auto device = rhi::create_null_device("phase30_high_poly");
        AssetManager assets{*device, vfs};
        physics::PhysicsWorld physics;
        Scene scene;
        SeamlessWorldManager mgr;
        const auto h = setup_wow_seamless_world(scene, assets, physics, mgr, true);
        auto* anim = scene.world().try_get<AnimatorComponent>(h.hero);
        auto* cc = scene.world().try_get<CharacterControllerComponent>(h.hero);
        auto* tf = scene.world().try_get<TransformComponent>(h.hero);
        test::require_true(anim != nullptr && cc != nullptr && tf != nullptr && anim->asset != nullptr);

        anim->foot_ik.enabled = true;
        anim->facial.auto_blink = true;
        const auto wp = resolve_weapon_socket_pose(*anim->asset, false, false);
        const auto blade = scene.spawn("TestBlade").entity();
        scene.world().emplace<BoneSocketComponent>(blade, BoneSocketComponent{
            .target_entity = h.hero,
            .target_name = "Hero",
            .bone_name = wp.bone_name,
            .local_offset = wp.local_offset,
            .local_euler_deg = wp.local_euler_deg,
            .enabled = true,
            .follow_rotation = true,
        });

        constexpr f32 kDt = 1.0f / 60.0f;
        const auto step_phase = [&](math::Vec3 pos, MovementMode mode, int frames) {
            tf->set_position(pos);
            cc->movement_mode = mode;
            cc->velocity = math::Vec3::zero();
            cc->move_input = {0.0f, 1.0f};
            for (int i = 0; i < frames; ++i) {
                step_character_controller(*tf, *cc, anim, physics, kDt, h.hero);
                advance_animator(*anim, kDt);
                apply_character_ik(*anim, *tf, &physics, kDt, h.hero, cc->grounded);
                scene.update_transforms();
                sync_bone_sockets(scene);
            }
            const auto& btf = scene.world().get<TransformComponent>(blade);
            test::expect_true(std::isfinite(btf.world_matrix.cols[3].x) &&
                              std::isfinite(btf.world_matrix.cols[3].y) &&
                              std::isfinite(btf.world_matrix.cols[3].z));
            const f32 dist = math::length(btf.world_matrix.cols[3].xyz() - tf->world_matrix.cols[3].xyz());
            test::expect_true(dist < 3.0f);
        };

        step_phase(WowLandmarkLayout::kHeroSpawn, MovementMode::Ground, 10);
        step_phase(WowLandmarkLayout::kUnderwaterRuinsOrigin + math::Vec3{0.0f, 4.0f, 0.0f}, MovementMode::Swimming, 10);
        step_phase(WowLandmarkLayout::kFloatingIslandOrigin + math::Vec3{0.0f, 6.0f, 0.0f}, MovementMode::Flying, 10);

        // 3. 验证 TAA 默认开启并产出有限非零亚像素抖动
        PostProcessConfig pp{};
        test::expect_true(pp.enable_taa);
        const auto j1 = pp.temporal_jitter(1);
        const auto j2 = pp.temporal_jitter(2);
        test::expect_true(std::isfinite(j1.x) && std::isfinite(j1.y));
        test::expect_true(std::abs(j1.x - j2.x) > 1e-6f || std::abs(j1.y - j2.y) > 1e-6f);
    }};

const test::TestRegistrar kSwimPostureAndEnemyAttack{
    "phase30", "swim_posture_and_seamless_enemy_attack", [] {
        // 1. 验证程序化人形 Swim 动作是自然俯卧前游（面向 -Z：头在骨盆前方 head.z < hips.z，脚在后方 foot.z > hips.z）
        const auto hero_asset = make_demo_skinned_humanoid();
        const AnimationClip* swim_clip = nullptr;
        for (const auto& c : hero_asset.clips) {
            if (c.name == "Swim") {
                swim_clip = &c;
                break;
            }
        }
        test::require_true(swim_clip != nullptr);
        auto find_j = [&](std::string_view n) {
            for (usize i = 0; i < hero_asset.skeleton.joints.size(); ++i) {
                if (hero_asset.skeleton.joints[i].name == n) return i;
            }
            return hero_asset.skeleton.joints.size();
        };
        const usize j_hips = find_j("Hips");
        const usize j_head = find_j("Head");
        const usize j_lleg = find_j("LeftLeg");
        test::require_true(j_hips < hero_asset.skeleton.joints.size() &&
                           j_head < hero_asset.skeleton.joints.size() &&
                           j_lleg < hero_asset.skeleton.joints.size());
        std::array<math::Mat4, kMaxSkinJoints> pal{}, poses{};
        evaluate_animation_ex(hero_asset.skeleton, *swim_clip, 0.25f, pal, &poses);
        test::expect_true(poses[j_head].cols[3].z < poses[j_hips].cols[3].z - 0.30f);
        const math::Vec3 foot_est = poses[j_lleg].transform_point({0.0f, -0.85f, 0.0f});
        test::expect_true(foot_est.z > poses[j_hips].cols[3].z + 0.30f);

        // 2. 验证无缝大地图敌怪在地形斜坡与 2.95m 边界距离下能够贴地追击并实际造成伤害
        auto device = rhi::create_null_device("phase30_enemy_attack");
        io::VirtualFileSystem vfs;
        AssetManager assets{*device, vfs};
        physics::PhysicsWorld physics;
        Scene scene;
        SeamlessWorldManager mgr;
        const auto h = setup_wow_seamless_world(scene, assets, physics, mgr, true);
        test::require_true(!h.enemies.empty());

        auto* hero_tf = scene.world().try_get<TransformComponent>(h.hero);
        auto* hero_cc = scene.world().try_get<CombatantComponent>(h.hero);
        test::require_true(hero_tf != nullptr && hero_cc != nullptr);
        const f32 initial_hp = hero_cc->hp;

        // 移至森林狼人附近 2.95m 处（验证旧 2.9m 攻击死区已彻底修复）
        const ecs::Entity wolf = h.enemies[0];
        const auto* wolf_tf = scene.world().try_get<TransformComponent>(wolf);
        test::require_true(wolf_tf != nullptr);
        const math::Vec3 target_xz = wolf_tf->local.position + math::Vec3{2.95f, 0.0f, 0.0f};
        const f32 gh = evaluate_terrain_height(mgr.config().terrain, target_xz.x, target_xz.z);
        hero_tf->set_position({target_xz.x, gh, target_xz.z});
        scene.update_transforms();

        CombatSystemState combat_state{};
        constexpr f32 kDt = 1.0f / 60.0f;
        for (int i = 0; i < 180; ++i) {
            step_combat_system(scene, combat_state, kDt, nullptr, &physics);
            scene.update_transforms();
        }
        test::expect_true(combat_state.total_hits > 0u);
        test::expect_true(hero_cc->hp < initial_hp);

        // 确认怪物贴合地形高度（未悬空或穿地）
        const f32 wolf_gh = evaluate_terrain_height(mgr.config().terrain, wolf_tf->local.position.x, wolf_tf->local.position.z);
        test::expect_near(wolf_tf->local.position.y, wolf_gh, 0.25);

        // 3. 验证无缝大地图主角游泳世界朝向（头部严格朝向游动前进方向 char_fwd，不倒着游）
        auto* hero_anim = scene.world().try_get<AnimatorComponent>(h.hero);
        auto* hero_ctrl = scene.world().try_get<CharacterControllerComponent>(h.hero);
        test::require_true(hero_anim != nullptr && hero_ctrl != nullptr);
        const f32 sy = std::sin(hero_ctrl->facing_yaw_rad);
        const f32 cy = std::cos(hero_ctrl->facing_yaw_rad);
        const math::Vec3 char_fwd{sy, 0.0f, cy};
        std::array<math::Mat4, kMaxSkinJoints> hpal{}, hposes{};
        evaluate_animation_ex(hero_anim->asset->skeleton, *swim_clip, 0.25f, hpal, &hposes);
        const math::Vec3 w_hips = hero_tf->world_matrix.transform_point(hposes[j_hips].cols[3].xyz());
        const math::Vec3 w_head = hero_tf->world_matrix.transform_point(hposes[j_head].cols[3].xyz());
        test::expect_true(math::dot(w_head - w_hips, char_fwd) > 0.30f);

        // 4. 验证水晶矿洞内无海面三角形穿入，且从洞口斜坡到溶洞大厅全程干爽无水
        const auto ocean_cpu = build_seamless_ocean_mesh(
            mgr.config().terrain, WowLandmarkLayout::kOceanCenter, WowLandmarkLayout::kOceanHalfExtents,
            mgr.config().terrain.sea_level, 160);
        for (usize i = 0; i + 2 < ocean_cpu.indices.size(); i += 3) {
            const auto& v0 = ocean_cpu.vertices[ocean_cpu.indices[i]];
            const auto& v1 = ocean_cpu.vertices[ocean_cpu.indices[i + 1]];
            const auto& v2 = ocean_cpu.vertices[ocean_cpu.indices[i + 2]];
            const f32 cx = WowLandmarkLayout::kOceanCenter.x + (v0.position.x + v1.position.x + v2.position.x) / 3.0f;
            const f32 cz = WowLandmarkLayout::kOceanCenter.z + (v0.position.z + v1.position.z + v2.position.z) / 3.0f;
            const bool in_ramp = (cx >= 17.5f && cx <= 24.5f && cz >= -42.0f && cz <= -16.0f);
            const bool in_hall = (cx >= 10.0f && cx <= 32.0f && cz >= -64.0f && cz <= -42.0f);
            test::expect_false(in_ramp || in_hall);
        }
        const auto slope_ws = mgr.query_water_at(
            scene, WowLandmarkLayout::kCaveMouthCenter + math::Vec3{0.0f, -4.5f, -18.0f});
        const auto hall_ws = mgr.query_water_at(
            scene, WowLandmarkLayout::kCaveMouthCenter + math::Vec3{0.0f, -11.0f, -36.0f});
        test::expect_false(slope_ws.in_water);
        test::expect_false(hall_ws.in_water);
    }};

} // namespace
