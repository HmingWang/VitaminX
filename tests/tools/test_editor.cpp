import std;
import vx.core;
import vx.io;
import vx.math;
import vx.ecs;
import vx.physics;
import vx.rhi;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

const test::TestRegistrar kImportScale{"tools", "editor_model_root_scale", [] {
    const math::Aabb bounds{{-53, 0, -20}, {53, 173, 20}};
    const f32 scale = model_import_scale(bounds, ModelImportUnit::Auto);
    test::expect_eq(scale, 0.01f);
    test::expect_eq(model_import_scale(bounds, ModelImportUnit::Meter), 1.0f);
    test::expect_eq(model_import_scale(bounds, ModelImportUnit::Millimeter), 0.001f);
    test::expect_eq(model_import_scale(math::Aabb::empty(), ModelImportUnit::Auto), 1.0f);
    test::expect_eq(model_import_scale({{0,0,0},{1,1.73f,1}}, ModelImportUnit::Auto), 1.0f);
    test::expect_eq(model_import_scale({{0,0,0},{500,173,300}}, ModelImportUnit::Auto), 1.0f);

    Scene scene;
    auto root = scene.spawn("model").with_scale(math::Vec3{scale}).entity();
    auto child = scene.spawn("head").with_parent(root).with_position({0, 173, 0}).entity();
    scene.update_transforms();
    test::expect_near(scene.world().get<TransformComponent>(child).world_matrix.cols[3].y, 1.73f, 1e-5f);
    auto& tf = scene.world().get<TransformComponent>(root);
    tf.set_scale(rescale_proportionally(tf.local.scale, 0.005f));
    scene.update_transforms();
    test::expect_near(scene.world().get<TransformComponent>(child).world_matrix.cols[3].y, 0.865f, 1e-5f);
    const auto scaled = rescale_proportionally({1, 0.5f, 0.25f}, 0.01f);
    test::expect_near(scaled.y, 0.005f, 1e-6f);
    test::expect_near(scaled.z, 0.0025f, 1e-6f);
    Scene restored;
    test::expect_ok(restored.from_json(scene.to_json()));
    const auto saved = restored.find_by_name("model");
    test::require_true(saved.is_valid());
    test::expect_near(restored.world().get<TransformComponent>(saved).local.scale.y, 0.005f, 1e-6f);
}};

const test::TestRegistrar kEditorCameraAndRayPicking{"tools", "editor_camera_ray_picking", [] {
    EditorCamera cam{};
    cam.position = {0.0f, 0.0f, 6.0f};
    cam.yaw_deg = 0.0f;
    cam.pitch_deg = 0.0f;

    Scene scene;
    const auto near_cube = scene.spawn("NearCube").with_position({0.0f, 0.0f, 1.0f}).entity();
    scene.world().emplace<MeshRendererComponent>(near_cube, MeshRendererComponent{.visible = true});
    scene.world().emplace<BoundsComponent>(near_cube, BoundsComponent{
        .local_bounds = math::Aabb::from_center_extents(math::Vec3::zero(), {0.5f, 0.5f, 0.5f}),
    });

    const auto far_cube = scene.spawn("FarCube").with_position({0.0f, 0.0f, -3.0f}).entity();
    scene.world().emplace<MeshRendererComponent>(far_cube, MeshRendererComponent{.visible = true});
    scene.world().emplace<BoundsComponent>(far_cube, BoundsComponent{
        .local_bounds = math::Aabb::from_center_extents(math::Vec3::zero(), {0.5f, 0.5f, 0.5f}),
    });

    const auto hidden_cube = scene.spawn("HiddenCube").with_position({0.0f, 0.0f, 3.0f}).entity();
    scene.world().emplace<MeshRendererComponent>(hidden_cube, MeshRendererComponent{.visible = false});
    scene.world().emplace<BoundsComponent>(hidden_cube, BoundsComponent{
        .local_bounds = math::Aabb::from_center_extents(math::Vec3::zero(), {0.5f, 0.5f, 0.5f}),
    });

    scene.update_transforms();

    const math::Ray center_ray = cam.screen_point_to_ray({0.5f, 0.5f}, 16.0f / 9.0f);
    const auto hit = pick_entity_by_ray(scene, center_ray);
    test::expect_true(hit.has_value());
    test::expect_eq(hit->entity.raw(), near_cube.raw());
    test::expect_near(hit->distance, 4.5, 0.05);

    const math::Ray miss_ray = cam.screen_point_to_ray({0.05f, 0.05f}, 16.0f / 9.0f);
    test::expect_true(!pick_entity_by_ray(scene, miss_ray).has_value());
}};

