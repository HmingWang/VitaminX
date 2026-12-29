import std;
import vx.core;
import vx.math;
import vx.io;
import vx.event;
import vx.reflect;
import vx.rhi;
import vx.audio;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

const test::TestRegistrar kInspectorReadEditAndJson{"tools", "inspector_read_edit_and_json", [] {
    register_builtin_components();

    Scene scene;
    auto e = scene.spawn("hero_lamp")
                 .with_position({1.0f, 2.0f, 3.0f})
                 .with_mesh(MeshHandle::make(1, 1), math::Color::white(), true)
                 .with<PointLightComponent>(PointLightComponent{
                     .color = {1.0f, 0.8f, 0.5f, 1.0f},
                     .intensity = 3.0f,
                     .range = 10.0f,
                     .enabled = true,
                 })
                 .with<AudioSourceComponent>(AudioSourceComponent{
                     .volume = 0.7f,
                     .spatial = true,
                 })
                 .entity();
    scene.update_transforms();

    auto snap = ReflectInspector::inspect_entity(scene, e);
    test::expect_ok(snap);
    test::expect_eq(snap->name, std::string{"hero_lamp"});
    test::expect_true(snap->components.size() >= 5u);

    // 实时字符串编辑多种类型（Vec3 / f32 / bool / Color / string）
    test::expect_ok(ReflectInspector::edit_entity_property(scene, e, "TransformComponent", "position", "4.5, 5.0, -2.5"));
    test::expect_ok(ReflectInspector::edit_entity_property(scene, e, "MeshRendererComponent", "metallic", "0.85"));
    test::expect_ok(ReflectInspector::edit_entity_property(scene, e, "PointLightComponent", "intensity", "6.25"));
    test::expect_ok(ReflectInspector::edit_entity_property(scene, e, "PointLightComponent", "enabled", "false"));
    test::expect_ok(ReflectInspector::edit_entity_property(scene, e, "vx::engine::PointLightComponent", "color", "0.2, 0.4, 0.8, 1.0"));
    test::expect_ok(ReflectInspector::edit_entity_property(scene, e, "AudioSourceComponent", "volume", "0.35"));
    test::expect_ok(ReflectInspector::edit_entity_property(scene, e, "NameComponent", "name", "edited_lamp"));

    const auto& tf = scene.world().get<TransformComponent>(e);
    test::expect_near(tf.local.position.x, 4.5, 1e-4);
    test::expect_near(tf.local.position.y, 5.0, 1e-4);
    test::expect_near(tf.local.position.z, -2.5, 1e-4);
    test::expect_true(tf.dirty);

    const auto& mr = scene.world().get<MeshRendererComponent>(e);
    test::expect_near(mr.material.metallic, 0.85, 1e-4);

    const auto& light = scene.world().get<PointLightComponent>(e);
    test::expect_near(light.intensity, 6.25, 1e-4);
    test::expect_true(!light.enabled);
    test::expect_near(light.color.b, 0.8, 1e-4);

    const auto& src = scene.world().get<AudioSourceComponent>(e);
    test::expect_near(src.volume, 0.35, 1e-4);
    test::expect_eq(scene.world().get<NameComponent>(e).name, std::string{"edited_lamp"});

    // 错误输入校验
    test::expect_true(!ReflectInspector::edit_entity_property(scene, e, "TransformComponent", "position", "1.0, 2.0").has_value());
    test::expect_true(!ReflectInspector::edit_entity_property(scene, e, "PointLightComponent", "missing_prop", "1").has_value());

    // 导出 JSON 校验
    auto snap2 = ReflectInspector::inspect_entity(scene, e);
    test::expect_ok(snap2);
    const io::JsonValue json = ReflectInspector::to_json(*snap2);
    test::expect_true(json.is_object());
    const auto* name_val = json.find("name");
    test::expect_true(name_val != nullptr);
    auto name_str = name_val->as_string();
    test::expect_ok(name_str);
    test::expect_eq(*name_str, std::string_view{"edited_lamp"});
    test::expect_true(json.find("components")->as_array()->size() >= 5u);
}};

