import std;
import vx.core;
import vx.math;
import vx.io;
import vx.ecs;
import vx.event;
import vx.physics;
import vx.audio;
import vx.rhi;
import vx.engine;
import vx.test;
#ifdef VX_TEST_VULKAN
import vx.rhi.vulkan;
#endif

namespace {

using namespace vx;
using namespace vx::engine;

// 编辑器的采样位置不依赖相机类型，独立运行仍默认使用八帧采样序列。
static_assert([] {
    constexpr PostProcessConfig editor{.enable_temporal_jitter = false};
    constexpr PostProcessConfig runtime{};
    for (u32 frame = 0; frame < 16; ++frame) {
        if (editor.temporal_jitter(frame) != math::Vec2::zero()) return false;
        const auto sample = runtime.temporal_jitter(frame);
        if (sample == math::Vec2::zero() || sample != runtime.temporal_jitter(frame + 8)) return false;
        if (sample == runtime.temporal_jitter(frame + 1)) return false;
    }
    return editor.enable_taa && editor.enable_fxaa;
}());

const test::TestRegistrar kStableEditorPlayback{"engine", "editor_playback_stable_projection", [] {
    SceneRenderer renderer;
    renderer.post_process().enable_temporal_jitter = false;
    for (int cycle = 0; cycle < 2; ++cycle) {
        renderer.set_camera_override({.active = true});
        test::expect_true(renderer.post_process().temporal_jitter(0) == math::Vec2::zero());
        renderer.clear_camera_override();
        for (u32 frame = 0; frame < 16; ++frame) {
            test::expect_true(renderer.post_process().temporal_jitter(frame) == math::Vec2::zero());
        }
    }
}};

const test::TestRegistrar kSkyboxTranslation{"engine", "skybox_ignores_camera_translation", [] {
    const CameraComponent camera{.fov_y_deg = 58.0f, .near_plane = 0.15f, .far_plane = 600.0f};
    const auto proj = camera.projection_matrix(16.0f / 9.0f, true);
    const auto rotation = math::Mat4::rotation_y(0.7f) * math::Mat4::rotation_x(-0.3f);
    const auto inv_proj = proj.inverse();
    test::require_true(inv_proj.has_value());
    for (const auto position : {math::Vec3::zero(), math::Vec3{600.0f, 20.0f, -350.0f},
                                math::Vec3{-12000.0f, 800.0f, 9000.0f}}) {
        const auto view = CameraComponent::view_matrix(math::Mat4::translation(position) * rotation);
        const auto inv_sky = SkyboxPushConstants::view_projection(view, proj).inverse();
        test::require_true(inv_sky.has_value());
        // 与天空盒着色器一致，检查屏幕中心及两侧角点的世界空间方向。
        for (const auto ndc : {math::Vec4{0, 0, 1, 1}, math::Vec4{-1, -1, 1, 1}, math::Vec4{1, 1, 1, 1}}) {
            const auto expected = math::normalize(rotation.transform_vector((*inv_proj * ndc).xyz()));
            const auto actual = math::normalize((*inv_sky * ndc).xyz());
            test::expect_near(math::length(actual - expected), 0.0, 1e-5);
        }
    }
}};

class TestApp final : public Application {
public:
    u32 init_calls{0};
    u32 fixed_calls{0};
    u32 update_calls{0};
    u32 shutdown_calls{0};
    ecs::Entity mover{ecs::Entity::invalid()};

protected:
    Status on_init() override {
        ++init_calls;
        const auto cube = make_cube(1.0f);
        auto mesh = assets().get_or_create_mesh("mover_cube", cube);
        if (!mesh) {
            return std::unexpected(mesh.error());
        }
        mover = scene().spawn("mover")
                    .with_position({0.0f, 0.0f, -4.0f})
                    .with_mesh(*mesh, math::Color::white(), true, cube.bounds)
                    .with_velocity({.linear = {6.0f, 0.0f, 0.0f}})
                    .entity();
        return ok();
    }

