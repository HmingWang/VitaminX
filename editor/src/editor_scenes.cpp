module vx.editor.app;

import std;
import vx.core;
import vx.io;
import vx.math;
import vx.ecs;
import vx.physics;
import vx.rhi;
import vx.engine;

namespace vx::editor_app {

vx::engine::TextureAssetHandle VitaminXEditorApp::make_default_checker() {
    const auto img = vx::engine::make_checkerboard_image(
        128, 128, 16,
        {0.28f, 0.32f, 0.38f, 1.0f},
        {0.16f, 0.19f, 0.24f, 1.0f});
    if (auto res = assets().get_or_create_texture("procedural:checker", img.width, img.height, img.as_bytes())) {
        return *res;
    }
    return vx::engine::TextureAssetHandle::invalid();
}

vx::engine::TextureAssetHandle VitaminXEditorApp::make_floor_normal() {
    const auto img = vx::engine::make_bevel_normal_image(128, 128, 16, 2.2f);
    if (auto res = assets().get_or_create_texture(
            "procedural:bevel_normal", img.width, img.height, img.as_bytes(), vx::rhi::Format::R8G8B8A8_Unorm)) {
        return *res;
    }
    return vx::engine::TextureAssetHandle::invalid();
}

void VitaminXEditorApp::create_scene(SceneTemplate scene_template) {
    cancel_anim_batch_import();
    stop_play_mode();
    renderer().reset_temporal_history();
    cleanup_animator_gpu_meshes();
    audio().stop_all();
    preview_voice_ = vx::audio::VoiceHandle::invalid();
    script_events().clear();
    combat_state().clear();
    // reset 只卸载地块，切换到普通场景时还需要关闭流式加载。
    seamless_world().reset(scene(), &assets(), &physics());
    seamless_world().configure({});
    scene().clear();
    scene().nav_grid().clear_obstacles();
    physics().clear();
    undo_stack_.clear();
    play_snapshot_.clear();
    selected_ = vx::ecs::Entity::invalid();
    editor_cam_ = {};
    hierarchy_search_.clear();
    hierarchy_reset_pending_ = true;
    preview_pose_ = false;

    if (workspace_ == 3 && scene_template != SceneTemplate::ThirdPerson) {
        workspace_ = 0;
        show_console_ = true;
    }
    switch (scene_template) {
        case SceneTemplate::Basic: build_basic_scene(); break;
        case SceneTemplate::Empty: break;
        case SceneTemplate::Showcase: build_showcase_scene(); break;
        case SceneTemplate::ThirdPerson: build_third_person_scene(); break;
        case SceneTemplate::SeamlessWorld: build_seamless_world_scene(); break;
    }
    set_inspected_entity(selected_);
}

void VitaminXEditorApp::build_basic_scene() {
    spawn_primitive("地面", "primitive:cube", vx::engine::TextureAssetHandle::invalid(),
                    {0.0f, -0.5f, 0.0f}, {16.0f, 1.0f, 16.0f},
                    {0.55f, 0.57f, 0.60f, 1.0f}, 0.0f, 0.8f, 0.0f, true, vx::physics::BodyType::Static);
    scene().spawn("点光源")
        .with_position({3.0f, 5.0f, 3.0f})
        .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
            .color = vx::math::Color::white(), .intensity = 8.0f, .range = 16.0f, .enabled = true,
        });
    scene().spawn("主相机")
        .with_position(editor_cam_.position)
        .with_rotation(vx::math::Quat::from_euler_xyz({vx::math::to_radians(editor_cam_.pitch_deg), 0.0f, 0.0f}))
        .with_camera({.fov_y_deg = editor_cam_.fov_y_deg, .near_plane = editor_cam_.near_plane,
                      .far_plane = editor_cam_.far_plane, .primary = true});
    scene().update_transforms();
}