const test::TestRegistrar kEditorSceneJsonFullRoundTrip{"tools", "editor_scene_json_full_roundtrip", [] {
    auto dev = rhi::create_null_device("NullSceneJsonTest");
    io::VirtualFileSystem vfs;
    AssetManager assets(*dev, vfs);

    Scene src;
    const auto parent = src.spawn("Parent").with_position({1.0f, 2.0f, 3.0f}).entity();
    const auto child = src.spawn("Child").with_parent(parent).with_position({0.0f, 1.5f, 0.0f}).entity();

    auto cube_data = make_cube(1.0f);
    auto mh = assets.get_or_create_mesh("primitive:cube", cube_data);
    test::expect_ok(mh);
    src.world().emplace<MeshRendererComponent>(child, MeshRendererComponent{
        .mesh = *mh,
        .mesh_asset = "primitive:cube",
        .texture_asset = "procedural:checker",
        .tint = {0.2f, 0.6f, 0.9f, 1.0f},
        .visible = true,
        .material = {.metallic = 0.75f, .roughness = 0.25f, .ao = 0.9f, .emissive_strength = 0.4f},
    });
    src.world().emplace<PointLightComponent>(parent, PointLightComponent{
        .color = {1.0f, 0.8f, 0.5f, 1.0f},
        .intensity = 7.0f,
        .range = 15.0f,
        .enabled = true,
    });
    src.world().emplace<RigidBodyComponent>(child, RigidBodyComponent{
        .body_type = physics::BodyType::Dynamic,
        .shape = physics::ColliderShape::make_box({0.5f, 0.5f, 0.5f}),
        .material = {.restitution = 0.4f, .friction = 0.6f},
        .mass = 2.5f,
    });
    src.update_transforms();

    const io::JsonValue doc = src.to_json();
    const std::string text = io::dump_json(doc, 2);
    auto parsed = io::parse_json(text);
    test::expect_ok(parsed);

    Scene dst;
    test::expect_ok(dst.from_json(*parsed, &assets));

    const auto dst_parent = dst.find_by_name("Parent");
    const auto dst_child = dst.find_by_name("Child");
    test::expect_true(dst_parent.is_valid());
    test::expect_true(dst_child.is_valid());

    const auto* pl = dst.world().try_get<PointLightComponent>(dst_parent);
    test::expect_true(pl != nullptr);
    test::expect_near(pl->intensity, 7.0, 1e-4);

    const auto* mr = dst.world().try_get<MeshRendererComponent>(dst_child);
    test::expect_true(mr != nullptr);
    test::expect_true(mr->mesh.is_valid());
    test::expect_true(mr->texture.is_valid());
    test::expect_eq(mr->mesh_asset, std::string{"primitive:cube"});
    test::expect_near(mr->material.metallic, 0.75, 1e-4);

    const auto* rb = dst.world().try_get<RigidBodyComponent>(dst_child);
    test::expect_true(rb != nullptr);
    test::expect_near(rb->mass, 2.5, 1e-4);

    const auto* c_tf = dst.world().try_get<TransformComponent>(dst_child);
    test::expect_true(c_tf != nullptr);
    test::expect_near(c_tf->world_matrix.cols[3].y, 3.5, 1e-4);
}};

const test::TestRegistrar kEditorOffscreenViewportAndGizmoMath{"tools", "editor_offscreen_viewport_and_gizmo_math", [] {
    auto dev = rhi::create_null_device("NullViewportTest");
    io::VirtualFileSystem vfs;
    AssetManager assets(*dev, vfs);
    SceneRenderer renderer;
    test::expect_ok(renderer.initialize(*dev, assets, {}));

    // 创建与动态缩放离屏视口
    test::expect_ok(renderer.ensure_viewport_target(*dev, assets, 640, 360));
    test::expect_true(renderer.has_viewport_target());
    test::expect_eq(renderer.viewport_target_size().x, 640u);
    test::expect_eq(renderer.viewport_target_size().y, 360u);

    test::expect_ok(renderer.ensure_viewport_target(*dev, assets, 800, 600));
    test::expect_eq(renderer.viewport_target_size().x, 800u);
    test::expect_eq(renderer.viewport_target_size().y, 600u);

    Scene scene;
    const auto parent = scene.spawn("RotParent")
                            .with_rotation(math::Quat::from_axis_angle({0.0f, 1.0f, 0.0f}, math::kHalfPi))
                            .entity();
    const auto child = scene.spawn("Child").with_parent(parent).entity();
    scene.update_transforms();

    // 世界 +X 位移经父节点绕 Y 轴 +90° 逆变换后应变为局部 +Z 位移
    const math::Vec3 local_delta = TransformGizmo::world_delta_to_local_delta(scene, child, {1.0f, 0.0f, 0.0f});
    test::expect_near(local_delta.x, 0.0, 1e-4);
    test::expect_near(local_delta.y, 0.0, 1e-4);
    test::expect_near(local_delta.z, 1.0, 1e-4);

    // 投影屏幕中心测试
    EditorCamera cam{};
    cam.position = {0.0f, 0.0f, 5.0f};
    cam.yaw_deg = 0.0f;
    cam.pitch_deg = 0.0f;
    const math::Mat4 vp = cam.projection_matrix(16.0f / 9.0f, true) * cam.view_matrix();
    const auto pt = project_world_to_viewport(math::Vec3::zero(), vp, {100.0f, 50.0f}, {800.0f, 450.0f});
    test::expect_true(pt.has_value());
    test::expect_near(pt->x, 500.0, 0.5);
    test::expect_near(pt->y, 275.0, 0.5);

    auto cmd = dev->begin_frame();
    test::expect_ok(cmd);
    const auto stats = renderer.render_scene(*dev, assets, scene, *cmd, {1280, 720});
    test::expect_ok(stats);
    test::expect_ok(dev->end_frame());

    renderer.shutdown(*dev);
}};

} // namespace
