module vx.editor.app;

import std;
import vx.core;
import vx.io;
import vx.math;
import vx.ecs;
import vx.audio;
import vx.engine;

namespace vx::editor_app {

void VitaminXEditorApp::save_scene(std::string_view vfs_path) {
    const auto json = scene().to_json();
    const std::string text = vx::io::dump_json(json, 2);
    if (auto st = vfs().write_text(vfs_path, text); !st) {
        vx::log::error("[Editor] 保存场景失败 ({}): {}", vfs_path, st.error().format());
    } else {
        vx::log::info("[Editor] 已保存场景: {} ({} 字节)", vfs_path, text.size());
        refresh_asset_entries();
    }
}

void VitaminXEditorApp::load_scene(std::string_view vfs_path) {
    auto text_res = vfs().read_text(vfs_path);
    if (!text_res) {
        vx::log::error("[Editor] 读取场景文件失败 ({}): {}", vfs_path, text_res.error().format());
        return;
    }
    auto json_res = vx::io::parse_json(*text_res);
    if (!json_res) {
        vx::log::error("[Editor] 解析场景 JSON 失败 ({}): {}", vfs_path, json_res.error().format());
        return;
    }
    cancel_anim_batch_import();
    cleanup_animator_gpu_meshes();
    audio().stop_all();
    seamless_world().reset(scene(), &assets(), &physics());
    physics().clear();
    if (auto st = scene().from_json(*json_res, &assets(), &audio(), &vfs()); !st) {
        vx::log::error("[Editor] 加载场景失败 ({}): {}", vfs_path, st.error().format());
        return;
    }
    renderer().reset_temporal_history();
    selected_ = vx::ecs::Entity::invalid();
    set_inspected_entity(selected_);
    undo_stack_.clear();
    vx::log::info("[Editor] 已加载场景: {} (实体数={})", vfs_path, scene().world().entity_count());
}

void VitaminXEditorApp::save_selected_as_prefab(vx::ecs::Entity entity) {
    if (!entity.is_valid() || !scene().world().alive(entity)) return;
    auto prefab_res = scene().export_prefab(entity);
    if (!prefab_res) {
        vx::log::error("[Editor] 导出预制体失败: {}", prefab_res.error().format());
        return;
    }
    std::string base_name = "prefab";
    if (const auto* nc = scene().world().try_get<vx::engine::NameComponent>(entity); nc && !nc->name.empty()) {
        base_name = sanitize_filename(nc->name);
    }
    const std::string out_dir = !options_.project.empty() ? "/project/Content" : vfs().stat(kEditorAssetsDir).is_directory
                                    ? std::string{kEditorAssetsDir}
                                    : std::string{"/workspace"};
    const std::string out_path = out_dir + "/" + base_name + ".vxprefab.json";
    const std::string text = vx::io::dump_json(*prefab_res, 2);
    if (auto st = vfs().write_text(out_path, text); !st) {
        vx::log::error("[Editor] 保存预制体失败 ({}): {}", out_path, st.error().format());
    } else {
        vx::log::info("[Editor] 已导出预制体: {} ({} 字节)", out_path, text.size());
        refresh_asset_entries();
    }
}

void VitaminXEditorApp::instantiate_prefab_from_vfs(
    std::string_view vfs_path,
    vx::ecs::Entity parent,
    std::optional<vx::math::Vec3> pos_override) {
    auto text_res = vfs().read_text(vfs_path);
    if (!text_res) {
        vx::log::error("[Editor] 读取预制体失败 ({}): {}", vfs_path, text_res.error().format());
        return;
    }
    auto json_res = vx::io::parse_json(*text_res);
    if (!json_res) {
        vx::log::error("[Editor] 解析预制体 JSON 失败 ({}): {}", vfs_path, json_res.error().format());
        return;
    }
    const auto before = scene().to_json();
    auto root_res = scene().instantiate_prefab(*json_res, &assets(), &audio(), &vfs(), parent, pos_override);
    if (!root_res) {
        vx::log::error("[Editor] 实例化预制体失败 ({}): {}", vfs_path, root_res.error().format());
        return;
    }
    selected_ = *root_res;
    set_inspected_entity(selected_);
    push_scene_undo("实例化预制体", before);
    vx::log::info("[Editor] 已实例化预制体: {}", vfs_path);
}

void VitaminXEditorApp::spawn_model_from_vfs(
    std::string_view vfs_path,
    vx::ecs::Entity parent,
    vx::math::Vec3 pos) {
    std::string base_name{vfs_path};
    if (const auto slash = base_name.rfind('/'); slash != std::string::npos) {
        base_name = base_name.substr(slash + 1);
    }

    // 若源文件为 FBX 或包含 glTF 骨骼定义，则以完整骨骼蒙皮动画角色实体导入（默认播放 Stand/Idle）
    if (to_lower_copy(vfs_path).ends_with(".fbx") || vx::engine::has_gltf_skin(vfs(), vfs_path)) {
        std::shared_ptr<vx::engine::SkeletonAsset> skel_asset;
        const std::string sk_key{vfs_path};
        if (auto it = skinned_asset_cache_.find(sk_key); it != skinned_asset_cache_.end()) {
            skel_asset = it->second;
        } else {
            auto loaded_sk = vx::engine::load_gltf_skinned_asset_cached(vfs(), vfs_path, assets().model_cache_dir());
            if (!loaded_sk) {
                import_status_ = std::format("加载角色失败 {}：{}", base_name, loaded_sk.error().format());
                vx::log::error("[Editor] {}", import_status_);
                return;
            }
            vx::log::info("[蒙皮模型] {} | {} {:.2f} 毫秒 | 磁盘缓存 {:.2f} MiB",
                          base_name,
                          loaded_sk->disk_hit ? "磁盘命中" : "源文件导入",
                          loaded_sk->load_ms,
                          static_cast<double>(loaded_sk->cache_bytes) / 1048576.0);
            skel_asset = std::make_shared<vx::engine::SkeletonAsset>(std::move(loaded_sk->asset));
            skinned_asset_cache_.emplace(sk_key, skel_asset);
        }

        const auto before = scene().to_json();
        const vx::f32 auto_yaw_offset = vx::engine::estimate_model_yaw_offset_deg(*skel_asset);
        auto root_builder = scene().spawn(base_name).with_position(pos).with_scale(
            vx::math::Vec3{vx::engine::model_import_scale(skel_asset->bounds, model_unit_)});
        if (std::abs(auto_yaw_offset) > 1e-3f) {
            root_builder.with_rotation(vx::math::Quat::from_axis_angle(
                vx::math::Vec3::up(), vx::math::to_radians(auto_yaw_offset)));
        }
        if (parent.is_valid() && scene().world().alive(parent)) {
            root_builder.with_parent(parent);
        }
        const vx::ecs::Entity e = root_builder.entity();

        vx::engine::AnimatorComponent anim{};
        anim.asset = skel_asset;
        anim.asset_path = sk_key;
        anim.clip_index = skel_asset->default_clip_index;
        anim.playing = true;
        anim.looping = true;
        anim.speed = 1.0f;
        vx::engine::advance_animator(anim, 0.0f);
        scene().world().emplace<vx::engine::AnimatorComponent>(e, std::move(anim));
        if (skel_asset->bounds.is_valid()) {
            scene().world().emplace<vx::engine::BoundsComponent>(
                e, vx::engine::BoundsComponent{.local_bounds = skel_asset->bounds});
        }

        scene().update_transforms();
        selected_ = e;
        set_inspected_entity(selected_);
        push_scene_undo("导入骨骼动画角色", before);
        import_status_ = std::format("已载入 {}，{} 个三角形，{} 个动作", base_name,
                                     skel_asset->geometry().indices.size() / 3, skel_asset->clips.size());
        vx::log::info("[Editor] 已导入骨骼动画角色: {} | 骨骼={} | 动作={} | 子网格={} | 顶点={} | 默认动作={} | 自动朝向修正={:.0f}°",
                      base_name,
                      skel_asset->skeleton.joints.size(),
                      skel_asset->clips.size(),
                      skel_asset->geometry().submeshes.size(),
                      skel_asset->geometry().vertices.size(),
                      skel_asset->clips.empty() ? "(无)" : skel_asset->clips[skel_asset->default_clip_index].name,
                      auto_yaw_offset);
        return;
    }

    auto gltf_res = assets().load_gltf_scene(vfs_path);
    if (!gltf_res || gltf_res->parts.empty()) {
        vx::log::error("[Editor] 加载 glTF 模型失败 ({}): {}",
                       vfs_path, gltf_res ? "模型无有效子网格" : gltf_res.error().format());
        return;
    }
    const auto& gltf = *gltf_res;
    vx::log::info("[模型] {} | {} {:.2f} 毫秒 | 网格 {:.2f} MiB | 纹理含多级采样 {:.2f} MiB | 磁盘缓存 {:.2f} MiB",
                  base_name, gltf.memory_hit ? "内存复用" : gltf.disk_hit ? "磁盘命中" : "源文件导入", gltf.load_ms,
                  static_cast<double>(gltf.mesh_bytes)/1048576, static_cast<double>(gltf.texture_bytes)/1048576,
                  static_cast<double>(gltf.cache_bytes)/1048576);
    const auto before = scene().to_json();

    auto attach_part = [&](vx::ecs::Entity target, const vx::engine::LoadedGltfPart& part) {
        scene().world().emplace<vx::engine::MeshRendererComponent>(target, vx::engine::MeshRendererComponent{
            .mesh = part.mesh,
            .texture = part.albedo_texture,
            .normal_texture = part.normal_texture,
            .mesh_asset = part.mesh_key,
            .texture_asset = part.albedo_key,
            .normal_texture_asset = part.normal_key,
            .normal_scale = part.normal_scale,
            .tint = part.base_color,
            .visible = true,
            .material = {
                .metallic = part.metallic,
                .roughness = std::clamp(part.roughness, 0.04f, 1.0f),
                .ao = 1.0f,
                .emissive_strength = part.emissive_strength,
                .shading_model = part.shading_model,
            },
        });
        if (part.bounds.is_valid()) {
            scene().world().emplace<vx::engine::BoundsComponent>(
                target, vx::engine::BoundsComponent{.local_bounds = part.bounds});
        }
    };

    auto root_builder = scene().spawn(base_name).with_position(pos).with_scale(
            vx::math::Vec3{vx::engine::model_import_scale(gltf.bounds, model_unit_)});
    if (parent.is_valid() && scene().world().alive(parent)) {
        root_builder.with_parent(parent);
    }
    const vx::ecs::Entity root_e = root_builder.entity();

    if (gltf.parts.size() == 1) {
        attach_part(root_e, gltf.parts[0]);
    } else {
        if (gltf.bounds.is_valid()) {
            scene().world().emplace<vx::engine::BoundsComponent>(
                root_e, vx::engine::BoundsComponent{.local_bounds = gltf.bounds});
        }
        for (const auto& part : gltf.parts) {
            const vx::ecs::Entity child_e = scene().spawn(part.name).with_parent(root_e).entity();
            attach_part(child_e, part);
        }
    }

    scene().update_transforms();
    selected_ = root_e;
    set_inspected_entity(selected_);
    push_scene_undo("导入 glTF 模型", before);
    vx::log::info("[Editor] 已导入 glTF 模型: {} | 子部件={} | 贴图={} | 顶点数={} | 三角形={}",
                  base_name, gltf.parts.size(), gltf.texture_count,
                  gltf.total_vertices, gltf.total_triangles);
}

void VitaminXEditorApp::audition_audio_from_vfs(std::string_view vfs_path) {
    if (!audio().is_initialized()) return;
    const auto clip = vx::engine::resolve_audio_clip(audio(), &vfs(), vfs_path);
    if (!clip.is_valid()) {
        vx::log::warn("[Editor] 无法加载音频试听: {}", vfs_path);
        return;
    }
    if (preview_voice_.is_valid()) {
        (void)audio().stop(preview_voice_);
    }
    preview_voice_ = audio().play(clip, {.volume = 0.8f, .spatial = false});
    vx::log::info("[Editor] 正在试听音频: {} (后端={})", vfs_path, vx::audio::to_string(audio().active_backend()));
}

void VitaminXEditorApp::apply_asset_to_entity(std::string_view vfs_path, vx::ecs::Entity target) {
    if (!target.is_valid() || !scene().world().alive(target)) return;
    std::string ext;
    const auto ext_v = file_extension_lower(vfs_path, ext);
    const auto before = scene().to_json();
    bool changed = false;

    if (ext_v == ".png" || ext_v == ".jpg" || ext_v == ".jpeg" || ext_v == ".tga" || ext_v == ".bmp") {
        if (auto* mr = scene().world().try_get<vx::engine::MeshRendererComponent>(target)) {
            if (auto th = assets().load_texture(vfs_path)) {
                mr->texture = *th;
                mr->texture_asset = std::string{vfs_path};
                changed = true;
            }
        }
    } else if (ext_v == ".lua") {
        if (auto* sc = scene().world().try_get<vx::engine::ScriptComponent>(target)) {
            sc->script_path = std::string{vfs_path};
            sc->loaded_hash = 0;
            sc->enabled = true;
        } else {
            scene().world().emplace<vx::engine::ScriptComponent>(target, vx::engine::ScriptComponent{
                .script_path = std::string{vfs_path},
                .enabled = true,
            });
        }
        changed = true;
    } else if (ext_v == ".wav") {
        const auto clip = vx::engine::resolve_audio_clip(audio(), &vfs(), vfs_path);
        if (auto* as = scene().world().try_get<vx::engine::AudioSourceComponent>(target)) {
            as->clip_asset = std::string{vfs_path};
            as->clip = clip;
        } else {
            scene().world().emplace<vx::engine::AudioSourceComponent>(target, vx::engine::AudioSourceComponent{
                .clip = clip,
                .clip_asset = std::string{vfs_path},
                .volume = 0.7f,
                .spatial = true,
            });
        }
        changed = true;
    }

    if (changed) {
        selected_ = target;
        set_inspected_entity(selected_);
        push_scene_undo("绑定资产", before);
    }
}

vx::math::Vec3 VitaminXEditorApp::compute_viewport_drop_position(vx::math::Vec2 uv, vx::f32 aspect) const {
    const auto ray = editor_cam_.screen_point_to_ray(uv, aspect);
    if (std::abs(ray.direction.y) > 0.001f) {
        const vx::f32 t = -ray.origin.y / ray.direction.y;
        if (t > 0.2f && t < 60.0f) {
            return ray.at(t);
        }
    }
    return editor_cam_.position + ray.direction * 6.0f;
}

void VitaminXEditorApp::refresh_asset_entries() {
    asset_entries_.clear();
    if (auto list = vfs().list_dir(asset_dir_); list) {
        std::sort(list->begin(), list->end());
        asset_entries_ = std::move(*list);
    }
}

vx::engine::ProjectPackageConfig VitaminXEditorApp::build_editor_package_config(
    std::string_view stage_scene_vfs_path,
    std::string_view project_name) {
    const std::string active_hdr{renderer().active_hdr_path()};
    std::string pak_hdr{};
    if (active_hdr.starts_with(kEditorAssetsDir)) {
        pak_hdr = "/assets" + active_hdr.substr(kEditorAssetsDir.size());
    } else if (active_hdr.starts_with("/project/Content/")) {
        pak_hdr = "/assets/project/" + active_hdr.substr(17);
    } else if (!active_hdr.empty()) {
        pak_hdr = active_hdr;
    }

    vx::engine::ProjectPackageConfig cfg{
        .project_name = std::string{project_name},
        .version = "0.1.0",
        .entry_scene = "scenes/main.json",
        .compress = true,
        .include_manifest = true,
        .launch = {
            .window_title = std::string{project_name},
            .window_width = config().window_width,
            .window_height = config().window_height,
            .fullscreen = false,
            .vsync = config().vsync,
            .resizable = true,
            .enable_physics = config().enable_physics,
            .enable_audio = config().enable_audio,
            .fixed_time_step = config().fixed_time_step,
            .environment_hdr = std::move(pak_hdr),
        },
        .directory_mappings = {},
        .file_mappings = {
            {std::string{stage_scene_vfs_path}, "scenes/main.json"},
            {std::string{kEditorRootDir} + "/demo_pulse.lua", "scripts/demo_pulse.lua"},
            {std::string{kEditorRootDir} + "/vx_api.lua", "scripts/vx_api.lua"},
        },
    };
    // 归档仅收录场景引用。GLB 已内嵌贴图，外链 glTF 要补齐缓冲区和图像。
    std::set<std::string> referenced;
    const auto add = [&](std::string_view uri) {
        if (!uri.starts_with("/project/Content/") && !uri.starts_with("/project/SourceAssets/") &&
            !uri.starts_with("/workspace/editor/assets/")) return;
        const auto file = uri.substr(0,uri.find('#'));
        if (file.contains("..") || file.ends_with(".meta") || file.ends_with(".import.json")) return;
        referenced.emplace(file);
    };
    const auto collect = [&](auto&& self,const vx::io::JsonValue& json) -> void {
        if (auto s=json.as_string(); s) add(*s);
        if (const auto* a=json.as_array()) for (const auto& item:*a) self(self,item);
        if (const auto* o=json.as_object()) for (const auto& entry:*o) self(self,entry.second);
    };
    collect(collect,scene().to_json());
    scene().world().view<vx::engine::AnimatorComponent>().each([&](const vx::engine::AnimatorComponent& anim) {
        if (anim.asset) for (const auto& image : anim.asset->geometry().external_images) add(image);
    });
    add(active_hdr);
    const auto roots = referenced;
    for (const auto& file:roots) {
        if (!to_lower_copy(file).ends_with(".gltf")) continue;
        auto doc = vfs().read_text(file);
        if (!doc) continue;
        auto parsed = vx::io::parse_json(*doc);
        if (!parsed) continue;
        for (auto key:{"buffers","images"}) {
            const auto* list = parsed->find(key);
            if (!list || !list->as_array()) continue;
            for (const auto& item:*list->as_array()) {
                const auto* uri = item.find("uri");
                if (!uri) continue;
                const auto s = uri->as_string().value_or("");
                if (!s.empty() && !s.starts_with("data:"))
                    add((std::filesystem::path(file).parent_path()/s).lexically_normal().generic_string());
            }
        }
    }
    for (const auto& file:referenced) {
        const auto target = file.starts_with("/project/SourceAssets/") ? "assets/source/"+file.substr(22)
                          : file.starts_with("/project/Content/") ? "assets/project/"+file.substr(17)
                                                         : "assets"+file.substr(kEditorAssetsDir.size());
        cfg.file_mappings.push_back({file,target});
    }
    if (vfs().stat("/shaders").is_directory) {
        cfg.directory_mappings.push_back({"/shaders", "shaders"});
    }
    return cfg;
}

std::string VitaminXEditorApp::build_rewritten_scene_json() {
    vx::io::JsonValue scene_json = scene().to_json();
    const std::array<vx::engine::PathRewriteRule, 4> rules = {{
        {"/project/SourceAssets/", "/assets/source/"},
        {"/project/Content/", "/assets/project/"},
        {std::string{kEditorAssetsDir} + "/", "/assets/"},
        {std::string{kEditorRootDir} + "/", "/scripts/"},
    }};
    const vx::usize rewritten = vx::engine::rewrite_scene_asset_paths(scene_json, rules);
    if (rewritten > 0) {
        vx::log::info("[Editor] 打包场景路径已重写为归档相对路径: {} 处", rewritten);
    }
    return vx::io::dump_json(scene_json, 2);
}

bool VitaminXEditorApp::pack_editor_project_pak() {
    constexpr std::string_view kStageMount = "/__vx_pack_stage";
    const std::string_view kOutPak = options_.project.empty() ? "/workspace/build/dist/editor_game.vxpak"
                                                             : "/project/Builds/game.vxpak";

    auto stage_mem = std::make_shared<vx::io::MemoryMount>();
    if (auto st = vfs().mount(kStageMount, stage_mem, 100); !st) {
        vx::log::error("[Editor] 创建临时打包挂载点失败: {}", st.error().format());
        return false;
    }
    vx::ScopeExit unmount_guard{[this, kStageMount] {
        (void)vfs().unmount(kStageMount);
    }};

    (void)vfs().write_text("/__vx_pack_stage/main.json", build_rewritten_scene_json());
    auto cfg = build_editor_package_config("/__vx_pack_stage/main.json", "VitaminXEditorGame");

    auto report_res = vx::engine::package_project_to_vfs(vfs(), vfs(), kOutPak, cfg);
    if (!report_res) {
        vx::log::error("[Editor] 打包资产归档失败: {}", report_res.error().format());
        return false;
    }

    auto raw_pak = vfs().read_bytes(kOutPak);
    if (!raw_pak) return false;
    {
        auto mount_res = vx::io::PakMount::open_bytes(std::move(*raw_pak));
        if (!mount_res || !(*mount_res)->verify_all()) {
            vx::log::error("[Editor] 打包后的 .vxpak 完整性校验失败");
            return false;
        }
    }

    const auto& st = report_res->pak_stats;
    vx::log::info("[Editor] 打包成功: {} | 条目={} | 原始={} B | 压缩后={} B | 体积比={:.1f}%",
                  kOutPak,
                  st.entry_count,
                  st.total_uncompressed_bytes,
                  st.total_compressed_bytes,
                  st.compression_ratio() * 100.0);
    for (const auto& w : report_res->warnings) {
        vx::log::warn("[Editor] 打包提示: {}", w);
    }
    return report_res->warnings.empty();
}

void VitaminXEditorApp::export_standalone_game() {
    constexpr std::string_view kStageMount = "/__vx_release_stage";
#if defined(_WIN32)
    const std::string player_name = "vx_player.exe";
#else
    const std::string player_name = "vx_player";
#endif
    const std::filesystem::path player_exe = options_.exe_dir / player_name;
    std::error_code ec;
    if (!std::filesystem::exists(player_exe, ec) || ec) {
        vx::log::error("[Editor] 未找到同级独立播放器 {}，请先构建 vx_player 目标", player_exe.string());
        return;
    }

    auto stage_mem = std::make_shared<vx::io::MemoryMount>();
    if (auto st = vfs().mount(kStageMount, stage_mem, 100); !st) {
        vx::log::error("[Editor] 创建临时发布挂载点失败: {}", st.error().format());
        return;
    }
    vx::ScopeExit unmount_guard{[this, kStageMount] {
        (void)vfs().unmount(kStageMount);
    }};

    (void)vfs().write_text("/__vx_release_stage/main.json", build_rewritten_scene_json());
    auto pkg_cfg = build_editor_package_config("/__vx_release_stage/main.json", "VitaminXGame");

#if defined(VX_PROJECT_ROOT)
    const std::filesystem::path out_dir = std::filesystem::path{VX_PROJECT_ROOT} / "build" / "dist" / "VitaminXGame";
#else
    const std::filesystem::path out_dir = options_.exe_dir / "dist" / "VitaminXGame";
#endif

    auto rel_res = vx::engine::export_standalone_release(vfs(), {
        .output_dir = out_dir,
        .executable_name = "VitaminXGame",
        .pak_filename = "game.vxpak",
        .player_executable = player_exe,
        .package = std::move(pkg_cfg),
        .verify_after_pack = true,
    });
    if (!rel_res) {
        vx::log::error("[Editor] 导出独立游戏失败: {}", rel_res.error().format());
        return;
    }

    const auto& st = rel_res->package_report.pak_stats;
    vx::log::info("[Editor] 独立游戏导出成功: {}", rel_res->output_dir.string());
    vx::log::info("  运行文件: {} | 资源包: {} ({} 条目, {:.1f}%)",
                  rel_res->executable_path.filename().string(),
                  rel_res->pak_path.filename().string(),
                  st.entry_count,
                  st.compression_ratio() * 100.0);
}

} // namespace vx::editor_app