void VitaminXEditorApp::build_showcase_scene() {
    const auto checker = make_default_checker();
    const auto bevel_norm = make_floor_normal();

    // 1. 程序化法线贴图地板（Static）
    const auto floor_e = spawn_primitive(
        "法线地砖 (Floor)", "primitive:cube", checker,
        {0.0f, -0.5f, 0.0f}, {16.0f, 1.0f, 16.0f},
        vx::math::Color::white(), 0.08f, 0.72f, 0.0f, true, vx::physics::BodyType::Static);
    if (auto* mr = scene().world().try_get<vx::engine::MeshRendererComponent>(floor_e)) {
        mr->normal_texture = bevel_norm;
        mr->normal_texture_asset = "procedural:bevel_normal";
        mr->normal_scale = 1.0f;
    }

    // 2. 高金属度球体（反射天空 IBL）
    const auto sphere = spawn_primitive(
        "金属球 (Sphere)", "primitive:sphere",
        vx::engine::TextureAssetHandle::invalid(),
        {-1.8f, 2.2f, 0.0f}, {1.2f, 1.2f, 1.2f},
        {0.32f, 0.80f, 1.00f, 1.0f}, 0.92f, 0.16f, 0.0f,
        true, vx::physics::BodyType::Dynamic);

    // 3. 铜色立方体（附带示例 Lua 热更脚本）
    const auto cube = spawn_primitive(
        "铜色立方体 (Cube)", "primitive:cube",
        vx::engine::TextureAssetHandle::invalid(),
        {1.8f, 1.2f, -0.4f}, {1.1f, 1.1f, 1.1f},
        {0.96f, 0.62f, 0.34f, 1.0f}, 0.78f, 0.26f, 0.0f,
        true, vx::physics::BodyType::Dynamic);
    scene().world().emplace<vx::engine::ScriptComponent>(cube, vx::engine::ScriptComponent{
        .script_path = "/workspace/editor/demo_pulse.lua",
        .enabled = false,
    });

    // 4. 发光琥珀金字塔（触发 HDR Bloom）
    spawn_primitive(
        "琥珀金字塔 (Pyramid)", "primitive:pyramid",
        vx::engine::TextureAssetHandle::invalid(),
        {0.0f, 0.0f, -2.6f}, {1.4f, 1.4f, 1.4f},
        {1.0f, 0.80f, 0.28f, 1.0f}, 0.25f, 0.35f, 1.35f,
        false, vx::physics::BodyType::Static);

    // 5. 骨骼蒙皮动画灯塔（配置双状态机：Idle Sway <-> Alert Wave 0.35s 交叉融合）
    auto beacon_asset = std::make_shared<vx::engine::SkeletonAsset>(vx::engine::make_demo_skinned_beacon());
    const auto beacon_e = scene().spawn("骨骼灯塔 (Skinned)").with_position({-3.6f, 0.0f, -2.0f}).entity();
    vx::engine::AnimatorComponent anim{};
    anim.asset = std::move(beacon_asset);
    anim.asset_path = "procedural:demo_beacon";
    anim.emissive_strength = 0.55f;
    anim.state_machine.add_state({"Idle", 0, 1.0f, true});
    anim.state_machine.add_state({"Alert", 1, 1.25f, true});
    anim.state_machine.add_transition({"Idle", "Alert", "alert", true, false, 0.35f});
    anim.state_machine.add_transition({"Alert", "Idle", "alert", false, false, 0.35f});
    anim.state_machine.set_bool("alert", false);
    vx::engine::advance_animator(anim, 0.0f);
    scene().world().emplace<vx::engine::AnimatorComponent>(beacon_e, std::move(anim));
    scene().world().emplace<vx::engine::BoundsComponent>(beacon_e, vx::engine::BoundsComponent{
        .local_bounds = vx::math::Aabb::from_center_extents({0.0f, 1.25f, 0.0f}, {0.4f, 1.3f, 0.4f}),
    });

    // 5b. 骨骼挂点水晶（随灯塔顶部 Crown 骨骼实时摆动）
    const auto socket_e = spawn_primitive(
        "挂点水晶 (Socket)", "primitive:pyramid",
        vx::engine::TextureAssetHandle::invalid(),
        {-3.6f, 2.5f, -2.0f}, {0.36f, 0.36f, 0.36f},
        {0.25f, 0.96f, 0.98f, 1.0f}, 0.6f, 0.15f, 1.8f,
        false, vx::physics::BodyType::Static);
    scene().world().emplace<vx::engine::BoneSocketComponent>(socket_e, vx::engine::BoneSocketComponent{
        .target_entity = beacon_e,
        .target_name = "骨骼灯塔 (Skinned)",
        .bone_name = "Crown",
        .local_offset = {0.0f, 0.72f, 0.0f},
        .enabled = true,
    });

    // 5c. AI A* 寻路哨兵（在 Play 模式下沿避障路径循环巡逻）
    const auto agent_e = spawn_primitive(
        "AI 寻路哨兵 (NavAgent)", "primitive:sphere",
        vx::engine::TextureAssetHandle::invalid(),
        {-5.0f, 0.45f, 4.5f}, {0.75f, 0.75f, 0.75f},
        {0.18f, 0.92f, 0.56f, 1.0f}, 0.35f, 0.30f, 0.65f,
        false, vx::physics::BodyType::Kinematic);
    scene().rebuild_nav_grid_from_static_bodies(0.45f);
    vx::engine::NavAgentComponent nav{};
    nav.enabled = true;
    nav.move_speed = 2.6f;
    nav.arrival_radius = 0.45f;
    nav.loop_patrol = true;
    nav.start_position = {-5.0f, 0.45f, 4.5f};
    nav.has_start_saved = true;
    nav.target_position = {5.0f, 0.45f, -4.5f};
    nav.path = scene().nav_grid().find_path_world(nav.start_position, nav.target_position, true);
    nav.repath_requested = false;
    scene().world().emplace<vx::engine::NavAgentComponent>(agent_e, std::move(nav));

    // 6. HDR 发光火焰粒子发射器
    const auto fire_e = scene().spawn("火焰粒子 (Particles)").with_position({3.3f, 0.4f, -1.8f}).entity();
    scene().world().emplace<vx::engine::ParticleEmitterComponent>(fire_e, vx::engine::ParticleEmitterComponent{});

    // 7. 空间音效信标（可在 Inspector 试听，或在 Play 模式自动发声）
    const auto audio_e = scene().spawn("空间音效信标 (Audio)").with_position({0.0f, 1.4f, -1.2f}).entity();
    const std::string default_wav = "/workspace/editor/assets/chime.wav";
    const std::string clip_key = vfs().exists(default_wav) ? default_wav : std::string{"procedural:chime"};
    scene().world().emplace<vx::engine::AudioSourceComponent>(audio_e, vx::engine::AudioSourceComponent{
        .clip_asset = clip_key,
        .volume = 0.65f,
        .spatial = true,
        .play_on_start = false,
        .min_distance = 1.5f,
        .max_distance = 22.0f,
    });

    // 8. 双点光源 + 主相机
    scene().spawn("暖光主灯 (Key Light)")
        .with_position({3.2f, 3.6f, 2.6f})
        .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
            .color = {1.0f, 0.88f, 0.70f, 1.0f},
            .intensity = 7.0f,
            .range = 14.0f,
            .enabled = true,
        });
    scene().spawn("青色轮廓灯 (Rim Light)")
        .with_position({-3.6f, 2.8f, -2.4f})
        .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
            .color = {0.32f, 0.78f, 1.0f, 1.0f},
            .intensity = 5.5f,
            .range = 14.0f,
            .enabled = true,
        });
    scene().spawn("主相机 (Main Camera)")
        .with_position({0.0f, 3.4f, 8.2f})
        .with_rotation(vx::math::Quat::from_euler_xyz({vx::math::to_radians(-16.0f), 0.0f, 0.0f}))
        .with_camera({.fov_y_deg = 55.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true});

    scene().update_transforms();
    selected_ = sphere;
}

