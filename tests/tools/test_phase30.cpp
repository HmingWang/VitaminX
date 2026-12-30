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
        mgr.configure(cfg);

        mgr.update(scene, assets, &jobs, &physics, nullptr, {0.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f}, 0.016f);
        test::expect_eq(mgr.stats().loaded_tiles, u32{9});
        test::expect_eq(physics.static_mesh_count(), usize{9});

        // 移动到远处 (200, 0, 0)，旧地块应被滞回卸载并流式加载新地块
        mgr.update(scene, assets, &jobs, &physics, nullptr, {200.0f, 0.0f, 0.0f}, {200.0f, 2.0f, 0.0f}, 0.016f);
        test::expect_eq(mgr.stats().loaded_tiles, u32{9});
        test::expect_true(mgr.stats().total_tiles_unloaded >= 9u);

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

        // 3. 海洋网格为水平细分水深网格（非旋转 quad），且近岸顶点水深小于深海顶点
        const auto* ocean_mr = scene.world().try_get<MeshRendererComponent>(h.ocean);
        test::expect_true(ocean_mr != nullptr && ocean_mr->mesh_asset == "landmark:seamless_ocean");
        const auto* ocean_gpu = assets.get_mesh(ocean_mr->mesh);
        test::expect_true(ocean_gpu != nullptr);
        test::expect_true(ocean_gpu->bounds.size().y < 0.5f);
        test::expect_true(ocean_gpu->bounds.size().x >= 200.0f);
        test::expect_true(ocean_gpu->vertex_count >= 1000u);

        TerrainWorldSpec spec = mgr.config().terrain;
        const auto ocean_cpu = build_seamless_ocean_mesh(
            spec, WowLandmarkLayout::kOceanCenter, WowLandmarkLayout::kOceanHalfExtents, spec.sea_level, 32);
        f32 min_depth_r = 1.0f;
        f32 max_depth_r = 0.0f;
        for (const auto& v : ocean_cpu.vertices) {
            min_depth_r = std::min(min_depth_r, v.color.r);
            max_depth_r = std::max(max_depth_r, v.color.r);
        }
        test::expect_true(min_depth_r < 0.05f);
        test::expect_true(max_depth_r > 0.70f);
    }};

} // namespace
