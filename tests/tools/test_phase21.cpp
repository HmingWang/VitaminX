import std;
import vx.core;
import vx.io;
import vx.math;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.rhi;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

const test::TestRegistrar kPhase21FullSceneV2RoundTrip{"tools", "phase21_full_scene_v2_roundtrip", [] {
    auto dev = rhi::create_null_device("NullPhase21SceneTest");
    io::VirtualFileSystem vfs;
    auto mem = std::make_shared<io::MemoryMount>();
    test::expect_ok(vfs.mount("/assets", mem));

    const auto tone = audio::make_sine_wave(523.25f, 0.1f, 48000, 0.4f);
    auto wav = audio::encode_wav(tone);
    test::expect_ok(wav);
    test::expect_ok(vfs.write_bytes("/assets/test_tone.wav", *wav));

    audio::AudioEngine audio_eng;
    test::expect_ok(audio_eng.initialize({.backend = audio::AudioBackend::Null, .sample_rate = 48000, .channels = 2}));
    AssetManager assets(*dev, vfs);

    Scene src;
    const auto hero = src.spawn("Hero").with_position({1.0f, 2.0f, 3.0f}).entity();
    src.world().emplace<MeshRendererComponent>(hero, MeshRendererComponent{
        .mesh_asset = "primitive:cube",
        .texture_asset = "procedural:checker",
        .normal_texture_asset = "procedural:bevel_normal",
        .normal_scale = 1.4f,
        .tint = {0.8f, 0.9f, 1.0f, 1.0f},
        .visible = true,
        .material = {.metallic = 0.6f, .roughness = 0.3f, .ao = 1.0f, .emissive_strength = 0.5f},
    });
    src.world().emplace<AudioSourceComponent>(hero, AudioSourceComponent{
        .clip_asset = "/assets/test_tone.wav",
        .volume = 0.75f,
        .pitch = 1.1f,
        .looping = true,
        .spatial = true,
        .play_on_start = true,
        .min_distance = 2.0f,
        .max_distance = 18.0f,
    });
    src.world().emplace<AudioListenerComponent>(hero, AudioListenerComponent{.primary = true});
    src.world().emplace<ParticleEmitterComponent>(hero, ParticleEmitterComponent{
        .enabled = true,
        .emit_rate = 42.0f,
        .start_size = 0.5f,
        .end_size = 0.1f,
        .max_particles = 96,
    });
    AnimatorComponent anim{};
    anim.asset_path = "procedural:demo_beacon";
    anim.speed = 1.5f;
    anim.playing = true;
    anim.emissive_strength = 0.9f;
    src.world().emplace<AnimatorComponent>(hero, std::move(anim));
    src.world().emplace<ScriptComponent>(hero, ScriptComponent{
        .script_path = "/assets/hero.lua",
        .enabled = true,
    });
    src.update_transforms();

    const std::string json_text = io::dump_json(src.to_json(), 2);
    auto parsed = io::parse_json(json_text);
    test::expect_ok(parsed);
    test::expect_eq((*parsed).find("version")->as_i64().value_or(0), 2);

    Scene dst;
    test::expect_ok(dst.from_json(*parsed, &assets, &audio_eng, &vfs));

    const auto dst_hero = dst.find_by_name("Hero");
    test::expect_true(dst_hero.is_valid());

    const auto* mr = dst.world().try_get<MeshRendererComponent>(dst_hero);
    test::expect_true(mr != nullptr);
    test::expect_true(mr->normal_texture.is_valid());
    test::expect_eq(mr->normal_texture_asset, std::string{"procedural:bevel_normal"});
    test::expect_near(mr->normal_scale, 1.4, 1e-4);

    const auto* as = dst.world().try_get<AudioSourceComponent>(dst_hero);
    test::expect_true(as != nullptr);
    test::expect_true(as->clip.is_valid());
    test::expect_true(as->looping && as->play_on_start);
    test::expect_near(as->volume, 0.75, 1e-4);

    const auto* al = dst.world().try_get<AudioListenerComponent>(dst_hero);
    test::expect_true(al != nullptr && al->primary);

    const auto* pe = dst.world().try_get<ParticleEmitterComponent>(dst_hero);
    test::expect_true(pe != nullptr);
    test::expect_near(pe->emit_rate, 42.0, 1e-4);
    test::expect_eq(pe->max_particles, 96u);

    const auto* dst_anim = dst.world().try_get<AnimatorComponent>(dst_hero);
    test::expect_true(dst_anim != nullptr);
    test::expect_true(dst_anim->asset != nullptr);
    test::expect_eq(dst_anim->asset->skeleton.joints.size(), 3u);
    test::expect_near(dst_anim->speed, 1.5, 1e-4);

    const auto* sc = dst.world().try_get<ScriptComponent>(dst_hero);
    test::expect_true(sc != nullptr);
    test::expect_eq(sc->script_path, std::string{"/assets/hero.lua"});
    test::expect_true(sc->enabled);
}};