void VitaminXEditorApp::build_seamless_world_scene() {
    const auto handles = vx::engine::setup_wow_seamless_world(
        scene(), assets(), physics(), seamless_world(), true);
    selected_ = handles.hero;
    editor_cam_.far_plane = 600.0f;
    editor_cam_.focus_on(vx::engine::WowLandmarkLayout::kHeroSpawn + vx::math::Vec3{0.0f, 1.5f, 0.0f}, 16.0f);
    vx::log::info("[Editor] 已创建无缝大世界示例（旅店/矿洞/无尽之海/云巅浮空岛）");
}

void VitaminXEditorApp::build_third_person_scene() {
    const auto checker = make_default_checker();
    const auto bevel_norm = make_floor_normal();

    // 1. 地面与防穿墙测试墙体
    const auto floor_e = spawn_primitive(
        "训练场地板 (Floor)", "primitive:cube", checker,
        {0.0f, -0.5f, 0.0f}, {22.0f, 1.0f, 22.0f},
        vx::math::Color::white(), 0.08f, 0.72f, 0.0f, true, vx::physics::BodyType::Static);
    if (auto* mr = scene().world().try_get<vx::engine::MeshRendererComponent>(floor_e)) {
        mr->normal_texture = bevel_norm;
        mr->normal_texture_asset = "procedural:bevel_normal";
    }
    spawn_primitive(
        "北侧防穿墙高墙 (Wall N)", "primitive:cube", vx::engine::TextureAssetHandle::invalid(),
        {0.0f, 1.8f, -5.8f}, {10.0f, 3.6f, 0.8f},
        {0.44f, 0.52f, 0.66f, 1.0f}, 0.2f, 0.55f, 0.0f, false, vx::physics::BodyType::Static);
    spawn_primitive(
        "台阶平台 (Platform)", "primitive:cube", vx::engine::TextureAssetHandle::invalid(),
        {3.2f, 0.35f, -1.8f}, {2.8f, 0.7f, 2.4f},
        {0.34f, 0.62f, 0.56f, 1.0f}, 0.2f, 0.52f, 0.0f, false, vx::physics::BodyType::Static);

    // 2. 第三人称主角（优先 editor/assets/bloodelffemale_hd.glb，否则回退 procedural:demo_combat_humanoid）
    std::shared_ptr<vx::engine::SkeletonAsset> hero_asset;
    std::string hero_key = "procedural:demo_humanoid";
    const std::string hero_path = active_character_.empty()
        ? "/workspace/editor/assets/bloodelffemale_hd.glb" : active_character_;
    if (vfs().exists(hero_path) && (to_lower_copy(hero_path).ends_with(".fbx") || vx::engine::has_gltf_skin(vfs(), hero_path))) {
        if (auto loaded = vx::engine::load_gltf_skinned_asset_cached(vfs(), hero_path, assets().model_cache_dir())) {
            hero_asset = std::make_shared<vx::engine::SkeletonAsset>(std::move(loaded->asset));
            hero_key = std::string{hero_path};
            vx::log::info("训练场角色 {} | {} {:.2f} 毫秒 | 缓存 {:.2f} MiB | 骨骼 {}，动作 {}，网格 {}，贴图 {}",
                hero_key,
                loaded->disk_hit ? "磁盘命中" : "源文件导入",
                loaded->load_ms,
                static_cast<double>(loaded->cache_bytes) / 1048576.0,
                hero_asset->skeleton.joints.size(),hero_asset->clips.size(),hero_asset->geometry().submeshes.size(),
                std::ranges::count_if(hero_asset->geometry().images,[](const auto& img){return img.is_valid();}));
        }
    }
    if (!hero_asset) {
        hero_asset = std::make_shared<vx::engine::SkeletonAsset>(vx::engine::make_demo_combat_humanoid());
        hero_key = "procedural:demo_combat_humanoid";
    }
    const auto bindings = vx::engine::resolve_locomotion_clips(*hero_asset);
    const auto right_pose = vx::engine::resolve_weapon_socket_pose(*hero_asset, false, false);
    const auto left_pose = vx::engine::resolve_weapon_socket_pose(*hero_asset, true, false);
    const auto great_pose = vx::engine::resolve_weapon_socket_pose(*hero_asset, false, true);
    const std::string& socket_bone = right_pose.bone_name;

    const auto hero_e = scene().spawn("第三人称主角 (Hero)").with_position({0.0f, 0.02f, 1.6f}).entity();
    vx::engine::AnimatorComponent anim{};
    anim.asset = hero_asset;
    anim.asset_path = hero_key;
    anim.foot_ik.enabled = true;
    anim.facial.auto_blink = true;
    vx::engine::configure_locomotion_state_machine(anim, bindings, 0.20f, 3.6f);
    scene().world().emplace<vx::engine::AnimatorComponent>(hero_e, std::move(anim));
    scene().world().emplace<vx::engine::BoundsComponent>(hero_e, vx::engine::BoundsComponent{
        .local_bounds = hero_asset->bounds.is_valid()
                            ? hero_asset->bounds
                            : vx::math::Aabb::from_center_extents({0.0f, 0.9f, 0.0f}, {0.4f, 0.95f, 0.4f}),
    });
    vx::engine::CharacterControllerComponent hero_cc{};
    hero_cc.model_yaw_offset_deg = vx::engine::estimate_model_yaw_offset_deg(*hero_asset);
    hero_cc.facing_yaw_rad = vx::math::kPi;
    vx::engine::apply_character_rotation(
        scene().world().get<vx::engine::TransformComponent>(hero_e), hero_cc);
    scene().world().emplace<vx::engine::CharacterControllerComponent>(hero_e, std::move(hero_cc));
    scene().world().emplace<vx::engine::CombatantComponent>(hero_e, vx::engine::CombatantComponent{
        .faction = vx::engine::CombatFaction::Player,
        .level = 60,
        .hp = 240.0f,
        .max_hp = 240.0f,
        .resource = 100.0f,
        .max_resource = 100.0f,
        .resource_regen = 16.0f,
        .armor = 35.0f,
        .crit_chance = 0.25f,
        .skills = vx::engine::make_default_wow_skills(),
        .allow_respawn = true,
        .respawn_delay_sec = 4.0f,
    });

    // 训练场示例：巨剑把旋风斩放到首格，两套快捷栏共用原技能冷却。
    auto& skills = scene().world().get<vx::engine::CombatantComponent>(hero_e).skills;
    skills[0].greatsword_skill = skills[2].id;
    skills[2].greatsword_skill = skills[0].id;

    if (!active_character_.empty()) {
        auto& profile = scene().world().get<vx::engine::CombatantComponent>(hero_e).battle;
        for (auto& weapon : profile.weapons) {
            weapon.clips = {"Attack","Attack2","Attack","Heavy"};
        }
    }
    // 2.1 添加 2 个巡逻敌对怪物（Phase 29 战斗与 AI 闭环）
    auto add_demo_enemy = [&](std::string ename, vx::math::Vec3 epos, vx::math::Color ecol, std::vector<vx::math::Vec3> patrol) {
        auto e_asset = std::make_shared<vx::engine::SkeletonAsset>(vx::engine::make_demo_combat_humanoid(ecol));
        const auto ee = scene().spawn(std::move(ename)).with_position(epos).entity();
        vx::engine::AnimatorComponent ea{};
        ea.asset = e_asset;
        ea.asset_path = "procedural:demo_combat_humanoid";
        vx::engine::configure_locomotion_state_machine(ea, vx::engine::resolve_locomotion_clips(*e_asset), 0.20f, 3.6f);
        scene().world().emplace<vx::engine::AnimatorComponent>(ee, std::move(ea));
        scene().world().emplace<vx::engine::BoundsComponent>(ee, vx::engine::BoundsComponent{.local_bounds = e_asset->bounds});
        scene().world().emplace<vx::engine::CombatantComponent>(ee, vx::engine::CombatantComponent{
            .faction = vx::engine::CombatFaction::Enemy,
            .level = 58,
            .hp = 120.0f,
            .max_hp = 120.0f,
            .armor = 15.0f,
            .nameplate_height = 2.15f,
            .skills = vx::engine::make_default_enemy_skills(),
            .allow_respawn = true,
            .respawn_delay_sec = 6.0f,
        });
        scene().world().emplace<vx::engine::CombatEnemyAiComponent>(ee, vx::engine::CombatEnemyAiComponent{
            .enabled = true,
            .aggro_radius = 8.0f,
            .leash_radius = 16.0f,
            .attack_range = 2.5f,
            .patrol_points = std::move(patrol),
        });
    };
    add_demo_enemy("暗影哨兵 (Enemy)", {-2.4f, 0.02f, -2.0f}, {0.72f, 0.18f, 0.24f, 1.0f},
                   {{-2.4f, 0.02f, -2.0f}, {-4.2f, 0.02f, -0.5f}});
    add_demo_enemy("赤焰法师 (Enemy)", {2.2f, 0.02f, -3.2f}, {0.88f, 0.36f, 0.12f, 1.0f},
                   {{2.2f, 0.02f, -3.2f}, {3.8f, 0.02f, -1.6f}});
    scene().rebuild_nav_grid_from_static_bodies(0.45f);

    // 3. 右手骨骼挂点武器 + 剑尖 HDR 粒子
    const auto weapon_e = spawn_primitive(
        "挂点能量剑 (EnergyBlade)", "primitive:cube", vx::engine::TextureAssetHandle::invalid(),
        {0.0f, 1.2f, 1.6f}, {0.06f, 0.95f, 0.08f},
        {0.32f, 0.92f, 1.0f, 1.0f}, 0.72f, 0.18f, 1.6f, false, vx::physics::BodyType::Static);
    scene().world().remove<vx::engine::RigidBodyComponent>(weapon_e);
    scene().world().emplace<vx::engine::BoneSocketComponent>(weapon_e, vx::engine::BoneSocketComponent{
        .target_entity = hero_e,
        .target_name = "第三人称主角 (Hero)",
        .bone_name = right_pose.bone_name,
        .local_offset = right_pose.local_offset,
        .local_euler_deg = right_pose.local_euler_deg,
        .enabled = true,
        .follow_rotation = true,
        .weapon_set = 1,
    });
    // 让剑柄落在手骨原点，沿剑身方向移开模型中心（兼容未含 anchor 命名但已切换外部高模的情况）。
    if (!active_character_.empty() &&
        !right_pose.bone_name.ends_with(".r") && !right_pose.bone_name.ends_with(".R") &&
        !right_pose.bone_name.ends_with(".l") && !right_pose.bone_name.ends_with(".L")) {
        auto& hand = scene().world().get<vx::engine::BoneSocketComponent>(weapon_e);
        hand.local_euler_deg = {-90,0,0};
        hand.local_offset = {0,0,-0.34f};
    }
    // 同一角色的两套挂点跟随战斗状态切换，存档后由播放器还原。
    const auto add_blade = [&](std::string name, const vx::engine::WeaponSocketPose& pose, bool left_offhand, bool great) {
        const auto blade = spawn_primitive(std::move(name), "primitive:cube", vx::engine::TextureAssetHandle::invalid(),
            {0,1,0}, great ? vx::math::Vec3{0.20f,1.55f,0.10f} : vx::math::Vec3{0.06f,0.95f,0.08f},
            great ? vx::math::Color{1.0f,0.52f,0.14f,1} : vx::math::Color{0.32f,0.92f,1,1},
            0.72f,0.18f,1.6f,false,vx::physics::BodyType::Static);
        scene().world().remove<vx::engine::RigidBodyComponent>(blade);
        auto socket = scene().world().get<vx::engine::BoneSocketComponent>(weapon_e);
        socket.bone_name = pose.bone_name;
        socket.local_offset = pose.local_offset;
        socket.local_euler_deg = pose.local_euler_deg;
        const bool is_blender_hand = pose.bone_name.ends_with(".r") || pose.bone_name.ends_with(".R") ||
                                     pose.bone_name.ends_with(".l") || pose.bone_name.ends_with(".L");
        if (left_offhand && !active_character_.empty() && !is_blender_hand) {
            socket.local_euler_deg = {90,0,0};
            socket.local_offset = {0,0,0.34f};
        }
        if (great) {
            socket.weapon_set = 2;
            if (!is_blender_hand) {
                socket.local_offset = active_character_.empty() ? vx::math::Vec3{0,-0.57f,0.38f} : vx::math::Vec3{0,0,-0.59f};
            }
        }
        scene().world().emplace<vx::engine::BoneSocketComponent>(blade, std::move(socket));
    };
    if (!left_pose.bone_name.empty() && left_pose.bone_name != socket_bone) add_blade("左手能量剑", left_pose, true, false);
    add_blade("双手巨剑", great_pose, false, true);
    const auto tip_e = scene().spawn("剑尖粒子 (BladeTipVfx)")
                           .with_parent(weapon_e)
                           .with_position({0.0f, 0.55f, 0.0f})
                           .entity();
    scene().world().emplace<vx::engine::ParticleEmitterComponent>(tip_e, vx::engine::ParticleEmitterComponent{
        .enabled = true,
        .emit_rate = 18.0f,
        .base_velocity = {0.0f, 0.5f, 0.0f},
        .spread = 0.25f,
        .gravity = {0.0f, 0.0f, 0.0f},
        .start_size = 0.10f,
        .end_size = 0.01f,
        .start_color = {0.25f, 0.96f, 1.0f, 1.0f},
        .end_color = {0.10f, 0.40f, 1.0f, 0.0f},
        .max_particles = 48,
    });

    // 4. 照明与第三人称弹簧臂主相机
    scene().spawn("暖光主灯 (Key Light)")
        .with_position({4.8f, 6.2f, 4.2f})
        .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
            .color = {1.0f, 0.88f, 0.72f, 1.0f}, .intensity = 11.0f, .range = 22.0f, .enabled = true,
        });
    scene().spawn("青色轮廓灯 (Rim Light)")
        .with_position({-4.8f, 3.8f, -3.8f})
        .with<vx::engine::PointLightComponent>(vx::engine::PointLightComponent{
            .color = {0.36f, 0.78f, 1.0f, 1.0f}, .intensity = 7.5f, .range = 18.0f, .enabled = true,
        });
    const auto cam_e = scene().spawn("弹簧臂主相机 (SpringArm Camera)")
                           .with_position({0.0f, 3.6f, 8.0f})
                           .with_camera({.fov_y_deg = 58.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true})
                           .entity();
    vx::engine::SpringArmCameraComponent demo_arm{
        .target_entity = hero_e,
        .target_name = "第三人称主角 (Hero)",
        .yaw_deg = 0.0f,
        .probe_radius = 0.25f,
        .preview_in_editor = true,
    };
    vx::engine::apply_wow_camera_preset(demo_arm);
    if (!active_character_.empty()) {
        demo_arm.arm_length = demo_arm.current_arm_length = demo_arm.smoothed_target_arm_length = 3.8f;
        editor_cam_.yaw_deg = 180.0f;
        editor_cam_.pitch_deg = -3.0f;
        editor_cam_.focus_on({0.0f,0.85f,1.60f},2.70f);
        demo_arm.target_offset.y = 1.12f;
        demo_arm.pitch_deg = -10.0f;
    }
    (void)vx::engine::preview_spring_arm_camera(
        scene().world(),
        scene().world().get<vx::engine::TransformComponent>(cam_e),
        demo_arm);
    scene().world().emplace<vx::engine::SpringArmCameraComponent>(cam_e, std::move(demo_arm));

    scene().update_transforms();
    vx::engine::sync_bone_sockets(scene());
    selected_ = hero_e;
    vx::log::info("[Editor] 已创建第三人称训练场，点击播放即可在视口内操控角色（挂点骨骼={}）", socket_bone);
}