    void on_fixed_update(f64) override { ++fixed_calls; }
    void on_update(f64) override { ++update_calls; }
    void on_shutdown() override { ++shutdown_calls; }
};

const test::TestRegistrar kFrustumCullingAndGraph{"engine", "renderer_frustum_culling_and_graph", [] {
    auto device = rhi::create_null_device("CullTestNull");
    io::VirtualFileSystem vfs;
    AssetManager assets{*device, vfs};
    Scene scene;

    const auto cube_data = make_cube(1.0f);
    auto cube_mesh = assets.create_mesh("cube", cube_data);
    test::require_true(cube_mesh.has_value());

    // 主相机位于原点朝 -Z
    scene.spawn("cam").with_camera({
        .projection = ProjectionType::Perspective,
        .fov_y_deg = 60.0f,
        .near_plane = 0.1f,
        .far_plane = 50.0f,
        .primary = true,
    });

    // 视野前方对象（可见）
    scene.spawn("visible_cube")
        .with_position({0.0f, 0.0f, -5.0f})
        .with_mesh(*cube_mesh, math::Color::white(), true, cube_data.bounds);

    // 相机背后对象（应被视锥剔除）
    scene.spawn("behind_cube")
        .with_position({0.0f, 0.0f, 8.0f})
        .with_mesh(*cube_mesh, math::Color::white(), true, cube_data.bounds);

    // 点光源
    scene.spawn("point_light")
        .with_position({2.0f, 2.0f, -3.0f})
        .with<PointLightComponent>(PointLightComponent{.intensity = 3.0f, .range = 10.0f});

    scene.update_transforms();

    SceneRenderer renderer;
    test::expect_ok(renderer.initialize(*device, assets, {.enable_frustum_culling = true}));
    renderer.debug_draw().axes(math::Transform::identity(), 1.0f);
    renderer.renderer2d().begin(math::Mat4::identity());
    renderer.renderer2d().draw_quad({0.0f, 0.0f}, {1.0f, 1.0f}, math::Color::white());
    renderer.renderer2d().end();

    auto cmd = device->begin_frame();
    test::require_true(cmd.has_value());

    auto stats = renderer.render_scene(*device, assets, scene, *cmd, {1280, 720});
    test::expect_ok(stats);
    test::expect_ok(device->end_frame());

    test::expect_eq(stats->total_renderables, 2u);
    test::expect_eq(stats->visible_draw_calls, 1u);
    test::expect_eq(stats->culled_count, 1u);
    test::expect_eq(stats->triangle_count, 12u);
    test::expect_eq(stats->point_light_count, 1u);
    test::expect_eq(stats->debug_line_count, 3u);
    test::expect_eq(stats->sprite_count, 1u);
    test::expect_eq(stats->sprite_batch_count, 1u);
    test::require_true(stats->executed_passes.size() == 3u);
    test::expect_eq(stats->executed_passes[0], std::string{"shadow_map"});
    test::expect_eq(stats->executed_passes[1], std::string{"scene_main"});
    test::expect_eq(stats->executed_passes[2], std::string{"overlay"});

    renderer.shutdown(*device);
}};

#ifdef VX_TEST_ENGINE_SHADER_DIR
const test::TestRegistrar kObjectMotion{"engine", "temporal_object_motion_history", [] {
    auto device = rhi::create_null_device("MotionNull");
    io::VirtualFileSystem vfs;
    test::require_true(vfs.mount("/shaders", std::make_shared<io::PhysicalMount>(VX_TEST_ENGINE_SHADER_DIR, true)).has_value());
    AssetManager assets{*device, vfs};
    SceneRenderer renderer;
    SceneRendererConfig config{};
    apply_default_shader_paths(config);
    config.shadow_map_size = 64;
    test::require_true(renderer.initialize(*device, assets, config).has_value());
    Scene scene;
    scene.spawn("camera").with_camera({.primary = true});
    const auto cube = make_cube(1.0f);
    const auto mesh = assets.create_mesh("motion_cube", cube);
    test::require_true(mesh.has_value());
    const auto entity = scene.spawn("cube").with_position({0,0,-4})
        .with_mesh(*mesh, math::Color::white(), true, cube.bounds).entity();
    auto frame = [&](u32 draws, u32 width = 128) {
        scene.update_transforms();
        auto cmd = device->begin_frame();
        test::require_true(cmd.has_value());
        auto stats = renderer.render_scene(*device, assets, scene, *cmd, {width, 96});
        test::expect_ok(device->end_frame());
        test::require_true(stats.has_value());
        test::expect_eq(stats->motion_draw_calls, draws);
        test::expect_eq(std::ranges::find(stats->executed_passes, "motion_vectors") != stats->executed_passes.end(),
                        renderer.post_process().enable_taa);
    };
    auto& tf = scene.world().get<TransformComponent>(entity);
    frame(0);
    frame(0);
    tf.set_position({0.5f, 0, -4});
    frame(1);
    frame(0);
    tf.set_position({1, 0, -4});
    renderer.reset_temporal_history();
    frame(0);
    tf.set_position({0, 0, -4});
    frame(0, 160);
    renderer.post_process().enable_taa = false;
    frame(0);
    renderer.post_process().enable_taa = true;
    frame(0);
    tf.set_position({0, 0, 5});
    frame(0);
    tf.set_position({0, 0, -4});
    frame(1); // 重新进入视野时写入拒绝历史的标记
    frame(0);
    const auto camera = scene.find_primary_camera();
    test::require_true(camera.has_value());
    scene.world().get<CameraComponent>(*camera).primary = false;
    scene.spawn("second_camera").with_camera({.primary = true});
    scene.world().get<TransformComponent>(entity).set_position({0.5f, 0, -4});
    frame(0); // 切换主相机后不可沿用旧视角的运动历史
    scene.world().get<TransformComponent>(entity).set_position({0, 0, -4});
    frame(1);
    renderer.shutdown(*device);
}};
#endif

const test::TestRegistrar kGrassLod{"engine", "grass_distance_density_and_budget", [] {
    auto device = rhi::create_null_device("GrassLod");
    io::VirtualFileSystem vfs;
    AssetManager assets{*device, vfs};
    Scene scene;
    scene.spawn("主相机").with_camera({.primary = true});
    MeshData roots{};
    roots.vertices.resize(100);
    for (u32 i = 0; i < 36; ++i) roots.indices.push_back(i);
    roots.bounds = math::Aabb::from_center_extents({0,0,0}, {0.4f,0.5f,0.4f});
    auto mesh = assets.create_mesh("实例预算测试", roots, true);
    test::require_true(mesh.has_value());
    const auto patch = scene.spawn("草地").with_mesh(*mesh, math::Color::white(), true, roots.bounds).entity();
    SceneRenderer renderer;
    test::expect_ok(renderer.initialize(*device, assets, {}));
    renderer.post_process().vegetation_distance = 50.0f;
    const auto check = [&](f32 distance, f32 density, u32 triangles) {
        auto* tf = scene.world().try_get<TransformComponent>(patch);
        test::require_true(tf != nullptr);
        tf->set_position({0,0,-distance});
        scene.update_transforms();
        renderer.post_process().vegetation_density = density;
        auto cmd = device->begin_frame();
        test::require_true(cmd.has_value());
        auto stats = renderer.render_scene(*device, assets, scene, *cmd, {640,360});
        test::expect_ok(device->end_frame());
        test::require_true(stats.has_value());
        test::expect_eq(stats->triangle_count, triangles);
        test::expect_eq(stats->shadow_draw_calls, 0u);
    };
    check(5, 1, 1200);
    check(30, 1, 500);
    check(42, 0.5f, 150);
    check(55, 1, 0);
    check(5, 0, 0);
    renderer.shutdown(*device);
}};

const test::TestRegistrar kDebugDrawPrimitives{"engine", "debug_draw_primitives_geometry", [] {
    DebugDraw dbg;
    dbg.line({0, 0, 0}, {1, 0, 0}, math::Color::red());
    test::expect_eq(dbg.line_count(), 1u);

    dbg.aabb(math::Aabb::from_center_extents(math::Vec3::zero(), math::Vec3::one()), math::Color::green());
    test::expect_eq(dbg.line_count(), 13u);

    dbg.axes(math::Transform::identity(), 2.0f);
    test::expect_eq(dbg.line_count(), 16u);

    dbg.grid(4.0f, 4, math::Color::white());
    // 5 条 X 线 + 5 条 Z 线 = 10 条
    test::expect_eq(dbg.line_count(), 26u);

    dbg.sphere(math::Vec3::zero(), 1.0f, math::Color::cyan(), 12);
    // 3 * 12 = 36 条
    test::expect_eq(dbg.line_count(), 62u);

    dbg.frustum(math::Mat4::identity(), math::Color::yellow());
    // 12 条视锥棱边
    test::expect_eq(dbg.line_count(), 74u);
    test::expect_eq(dbg.vertex_count(), 148u);

    dbg.clear();
    test::expect_eq(dbg.line_count(), 0u);
}};

const test::TestRegistrar kRenderer2DBatching{"engine", "renderer2d_sorting_and_batch_merging", [] {
    Renderer2D r2d;
    r2d.begin(math::Mat4::ortho_rh_zo(0.0f, 1280.0f, 720.0f, 0.0f, -1.0f, 1.0f));
    const auto tex_a = TextureAssetHandle::make(1, 1);
    const auto tex_b = TextureAssetHandle::make(2, 1);

    // 同层交错提交 tex_a / tex_b / tex_a，排序后应合并为 2 批（layer 0: 2 批；layer 1: 1 批 -> 共 3 批）
    r2d.draw_sprite({.position = {0, 0}, .size = {32, 32}, .texture = tex_a, .layer = 0});
    r2d.draw_sprite({.position = {40, 0}, .size = {32, 32}, .texture = tex_b, .layer = 0});
    r2d.draw_sprite({.position = {80, 0}, .size = {32, 32}, .texture = tex_a, .layer = 0});
    r2d.draw_sprite({.position = {0, 40}, .size = {32, 32}, .texture = tex_a, .layer = 1});
    r2d.end();

    test::expect_eq(r2d.stats().sprite_count, 4u);
    test::expect_eq(r2d.stats().batch_count, 3u);
    test::expect_eq(r2d.stats().vertex_count, 16u);
    test::expect_eq(r2d.stats().index_count, 24u);
}};

const test::TestRegistrar kApplicationLifecycleNull{"engine", "application_lifecycle_null_backend", [] {
    TestApp app;
    const EngineConfig cfg{
        .app_name = "TestNullApp",
        .window_width = 640,
        .window_height = 480,
        .headless = true,
        .backend = RendererBackend::Null,
        .fixed_time_step = 1.0 / 60.0,
        .max_frames = 5,
    };

    test::expect_ok(app.initialize(cfg));
    test::expect_eq(app.init_calls, 1u);

    while (!app.should_quit()) {
        test::expect_ok(app.step_frame());
    }

    test::expect_eq(app.frame_index(), 5u);
    test::expect_eq(app.fixed_calls, 5u);
    test::expect_eq(app.update_calls, 5u);

    // 速度 6.0 m/s * (5 / 60 s) = 0.5 m
    const auto x = app.scene().world().get<TransformComponent>(app.mover).world_matrix.cols[3].x;
    test::expect_near(x, 0.5, 1e-4);
    test::expect_eq(app.last_render_stats().visible_draw_calls, 1u);

    app.shutdown();
    test::expect_eq(app.shutdown_calls, 1u);
}};

const test::TestRegistrar kApplicationHeadlessVulkan{"engine", "application_headless_vulkan_backend", [] {
#ifdef VX_TEST_VULKAN
    const auto adapters = vx::rhi::vulkan::enumerate_vulkan_adapters();
    if (!adapters && adapters.error().code == vx::ErrorCode::Unsupported)
        vx::test::skip_current_test(adapters.error().format());
    vx::test::require_true(adapters.has_value(), "枚举 Vulkan 设备失败");
    if (adapters->empty()) vx::test::skip_current_test("没有 Vulkan 物理设备");
    TestApp app;
    const int exit_code = app.run({
        .app_name = "TestVulkanEngine",
        .window_width = 640,
        .window_height = 480,
        .headless = true,
        .enable_validation = platform::kIsDebug,
        .backend = RendererBackend::Vulkan,
        .fixed_time_step = 1.0 / 60.0,
        .max_frames = 3,
    });
    test::expect_eq(exit_code, 0);
    test::expect_eq(app.frame_index(), 3u);
    test::expect_eq(app.init_calls, 1u);
    test::expect_eq(app.shutdown_calls, 1u);
#else
    test::skip_current_test("未构建 Vulkan 后端");
#endif
}};

class PhysicsTestApp final : public Application {
public:
    ecs::Entity box{ecs::Entity::invalid()};
    u32 hits{0};

protected:
    Status on_init() override {
        conn_ = scene().world().events().subscribe_scoped<vx::physics::CollisionEnterEvent>(
            [this](const vx::physics::CollisionEnterEvent&) { ++hits; });
        scene().spawn("ground")
            .with_position({0.0f, -0.5f, 0.0f})
            .with<RigidBodyComponent>(RigidBodyComponent{
                .body_type = vx::physics::BodyType::Static,
                .shape = vx::physics::ColliderShape::make_box({5.0f, 0.5f, 5.0f}),
                .material = {.restitution = 0.2f, .friction = 0.6f},
            });
        box = scene().spawn("falling_box")
                  .with_position({0.0f, 2.0f, 0.0f})
                  .with<RigidBodyComponent>(RigidBodyComponent{
                      .body_type = vx::physics::BodyType::Dynamic,
                      .shape = vx::physics::ColliderShape::make_box({0.5f, 0.5f, 0.5f}),
                      .material = {.restitution = 0.2f, .friction = 0.6f},
                      .mass = 1.0f,
                  })
                  .entity();
        return ok();
    }

private:
    event::ScopedConnection conn_{};
};

const test::TestRegistrar kApplicationPhysicsSync{"engine", "application_physics_ecs_sync", [] {
    PhysicsTestApp app;
    test::expect_ok(app.initialize({
        .app_name = "PhysicsSyncTest",
        .headless = true,
        .backend = RendererBackend::Null,
        .fixed_time_step = 1.0 / 60.0,
        .enable_physics = true,
        .max_frames = 90,
    }));
    while (!app.should_quit()) {
        test::expect_ok(app.step_frame());
    }

    const f32 y = app.scene().world().get<TransformComponent>(app.box).local.position.y;
    test::expect_ge(app.hits, 1u);
    test::expect_ge(y, 0.48f);
    test::expect_le(y, 0.60f);
    app.shutdown();
}};

class AudioTestApp final : public Application {
public:
    ecs::Entity emitter{ecs::Entity::invalid()};

protected:
    Status on_init() override {
        const auto tone = audio().register_clip("tone", vx::audio::make_sine_wave(440.0f, 0.5f, 48000, 0.5f));
        scene().spawn("listener")
            .with_position({0.0f, 0.0f, 0.0f})
            .with<AudioListenerComponent>(AudioListenerComponent{.primary = true});
        emitter = scene().spawn("right_emitter")
                      .with_position({4.0f, 0.0f, 0.0f})
                      .with<AudioSourceComponent>(AudioSourceComponent{
                          .clip = tone,
                          .bus = vx::audio::AudioBus::Sfx,
                          .volume = 0.8f,
                          .looping = true,
                          .spatial = true,
                          .play_on_start = true,
                          .min_distance = 1.0f,
                          .max_distance = 20.0f,
                      })
                      .entity();
        return ok();
    }
};

const test::TestRegistrar kApplicationAudioSync{"engine", "application_audio_ecs_sync", [] {
    AudioTestApp app;
    test::expect_ok(app.initialize({
        .app_name = "AudioSyncTest",
        .headless = true,
        .backend = RendererBackend::Null,
        .enable_audio = true,
        .max_frames = 2,
    }));
    test::expect_eq(app.audio().active_backend(), vx::audio::AudioBackend::Null);
    test::expect_ok(app.step_frame());

    const auto& src = app.scene().world().get<AudioSourceComponent>(app.emitter);
    test::expect_true(src.started);
    test::expect_true(src.active_voice.is_valid());

    const auto pcm = app.audio().render_offline_frames(512);
    f64 sum_l = 0.0;
    f64 sum_r = 0.0;
    for (usize i = 0; i < 512; ++i) {
        sum_l += static_cast<f64>(pcm[i * 2]) * static_cast<f64>(pcm[i * 2]);
        sum_r += static_cast<f64>(pcm[i * 2 + 1]) * static_cast<f64>(pcm[i * 2 + 1]);
    }
    const f64 rms_l = std::sqrt(sum_l / 512.0);
    const f64 rms_r = std::sqrt(sum_r / 512.0);
    test::expect_true(rms_r > rms_l * 5.0);
    app.shutdown();
}};

} // namespace