const test::TestRegistrar kPhase21PrefabExportAndInstantiate{"tools", "phase21_prefab_export_and_instantiate", [] {
    auto dev = rhi::create_null_device("NullPhase21PrefabTest");
    io::VirtualFileSystem vfs;
    AssetManager assets(*dev, vfs);
    audio::AudioEngine audio_eng;
    test::expect_ok(audio_eng.initialize({.backend = audio::AudioBackend::Null}));

    Scene scene;
    const auto parent = scene.spawn("PillarRoot").with_position({2.0f, 0.0f, -1.0f}).entity();
    scene.world().emplace<MeshRendererComponent>(parent, MeshRendererComponent{
        .mesh_asset = "primitive:cube",
        .visible = true,
    });
    const auto child = scene.spawn("PillarLight").with_parent(parent).with_position({0.0f, 2.5f, 0.0f}).entity();
    scene.world().emplace<PointLightComponent>(child, PointLightComponent{
        .color = {0.4f, 0.8f, 1.0f, 1.0f},
        .intensity = 6.0f,
        .range = 10.0f,
    });
    scene.update_transforms();

    auto prefab = scene.export_prefab(parent);
    test::expect_ok(prefab);
    test::expect_eq(prefab->find("kind")->as_string().value_or(""), std::string_view{"prefab"});

    const auto anchor = scene.spawn("Anchor").with_position({10.0f, 1.0f, 0.0f}).entity();
    scene.update_transforms();

    // 实例化 #1：带位置覆盖，不挂父节点
    auto inst1 = scene.instantiate_prefab(*prefab, &assets, &audio_eng, &vfs, ecs::Entity::invalid(), math::Vec3{-4.0f, 0.0f, 3.0f});
    test::expect_ok(inst1);
    const auto* h1 = scene.world().try_get<HierarchyComponent>(*inst1);
    test::expect_true(h1 != nullptr && h1->children.size() == 1u);
    const auto* c1_tf = scene.world().try_get<TransformComponent>(h1->children[0]);
    test::expect_true(c1_tf != nullptr);
    test::expect_near(c1_tf->world_matrix.cols[3].x, -4.0, 1e-4);
    test::expect_near(c1_tf->world_matrix.cols[3].y, 2.5, 1e-4);

    // 实例化 #2：挂在 anchor 节点下
    auto inst2 = scene.instantiate_prefab(*prefab, &assets, &audio_eng, &vfs, anchor);
    test::expect_ok(inst2);
    const auto* h2 = scene.world().try_get<HierarchyComponent>(*inst2);
    test::expect_true(h2 != nullptr && h2->children.size() == 1u);
    const auto* c2_tf = scene.world().try_get<TransformComponent>(h2->children[0]);
    test::expect_true(c2_tf != nullptr);
    test::expect_near(c2_tf->world_matrix.cols[3].x, 12.0, 1e-4);
    test::expect_near(c2_tf->world_matrix.cols[3].y, 3.5, 1e-4);

    // 原有实体未被破坏，总数为 2 + 1 + 2 + 2 = 7
    test::expect_eq(scene.world().entity_count(), 7u);
    test::expect_true(scene.world().alive(parent) && scene.world().alive(child));
}};

const test::TestRegistrar kPhase21PieSnapshotAndRollback{"tools", "phase21_pie_snapshot_and_rollback", [] {
    auto dev = rhi::create_null_device("NullPhase21PieTest");
    io::VirtualFileSystem vfs;
    AssetManager assets(*dev, vfs);
    audio::AudioEngine audio_eng;
    test::expect_ok(audio_eng.initialize({.backend = audio::AudioBackend::Null}));

    Scene scene;
    const auto box_a = scene.spawn("Box").with_position({1.0f, 2.0f, 3.0f}).entity();
    const auto box_b = scene.spawn("Box").with_position({5.0f, 0.0f, -2.0f}).entity();
    scene.update_transforms();

    PostProcessConfig pp{};
    pp.exposure = 1.25f;
    pp.bloom_intensity = 0.42f;

    // 捕获编辑态快照（特意选中第二个同名实体 box_b）
    PlaySessionSnapshot snapshot;
    test::expect_ok(snapshot.capture(scene, box_b, &pp));
    test::expect_true(snapshot.active());

    // 模拟运行期剧烈改动：位移、删除、新建运行时实体、修改后处理参数
    scene.world().get<TransformComponent>(box_a).set_position({99.0f, -50.0f, 12.0f});
    scene.destroy_recursive(box_b);
    (void)scene.spawn("RuntimeBullet").with_position({0.0f, 10.0f, 0.0f});
    pp.exposure = 2.8f;
    pp.bloom_intensity = 1.3f;

    // 回滚编辑态快照
    auto restored_sel = snapshot.restore(scene, &assets, &audio_eng, &vfs, &pp);
    test::expect_ok(restored_sel);
    test::expect_true(!snapshot.active());
    test::expect_eq(scene.world().entity_count(), 2u);
    test::expect_true(!scene.find_by_name("RuntimeBullet").is_valid());
    test::expect_near(pp.exposure, 1.25, 1e-4);
    test::expect_near(pp.bloom_intensity, 0.42, 1e-4);

    // 验证精准恢复了第二个同名实体（position == {5, 0, -2}）
    test::expect_true(restored_sel->is_valid() && scene.world().alive(*restored_sel));
    const auto& sel_pos = scene.world().get<TransformComponent>(*restored_sel).local.position;
    test::expect_near(sel_pos.x, 5.0, 1e-4);
    test::expect_near(sel_pos.y, 0.0, 1e-4);
    test::expect_near(sel_pos.z, -2.0, 1e-4);
}};

} // namespace