void VitaminXEditorApp::spawn_combat_enemy(vx::math::Vec3 pos) {
    const auto before = scene().to_json();
    auto enemy_asset = std::make_shared<vx::engine::SkeletonAsset>(
        vx::engine::make_demo_combat_humanoid({0.78f, 0.20f, 0.22f, 1.0f}));
    const auto enemy_e = scene().spawn("敌对怪物 (Enemy)").with_position(pos).entity();

    vx::engine::AnimatorComponent anim{};
    anim.asset = enemy_asset;
    anim.asset_path = "procedural:demo_combat_humanoid";
    vx::engine::configure_locomotion_state_machine(
        anim, vx::engine::resolve_locomotion_clips(*enemy_asset), 0.20f, 3.6f);
    scene().world().emplace<vx::engine::AnimatorComponent>(enemy_e, std::move(anim));
    scene().world().emplace<vx::engine::BoundsComponent>(enemy_e, vx::engine::BoundsComponent{
        .local_bounds = enemy_asset->bounds,
    });
    scene().world().emplace<vx::engine::CombatantComponent>(enemy_e, vx::engine::CombatantComponent{
        .faction = vx::engine::CombatFaction::Enemy,
        .level = 58,
        .hp = 120.0f,
        .max_hp = 120.0f,
        .armor = 15.0f,
        .nameplate_height = 2.15f,
        .skills = vx::engine::make_default_enemy_skills(),
        .allow_respawn = true,
        .respawn_delay_sec = 6.0f,
    });
    scene().world().emplace<vx::engine::CombatEnemyAiComponent>(enemy_e, vx::engine::CombatEnemyAiComponent{
        .enabled = true,
        .aggro_radius = 8.5f,
        .leash_radius = 16.0f,
        .attack_range = 2.5f,
        .patrol_points = {pos, {pos.x + 2.5f, pos.y, pos.z}},
    });
    scene().update_transforms();
    selected_ = enemy_e;
    set_inspected_entity(selected_);
    push_scene_undo("新建敌对怪物", before);
    vx::log::info("[Editor] 已在当前场景添加敌对怪物（AI + 战斗闭环）");
}