const test::TestRegistrar kHotReloadTextureSameAndResized{"tools", "hot_reloader_texture_same_and_resized", [] {
    io::VirtualFileSystem vfs;
    auto mem = std::make_shared<io::MemoryMount>();
    test::expect_ok(vfs.mount("/assets", mem));

    auto device = rhi::create_null_device("HotReloadNull");
    AssetManager assets(*device, vfs);
    event::EventBus bus;

    u32 reload_events = 0;
    auto conn = bus.subscribe_scoped<AssetReloadedEvent>([&](const AssetReloadedEvent& ev) {
        if (ev.success && ev.kind == WatchedAssetKind::Texture && ev.virtual_path == "/assets/wall.tga") {
            ++reload_events;
        }
    });

    // 写入初始 4x4 TGA
    const auto img1 = make_solid_image(4, 4, {1.0f, 0.0f, 0.0f, 1.0f});
    auto tga1 = encode_tga(img1);
    test::expect_ok(tga1);
    test::expect_ok(vfs.write_bytes("/assets/wall.tga", *tga1));

    auto tex_handle = assets.load_texture("/assets/wall.tga");
    test::expect_ok(tex_handle);
    test::expect_eq(assets.get_texture(*tex_handle)->width, 4u);

    AssetHotReloader reloader;
    reloader.watch_texture("/assets/wall.tga", &vfs);
    test::expect_eq(reloader.poll(vfs, assets, &bus), 0u);

    // 1) 同尺寸新颜色原位热重载
    const auto img2 = make_solid_image(4, 4, {0.0f, 1.0f, 0.0f, 1.0f});
    auto tga2 = encode_tga(img2);
    test::expect_ok(tga2);
    test::expect_ok(vfs.write_bytes("/assets/wall.tga", *tga2));
    test::expect_eq(reloader.poll(vfs, assets, &bus), 1u);
    test::expect_eq(assets.get_texture(*tex_handle)->width, 4u);
    test::expect_eq(reload_events, 1u);

    // 2) 变尺寸 8x8 热重载：外部 TextureAssetHandle 保持不变，底层宽高更新
    const auto img3 = make_solid_image(8, 8, {0.0f, 0.0f, 1.0f, 1.0f});
    auto tga3 = encode_tga(img3);
    test::expect_ok(tga3);
    test::expect_ok(vfs.write_bytes("/assets/wall.tga", *tga3));
    test::expect_eq(reloader.poll(vfs, assets, &bus), 1u);
    test::expect_eq(assets.get_texture(*tex_handle)->width, 8u);
    test::expect_eq(assets.get_texture(*tex_handle)->height, 8u);
    test::expect_eq(reload_events, 2u);
}};

const test::TestRegistrar kHotReloadCustomAndThrottle{"tools", "hot_reloader_custom_and_poll_interval", [] {
    io::VirtualFileSystem vfs;
    auto mem = std::make_shared<io::MemoryMount>();
    test::expect_ok(vfs.mount("/cfg", mem));
    test::expect_ok(vfs.write_text("/cfg/tuning.json", R"({"speed": 1})"));

    auto device = rhi::create_null_device("HotReloadCustomNull");
    AssetManager assets(*device, vfs);
    event::EventBus bus;

    std::string latest_text;
    AssetHotReloader reloader;
    reloader.set_poll_interval(0.5);
    reloader.watch_custom(
        "/cfg/tuning.json",
        [&](std::span<const byte> data) -> Status {
            latest_text.assign(reinterpret_cast<const char*>(data.data()), data.size());
            return ok();
        },
        &vfs);

    test::expect_ok(vfs.write_text("/cfg/tuning.json", R"({"speed": 5})"));
    // 未达节流阈值不触发重载
    test::expect_eq(reloader.poll_if_due(0.2, vfs, assets, &bus), 0u);
    test::expect_true(latest_text.empty());
    // 累计超过阈值触发重载
    test::expect_eq(reloader.poll_if_due(0.35, vfs, assets, &bus), 1u);
    test::expect_eq(latest_text, std::string{R"({"speed": 5})"});
}};

} // namespace
