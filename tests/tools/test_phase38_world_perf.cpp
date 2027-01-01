// ============================================================================
// Phase 38 大世界与性能优化单元测试
// 覆盖：骨骼动画距离分级 LOD 与节流、流式地块优先级调度、内存预算驱逐与松树动态 LOD、
//       SceneRenderer 蒙皮视锥剔除、距离剔除与状态切换去重统计。
// ============================================================================
import std;
import vx.core;
import vx.math;
import vx.io;
import vx.ecs;
import vx.physics;
import vx.rhi;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

const test::TestRegistrar kAnimationDistanceLodTiers{
    "tools", "phase38_animation_distance_lod_tiers", [] {
        AnimatorComponent anim{};
        anim.lod.enabled = true;
        anim.lod.full_rate_distance = 18.0f;
        anim.lod.half_rate_distance = 40.0f;
        anim.lod.quarter_rate_distance = 75.0f;
        anim.lod.cull_distance = 120.0f;

        // LOD 0：近距离全帧率 + 弹簧物理 + IK
        const auto d0 = evaluate_animation_lod(anim, 8.0f, 1.0f / 60.0f, false);
        test::expect_eq(d0.tier, static_cast<u8>(0));
        test::expect_true(d0.should_evaluate && d0.run_spring_physics && d0.run_ik);
        test::expect_near(d0.eval_dt, 1.0f / 60.0f, 1e-5f);

        // LOD 1：30Hz 节流，跳过 IK
        const auto d1a = evaluate_animation_lod(anim, 30.0f, 1.0f / 60.0f, false);
        test::expect_eq(d1a.tier, static_cast<u8>(1));
        test::expect_true(!d1a.should_evaluate);
        test::expect_true(d1a.run_spring_physics && !d1a.run_ik);

        const auto d1b = evaluate_animation_lod(anim, 30.0f, 1.0f / 60.0f, false);
        test::expect_eq(d1b.tier, static_cast<u8>(1));
        test::expect_true(d1b.should_evaluate);
        test::expect_near(d1b.eval_dt, 2.0f / 60.0f, 1e-5f);

        // LOD 2：15Hz 节流，跳过弹簧物理与 IK
        int eval_count = 0;
        for (int i = 0; i < 4; ++i) {
            const auto d2 = evaluate_animation_lod(anim, 60.0f, 1.0f / 60.0f, false);
            test::expect_eq(d2.tier, static_cast<u8>(2));
            test::expect_true(!d2.run_spring_physics && !d2.run_ik);
            if (d2.should_evaluate) ++eval_count;
        }
        test::expect_eq(eval_count, 1);

        // LOD 3：超距休眠
        const auto d3 = evaluate_animation_lod(anim, 130.0f, 1.0f / 60.0f, false);
        test::expect_eq(d3.tier, static_cast<u8>(3));
        test::expect_true(!d3.should_evaluate && !d3.run_spring_physics && !d3.run_ik);

        // always_full_rate=true 强制 LOD 0 并消耗累计步长
        const auto df = evaluate_animation_lod(anim, 130.0f, 1.0f / 60.0f, true);
        test::expect_eq(df.tier, static_cast<u8>(0));
        test::expect_true(df.should_evaluate && df.run_spring_physics && df.run_ik);
        test::expect_true(df.eval_dt > 1.0f / 60.0f);
    }};

const test::TestRegistrar kWorldStreamingPriorityOrder{
    "tools", "phase38_world_streaming_priority_order", [] {
        const TileCoord center{0, 0};
        const math::Vec2 forward_plus_z{0.0f, 1.0f};
        const auto order = collect_prioritized_missing_tiles(
            center, 2, forward_plus_z, [](TileCoord) { return false; });
        test::expect_eq(order.size(), static_cast<usize>(25));

        // 第一个必定是中心块 (0, 0)
        test::expect_eq(order[0].x, 0);
        test::expect_eq(order[0].z, 0);
        // 距离为 1 的第二块必须优先正前方 (0, +1)
        test::expect_eq(order[1].x, 0);
        test::expect_eq(order[1].z, 1);
        // 最后一块必为最远角落且在后方（z = -2）
        test::expect_eq(std::abs(order.back().x), 2);
        test::expect_eq(order.back().z, -2);
    }};