void VitaminXEditorApp::spawn_third_person_character(vx::math::Vec3 pos) {
    const auto before = scene().to_json();
    auto hero_asset = std::make_shared<vx::engine::SkeletonAsset>(vx::engine::make_demo_skinned_humanoid());
    const auto hero_e = scene().spawn("第三人称角色 (Hero)").with_position(pos).entity();

    vx::engine::AnimatorComponent anim{};
    anim.asset = hero_asset;
    anim.asset_path = "procedural:demo_humanoid";
    vx::engine::CharacterControllerComponent cc{};
    cc.model_yaw_offset_deg = vx::engine::estimate_model_yaw_offset_deg(*hero_asset);
    (void)vx::engine::fit_capsule_to_bounds(cc, hero_asset->bounds, vx::math::Vec3::one());
    vx::engine::apply_character_locomotion(anim, cc);
    vx::engine::apply_character_rotation(
        scene().world().get<vx::engine::TransformComponent>(hero_e), cc);

    scene().world().emplace<vx::engine::AnimatorComponent>(hero_e, std::move(anim));
    scene().world().emplace<vx::engine::BoundsComponent>(hero_e, vx::engine::BoundsComponent{
        .local_bounds = hero_asset->bounds.is_valid()
                            ? hero_asset->bounds
                            : vx::math::Aabb::from_center_extents({0.0f, 0.9f, 0.0f}, {0.4f, 0.95f, 0.4f}),
    });
    scene().world().emplace<vx::engine::CharacterControllerComponent>(hero_e, std::move(cc));

    scene().update_transforms();
    selected_ = hero_e;
    set_inspected_entity(selected_);
    push_scene_undo("新建第三人称角色", before);
    vx::log::info("[Editor] 已在当前场景添加第三人称角色（procedural:demo_humanoid）");
}

void VitaminXEditorApp::spawn_spring_arm_camera(vx::ecs::Entity target) {
    const auto before = scene().to_json();
    if (!target.is_valid() || !scene().world().alive(target)) {
        target = find_first_character_entity();
    }
    const auto cam_e = scene().spawn("弹簧臂主相机 (SpringArm Camera)")
                           .with_position({0.0f, 2.8f, 6.0f})
                           .with_camera({.fov_y_deg = 58.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true})
                           .entity();
    set_unique_primary_camera(cam_e);

    vx::engine::SpringArmCameraComponent arm{
        .target_entity = target,
        .target_name = entity_label_name(target),
        .yaw_deg = 0.0f,
        .probe_radius = 0.25f,
        .preview_in_editor = true,
    };
    vx::engine::apply_wow_camera_preset(arm);
    auto& cam_tf = scene().world().get<vx::engine::TransformComponent>(cam_e);
    (void)vx::engine::preview_spring_arm_camera(scene().world(), cam_tf, arm);
    scene().world().emplace<vx::engine::SpringArmCameraComponent>(cam_e, std::move(arm));

    scene().update_transforms();
    selected_ = cam_e;
    set_inspected_entity(selected_);
    push_scene_undo("新建第三人称弹簧臂相机", before);
    vx::log::info("[Editor] 已创建第三人称弹簧臂相机，跟随目标={}",
                  target.is_valid() ? entity_label_name(target) : "(未绑定)");
}