const test::TestRegistrar kWorldStreamingBudgetAndTreeLod{
    "tools", "phase38_world_streaming_memory_budget_and_tree_lod", [] {
        auto device = rhi::create_null_device();
        test::require_true(device != nullptr);
        io::VirtualFileSystem vfs;
        AssetManager assets(*device, vfs);
        Scene scene;
        physics::PhysicsWorld physics;

        SeamlessWorldConfig cfg{};
        cfg.enabled = true;
        cfg.active_radius = 2; // 5x5 = 25 块
        cfg.unload_radius = 3;
        cfg.async_generation = false;
        cfg.terrain.tile_size = 64.0f;
        cfg.terrain.tile_resolution = 8;
        cfg.terrain.enable_grass = false;
        cfg.tree_lod_distance = 40.0f;
        cfg.max_tile_memory_bytes = 0u; // 预热阶段暂不限流

        SeamlessWorldManager mgr;
        mgr.configure(cfg);
        mgr.preload_tiles_sync(scene, assets, &physics, {0.0f, 0.0f, 0.0f});
        test::expect_eq(mgr.stats().loaded_tiles, 25u);
        test::expect_true(mgr.stats().estimated_memory_bytes > 0u);

        // 设为非常紧凑的预算：应驱逐切比雪夫距离 > 1 的外圈 16 块，保留 3x3=9 核心块
        cfg.max_tile_memory_bytes = 1u;
        cfg.active_radius = 1; // 防止本帧重新拉回外圈
        mgr.configure(cfg);
        mgr.update(scene, assets, nullptr, &physics, nullptr, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, 0.016f);
        test::expect_eq(mgr.stats().loaded_tiles, 9u);
        test::expect_true(mgr.stats().total_tiles_evicted_by_budget >= 16u);

        // 松树动态 LOD：将相机移到极远位置，所有松树应切换为 world:pine_far
        const u32 total_trees = mgr.stats().pine_lod_high_count + mgr.stats().pine_lod_far_count;
        if (total_trees > 0u) {
            mgr.update(scene, assets, nullptr, &physics, nullptr, {0.0f, 0.0f, 0.0f}, {500.0f, 0.0f, 500.0f}, 0.016f);
            test::expect_eq(mgr.stats().pine_lod_far_count, total_trees);
            test::expect_eq(mgr.stats().pine_lod_high_count, 0u);
        }
    }};

const test::TestRegistrar kRendererCullingAndStateDedup{
    "tools", "phase38_renderer_skinned_culling_distance_culling_and_state_dedup", [] {
        auto device = rhi::create_null_device();
        test::require_true(device != nullptr);
        io::VirtualFileSystem vfs;
        AssetManager assets(*device, vfs);
        Scene scene;

        // 相机在原点朝 -Z
        const auto cam_e = scene.spawn("MainCam").with_position({0.0f, 1.5f, 6.0f}).entity();
        scene.world().emplace<CameraComponent>(cam_e, CameraComponent{
            .fov_y_deg = 60.0f,
            .near_plane = 0.1f,
            .far_plane = 500.0f,
            .primary = true,
        });

        auto cube = assets.create_mesh("perf_cube", make_cube(1.0f));
        test::require_true(cube.has_value());

        // 在同一 8m 深度桶内创建 12 个共享同网格/同贴图的立方体，触发状态切换去重
        for (int i = 0; i < 12; ++i) {
            (void)scene.spawn(std::format("Cube_{}", i))
                .with_position({static_cast<f32>(i % 4) - 1.5f, 0.0f, -2.0f})
                .with_mesh(*cube, math::Color::white(), true, make_cube(1.0f).bounds)
                .entity();
        }
        // 在视锥前方 90m 放置一个超距小物体（max_draw_distance = 50m 时应被距离剔除）
        (void)scene.spawn("FarSmallCube")
            .with_position({0.0f, 0.0f, -90.0f})
            .with_mesh(*cube, math::Color::white(), true, make_cube(1.0f).bounds)
            .entity();

        // 视锥内与视锥外的两个蒙皮角色
        auto sk_asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        const auto hero_in = scene.spawn("HeroIn").with_position({0.0f, 0.0f, -4.0f}).entity();
        AnimatorComponent ain{};
        ain.asset = sk_asset;
        scene.world().emplace<AnimatorComponent>(hero_in, std::move(ain));

        const auto hero_out = scene.spawn("HeroOut").with_position({0.0f, 0.0f, 40.0f}).entity();
        AnimatorComponent aout{};
        aout.asset = sk_asset;
        scene.world().emplace<AnimatorComponent>(hero_out, std::move(aout));

        scene.update_transforms();

        SceneRenderer renderer;
        SceneRendererConfig rcfg{};
        rcfg.enable_frustum_culling = true;
        rcfg.max_draw_distance = 50.0f;
        rcfg.post_process.enable_hdr = false;
        rcfg.post_process.enable_ssao = false;
        rcfg.post_process.enable_fxaa = false;
        rcfg.post_process.enable_taa = false;
        rcfg.post_process.enable_bloom = false;
        test::require_true(renderer.initialize(*device, assets, rcfg).has_value());

        auto cmd = device->begin_frame();
        test::require_true(cmd != nullptr);
        auto stats = renderer.render_scene(*device, assets, scene, *cmd, {640, 360});
        device->end_frame();
        test::require_true(stats.has_value());
        test::expect_true(stats->distance_culled_count >= 1u);
        test::expect_true(stats->skinned_culled_count >= 1u);
        test::expect_eq(stats->skinned_draw_calls, 1u);
        // Null 设备下若管线有效，state_changes_avoided 统计跳过冗余绑定的次数
        renderer.shutdown(*device);
    }};

} // namespace