void VitaminXEditorApp::setup_entity_as_third_person_hero(vx::ecs::Entity e) {
    if (!e.is_valid() || !scene().world().alive(e)) return;
    const auto before = scene().to_json();
    auto& world = scene().world();

    // 1. 补齐/保留 CharacterControllerComponent 并按包围盒拟合胶囊体
    if (!world.has<vx::engine::CharacterControllerComponent>(e)) {
        world.emplace<vx::engine::CharacterControllerComponent>(e, vx::engine::CharacterControllerComponent{});
    }
    auto& cc = world.get<vx::engine::CharacterControllerComponent>(e);
    vx::math::Vec3 scale = vx::math::Vec3::one();
    if (const auto* tf = world.try_get<vx::engine::TransformComponent>(e)) {
        scale = tf->local.scale;
    }
    if (const auto* bc = world.try_get<vx::engine::BoundsComponent>(e); bc && bc->local_bounds.is_valid()) {
        (void)vx::engine::fit_capsule_to_bounds(cc, bc->local_bounds, scale);
    } else if (const auto* anim = world.try_get<vx::engine::AnimatorComponent>(e);
               anim && anim->asset && anim->asset->bounds.is_valid()) {
        (void)vx::engine::fit_capsule_to_bounds(cc, anim->asset->bounds, scale);
    }
    if (auto* anim = world.try_get<vx::engine::AnimatorComponent>(e); anim && anim->asset) {
        cc.model_yaw_offset_deg = vx::engine::estimate_model_yaw_offset_deg(*anim->asset);
        vx::engine::apply_character_locomotion(*anim, cc);
    }

    // 2. 绑定已有弹簧臂相机，否则自动新建唯一主弹簧臂相机
    const std::string hero_name = entity_label_name(e);
    vx::ecs::Entity arm_cam = vx::ecs::Entity::invalid();
    world.view<vx::engine::SpringArmCameraComponent>().each(
        [&](vx::ecs::Entity ce, vx::engine::SpringArmCameraComponent&) {
            if (!arm_cam.is_valid()) arm_cam = ce;
        });
    vx::math::Vec3 arm_fwd = vx::math::Vec3::forward();
    if (arm_cam.is_valid()) {
        auto& arm = world.get<vx::engine::SpringArmCameraComponent>(arm_cam);
        arm.target_entity = e;
        arm.target_name = hero_name;
        set_unique_primary_camera(arm_cam);
        if (auto* cam_tf = world.try_get<vx::engine::TransformComponent>(arm_cam)) {
            (void)vx::engine::preview_spring_arm_camera(world, *cam_tf, arm);
        }
        arm_fwd = arm.forward();
    } else {
        arm_cam = scene().spawn("弹簧臂主相机 (SpringArm Camera)")
                      .with_position({0.0f, 2.8f, 6.0f})
                      .with_camera({.fov_y_deg = 58.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true})
                      .entity();
        set_unique_primary_camera(arm_cam);
        vx::engine::SpringArmCameraComponent arm{
            .target_entity = e,
            .target_name = hero_name,
            .yaw_deg = 0.0f,
            .probe_radius = 0.25f,
            .preview_in_editor = true,
        };
        vx::engine::apply_wow_camera_preset(arm);
        auto& cam_tf = world.get<vx::engine::TransformComponent>(arm_cam);
        (void)vx::engine::preview_spring_arm_camera(world, cam_tf, arm);
        arm_fwd = arm.forward();
        world.emplace<vx::engine::SpringArmCameraComponent>(arm_cam, std::move(arm));
    }

    // 对齐角色初始面向至弹簧臂相机正前方（背对过肩镜头）并应用模型偏航修正
    cc.facing_yaw_rad = std::atan2(arm_fwd.x, arm_fwd.z);
    if (auto* hero_tf = world.try_get<vx::engine::TransformComponent>(e)) {
        vx::engine::apply_character_rotation(*hero_tf, cc);
    }

    scene().update_transforms();
    selected_ = e;
    set_inspected_entity(selected_);
    push_scene_undo("配置第三人称主角", before);
    vx::log::info("[Editor] 已将 '{}' 配置为第三人称主角并绑定弹簧臂主相机", hero_name);
}

vx::ecs::Entity VitaminXEditorApp::spawn_primitive(
    std::string name,
    std::string_view mesh_key,
    vx::engine::TextureAssetHandle tex,
    vx::math::Vec3 pos,
    vx::math::Vec3 scale,
    vx::math::Color tint,
    vx::f32 metallic,
    vx::f32 roughness,
    vx::f32 emissive,
    bool add_rb,
    vx::physics::BodyType body_type,
    vx::ecs::Entity parent) {
    vx::engine::MeshData data{};
    if (mesh_key == "primitive:sphere") data = vx::engine::make_uv_sphere(0.5f, 24, 16);
    else if (mesh_key == "primitive:pyramid") data = vx::engine::make_pyramid(1.0f, 1.2f);
    else if (mesh_key == "primitive:quad") data = vx::engine::make_quad(1.0f, 1.0f);
    else data = vx::engine::make_cube(1.0f);

    auto mh_res = assets().get_or_create_mesh(std::string{mesh_key}, data);
    if (!mh_res) return vx::ecs::Entity::invalid();

    auto builder = scene().spawn(std::move(name)).with_position(pos).with_scale(scale);
    if (parent.is_valid() && scene().world().alive(parent)) {
        builder.with_parent(parent);
    }
    const vx::ecs::Entity e = builder.entity();
    scene().world().emplace<vx::engine::MeshRendererComponent>(e, vx::engine::MeshRendererComponent{
        .mesh = *mh_res,
        .texture = tex,
        .mesh_asset = std::string{mesh_key},
        .texture_asset = tex.is_valid() ? std::string{"procedural:checker"} : std::string{},
        .tint = tint,
        .visible = true,
        .material = {.metallic = metallic, .roughness = roughness, .ao = 1.0f, .emissive_strength = emissive},
    });
    scene().world().emplace<vx::engine::BoundsComponent>(e, vx::engine::BoundsComponent{.local_bounds = data.bounds});
    if (add_rb) {
        const auto shape = (mesh_key == "primitive:sphere")
                               ? vx::physics::ColliderShape::make_sphere(0.5f)
                               : vx::physics::ColliderShape::make_box({0.5f, 0.5f, 0.5f});
        scene().world().emplace<vx::engine::RigidBodyComponent>(e, vx::engine::RigidBodyComponent{
            .body_type = body_type,
            .shape = shape,
            .material = {.restitution = 0.35f, .friction = 0.55f},
            .mass = (body_type == vx::physics::BodyType::Static) ? 0.0f : 1.0f,
        });
    }
    scene().update_transforms();
    return e;
}

} // namespace vx::editor_app
