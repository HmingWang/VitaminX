module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.ai;

namespace vx::engine {

namespace {

io::JsonValue color_to_json(math::Color c) {
    io::JsonValue arr = io::JsonValue::array();
    arr.push(static_cast<f64>(c.r));
    arr.push(static_cast<f64>(c.g));
    arr.push(static_cast<f64>(c.b));
    arr.push(static_cast<f64>(c.a));
    return arr;
}

Result<math::Color> json_to_color(const io::JsonValue& val) {
    const auto* arr = val.as_array();
    if (!arr || arr->size() != 4) {
        return err(ErrorCode::InvalidArgument, "JSON Color 字段必须是长度为 4 的数组");
    }
    auto r = (*arr)[0].as_f64();
    auto g = (*arr)[1].as_f64();
    auto b = (*arr)[2].as_f64();
    auto a = (*arr)[3].as_f64();
    if (!r || !g || !b || !a) {
        return err(ErrorCode::InvalidArgument, "JSON Color 元素必须是数值");
    }
    return math::Color{
        static_cast<f32>(*r),
        static_cast<f32>(*g),
        static_cast<f32>(*b),
        static_cast<f32>(*a),
    };
}

io::JsonValue vec3_to_json(math::Vec3 v) {
    io::JsonValue arr = io::JsonValue::array();
    arr.push(static_cast<f64>(v.x));
    arr.push(static_cast<f64>(v.y));
    arr.push(static_cast<f64>(v.z));
    return arr;
}

io::JsonValue quat_to_json(math::Quat q) {
    io::JsonValue arr = io::JsonValue::array();
    arr.push(static_cast<f64>(q.x));
    arr.push(static_cast<f64>(q.y));
    arr.push(static_cast<f64>(q.z));
    arr.push(static_cast<f64>(q.w));
    return arr;
}

Result<math::Vec3> json_to_vec3(const io::JsonValue& val) {
    const auto* arr = val.as_array();
    if (!arr || arr->size() != 3) {
        return err(ErrorCode::InvalidArgument, "JSON Vec3 字段必须是长度为 3 的数组");
    }
    auto x = (*arr)[0].as_f64();
    auto y = (*arr)[1].as_f64();
    auto z = (*arr)[2].as_f64();
    if (!x || !y || !z) {
        return err(ErrorCode::InvalidArgument, "JSON Vec3 元素必须是数值");
    }
    return math::Vec3{static_cast<f32>(*x), static_cast<f32>(*y), static_cast<f32>(*z)};
}

Result<math::Quat> json_to_quat(const io::JsonValue& val) {
    const auto* arr = val.as_array();
    if (!arr || arr->size() != 4) {
        return err(ErrorCode::InvalidArgument, "JSON Quat 字段必须是长度为 4 的数组");
    }
    auto x = (*arr)[0].as_f64();
    auto y = (*arr)[1].as_f64();
    auto z = (*arr)[2].as_f64();
    auto w = (*arr)[3].as_f64();
    if (!x || !y || !z || !w) {
        return err(ErrorCode::InvalidArgument, "JSON Quat 元素必须是数值");
    }
    return math::Quat{
        static_cast<f32>(*x),
        static_cast<f32>(*y),
        static_cast<f32>(*z),
        static_cast<f32>(*w),
    };
}

MeshHandle resolve_mesh_asset(AssetManager& assets, std::string_view key, math::Aabb& out_bounds) {
    if (key.empty()) {
        return MeshHandle::invalid();
    }
    Result<MeshHandle> res = err(ErrorCode::NotFound, "未知网格资产标识");
    if (key == "primitive:cube") {
        auto data = make_cube(1.0f);
        out_bounds = data.bounds;
        res = assets.get_or_create_mesh("primitive:cube", data);
    } else if (key == "primitive:sphere") {
        auto data = make_uv_sphere(0.5f, 24, 16);
        out_bounds = data.bounds;
        res = assets.get_or_create_mesh("primitive:sphere", data);
    } else if (key == "primitive:pyramid") {
        auto data = make_pyramid(1.0f, 1.2f);
        out_bounds = data.bounds;
        res = assets.get_or_create_mesh("primitive:pyramid", data);
    } else if (key == "primitive:quad") {
        auto data = make_quad(1.0f, 1.0f);
        out_bounds = data.bounds;
        res = assets.get_or_create_mesh("primitive:quad", data);
    } else if (key == "primitive:water_grid") {
        auto data = make_water_grid(1.0f, 1.0f, 32, 32, {0.85f, 0.45f, 0.90f, 1.0f});
        data.bounds.min.y = -1.5f;
        data.bounds.max.y = 1.5f;
        out_bounds = data.bounds;
        res = assets.get_or_create_mesh("primitive:water_grid", data);
    } else if (key == "landmark:seamless_ocean") {
        TerrainWorldSpec spec{};
        spec.holes = {WowLandmarkLayout::kCaveHole};
        auto data = build_seamless_ocean_mesh(
            spec, WowLandmarkLayout::kOceanCenter, WowLandmarkLayout::kOceanHalfExtents, spec.sea_level, 160);
        out_bounds = data.bounds;
        res = assets.get_or_create_mesh(std::string{key}, data);
    } else if (key == "landmark:seamless_inn") {
        auto lm = build_seamless_inn_mesh();
        out_bounds = lm.mesh_data.bounds;
        res = assets.get_or_create_mesh(std::string{key}, lm.mesh_data);
    } else if (key == "landmark:seamless_cave") {
        auto lm = build_seamless_cave_mesh();
        out_bounds = lm.mesh_data.bounds;
        res = assets.get_or_create_mesh(std::string{key}, lm.mesh_data);
    } else if (key == "landmark:underwater_ruins") {
        auto lm = build_underwater_ruins_mesh();
        out_bounds = lm.mesh_data.bounds;
        res = assets.get_or_create_mesh(std::string{key}, lm.mesh_data);
    } else if (key == "landmark:floating_island") {
        auto lm = build_floating_island_mesh();
        out_bounds = lm.mesh_data.bounds;
        res = assets.get_or_create_mesh(std::string{key}, lm.mesh_data);
    } else if (key.starts_with('/')) {
        if (const MeshHandle existing = assets.find_mesh(key); existing.is_valid()) {
            if (const auto* gm = assets.get_mesh(existing); gm && gm->bounds.is_valid()) {
                out_bounds = gm->bounds;
            }
            return existing;
        }
        if (const usize hash_pos = key.find("#sub"); hash_pos != std::string_view::npos) {
            const std::string_view base_path = key.substr(0, hash_pos);
            (void)assets.load_gltf_scene(base_path);
            if (const MeshHandle sub = assets.find_mesh(key); sub.is_valid()) {
                if (const auto* gm = assets.get_mesh(sub); gm && gm->bounds.is_valid()) {
                    out_bounds = gm->bounds;
                }
                return sub;
            }
        }
        res = assets.load_gltf_mesh(key);
        if (res) {
            if (const auto* gm = assets.get_mesh(*res)) {
                out_bounds = gm->bounds;
            }
        }
    } else if (const MeshHandle existing = assets.find_mesh(key); existing.is_valid()) {
        if (const auto* gm = assets.get_mesh(existing); gm && gm->bounds.is_valid()) {
            out_bounds = gm->bounds;
        }
        return existing;
    }
    if (!res) {
        return MeshHandle::invalid();
    }
    if (const auto* gm = assets.get_mesh(*res); gm && gm->bounds.is_valid()) {
        out_bounds = gm->bounds;
    }
    return *res;
}

TextureAssetHandle resolve_texture_asset(AssetManager& assets, std::string_view key, bool is_normal_map = false) {
    if (key.empty()) {
        return TextureAssetHandle::invalid();
    }
    if (key == "procedural:checker") {
        const auto img = make_checkerboard_image(
            128, 128, 16,
            {0.28f, 0.32f, 0.38f, 1.0f},
            {0.16f, 0.19f, 0.24f, 1.0f});
        if (auto res = assets.get_or_create_texture("procedural:checker", img.width, img.height, img.as_bytes())) {
            return *res;
        }
        return TextureAssetHandle::invalid();
    }
    if (key == "procedural:bevel_normal") {
        const auto img = make_bevel_normal_image(128, 128, 16, 2.2f);
        if (auto res = assets.get_or_create_normal(
                "procedural:bevel_normal", img.width, img.height, img.as_bytes())) {
            return *res;
        }
        return TextureAssetHandle::invalid();
    }
    if (key.starts_with('/')) {
        if (auto existing = assets.find_texture(key); existing.is_valid()) {
            return existing;
        }
        if (const usize hash_pos = key.find("#img"); hash_pos != std::string_view::npos) {
            const std::string_view base_path = key.substr(0, hash_pos);
            (void)assets.load_gltf_scene(base_path);
            if (auto sub_tex = assets.find_texture(key); sub_tex.is_valid()) {
                return sub_tex;
            }
        }
        if (is_normal_map) {
            if (auto existing = assets.find_texture(key); existing.is_valid()) {
                return existing;
            }
        }
        if (auto res = assets.load_texture(key)) {
            return *res;
        }
    }
    return TextureAssetHandle::invalid();
}

io::JsonValue serialize_entity_list(const ecs::World& world, std::span<const ecs::Entity> ordered) {
    io::JsonValue entities_arr = io::JsonValue::array();
    std::unordered_map<u64, i64> entity_to_idx;
    entity_to_idx.reserve(ordered.size());
    for (usize i = 0; i < ordered.size(); ++i) {
        entity_to_idx.emplace(ordered[i].raw(), static_cast<i64>(i));
    }

    for (ecs::Entity e : ordered) {
        io::JsonValue item = io::JsonValue::object();

        if (const auto* name = world.try_get<NameComponent>(e)) {
            item.set("name", name->name);
        }

        if (const auto* tf = world.try_get<TransformComponent>(e)) {
            io::JsonValue tf_obj = io::JsonValue::object();
            tf_obj.set("position", vec3_to_json(tf->local.position));
            tf_obj.set("rotation", quat_to_json(tf->local.rotation));
            tf_obj.set("scale", vec3_to_json(tf->local.scale));
            item.set("transform", std::move(tf_obj));
        }

        i64 parent_index = -1;
        if (const auto* h = world.try_get<HierarchyComponent>(e); h && h->parent.is_valid()) {
            if (auto it = entity_to_idx.find(h->parent.raw()); it != entity_to_idx.end()) {
                parent_index = it->second;
            }
        }
        item.set("parent", parent_index);

        if (const auto* cam = world.try_get<CameraComponent>(e)) {
            io::JsonValue cam_obj = io::JsonValue::object();
            cam_obj.set("projection", static_cast<i64>(cam->projection));
            cam_obj.set("fov_y_deg", static_cast<f64>(cam->fov_y_deg));
            cam_obj.set("ortho_size", static_cast<f64>(cam->ortho_size));
            cam_obj.set("near_plane", static_cast<f64>(cam->near_plane));
            cam_obj.set("far_plane", static_cast<f64>(cam->far_plane));
            cam_obj.set("flip_y_for_vulkan", cam->flip_y_for_vulkan);
            cam_obj.set("primary", cam->primary);
            item.set("camera", std::move(cam_obj));
        }

        if (const auto* vel = world.try_get<VelocityComponent>(e)) {
            io::JsonValue vel_obj = io::JsonValue::object();
            vel_obj.set("linear", vec3_to_json(vel->linear));
            vel_obj.set("angular_euler", vec3_to_json(vel->angular_euler));
            item.set("velocity", std::move(vel_obj));
        }

        if (const auto* mr = world.try_get<MeshRendererComponent>(e)) {
            io::JsonValue mr_obj = io::JsonValue::object();
            mr_obj.set("mesh_asset", mr->mesh_asset);
            mr_obj.set("texture_asset", mr->texture_asset);
            mr_obj.set("normal_texture_asset", mr->normal_texture_asset);
            mr_obj.set("normal_scale", static_cast<f64>(mr->normal_scale));
            mr_obj.set("tint", color_to_json(mr->tint));
            mr_obj.set("visible", mr->visible);
            io::JsonValue mat_obj = io::JsonValue::object();
            mat_obj.set("base_color", color_to_json(mr->material.base_color));
            mat_obj.set("metallic", static_cast<f64>(mr->material.metallic));
            mat_obj.set("roughness", static_cast<f64>(mr->material.roughness));
            mat_obj.set("ao", static_cast<f64>(mr->material.ao));
            mat_obj.set("emissive_strength", static_cast<f64>(mr->material.emissive_strength));
            if (mr->material.shading_model != SurfaceShadingModel::Standard) {
                mat_obj.set("shading_model", static_cast<i64>(mr->material.shading_model));
            }
            mr_obj.set("material", std::move(mat_obj));
            item.set("mesh_renderer", std::move(mr_obj));
        }

        if (const auto* pl = world.try_get<PointLightComponent>(e)) {
            io::JsonValue pl_obj = io::JsonValue::object();
            pl_obj.set("color", color_to_json(pl->color));
            pl_obj.set("intensity", static_cast<f64>(pl->intensity));
            pl_obj.set("range", static_cast<f64>(pl->range));
            pl_obj.set("enabled", pl->enabled);
            item.set("point_light", std::move(pl_obj));
        }

        if (const auto* rb = world.try_get<RigidBodyComponent>(e)) {
            io::JsonValue rb_obj = io::JsonValue::object();
            rb_obj.set("body_type", static_cast<i64>(rb->body_type));
            rb_obj.set("shape_type", static_cast<i64>(rb->shape.type));
            rb_obj.set("center_offset", vec3_to_json(rb->shape.center_offset));
            rb_obj.set("half_extents", vec3_to_json(rb->shape.half_extents));
            rb_obj.set("radius", static_cast<f64>(rb->shape.radius));
            rb_obj.set("half_height", static_cast<f64>(rb->shape.half_height));
            rb_obj.set("mass", static_cast<f64>(rb->mass));
            rb_obj.set("linear_damping", static_cast<f64>(rb->linear_damping));
            rb_obj.set("gravity_scale", static_cast<f64>(rb->gravity_scale));
            rb_obj.set("is_trigger", rb->is_trigger);
            rb_obj.set("friction", static_cast<f64>(rb->material.friction));
            rb_obj.set("restitution", static_cast<f64>(rb->material.restitution));
            item.set("rigid_body", std::move(rb_obj));
        }

        if (const auto* as = world.try_get<AudioSourceComponent>(e)) {
            io::JsonValue as_obj = io::JsonValue::object();
            as_obj.set("clip_asset", as->clip_asset);
            as_obj.set("bus", static_cast<i64>(as->bus));
            as_obj.set("volume", static_cast<f64>(as->volume));
            as_obj.set("pitch", static_cast<f64>(as->pitch));
            as_obj.set("looping", as->looping);
            as_obj.set("spatial", as->spatial);
            as_obj.set("play_on_start", as->play_on_start);
            as_obj.set("min_distance", static_cast<f64>(as->min_distance));
            as_obj.set("max_distance", static_cast<f64>(as->max_distance));
            item.set("audio_source", std::move(as_obj));
        }

        if (const auto* al = world.try_get<AudioListenerComponent>(e)) {
            io::JsonValue al_obj = io::JsonValue::object();
            al_obj.set("primary", al->primary);
            item.set("audio_listener", std::move(al_obj));
        }

        if (const auto* pe = world.try_get<ParticleEmitterComponent>(e)) {
            io::JsonValue pe_obj = io::JsonValue::object();
            pe_obj.set("enabled", pe->enabled);
            pe_obj.set("emit_rate", static_cast<f64>(pe->emit_rate));
            pe_obj.set("lifetime_min", static_cast<f64>(pe->lifetime_min));
            pe_obj.set("lifetime_max", static_cast<f64>(pe->lifetime_max));
            pe_obj.set("base_velocity", vec3_to_json(pe->base_velocity));
            pe_obj.set("spread", static_cast<f64>(pe->spread));
            pe_obj.set("gravity", vec3_to_json(pe->gravity));
            pe_obj.set("start_size", static_cast<f64>(pe->start_size));
            pe_obj.set("end_size", static_cast<f64>(pe->end_size));
            pe_obj.set("start_color", color_to_json(pe->start_color));
            pe_obj.set("end_color", color_to_json(pe->end_color));
            pe_obj.set("max_particles", static_cast<i64>(pe->max_particles));
            item.set("particle_emitter", std::move(pe_obj));
        }

        if (const auto* anim = world.try_get<AnimatorComponent>(e)) {
            io::JsonValue an_obj = io::JsonValue::object();
            an_obj.set("asset_path", anim->asset_path);
            auto motions = io::JsonValue::array();
            for (const auto& ref : anim->motion_libraries) {
                auto entry = io::JsonValue::object();
                entry.set("path", ref.path);
                entry.set("in_place", ref.in_place);
                motions.push(std::move(entry));
            }
            an_obj.set("motions", std::move(motions));
            if (!anim->humanoid_bone_overrides.empty()) {
                auto bone_ov = io::JsonValue::object();
                for (const auto& [slot_key, joint_name] : anim->humanoid_bone_overrides) {
                    if (!joint_name.empty()) {
                        bone_ov.set(slot_key, joint_name);
                    }
                }
                an_obj.set("bone_overrides", std::move(bone_ov));
            }
            if (!anim->clip_renames.empty()) {
                auto renames = io::JsonValue::object();
                for (const auto& [clip_id, display_name] : anim->clip_renames) {
                    if (!clip_id.empty() && !display_name.empty()) {
                        renames.set(clip_id, display_name);
                    }
                }
                an_obj.set("clip_renames", std::move(renames));
            }
            if (!anim->deleted_clip_ids.empty()) {
                std::vector<std::string> sorted_ids(anim->deleted_clip_ids.begin(), anim->deleted_clip_ids.end());
                std::sort(sorted_ids.begin(), sorted_ids.end());
                auto deleted = io::JsonValue::array();
                for (const auto& clip_id : sorted_ids) {
                    deleted.push(clip_id);
                }
                an_obj.set("deleted_clips", std::move(deleted));
            }
            if (!anim->clip_event_overrides.empty()) {
                auto clip_ev = io::JsonValue::object();
                for (const auto& [clip_name, events] : anim->clip_event_overrides) {
                    auto arr = io::JsonValue::array();
                    for (const auto& ev : events) {
                        auto ev_obj = io::JsonValue::object();
                        ev_obj.set("time", static_cast<f64>(ev.time_sec));
                        ev_obj.set("name", ev.name);
                        arr.push(std::move(ev_obj));
                    }
                    clip_ev.set(clip_name, std::move(arr));
                }
                an_obj.set("clip_events", std::move(clip_ev));
            }
            if (anim->asset && anim->clip_index < anim->asset->clips.size()) {
                an_obj.set("clip_id", std::string{clip_stable_id(anim->asset->clips[anim->clip_index])});
            }
            an_obj.set("clip_index", static_cast<i64>(anim->clip_index));
            if (!anim->blend_spaces.empty()) {
                auto bs_arr = io::JsonValue::array();
                for (const auto& bs : anim->blend_spaces) {
                    auto obj = io::JsonValue::object();
                    obj.set("name", bs.name);
                    obj.set("type", bs.type == BlendSpaceType::Blend2D ? "2d" : "1d");
                    obj.set("param_x", bs.param_x);
                    obj.set("param_y", bs.param_y);
                    auto min_a = io::JsonValue::array();
                    min_a.push(static_cast<f64>(bs.min_bounds.x));
                    min_a.push(static_cast<f64>(bs.min_bounds.y));
                    obj.set("min_bounds", std::move(min_a));
                    auto max_a = io::JsonValue::array();
                    max_a.push(static_cast<f64>(bs.max_bounds.x));
                    max_a.push(static_cast<f64>(bs.max_bounds.y));
                    obj.set("max_bounds", std::move(max_a));
                    obj.set("phase_sync", bs.phase_sync);
                    auto s_arr = io::JsonValue::array();
                    for (const auto& s : bs.samples) {
                        auto so = io::JsonValue::object();
                        so.set("clip_id", s.clip_id);
                        auto pa = io::JsonValue::array();
                        pa.push(static_cast<f64>(s.position.x));
                        pa.push(static_cast<f64>(s.position.y));
                        so.set("pos", std::move(pa));
                        so.set("speed_scale", static_cast<f64>(s.speed_scale));
                        so.set("sync_phase", s.sync_phase);
                        s_arr.push(std::move(so));
                    }
                    obj.set("samples", std::move(s_arr));
                    bs_arr.push(std::move(obj));
                }
                an_obj.set("blend_spaces", std::move(bs_arr));
            }
            if (anim->active_blend_space >= 0) {
                an_obj.set("active_blend_space", static_cast<i64>(anim->active_blend_space));
            }
            auto serialize_state_machine = [&](const AnimationStateMachine& sm) -> io::JsonValue {
                auto compare_to_str = [](TransitionCompare cmp) -> std::string_view {
                    switch (cmp) {
                    case TransitionCompare::FloatGreater: return "gt";
                    case TransitionCompare::FloatLess: return "lt";
                    case TransitionCompare::FloatGreaterEqual: return "ge";
                    case TransitionCompare::FloatLessEqual: return "le";
                    case TransitionCompare::OnClipFinished: return "finished";
                    case TransitionCompare::BoolOrTrigger:
                    default: return "bool";
                    }
                };
                auto sm_obj = io::JsonValue::object();
                sm_obj.set("active", sm.active);
                sm_obj.set("current_state", static_cast<i64>(sm.current_state));
                auto st_arr = io::JsonValue::array();
                for (const auto& st : sm.states) {
                    auto so = io::JsonValue::object();
                    so.set("name", st.name);
                    if (!st.clip_id.empty() && anim->deleted_clip_ids.contains(st.clip_id)) {
                        so.set("clip_id", st.clip_id);
                    } else if (anim->asset && st.clip_index < anim->asset->clips.size()) {
                        so.set("clip_id", std::string{clip_stable_id(anim->asset->clips[st.clip_index])});
                    } else if (!st.clip_id.empty()) {
                        so.set("clip_id", st.clip_id);
                    }
                    so.set("clip_index", static_cast<i64>(st.clip_index));
                    so.set("speed", static_cast<f64>(st.speed));
                    so.set("looping", st.looping);
                    so.set("blend_space_index", static_cast<i64>(st.blend_space_index));
                    so.set("root_motion", st.root_motion);
                    so.set("has_editor_pos", st.has_editor_pos);
                    auto ep = io::JsonValue::array();
                    ep.push(static_cast<f64>(st.editor_pos.x));
                    ep.push(static_cast<f64>(st.editor_pos.y));
                    so.set("editor_pos", std::move(ep));
                    st_arr.push(std::move(so));
                }
                sm_obj.set("states", std::move(st_arr));

                auto tr_arr = io::JsonValue::array();
                for (const auto& tr : sm.transitions) {
                    auto to = io::JsonValue::object();
                    to.set("from", tr.from_state);
                    to.set("to", tr.to_state);
                    to.set("param", tr.condition_param);
                    to.set("expected", tr.expected_value);
                    to.set("is_trigger", tr.is_trigger);
                    to.set("blend_duration", static_cast<f64>(tr.blend_duration));
                    to.set("compare", compare_to_str(tr.compare));
                    to.set("threshold", static_cast<f64>(tr.threshold));
                    to.set("has_exit_time", tr.has_exit_time);
                    to.set("exit_time", static_cast<f64>(tr.exit_time_normalized));
                    to.set("priority", static_cast<i64>(tr.priority));
                    to.set("can_interrupt", tr.can_interrupt);
                    if (!tr.extra_conditions.empty()) {
                        auto ec_arr = io::JsonValue::array();
                        for (const auto& ec : tr.extra_conditions) {
                            auto eo = io::JsonValue::object();
                            eo.set("param", ec.param);
                            eo.set("compare", compare_to_str(ec.compare));
                            eo.set("expected", ec.expected_value);
                            eo.set("is_trigger", ec.is_trigger);
                            eo.set("threshold", static_cast<f64>(ec.threshold));
                            ec_arr.push(std::move(eo));
                        }
                        to.set("extra_conditions", std::move(ec_arr));
                    }
                    tr_arr.push(std::move(to));
                }
                sm_obj.set("transitions", std::move(tr_arr));

                if (!sm.bool_params.empty()) {
                    auto bp = io::JsonValue::object();
                    for (const auto& [k, v] : sm.bool_params) bp.set(k, v);
                    sm_obj.set("bool_params", std::move(bp));
                }
                if (!sm.float_params.empty()) {
                    auto fp = io::JsonValue::object();
                    for (const auto& [k, v] : sm.float_params) fp.set(k, static_cast<f64>(v));
                    sm_obj.set("float_params", std::move(fp));
                }
                return sm_obj;
            };
            if (!anim->state_machine.states.empty()) {
                an_obj.set("state_machine", serialize_state_machine(anim->state_machine));
            }
            if (!anim->layers.empty()) {
                auto preset_to_str = [](BoneMaskPreset p) -> std::string_view {
                    switch (p) {
                    case BoneMaskPreset::FullBody: return "full_body";
                    case BoneMaskPreset::UpperBody: return "upper_body";
                    case BoneMaskPreset::LowerBody: return "lower_body";
                    case BoneMaskPreset::HeadOnly: return "head_only";
                    case BoneMaskPreset::LeftArm: return "left_arm";
                    case BoneMaskPreset::RightArm: return "right_arm";
                    case BoneMaskPreset::Custom:
                    default: return "custom";
                    }
                };
                auto layer_arr = io::JsonValue::array();
                for (const auto& layer : anim->layers) {
                    auto lo = io::JsonValue::object();
                    lo.set("name", layer.name);
                    lo.set("enabled", layer.enabled);
                    lo.set("weight", static_cast<f64>(layer.weight));
                    lo.set("target_weight", static_cast<f64>(layer.target_weight));
                    lo.set("weight_blend_speed", static_cast<f64>(layer.weight_blend_speed));
                    lo.set("blend_mode", layer.blend_mode == LayerBlendMode::Additive ? "additive" : "override");
                    if (!layer.clip_id.empty() && anim->deleted_clip_ids.contains(layer.clip_id)) {
                        lo.set("clip_id", layer.clip_id);
                    } else if (anim->asset && layer.clip_index < anim->asset->clips.size()) {
                        lo.set("clip_id", std::string{clip_stable_id(anim->asset->clips[layer.clip_index])});
                    } else if (!layer.clip_id.empty()) {
                        lo.set("clip_id", layer.clip_id);
                    }
                    lo.set("clip_index", static_cast<i64>(layer.clip_index));
                    lo.set("speed", static_cast<f64>(layer.speed));
                    lo.set("playing", layer.playing);
                    lo.set("looping", layer.looping);
                    lo.set("auto_fade_out", layer.auto_fade_out);
                    lo.set("fade_out_duration", static_cast<f64>(layer.fade_out_duration));

                    auto mo = io::JsonValue::object();
                    mo.set("name", layer.mask.name);
                    mo.set("preset", preset_to_str(layer.mask.preset));
                    mo.set("exclude_physics_bones", layer.mask.exclude_physics_bones);
                    if (!layer.mask.include_roots.empty()) {
                        auto inc = io::JsonValue::array();
                        for (const auto& s : layer.mask.include_roots) inc.push(s);
                        mo.set("include_roots", std::move(inc));
                    }
                    if (!layer.mask.exclude_roots.empty()) {
                        auto exc = io::JsonValue::array();
                        for (const auto& s : layer.mask.exclude_roots) exc.push(s);
                        mo.set("exclude_roots", std::move(exc));
                    }
                    if (!layer.mask.bone_weights.empty()) {
                        auto bw = io::JsonValue::object();
                        for (const auto& [k, v] : layer.mask.bone_weights) bw.set(k, static_cast<f64>(v));
                        mo.set("bone_weights", std::move(bw));
                    }
                    lo.set("mask", std::move(mo));
                    if (!layer.state_machine.states.empty()) {
                        lo.set("state_machine", serialize_state_machine(layer.state_machine));
                    }
                    layer_arr.push(std::move(lo));
                }
                an_obj.set("layers", std::move(layer_arr));
            }
            an_obj.set("speed", static_cast<f64>(anim->speed));
            an_obj.set("playing", anim->playing);
            an_obj.set("looping", anim->looping);
            an_obj.set("tint", color_to_json(anim->tint));
            an_obj.set("metallic", static_cast<f64>(anim->metallic));
            an_obj.set("roughness", static_cast<f64>(anim->roughness));
            an_obj.set("emissive_strength", static_cast<f64>(anim->emissive_strength));
            an_obj.set("rim_light_strength", static_cast<f64>(anim->rim_light_strength));
            {
                auto facial_preset_to_str = [](FacialPreset p) -> std::string_view {
                    switch (p) {
                    case FacialPreset::Happy: return "happy";
                    case FacialPreset::Angry: return "angry";
                    case FacialPreset::Surprised: return "surprised";
                    case FacialPreset::Pain: return "pain";
                    case FacialPreset::Focused: return "focused";
                    case FacialPreset::Exhausted: return "exhausted";
                    case FacialPreset::Neutral:
                    default: return "neutral";
                    }
                };
                auto fobj = io::JsonValue::object();
                fobj.set("auto_blink", anim->facial.auto_blink);
                fobj.set("auto_combat_expression", anim->facial.auto_combat_expression);
                fobj.set("preset", facial_preset_to_str(anim->facial.active_preset));
                an_obj.set("facial", std::move(fobj));
            }
            {
                const auto& sp = anim->spring_config;
                auto sp_obj = io::JsonValue::object();
                sp_obj.set("enabled", sp.enabled);
                sp_obj.set("stiffness_scale", static_cast<f64>(sp.stiffness_scale));
                sp_obj.set("damping_scale", static_cast<f64>(sp.damping_scale));
                sp_obj.set("follow_scale", static_cast<f64>(sp.follow_scale));
                sp_obj.set("max_angle_scale", static_cast<f64>(sp.max_angle_scale));
                sp_obj.set("collider_radius_scale", static_cast<f64>(sp.collider_radius_scale));
                sp_obj.set("wind_world", vec3_to_json(sp.wind_world));
                sp_obj.set("wind_turbulence", static_cast<f64>(sp.wind_turbulence));
                sp_obj.set("wind_frequency", static_cast<f64>(sp.wind_frequency));
                sp_obj.set("hair_wind_scale", static_cast<f64>(sp.hair_wind_scale));
                sp_obj.set("cloth_wind_scale", static_cast<f64>(sp.cloth_wind_scale));
                sp_obj.set("motion_inertia_scale", static_cast<f64>(sp.motion_inertia_scale));
                sp_obj.set("enable_floor_collision", sp.enable_floor_collision);
                sp_obj.set("floor_height_local", static_cast<f64>(sp.floor_height_local));
                sp_obj.set("underwater_buoyancy", static_cast<f64>(sp.underwater_buoyancy));
                sp_obj.set("underwater_drag_scale", static_cast<f64>(sp.underwater_drag_scale));
                an_obj.set("spring_physics", std::move(sp_obj));
            }
            item.set("animator", std::move(an_obj));
        }

        if (const auto* sc = world.try_get<ScriptComponent>(e)) {
            io::JsonValue sc_obj = io::JsonValue::object();
            sc_obj.set("script_path", sc->script_path);
            sc_obj.set("enabled", sc->enabled);
            item.set("script", std::move(sc_obj));
        }

        if (const auto* bs = world.try_get<BoneSocketComponent>(e)) {
            io::JsonValue bs_obj = io::JsonValue::object();
            bs_obj.set("target_name", bs->target_name);
            bs_obj.set("bone_name", bs->bone_name);
            bs_obj.set("local_offset", vec3_to_json(bs->local_offset));
            bs_obj.set("local_euler_deg", vec3_to_json(bs->local_euler_deg));
            bs_obj.set("enabled", bs->enabled);
            bs_obj.set("follow_rotation", bs->follow_rotation);
            bs_obj.set("weapon_set", static_cast<i64>(bs->weapon_set));
            item.set("bone_socket", std::move(bs_obj));
        }

        if (const auto* cc = world.try_get<CharacterControllerComponent>(e)) {
            io::JsonValue cc_obj = io::JsonValue::object();
            cc_obj.set("enabled", cc->enabled);
            cc_obj.set("accept_input", cc->accept_input);
            cc_obj.set("capsule_radius", static_cast<f64>(cc->capsule_radius));
            cc_obj.set("capsule_half_height", static_cast<f64>(cc->capsule_half_height));
            cc_obj.set("max_slope_cos", static_cast<f64>(cc->max_slope_cos));
            cc_obj.set("control_mode",
                       cc->control_mode == CharacterControlMode::WowMmo ? "wow_mmo" : "action_orbit");
            cc_obj.set("walk_speed", static_cast<f64>(cc->walk_speed));
            cc_obj.set("run_speed", static_cast<f64>(cc->run_speed));
            cc_obj.set("backward_speed", static_cast<f64>(cc->backward_speed));
            cc_obj.set("strafe_speed", static_cast<f64>(cc->strafe_speed));
            cc_obj.set("acceleration", static_cast<f64>(cc->acceleration));
            cc_obj.set("deceleration", static_cast<f64>(cc->deceleration));
            cc_obj.set("air_control", static_cast<f64>(cc->air_control));
            cc_obj.set("jump_speed", static_cast<f64>(cc->jump_speed));
            cc_obj.set("gravity_scale", static_cast<f64>(cc->gravity_scale));
            cc_obj.set("coyote_time_sec", static_cast<f64>(cc->coyote_time_sec));
            cc_obj.set("jump_buffer_sec", static_cast<f64>(cc->jump_buffer_sec));
            cc_obj.set("turn_speed_rad", static_cast<f64>(cc->turn_speed_rad));
            cc_obj.set("key_turn_speed_deg", static_cast<f64>(cc->key_turn_speed_deg));
            cc_obj.set("model_yaw_offset_deg", static_cast<f64>(cc->model_yaw_offset_deg));
            cc_obj.set("walk_threshold", static_cast<f64>(cc->walk_threshold));
            cc_obj.set("run_threshold", static_cast<f64>(cc->run_threshold));
            cc_obj.set("default_run", cc->default_run);
            cc_obj.set("walk_toggle", cc->walk_toggle);
            cc_obj.set("lock_air_momentum", cc->lock_air_momentum);
            cc_obj.set("drive_animator", cc->drive_animator);
            cc_obj.set("camera_relative_movement", cc->camera_relative_movement);
            cc_obj.set("use_blend_space", cc->use_blend_space);
            cc_obj.set("sprint_speed", static_cast<f64>(cc->sprint_speed));
            cc_obj.set("enable_turn_lean", cc->enable_turn_lean);
            cc_obj.set("max_lean_angle_deg", static_cast<f64>(cc->max_lean_angle_deg));
            cc_obj.set("lean_smooth_speed", static_cast<f64>(cc->lean_smooth_speed));
            cc_obj.set("enable_slope_snap", cc->enable_slope_snap);
            cc_obj.set("slope_snap_distance", static_cast<f64>(cc->slope_snap_distance));
            cc_obj.set("hard_land_speed_threshold", static_cast<f64>(cc->hard_land_speed_threshold));
            cc_obj.set("idle_clip_name", cc->idle_clip_name);
            cc_obj.set("walk_clip_name", cc->walk_clip_name);
            cc_obj.set("run_clip_name", cc->run_clip_name);
            cc_obj.set("sprint_clip_name", cc->sprint_clip_name);
            cc_obj.set("backward_clip_name", cc->backward_clip_name);
            cc_obj.set("strafe_left_clip_name", cc->strafe_left_clip_name);
            cc_obj.set("strafe_right_clip_name", cc->strafe_right_clip_name);
            cc_obj.set("swim_idle_clip_name", cc->swim_idle_clip_name);
            cc_obj.set("swim_clip_name", cc->swim_clip_name);
            cc_obj.set("swim_back_clip_name", cc->swim_back_clip_name);
            cc_obj.set("swim_left_clip_name", cc->swim_left_clip_name);
            cc_obj.set("swim_right_clip_name", cc->swim_right_clip_name);
            cc_obj.set("jump_clip_name", cc->jump_clip_name);
            cc_obj.set("jump_start_clip_name", cc->jump_start_clip_name);
            cc_obj.set("jump_end_clip_name", cc->jump_end_clip_name);
            cc_obj.set("attack_clip_name", cc->attack_clip_name);
            cc_obj.set("cast_clip_name", cc->cast_clip_name);
            cc_obj.set("hit_clip_name", cc->hit_clip_name);
            cc_obj.set("death_clip_name", cc->death_clip_name);
            cc_obj.set("step_height", static_cast<f64>(cc->step_height));
            cc_obj.set("swim_speed", static_cast<f64>(cc->swim_speed));
            cc_obj.set("swim_backward_speed", static_cast<f64>(cc->swim_backward_speed));
            cc_obj.set("swim_enter_depth", static_cast<f64>(cc->swim_enter_depth));
            cc_obj.set("swim_exit_depth", static_cast<f64>(cc->swim_exit_depth));
            cc_obj.set("fly_speed", static_cast<f64>(cc->fly_speed));
            cc_obj.set("fly_vertical_speed", static_cast<f64>(cc->fly_vertical_speed));
            cc_obj.set("can_fly", cc->can_fly);
            cc_obj.set("max_breath_sec", static_cast<f64>(cc->max_breath_sec));
            item.set("character_controller", std::move(cc_obj));
        }

        if (const auto* arm = world.try_get<SpringArmCameraComponent>(e)) {
            io::JsonValue arm_obj = io::JsonValue::object();
            arm_obj.set("enabled", arm->enabled);
            arm_obj.set("wow_camera_mode", arm->wow_camera_mode);
            arm_obj.set("auto_follow_behind", arm->auto_follow_behind);
            arm_obj.set("auto_follow_speed", static_cast<f64>(arm->auto_follow_speed));
            arm_obj.set("zoom_smooth_speed", static_cast<f64>(arm->zoom_smooth_speed));
            arm_obj.set("target_name", arm->target_name);
            arm_obj.set("target_offset", vec3_to_json(arm->target_offset));
            arm_obj.set("shoulder_offset", vec3_to_json(arm->shoulder_offset));
            arm_obj.set("yaw_deg", static_cast<f64>(arm->yaw_deg));
            arm_obj.set("pitch_deg", static_cast<f64>(arm->pitch_deg));
            arm_obj.set("min_pitch_deg", static_cast<f64>(arm->min_pitch_deg));
            arm_obj.set("max_pitch_deg", static_cast<f64>(arm->max_pitch_deg));
            arm_obj.set("arm_length", static_cast<f64>(arm->arm_length));
            arm_obj.set("min_arm_length", static_cast<f64>(arm->min_arm_length));
            arm_obj.set("max_arm_length", static_cast<f64>(arm->max_arm_length));
            arm_obj.set("probe_radius", static_cast<f64>(arm->probe_radius));
            arm_obj.set("follow_stiffness", static_cast<f64>(arm->follow_stiffness));
            arm_obj.set("retract_speed", static_cast<f64>(arm->retract_speed));
            arm_obj.set("recover_speed", static_cast<f64>(arm->recover_speed));
            arm_obj.set("mouse_sensitivity", static_cast<f64>(arm->mouse_sensitivity));
            arm_obj.set("gamepad_look_speed_deg", static_cast<f64>(arm->gamepad_look_speed_deg));
            arm_obj.set("zoom_sensitivity", static_cast<f64>(arm->zoom_sensitivity));
            arm_obj.set("accept_input", arm->accept_input);
            arm_obj.set("sync_target_reference_yaw", arm->sync_target_reference_yaw);
            arm_obj.set("preview_in_editor", arm->preview_in_editor);
            arm_obj.set("enable_dynamic_fov", arm->enable_dynamic_fov);
            arm_obj.set("base_fov_deg", static_cast<f64>(arm->base_fov_deg));
            arm_obj.set("sprint_fov_bonus_deg", static_cast<f64>(arm->sprint_fov_bonus_deg));
            arm_obj.set("min_collision_hold_sec", static_cast<f64>(arm->min_collision_hold_sec));
            item.set("spring_arm_camera", std::move(arm_obj));
        }

        if (const auto* nav = world.try_get<NavAgentComponent>(e)) {
            io::JsonValue nav_obj = io::JsonValue::object();
            nav_obj.set("enabled", nav->enabled);
            nav_obj.set("move_speed", static_cast<f64>(nav->move_speed));
            nav_obj.set("arrival_radius", static_cast<f64>(nav->arrival_radius));
            nav_obj.set("loop_patrol", nav->loop_patrol);
            nav_obj.set("target_position", vec3_to_json(nav->target_position));
            item.set("nav_agent", std::move(nav_obj));
        }

        if (const auto* cb = world.try_get<CombatantComponent>(e)) {
            io::JsonValue cb_obj = io::JsonValue::object();
            cb_obj.set("faction", static_cast<i64>(cb->faction));
            cb_obj.set("level", static_cast<i64>(cb->level));
            cb_obj.set("hp", static_cast<f64>(cb->hp));
            cb_obj.set("max_hp", static_cast<f64>(cb->max_hp));
            cb_obj.set("resource", static_cast<f64>(cb->resource));
            cb_obj.set("max_resource", static_cast<f64>(cb->max_resource));
            cb_obj.set("resource_regen", static_cast<f64>(cb->resource_regen));
            cb_obj.set("armor", static_cast<f64>(cb->armor));
            cb_obj.set("crit_chance", static_cast<f64>(cb->crit_chance));
            cb_obj.set("crit_multiplier", static_cast<f64>(cb->crit_multiplier));
            cb_obj.set("gcd_duration", static_cast<f64>(cb->gcd_duration));
            cb_obj.set("battle_enabled", cb->battle.enabled);
            cb_obj.set("show_builtin_frame", cb->battle.show_builtin_frame);
            cb_obj.set("show_builtin_bar", cb->battle.show_builtin_bar);
            for (usize i = 0; i < cb->battle.weapons.size(); ++i) {
                const auto& clips = cb->battle.weapons[i].clips;
                for (usize j = 0; j < clips.size(); ++j)
                    cb_obj.set(std::format("attack_clip_{}_{}", i, j), clips[j]);
            }
            auto widgets = io::JsonValue::array();
            for (const auto& w : cb->battle.widgets) {
                auto widget = io::JsonValue::object();
                widget.set("text", w.text);
                widget.set("kind", static_cast<i64>(w.kind));
                widget.set("x", static_cast<f64>(w.x));
                widget.set("y", static_cast<f64>(w.y));
                widget.set("width", static_cast<f64>(w.width));
                widget.set("height", static_cast<f64>(w.height));
                widget.set("tint", color_to_json(w.tint));
                widget.set("skill_id", w.skill_id);
                widget.set("visible", w.visible);
                widgets.push(std::move(widget));
            }
            cb_obj.set("hud_widgets", std::move(widgets));
            cb_obj.set("start_greatsword", cb->battle.start_greatsword);
            visit_battle_settings(cb->battle, [&](std::string_view key, std::string_view, f32 value, int, int) {
                cb_obj.set(std::string{key}, static_cast<f64>(value));
            });
            cb_obj.set("nameplate_height", static_cast<f64>(cb->nameplate_height));
            cb_obj.set("target_name", cb->target_name);
            cb_obj.set("allow_respawn", cb->allow_respawn);
            cb_obj.set("respawn_delay_sec", static_cast<f64>(cb->respawn_delay_sec));
            io::JsonValue skills_arr = io::JsonValue::array();
            for (const auto& sk : cb->skills) {
                io::JsonValue so = io::JsonValue::object();
                so.set("id", sk.id);
                so.set("display_name", sk.display_name);
                so.set("hotkey_label", sk.hotkey_label);
                so.set("cooldown_group", sk.cooldown_group);
                so.set("greatsword_skill", sk.greatsword_skill);
                so.set("type", static_cast<i64>(sk.type));
                so.set("damage_or_heal", static_cast<f64>(sk.damage_or_heal));
                so.set("resource_cost", static_cast<f64>(sk.resource_cost));
                so.set("cooldown_sec", static_cast<f64>(sk.cooldown_sec));
                so.set("cast_time_sec", static_cast<f64>(sk.cast_time_sec));
                so.set("range", static_cast<f64>(sk.range));
                so.set("radius", static_cast<f64>(sk.radius));
                so.set("arc_deg", static_cast<f64>(sk.arc_deg));
                so.set("projectile_speed", static_cast<f64>(sk.projectile_speed));
                so.set("triggers_gcd", sk.triggers_gcd);
                so.set("requires_target", sk.requires_target);
                so.set("requires_facing", sk.requires_facing);
                so.set("vfx_color", color_to_json(sk.vfx_color));
                skills_arr.push(std::move(so));
            }
            cb_obj.set("skills", std::move(skills_arr));
            item.set("combatant", std::move(cb_obj));
        }

        if (const auto* inv = world.try_get<InventoryComponent>(e)) {
            io::JsonValue inv_obj = io::JsonValue::object();
            inv_obj.set("capacity", static_cast<f64>(inv->capacity));
            inv_obj.set("gold", static_cast<f64>(inv->gold));
            inv_obj.set("level", static_cast<f64>(inv->level));
            inv_obj.set("xp", static_cast<f64>(inv->xp));
            inv_obj.set("xp_to_next_level", static_cast<f64>(inv->xp_to_next_level));
            inv_obj.set("skill_points", static_cast<f64>(inv->skill_points));
            inv_obj.set("hp_per_level", static_cast<f64>(inv->hp_per_level));
            inv_obj.set("resource_per_level", static_cast<f64>(inv->resource_per_level));
            inv_obj.set("armor_per_level", static_cast<f64>(inv->armor_per_level));
            inv_obj.set("attack_power_per_level", static_cast<f64>(inv->attack_power_per_level));
            io::JsonValue eq_arr = io::JsonValue::array();
            for (const auto& eq_id : inv->equipped) {
                eq_arr.push(eq_id);
            }
            inv_obj.set("equipped", std::move(eq_arr));
            io::JsonValue slots_arr = io::JsonValue::array();
            for (const auto& s : inv->slots) {
                if (s.empty()) continue;
                io::JsonValue so = io::JsonValue::object();
                so.set("item_id", s.item_id);
                so.set("count", static_cast<f64>(s.count));
                slots_arr.push(std::move(so));
            }
            inv_obj.set("slots", std::move(slots_arr));
            io::JsonValue ranks_obj = io::JsonValue::object();
            for (const auto& [sk_id, rank] : inv->skill_ranks) {
                ranks_obj.set(sk_id, static_cast<f64>(rank));
            }
            inv_obj.set("skill_ranks", std::move(ranks_obj));
            item.set("inventory", std::move(inv_obj));
        }

        if (const auto* loot = world.try_get<LootTableComponent>(e)) {
            io::JsonValue loot_obj = io::JsonValue::object();
            loot_obj.set("xp_reward", static_cast<f64>(loot->xp_reward));
            loot_obj.set("gold_min", static_cast<f64>(loot->gold_min));
            loot_obj.set("gold_max", static_cast<f64>(loot->gold_max));
            io::JsonValue entries_arr = io::JsonValue::array();
            for (const auto& en : loot->entries) {
                io::JsonValue eo = io::JsonValue::object();
                eo.set("item_id", en.item_id);
                eo.set("drop_chance", static_cast<f64>(en.drop_chance));
                eo.set("min_count", static_cast<f64>(en.min_count));
                eo.set("max_count", static_cast<f64>(en.max_count));
                entries_arr.push(std::move(eo));
            }
            loot_obj.set("entries", std::move(entries_arr));
            item.set("loot_table", std::move(loot_obj));
        }

        if (const auto* ai = world.try_get<CombatEnemyAiComponent>(e)) {
            io::JsonValue ai_obj = io::JsonValue::object();
            ai_obj.set("enabled", ai->enabled);
            ai_obj.set("aggro_radius", static_cast<f64>(ai->aggro_radius));
            ai_obj.set("leash_radius", static_cast<f64>(ai->leash_radius));
            ai_obj.set("attack_range", static_cast<f64>(ai->attack_range));
            ai_obj.set("patrol_speed", static_cast<f64>(ai->patrol_speed));
            ai_obj.set("chase_speed", static_cast<f64>(ai->chase_speed));
            ai_obj.set("attack_interval", static_cast<f64>(ai->attack_interval));
            io::JsonValue pts = io::JsonValue::array();
            for (const auto& p : ai->patrol_points) {
                pts.push(vec3_to_json(p));
            }
            ai_obj.set("patrol_points", std::move(pts));
            item.set("combat_enemy_ai", std::move(ai_obj));
        }

        if (const auto* mc = world.try_get<MeshColliderComponent>(e)) {
            io::JsonValue mc_obj = io::JsonValue::object();
            mc_obj.set("enabled", mc->enabled);
            mc_obj.set("layer_mask", static_cast<i64>(mc->layer_mask));
            mc_obj.set("mesh_asset", mc->mesh_asset);
            item.set("mesh_collider", std::move(mc_obj));
        }

        if (const auto* wv = world.try_get<WaterVolumeComponent>(e)) {
            io::JsonValue w_obj = io::JsonValue::object();
            w_obj.set("enabled", wv->enabled);
            w_obj.set("is_ocean", wv->is_ocean);
            w_obj.set("half_extents", vec3_to_json(wv->half_extents));
            w_obj.set("surface_y", static_cast<f64>(wv->surface_y));
            w_obj.set("floor_y", static_cast<f64>(wv->floor_y));
            w_obj.set("buoyancy", static_cast<f64>(wv->buoyancy));
            w_obj.set("wave_amplitude", static_cast<f64>(wv->wave_amplitude));
            w_obj.set("wave_speed", static_cast<f64>(wv->wave_speed));
            w_obj.set("shallow_color", color_to_json(wv->shallow_color));
            w_obj.set("deep_color", color_to_json(wv->deep_color));
            w_obj.set("zone_name", wv->zone_name);
            item.set("water_volume", std::move(w_obj));
        }

        if (const auto* zv = world.try_get<ZoneVolumeComponent>(e)) {
            io::JsonValue z_obj = io::JsonValue::object();
            z_obj.set("enabled", zv->enabled);
            z_obj.set("zone_name", zv->zone_name);
            z_obj.set("priority", static_cast<i64>(zv->priority));
            z_obj.set("half_extents", vec3_to_json(zv->half_extents));
            z_obj.set("blend_distance", static_cast<f64>(zv->blend_distance));
            z_obj.set("is_indoor", zv->is_indoor);
            z_obj.set("is_cave", zv->is_cave);
            z_obj.set("is_underwater", zv->is_underwater);
            z_obj.set("is_high_altitude", zv->is_high_altitude);
            z_obj.set("sky_zenith", color_to_json(zv->sky_zenith));
            z_obj.set("sky_horizon", color_to_json(zv->sky_horizon));
            z_obj.set("sky_ground", color_to_json(zv->sky_ground));
            z_obj.set("dir_light_color", color_to_json(zv->dir_light_color));
            z_obj.set("dir_light_intensity", static_cast<f64>(zv->dir_light_intensity));
            z_obj.set("ambient_strength", static_cast<f64>(zv->ambient_strength));
            z_obj.set("env_intensity", static_cast<f64>(zv->env_intensity));
            z_obj.set("exposure", static_cast<f64>(zv->exposure));
            z_obj.set("screen_tint", color_to_json(zv->screen_tint));
            item.set("zone_volume", std::move(z_obj));
        }

        if (const auto* bc = world.try_get<BoundsComponent>(e); bc && bc->local_bounds.is_valid()) {
            io::JsonValue bc_obj = io::JsonValue::object();
            bc_obj.set("min", vec3_to_json(bc->local_bounds.min));
            bc_obj.set("max", vec3_to_json(bc->local_bounds.max));
            item.set("bounds", std::move(bc_obj));
        }

        entities_arr.push(std::move(item));
    }

    return entities_arr;
}

Result<std::vector<ecs::Entity>> deserialize_entity_list(
    Scene& scene,
    const io::JsonValue& root,
    AssetManager* assets,
    audio::AudioEngine* audio,
    const io::VirtualFileSystem* vfs) {
    const auto* entities_val = root.find("entities");
    if (!entities_val || !entities_val->is_array()) {
        return err(ErrorCode::InvalidArgument, "场景/预制体 JSON 缺少 entities 数组");
    }
    const auto& entities_arr = *entities_val->as_array();

    auto& world = scene.world();
    std::vector<ecs::Entity> created;
    std::vector<i64> parent_indices;
    created.reserve(entities_arr.size());
    parent_indices.reserve(entities_arr.size());

    for (const auto& item : entities_arr) {
        if (!item.is_object()) {
            return err(ErrorCode::InvalidArgument, "场景/预制体 JSON 实体项必须是对象");
        }
        std::string name;
        if (const auto* name_val = item.find("name")) {
            if (auto s = name_val->as_string()) {
                name = std::string{*s};
            }
        }
        math::Transform local = math::Transform::identity();
        if (const auto* tf_val = item.find("transform"); tf_val && tf_val->is_object()) {
            if (const auto* p = tf_val->find("position")) {
                auto v = json_to_vec3(*p);
                if (!v) return std::unexpected(v.error());
                local.position = *v;
            }
            if (const auto* r = tf_val->find("rotation")) {
                auto q = json_to_quat(*r);
                if (!q) return std::unexpected(q.error());
                local.rotation = *q;
            }
            if (const auto* s = tf_val->find("scale")) {
                auto v = json_to_vec3(*s);
                if (!v) return std::unexpected(v.error());
                local.scale = *v;
            }
        }

        const ecs::Entity e = scene.spawn(std::move(name), local).entity();

        if (const auto* cam_val = item.find("camera"); cam_val && cam_val->is_object()) {
            CameraComponent cam{};
            if (const auto* proj = cam_val->find("projection")) {
                if (auto v = proj->as_i64()) cam.projection = static_cast<ProjectionType>(*v);
            }
            if (const auto* fov = cam_val->find("fov_y_deg")) {
                if (auto v = fov->as_f64()) cam.fov_y_deg = static_cast<f32>(*v);
            }
            if (const auto* os = cam_val->find("ortho_size")) {
                if (auto v = os->as_f64()) cam.ortho_size = static_cast<f32>(*v);
            }
            if (const auto* np = cam_val->find("near_plane")) {
                if (auto v = np->as_f64()) cam.near_plane = static_cast<f32>(*v);
            }
            if (const auto* fp = cam_val->find("far_plane")) {
                if (auto v = fp->as_f64()) cam.far_plane = static_cast<f32>(*v);
            }
            if (const auto* fy = cam_val->find("flip_y_for_vulkan")) {
                if (auto v = fy->as_bool()) cam.flip_y_for_vulkan = *v;
            }
            if (const auto* pr = cam_val->find("primary")) {
                if (auto v = pr->as_bool()) cam.primary = *v;
            }
            world.emplace<CameraComponent>(e, cam);
        }

        if (const auto* vel_val = item.find("velocity"); vel_val && vel_val->is_object()) {
            VelocityComponent vel{};
            if (const auto* l = vel_val->find("linear")) {
                auto v = json_to_vec3(*l);
                if (!v) return std::unexpected(v.error());
                vel.linear = *v;
            }
            if (const auto* a = vel_val->find("angular_euler")) {
                auto v = json_to_vec3(*a);
                if (!v) return std::unexpected(v.error());
                vel.angular_euler = *v;
            }
            world.emplace<VelocityComponent>(e, vel);
        }

        if (const auto* mr_val = item.find("mesh_renderer"); mr_val && mr_val->is_object()) {
            MeshRendererComponent mr{};
            if (const auto* ma = mr_val->find("mesh_asset")) {
                if (auto s = ma->as_string()) mr.mesh_asset = std::string{*s};
            }
            if (const auto* ta = mr_val->find("texture_asset")) {
                if (auto s = ta->as_string()) mr.texture_asset = std::string{*s};
            }
            if (const auto* na = mr_val->find("normal_texture_asset")) {
                if (auto s = na->as_string()) mr.normal_texture_asset = std::string{*s};
            }
            if (const auto* ns = mr_val->find("normal_scale")) {
                if (auto v = ns->as_f64()) mr.normal_scale = static_cast<f32>(*v);
            }
            if (const auto* tint = mr_val->find("tint")) {
                auto c = json_to_color(*tint);
                if (!c) return std::unexpected(c.error());
                mr.tint = *c;
            }
            if (const auto* vis = mr_val->find("visible")) {
                if (auto b = vis->as_bool()) mr.visible = *b;
            }
            if (const auto* mat = mr_val->find("material"); mat && mat->is_object()) {
                if (const auto* bc = mat->find("base_color")) {
                    auto c = json_to_color(*bc);
                    if (!c) return std::unexpected(c.error());
                    mr.material.base_color = *c;
                }
                if (const auto* m = mat->find("metallic")) {
                    if (auto v = m->as_f64()) mr.material.metallic = static_cast<f32>(*v);
                }
                if (const auto* r = mat->find("roughness")) {
                    if (auto v = r->as_f64()) mr.material.roughness = static_cast<f32>(*v);
                }
                if (const auto* ao = mat->find("ao")) {
                    if (auto v = ao->as_f64()) mr.material.ao = static_cast<f32>(*v);
                }
                if (const auto* em = mat->find("emissive_strength")) {
                    if (auto v = em->as_f64()) mr.material.emissive_strength = static_cast<f32>(*v);
                }
                if (const auto* sm = mat->find("shading_model")) {
                    if (auto v = sm->as_i64(); v && *v >= 0 && *v <= static_cast<i64>(SurfaceShadingModel::Eye)) {
                        mr.material.shading_model = static_cast<SurfaceShadingModel>(*v);
                    }
                }
            }
            if (assets != nullptr) {
                math::Aabb bounds = math::Aabb::empty();
                mr.mesh = resolve_mesh_asset(*assets, mr.mesh_asset, bounds);
                mr.texture = resolve_texture_asset(*assets, mr.texture_asset, false);
                mr.normal_texture = resolve_texture_asset(*assets, mr.normal_texture_asset, true);
                if (bounds.is_valid()) {
                    world.emplace<BoundsComponent>(e, BoundsComponent{.local_bounds = bounds});
                }
            }
            world.emplace<MeshRendererComponent>(e, std::move(mr));
        }

        if (const auto* pl_val = item.find("point_light"); pl_val && pl_val->is_object()) {
            PointLightComponent pl{};
            if (const auto* c = pl_val->find("color")) {
                auto col = json_to_color(*c);
                if (!col) return std::unexpected(col.error());
                pl.color = *col;
            }
            if (const auto* in = pl_val->find("intensity")) {
                if (auto v = in->as_f64()) pl.intensity = static_cast<f32>(*v);
            }
            if (const auto* rg = pl_val->find("range")) {
                if (auto v = rg->as_f64()) pl.range = static_cast<f32>(*v);
            }
            if (const auto* en = pl_val->find("enabled")) {
                if (auto b = en->as_bool()) pl.enabled = *b;
            }
            world.emplace<PointLightComponent>(e, pl);
        }

        if (const auto* rb_val = item.find("rigid_body"); rb_val && rb_val->is_object()) {
            RigidBodyComponent rb{};
            if (const auto* bt = rb_val->find("body_type")) {
                if (auto v = bt->as_i64()) rb.body_type = static_cast<physics::BodyType>(*v);
            }
            if (const auto* st = rb_val->find("shape_type")) {
                if (auto v = st->as_i64()) rb.shape.type = static_cast<physics::ShapeType>(*v);
            }
            if (const auto* co = rb_val->find("center_offset")) {
                auto v = json_to_vec3(*co);
                if (!v) return std::unexpected(v.error());
                rb.shape.center_offset = *v;
            }
            if (const auto* he = rb_val->find("half_extents")) {
                auto v = json_to_vec3(*he);
                if (!v) return std::unexpected(v.error());
                rb.shape.half_extents = *v;
            }
            if (const auto* r = rb_val->find("radius")) {
                if (auto v = r->as_f64()) rb.shape.radius = static_cast<f32>(*v);
            }
            if (const auto* hh = rb_val->find("half_height")) {
                if (auto v = hh->as_f64()) rb.shape.half_height = static_cast<f32>(*v);
            }
            if (const auto* m = rb_val->find("mass")) {
                if (auto v = m->as_f64()) rb.mass = static_cast<f32>(*v);
            }
            if (const auto* ld = rb_val->find("linear_damping")) {
                if (auto v = ld->as_f64()) rb.linear_damping = static_cast<f32>(*v);
            }
            if (const auto* gs = rb_val->find("gravity_scale")) {
                if (auto v = gs->as_f64()) rb.gravity_scale = static_cast<f32>(*v);
            }
            if (const auto* tr = rb_val->find("is_trigger")) {
                if (auto b = tr->as_bool()) rb.is_trigger = *b;
            }
            if (const auto* fr = rb_val->find("friction")) {
                if (auto v = fr->as_f64()) rb.material.friction = static_cast<f32>(*v);
            }
            if (const auto* rs = rb_val->find("restitution")) {
                if (auto v = rs->as_f64()) rb.material.restitution = static_cast<f32>(*v);
            }
            world.emplace<RigidBodyComponent>(e, rb);
        }

        if (const auto* as_val = item.find("audio_source"); as_val && as_val->is_object()) {
            AudioSourceComponent as{};
            if (const auto* ca = as_val->find("clip_asset")) {
                if (auto s = ca->as_string()) as.clip_asset = std::string{*s};
            }
            if (const auto* b = as_val->find("bus")) {
                if (auto v = b->as_i64()) as.bus = static_cast<audio::AudioBus>(*v);
            }
            if (const auto* vol = as_val->find("volume")) {
                if (auto v = vol->as_f64()) as.volume = static_cast<f32>(*v);
            }
            if (const auto* pit = as_val->find("pitch")) {
                if (auto v = pit->as_f64()) as.pitch = static_cast<f32>(*v);
            }
            if (const auto* lp = as_val->find("looping")) {
                if (auto b = lp->as_bool()) as.looping = *b;
            }
            if (const auto* sp = as_val->find("spatial")) {
                if (auto b = sp->as_bool()) as.spatial = *b;
            }
            if (const auto* pos = as_val->find("play_on_start")) {
                if (auto b = pos->as_bool()) as.play_on_start = *b;
            }
            if (const auto* md = as_val->find("min_distance")) {
                if (auto v = md->as_f64()) as.min_distance = static_cast<f32>(*v);
            }
            if (const auto* xd = as_val->find("max_distance")) {
                if (auto v = xd->as_f64()) as.max_distance = static_cast<f32>(*v);
            }
            if (audio != nullptr && !as.clip_asset.empty()) {
                as.clip = resolve_audio_clip(*audio, vfs, as.clip_asset);
            }
            world.emplace<AudioSourceComponent>(e, std::move(as));
        }

        if (const auto* al_val = item.find("audio_listener"); al_val && al_val->is_object()) {
            AudioListenerComponent al{};
            if (const auto* pr = al_val->find("primary")) {
                if (auto b = pr->as_bool()) al.primary = *b;
            }
            world.emplace<AudioListenerComponent>(e, al);
        }

        if (const auto* pe_val = item.find("particle_emitter"); pe_val && pe_val->is_object()) {
            ParticleEmitterComponent pe{};
            if (const auto* en = pe_val->find("enabled")) {
                if (auto b = en->as_bool()) pe.enabled = *b;
            }
            if (const auto* er = pe_val->find("emit_rate")) {
                if (auto v = er->as_f64()) pe.emit_rate = static_cast<f32>(*v);
            }
            if (const auto* lmin = pe_val->find("lifetime_min")) {
                if (auto v = lmin->as_f64()) pe.lifetime_min = static_cast<f32>(*v);
            }
            if (const auto* lmax = pe_val->find("lifetime_max")) {
                if (auto v = lmax->as_f64()) pe.lifetime_max = static_cast<f32>(*v);
            }
            if (const auto* bv = pe_val->find("base_velocity")) {
                auto v = json_to_vec3(*bv);
                if (!v) return std::unexpected(v.error());
                pe.base_velocity = *v;
            }
            if (const auto* sp = pe_val->find("spread")) {
                if (auto v = sp->as_f64()) pe.spread = static_cast<f32>(*v);
            }
            if (const auto* gv = pe_val->find("gravity")) {
                auto v = json_to_vec3(*gv);
                if (!v) return std::unexpected(v.error());
                pe.gravity = *v;
            }
            if (const auto* ss = pe_val->find("start_size")) {
                if (auto v = ss->as_f64()) pe.start_size = static_cast<f32>(*v);
            }
            if (const auto* es = pe_val->find("end_size")) {
                if (auto v = es->as_f64()) pe.end_size = static_cast<f32>(*v);
            }
            if (const auto* sc = pe_val->find("start_color")) {
                auto c = json_to_color(*sc);
                if (!c) return std::unexpected(c.error());
                pe.start_color = *c;
            }
            if (const auto* ec = pe_val->find("end_color")) {
                auto c = json_to_color(*ec);
                if (!c) return std::unexpected(c.error());
                pe.end_color = *c;
            }
            if (const auto* mp = pe_val->find("max_particles")) {
                if (auto v = mp->as_i64(); v && *v > 0) pe.max_particles = static_cast<u32>(*v);
            }
            world.emplace<ParticleEmitterComponent>(e, std::move(pe));
        }

        if (const auto* an_val = item.find("animator"); an_val && an_val->is_object()) {
            AnimatorComponent anim{};
            if (const auto* ap = an_val->find("asset_path")) {
                if (auto s = ap->as_string()) anim.asset_path = std::string{*s};
            }
            if (const auto* ci = an_val->find("clip_index")) {
                if (auto v = ci->as_i64(); v && *v >= 0) anim.clip_index = static_cast<usize>(*v);
            }
            if (const auto* sp = an_val->find("speed")) {
                if (auto v = sp->as_f64()) anim.speed = static_cast<f32>(*v);
            }
            if (const auto* pl = an_val->find("playing")) {
                if (auto b = pl->as_bool()) anim.playing = *b;
            }
            if (const auto* lp = an_val->find("looping")) {
                if (auto b = lp->as_bool()) anim.looping = *b;
            }
            if (const auto* tint = an_val->find("tint")) {
                auto c = json_to_color(*tint);
                if (!c) return std::unexpected(c.error());
                anim.tint = *c;
            }
            if (const auto* m = an_val->find("metallic")) {
                if (auto v = m->as_f64()) anim.metallic = static_cast<f32>(*v);
            }
            if (const auto* r = an_val->find("roughness")) {
                if (auto v = r->as_f64()) anim.roughness = static_cast<f32>(*v);
            }
            if (const auto* em = an_val->find("emissive_strength")) {
                if (auto v = em->as_f64()) anim.emissive_strength = static_cast<f32>(*v);
            }
            if (anim.asset_path == "procedural:demo_beacon") {
                anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_beacon());
            } else if (anim.asset_path == "procedural:demo_humanoid") {
                anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
            } else if (anim.asset_path == "procedural:demo_combat_humanoid") {
                anim.asset = std::make_shared<SkeletonAsset>(make_demo_combat_humanoid());
            } else if (anim.asset_path.starts_with('/') && vfs != nullptr) {
                const std::string_view cache_dir = assets ? assets->model_cache_dir() : std::string_view{};
                if (auto loaded = load_gltf_skinned_asset_cached_readonly(*vfs, anim.asset_path, cache_dir)) {
                    anim.asset = std::make_shared<SkeletonAsset>(std::move(loaded->asset));
                }
            }
            if (const auto* bone_ov = an_val->find("bone_overrides"); bone_ov && bone_ov->as_object()) {
                for (const auto& [slot_key, jv] : *bone_ov->as_object()) {
                    if (auto name = jv.as_string(); name && !name->empty()) {
                        anim.humanoid_bone_overrides[slot_key] = std::string{*name};
                    }
                }
            }
            if (anim.asset && vfs) {
                if (const auto* motions = an_val->find("motions"); motions && motions->as_array()) {
                    for (const auto& entry : *motions->as_array()) {
                        const auto* path = entry.find("path");
                        if (!path || !path->as_string()) continue;
                        const auto* mode = entry.find("in_place");
                        MotionLibraryRef ref{std::string{*path->as_string()}, !mode || mode->as_bool().value_or(true)};
                        if (auto result = attach_motion_library(*vfs, anim, ref); !result) {
                            log::warn("无法恢复外部动作 {}：{}", ref.path, result.error().format());
                            anim.motion_libraries.push_back(std::move(ref));
                        }
                    }
                }
            }
            if (const auto* renames = an_val->find("clip_renames"); renames && renames->as_object()) {
                for (const auto& [clip_id, jv] : *renames->as_object()) {
                    if (auto name = jv.as_string(); name && !name->empty()) {
                        anim.clip_renames[clip_id] = std::string{*name};
                    }
                }
            }
            if (const auto* deleted = an_val->find("deleted_clips"); deleted && deleted->as_array()) {
                for (const auto& jv : *deleted->as_array()) {
                    if (auto clip_id = jv.as_string(); clip_id && !clip_id->empty()) {
                        anim.deleted_clip_ids.insert(std::string{*clip_id});
                    }
                }
            }
            if (const auto* clip_ev = an_val->find("clip_events"); clip_ev && clip_ev->as_object()) {
                for (const auto& [clip_name, arr_val] : *clip_ev->as_object()) {
                    const auto* arr = arr_val.as_array();
                    if (!arr) continue;
                    std::vector<AnimationEvent> events;
                    events.reserve(arr->size());
                    for (const auto& ev_val : *arr) {
                        const auto* t = ev_val.find("time");
                        const auto* n = ev_val.find("name");
                        if (!t || !n || !n->as_string()) continue;
                        events.push_back(AnimationEvent{
                            .time_sec = static_cast<f32>(t->as_f64().value_or(0.0)),
                            .name = std::string{*n->as_string()},
                        });
                    }
                    sort_animation_events(events);
                    anim.clip_event_overrides[clip_name] = std::move(events);
                }
            }
            if (const auto* bs_arr = an_val->find("blend_spaces"); bs_arr && bs_arr->as_array()) {
                for (const auto& obj : *bs_arr->as_array()) {
                    if (!obj.is_object()) continue;
                    BlendSpace bs{};
                    if (const auto* nm = obj.find("name"); nm && nm->as_string()) bs.name = std::string{*nm->as_string()};
                    if (const auto* tp = obj.find("type"); tp && tp->as_string()) {
                        bs.type = (*tp->as_string() == "2d") ? BlendSpaceType::Blend2D : BlendSpaceType::Blend1D;
                    }
                    if (const auto* px = obj.find("param_x"); px && px->as_string()) bs.param_x = std::string{*px->as_string()};
                    if (const auto* py = obj.find("param_y"); py && py->as_string()) bs.param_y = std::string{*py->as_string()};
                    auto load_v2 = [&](std::string_view key, math::Vec2& dst) {
                        if (const auto* jv = obj.find(key); jv && jv->as_array() && jv->as_array()->size() >= 2) {
                            const auto& a = *jv->as_array();
                            dst.x = static_cast<f32>(a[0].as_f64().value_or(dst.x));
                            dst.y = static_cast<f32>(a[1].as_f64().value_or(dst.y));
                        }
                    };
                    load_v2("min_bounds", bs.min_bounds);
                    load_v2("max_bounds", bs.max_bounds);
                    if (const auto* ps = obj.find("phase_sync"); ps && ps->as_bool()) bs.phase_sync = *ps->as_bool();
                    if (const auto* samples = obj.find("samples"); samples && samples->as_array()) {
                        for (const auto& so : *samples->as_array()) {
                            if (!so.is_object()) continue;
                            BlendSpaceSample s{};
                            if (const auto* cid = so.find("clip_id"); cid && cid->as_string()) {
                                s.clip_id = std::string{*cid->as_string()};
                            }
                            if (const auto* pa = so.find("pos"); pa && pa->as_array() && pa->as_array()->size() >= 2) {
                                const auto& a = *pa->as_array();
                                s.position.x = static_cast<f32>(a[0].as_f64().value_or(0.0));
                                s.position.y = static_cast<f32>(a[1].as_f64().value_or(0.0));
                            }
                            if (const auto* ss = so.find("speed_scale"); ss && ss->as_f64()) {
                                s.speed_scale = static_cast<f32>(*ss->as_f64());
                            }
                            if (const auto* sp = so.find("sync_phase"); sp && sp->as_bool()) {
                                s.sync_phase = *sp->as_bool();
                            }
                            bs.samples.push_back(std::move(s));
                        }
                    }
                    anim.blend_spaces.push_back(std::move(bs));
                }
            }
            if (const auto* abs = an_val->find("active_blend_space"); abs && abs->as_i64()) {
                anim.active_blend_space = static_cast<i32>(*abs->as_i64());
            }
            if (anim.asset) {
                apply_animator_clip_overrides(anim);
                if (const auto* cid = an_val->find("clip_id"); cid && cid->as_string() && !cid->as_string()->empty()) {
                    if (auto resolved = find_clip_by_id(*anim.asset, *cid->as_string())) {
                        anim.clip_index = *resolved;
                    }
                }
            }
            auto deserialize_state_machine = [&](const io::JsonValue& sm_val, AnimationStateMachine& sm) {
                auto parse_compare = [](std::string_view sv) -> TransitionCompare {
                    if (sv == "gt") return TransitionCompare::FloatGreater;
                    if (sv == "lt") return TransitionCompare::FloatLess;
                    if (sv == "ge") return TransitionCompare::FloatGreaterEqual;
                    if (sv == "le") return TransitionCompare::FloatLessEqual;
                    if (sv == "finished") return TransitionCompare::OnClipFinished;
                    return TransitionCompare::BoolOrTrigger;
                };
                sm = AnimationStateMachine{};
                if (const auto* st_arr = sm_val.find("states"); st_arr && st_arr->as_array()) {
                    for (const auto& so : *st_arr->as_array()) {
                        if (!so.is_object()) continue;
                        AnimationState st{};
                        if (const auto* nm = so.find("name"); nm && nm->as_string()) st.name = std::string{*nm->as_string()};
                        if (const auto* ci = so.find("clip_index"); ci && ci->as_i64()) {
                            st.clip_index = static_cast<usize>(std::max<i64>(0, *ci->as_i64()));
                        }
                        if (const auto* cid = so.find("clip_id"); cid && cid->as_string() && !cid->as_string()->empty()) {
                            st.clip_id = std::string{*cid->as_string()};
                        }
                        if (anim.asset && !anim.asset->clips.empty()) {
                            const usize fallback = std::min(anim.asset->default_clip_index, anim.asset->clips.size() - 1u);
                            if (!st.clip_id.empty()) {
                                if (auto resolved = find_clip_index(*anim.asset, st.clip_id)) {
                                    st.clip_index = *resolved;
                                    st.clip_id = std::string{clip_stable_id(anim.asset->clips[*resolved])};
                                } else {
                                    st.clip_index = fallback;
                                }
                            } else {
                                st.clip_index = std::min(st.clip_index, anim.asset->clips.size() - 1u);
                                st.clip_id = std::string{clip_stable_id(anim.asset->clips[st.clip_index])};
                            }
                        }
                        if (const auto* sp = so.find("speed"); sp && sp->as_f64()) st.speed = static_cast<f32>(*sp->as_f64());
                        if (const auto* lp = so.find("looping"); lp && lp->as_bool()) st.looping = *lp->as_bool();
                        if (const auto* bsi = so.find("blend_space_index"); bsi && bsi->as_i64()) {
                            st.blend_space_index = static_cast<i32>(*bsi->as_i64());
                        }
                        if (const auto* rm = so.find("root_motion"); rm && rm->as_bool()) st.root_motion = *rm->as_bool();
                        if (const auto* hp = so.find("has_editor_pos"); hp && hp->as_bool()) st.has_editor_pos = *hp->as_bool();
                        if (const auto* ep = so.find("editor_pos"); ep && ep->as_array() && ep->as_array()->size() >= 2) {
                            const auto& a = *ep->as_array();
                            st.editor_pos.x = static_cast<f32>(a[0].as_f64().value_or(0.0));
                            st.editor_pos.y = static_cast<f32>(a[1].as_f64().value_or(0.0));
                        }
                        sm.states.push_back(std::move(st));
                    }
                }
                if (const auto* tr_arr = sm_val.find("transitions"); tr_arr && tr_arr->as_array()) {
                    for (const auto& to : *tr_arr->as_array()) {
                        if (!to.is_object()) continue;
                        AnimationTransition tr{};
                        if (const auto* fr = to.find("from"); fr && fr->as_string()) tr.from_state = std::string{*fr->as_string()};
                        if (const auto* dst = to.find("to"); dst && dst->as_string()) tr.to_state = std::string{*dst->as_string()};
                        if (const auto* pm = to.find("param"); pm && pm->as_string()) tr.condition_param = std::string{*pm->as_string()};
                        if (const auto* ex = to.find("expected"); ex && ex->as_bool()) tr.expected_value = *ex->as_bool();
                        if (const auto* ig = to.find("is_trigger"); ig && ig->as_bool()) tr.is_trigger = *ig->as_bool();
                        if (const auto* bd = to.find("blend_duration"); bd && bd->as_f64()) {
                            tr.blend_duration = static_cast<f32>(*bd->as_f64());
                        }
                        if (const auto* cp = to.find("compare"); cp && cp->as_string()) {
                            tr.compare = parse_compare(*cp->as_string());
                        }
                        if (const auto* th = to.find("threshold"); th && th->as_f64()) {
                            tr.threshold = static_cast<f32>(*th->as_f64());
                        }
                        if (const auto* het = to.find("has_exit_time"); het && het->as_bool()) {
                            tr.has_exit_time = *het->as_bool();
                        }
                        if (const auto* et = to.find("exit_time"); et && et->as_f64()) {
                            tr.exit_time_normalized = static_cast<f32>(*et->as_f64());
                        }
                        if (const auto* pr = to.find("priority"); pr && pr->as_i64()) {
                            tr.priority = static_cast<i32>(*pr->as_i64());
                        }
                        if (const auto* ci = to.find("can_interrupt"); ci && ci->as_bool()) {
                            tr.can_interrupt = *ci->as_bool();
                        }
                        if (const auto* ec_arr = to.find("extra_conditions"); ec_arr && ec_arr->as_array()) {
                            for (const auto& eo : *ec_arr->as_array()) {
                                if (!eo.is_object()) continue;
                                TransitionCondition ec{};
                                if (const auto* pm = eo.find("param"); pm && pm->as_string()) ec.param = std::string{*pm->as_string()};
                                if (const auto* cp = eo.find("compare"); cp && cp->as_string()) ec.compare = parse_compare(*cp->as_string());
                                if (const auto* ex = eo.find("expected"); ex && ex->as_bool()) ec.expected_value = *ex->as_bool();
                                if (const auto* ig = eo.find("is_trigger"); ig && ig->as_bool()) ec.is_trigger = *ig->as_bool();
                                if (const auto* th = eo.find("threshold"); th && th->as_f64()) ec.threshold = static_cast<f32>(*th->as_f64());
                                tr.extra_conditions.push_back(std::move(ec));
                            }
                        }
                        sm.transitions.push_back(std::move(tr));
                    }
                }
                if (const auto* bp = sm_val.find("bool_params"); bp && bp->as_object()) {
                    for (const auto& [k, v] : *bp->as_object()) {
                        if (auto b = v.as_bool()) sm.bool_params[k] = *b;
                    }
                }
                if (const auto* fp = sm_val.find("float_params"); fp && fp->as_object()) {
                    for (const auto& [k, v] : *fp->as_object()) {
                        if (auto d = v.as_f64()) sm.float_params[k] = static_cast<f32>(*d);
                    }
                }
                if (const auto* cs = sm_val.find("current_state"); cs && cs->as_i64() && !sm.states.empty()) {
                    sm.current_state = std::min(static_cast<usize>(std::max<i64>(0, *cs->as_i64())),
                                                sm.states.size() - 1u);
                }
                if (const auto* ac = sm_val.find("active"); ac && ac->as_bool()) {
                    sm.active = *ac->as_bool() && !sm.states.empty();
                } else {
                    sm.active = !sm.states.empty();
                }
            };
            if (const auto* sm_val = an_val->find("state_machine"); sm_val && sm_val->is_object()) {
                deserialize_state_machine(*sm_val, anim.state_machine);
            }
            if (const auto* l_arr = an_val->find("layers"); l_arr && l_arr->as_array()) {
                auto parse_preset = [](std::string_view sv) -> BoneMaskPreset {
                    if (sv == "full_body") return BoneMaskPreset::FullBody;
                    if (sv == "upper_body") return BoneMaskPreset::UpperBody;
                    if (sv == "lower_body") return BoneMaskPreset::LowerBody;
                    if (sv == "head_only") return BoneMaskPreset::HeadOnly;
                    if (sv == "left_arm") return BoneMaskPreset::LeftArm;
                    if (sv == "right_arm") return BoneMaskPreset::RightArm;
                    return BoneMaskPreset::Custom;
                };
                for (const auto& lo : *l_arr->as_array()) {
                    if (!lo.is_object()) continue;
                    AnimationLayer layer{};
                    if (const auto* nm = lo.find("name"); nm && nm->as_string()) layer.name = std::string{*nm->as_string()};
                    if (const auto* en = lo.find("enabled"); en && en->as_bool()) layer.enabled = *en->as_bool();
                    if (const auto* w = lo.find("weight"); w && w->as_f64()) layer.weight = static_cast<f32>(*w->as_f64());
                    if (const auto* tw = lo.find("target_weight"); tw && tw->as_f64()) layer.target_weight = static_cast<f32>(*tw->as_f64());
                    if (const auto* ws = lo.find("weight_blend_speed"); ws && ws->as_f64()) layer.weight_blend_speed = static_cast<f32>(*ws->as_f64());
                    if (const auto* bm = lo.find("blend_mode"); bm && bm->as_string()) {
                        layer.blend_mode = (*bm->as_string() == "additive") ? LayerBlendMode::Additive : LayerBlendMode::Override;
                    }
                    if (const auto* cid = lo.find("clip_id"); cid && cid->as_string()) layer.clip_id = std::string{*cid->as_string()};
                    if (const auto* ci = lo.find("clip_index"); ci && ci->as_i64()) {
                        layer.clip_index = static_cast<usize>(std::max<i64>(0, *ci->as_i64()));
                    }
                    if (anim.asset && !anim.asset->clips.empty()) {
                        const usize fallback = std::min(anim.asset->default_clip_index, anim.asset->clips.size() - 1u);
                        if (!layer.clip_id.empty()) {
                            if (auto resolved = find_clip_index(*anim.asset, layer.clip_id)) {
                                layer.clip_index = *resolved;
                                layer.clip_id = std::string{clip_stable_id(anim.asset->clips[*resolved])};
                            } else {
                                layer.clip_index = fallback;
                            }
                        } else {
                            layer.clip_index = std::min(layer.clip_index, anim.asset->clips.size() - 1u);
                            layer.clip_id = std::string{clip_stable_id(anim.asset->clips[layer.clip_index])};
                        }
                    }
                    if (const auto* sp = lo.find("speed"); sp && sp->as_f64()) layer.speed = static_cast<f32>(*sp->as_f64());
                    if (const auto* pl = lo.find("playing"); pl && pl->as_bool()) layer.playing = *pl->as_bool();
                    if (const auto* lp = lo.find("looping"); lp && lp->as_bool()) layer.looping = *lp->as_bool();
                    if (const auto* af = lo.find("auto_fade_out"); af && af->as_bool()) layer.auto_fade_out = *af->as_bool();
                    if (const auto* fd = lo.find("fade_out_duration"); fd && fd->as_f64()) layer.fade_out_duration = static_cast<f32>(*fd->as_f64());
                    if (const auto* mo = lo.find("mask"); mo && mo->is_object()) {
                        if (const auto* mn = mo->find("name"); mn && mn->as_string()) layer.mask.name = std::string{*mn->as_string()};
                        if (const auto* pr = mo->find("preset"); pr && pr->as_string()) layer.mask.preset = parse_preset(*pr->as_string());
                        if (const auto* ep = mo->find("exclude_physics_bones"); ep && ep->as_bool()) {
                            layer.mask.exclude_physics_bones = *ep->as_bool();
                        }
                        if (const auto* inc = mo->find("include_roots"); inc && inc->as_array()) {
                            for (const auto& jv : *inc->as_array()) {
                                if (auto s = jv.as_string(); s && !s->empty()) layer.mask.include_roots.emplace_back(*s);
                            }
                        }
                        if (const auto* exc = mo->find("exclude_roots"); exc && exc->as_array()) {
                            for (const auto& jv : *exc->as_array()) {
                                if (auto s = jv.as_string(); s && !s->empty()) layer.mask.exclude_roots.emplace_back(*s);
                            }
                        }
                        if (const auto* bw = mo->find("bone_weights"); bw && bw->as_object()) {
                            for (const auto& [k, v] : *bw->as_object()) {
                                if (auto d = v.as_f64()) layer.mask.bone_weights[k] = static_cast<f32>(*d);
                            }
                        }
                    }
                    if (const auto* lsm_val = lo.find("state_machine"); lsm_val && lsm_val->is_object()) {
                        deserialize_state_machine(*lsm_val, layer.state_machine);
                    }
                    anim.layers.push_back(std::move(layer));
                }
            }
            if (anim.asset) {
                sync_animator_clip_references(anim);
            }
            if (const auto* rl = an_val->find("rim_light_strength"); rl && rl->as_f64()) {
                anim.rim_light_strength = static_cast<f32>(*rl->as_f64());
            }
            if (const auto* fv = an_val->find("facial"); fv && fv->is_object()) {
                if (const auto* ab = fv->find("auto_blink"); ab && ab->as_bool()) anim.facial.auto_blink = *ab->as_bool();
                if (const auto* ac = fv->find("auto_combat_expression"); ac && ac->as_bool()) {
                    anim.facial.auto_combat_expression = *ac->as_bool();
                }
                if (const auto* ps = fv->find("preset"); ps && ps->as_string()) {
                    const auto sv = *ps->as_string();
                    FacialPreset p = FacialPreset::Neutral;
                    if (sv == "happy") p = FacialPreset::Happy;
                    else if (sv == "angry") p = FacialPreset::Angry;
                    else if (sv == "surprised") p = FacialPreset::Surprised;
                    else if (sv == "pain") p = FacialPreset::Pain;
                    else if (sv == "focused") p = FacialPreset::Focused;
                    else if (sv == "exhausted") p = FacialPreset::Exhausted;
                    set_facial_preset(anim.facial, p, 0.0f);
                }
            }
            if (const auto* sp_val = an_val->find("spring_physics"); sp_val && sp_val->is_object()) {
                auto& sp = anim.spring_config;
                auto load_f32 = [&](std::string_view key, f32& dst) {
                    if (const auto* jv = sp_val->find(key)) {
                        if (auto v = jv->as_f64()) dst = static_cast<f32>(*v);
                    }
                };
                auto load_bool = [&](std::string_view key, bool& dst) {
                    if (const auto* jv = sp_val->find(key)) {
                        if (auto b = jv->as_bool()) dst = *b;
                    }
                };
                load_bool("enabled", sp.enabled);
                load_f32("stiffness_scale", sp.stiffness_scale);
                load_f32("damping_scale", sp.damping_scale);
                load_f32("follow_scale", sp.follow_scale);
                load_f32("max_angle_scale", sp.max_angle_scale);
                load_f32("collider_radius_scale", sp.collider_radius_scale);
                if (const auto* wv = sp_val->find("wind_world")) {
                    if (auto v = json_to_vec3(*wv)) sp.wind_world = *v;
                }
                load_f32("wind_turbulence", sp.wind_turbulence);
                load_f32("wind_frequency", sp.wind_frequency);
                load_f32("hair_wind_scale", sp.hair_wind_scale);
                load_f32("cloth_wind_scale", sp.cloth_wind_scale);
                load_f32("motion_inertia_scale", sp.motion_inertia_scale);
                load_bool("enable_floor_collision", sp.enable_floor_collision);
                load_f32("floor_height_local", sp.floor_height_local);
                load_f32("underwater_buoyancy", sp.underwater_buoyancy);
                load_f32("underwater_drag_scale", sp.underwater_drag_scale);
            }
            if (anim.asset) {
                advance_animator(anim, 0.0f);
                if (anim.asset->bounds.is_valid() && !world.has<BoundsComponent>(e)) {
                    world.emplace<BoundsComponent>(e, BoundsComponent{.local_bounds = anim.asset->bounds});
                }
            }
            world.emplace<AnimatorComponent>(e, std::move(anim));
        }

        if (const auto* sc_val = item.find("script"); sc_val && sc_val->is_object()) {
            ScriptComponent sc{};
            if (const auto* sp = sc_val->find("script_path")) {
                if (auto s = sp->as_string()) sc.script_path = std::string{*s};
            }
            if (const auto* en = sc_val->find("enabled")) {
                if (auto b = en->as_bool()) sc.enabled = *b;
            }
            world.emplace<ScriptComponent>(e, std::move(sc));
        }

        if (const auto* bs_val = item.find("bone_socket"); bs_val && bs_val->is_object()) {
            BoneSocketComponent bs{};
            if (const auto* tn = bs_val->find("target_name")) {
                if (auto s = tn->as_string()) bs.target_name = std::string{*s};
            }
            if (const auto* bn = bs_val->find("bone_name")) {
                if (auto s = bn->as_string()) bs.bone_name = std::string{*s};
            }
            if (const auto* off = bs_val->find("local_offset")) {
                if (auto v = json_to_vec3(*off)) bs.local_offset = *v;
            }
            if (const auto* eu = bs_val->find("local_euler_deg")) {
                if (auto v = json_to_vec3(*eu)) bs.local_euler_deg = *v;
            }
            if (const auto* en = bs_val->find("enabled")) {
                if (auto b = en->as_bool()) bs.enabled = *b;
            }
            if (const auto* fr = bs_val->find("follow_rotation")) {
                if (auto b = fr->as_bool()) bs.follow_rotation = *b;
            }
            if (const auto* value = bs_val->find("weapon_set"))
                bs.weapon_set = static_cast<i32>(std::clamp<i64>(value->as_i64().value_or(0), 0, 2));
            world.emplace<BoneSocketComponent>(e, std::move(bs));
        }

        if (const auto* cc_val = item.find("character_controller"); cc_val && cc_val->is_object()) {
            CharacterControllerComponent cc{};
            auto load_f32 = [&](std::string_view key, f32& dst) {
                if (const auto* jv = cc_val->find(key)) {
                    if (auto v = jv->as_f64()) dst = static_cast<f32>(*v);
                }
            };
            auto load_bool = [&](std::string_view key, bool& dst) {
                if (const auto* jv = cc_val->find(key)) {
                    if (auto b = jv->as_bool()) dst = *b;
                }
            };
            if (const auto* cm = cc_val->find("control_mode")) {
                if (auto s = cm->as_string()) {
                    if (*s == "action_orbit") cc.control_mode = CharacterControlMode::ActionOrbit;
                    else cc.control_mode = CharacterControlMode::WowMmo;
                }
            }
            load_bool("enabled", cc.enabled);
            load_bool("accept_input", cc.accept_input);
            load_f32("capsule_radius", cc.capsule_radius);
            load_f32("capsule_half_height", cc.capsule_half_height);
            load_f32("max_slope_cos", cc.max_slope_cos);
            load_f32("walk_speed", cc.walk_speed);
            load_f32("run_speed", cc.run_speed);
            load_f32("backward_speed", cc.backward_speed);
            load_f32("strafe_speed", cc.strafe_speed);
            load_f32("acceleration", cc.acceleration);
            load_f32("deceleration", cc.deceleration);
            load_f32("air_control", cc.air_control);
            load_f32("jump_speed", cc.jump_speed);
            load_f32("gravity_scale", cc.gravity_scale);
            load_f32("coyote_time_sec", cc.coyote_time_sec);
            load_f32("jump_buffer_sec", cc.jump_buffer_sec);
            load_f32("turn_speed_rad", cc.turn_speed_rad);
            load_f32("key_turn_speed_deg", cc.key_turn_speed_deg);
            load_f32("model_yaw_offset_deg", cc.model_yaw_offset_deg);
            load_f32("walk_threshold", cc.walk_threshold);
            load_f32("run_threshold", cc.run_threshold);
            load_bool("default_run", cc.default_run);
            load_bool("walk_toggle", cc.walk_toggle);
            load_bool("lock_air_momentum", cc.lock_air_momentum);
            load_bool("drive_animator", cc.drive_animator);
            load_bool("camera_relative_movement", cc.camera_relative_movement);
            load_bool("use_blend_space", cc.use_blend_space);
            load_f32("sprint_speed", cc.sprint_speed);
            load_bool("enable_turn_lean", cc.enable_turn_lean);
            load_f32("max_lean_angle_deg", cc.max_lean_angle_deg);
            load_f32("lean_smooth_speed", cc.lean_smooth_speed);
            load_bool("enable_slope_snap", cc.enable_slope_snap);
            load_f32("slope_snap_distance", cc.slope_snap_distance);
            load_f32("hard_land_speed_threshold", cc.hard_land_speed_threshold);
            auto load_str = [&](std::string_view key, std::string& dst) {
                if (const auto* jv = cc_val->find(key)) {
                    if (auto s = jv->as_string()) dst = std::string{*s};
                }
            };
            load_str("idle_clip_name", cc.idle_clip_name);
            load_str("walk_clip_name", cc.walk_clip_name);
            load_str("run_clip_name", cc.run_clip_name);
            load_str("sprint_clip_name", cc.sprint_clip_name);
            load_str("backward_clip_name", cc.backward_clip_name);
            load_str("strafe_left_clip_name", cc.strafe_left_clip_name);
            load_str("strafe_right_clip_name", cc.strafe_right_clip_name);
            load_str("swim_idle_clip_name", cc.swim_idle_clip_name);
            load_str("swim_clip_name", cc.swim_clip_name);
            load_str("swim_back_clip_name", cc.swim_back_clip_name);
            load_str("swim_left_clip_name", cc.swim_left_clip_name);
            load_str("swim_right_clip_name", cc.swim_right_clip_name);
            load_str("jump_clip_name", cc.jump_clip_name);
            load_str("jump_start_clip_name", cc.jump_start_clip_name);
            load_str("jump_end_clip_name", cc.jump_end_clip_name);
            load_str("attack_clip_name", cc.attack_clip_name);
            load_str("cast_clip_name", cc.cast_clip_name);
            load_str("hit_clip_name", cc.hit_clip_name);
            load_str("death_clip_name", cc.death_clip_name);
            load_f32("step_height", cc.step_height);
            load_f32("swim_speed", cc.swim_speed);
            load_f32("swim_backward_speed", cc.swim_backward_speed);
            load_f32("swim_enter_depth", cc.swim_enter_depth);
            load_f32("swim_exit_depth", cc.swim_exit_depth);
            load_f32("fly_speed", cc.fly_speed);
            load_f32("fly_vertical_speed", cc.fly_vertical_speed);
            load_bool("can_fly", cc.can_fly);
            load_f32("max_breath_sec", cc.max_breath_sec);
            cc.breath_remaining_sec = cc.max_breath_sec;
            if (cc.drive_animator) {
                if (auto* anim = world.try_get<AnimatorComponent>(e);
                    anim && anim->asset && anim->state_machine.states.empty()) {
                    apply_character_locomotion(*anim, cc);
                }
            }
            world.emplace<CharacterControllerComponent>(e, std::move(cc));
        }

        if (const auto* arm_val = item.find("spring_arm_camera"); arm_val && arm_val->is_object()) {
            SpringArmCameraComponent arm{};
            auto load_f32 = [&](std::string_view key, f32& dst) {
                if (const auto* jv = arm_val->find(key)) {
                    if (auto v = jv->as_f64()) dst = static_cast<f32>(*v);
                }
            };
            auto load_bool = [&](std::string_view key, bool& dst) {
                if (const auto* jv = arm_val->find(key)) {
                    if (auto b = jv->as_bool()) dst = *b;
                }
            };
            load_bool("enabled", arm.enabled);
            load_bool("wow_camera_mode", arm.wow_camera_mode);
            load_bool("auto_follow_behind", arm.auto_follow_behind);
            load_f32("auto_follow_speed", arm.auto_follow_speed);
            load_f32("zoom_smooth_speed", arm.zoom_smooth_speed);
            if (const auto* tn = arm_val->find("target_name")) {
                if (auto s = tn->as_string()) arm.target_name = std::string{*s};
            }
            if (const auto* to = arm_val->find("target_offset")) {
                if (auto v = json_to_vec3(*to)) arm.target_offset = *v;
            }
            if (const auto* so = arm_val->find("shoulder_offset")) {
                if (auto v = json_to_vec3(*so)) arm.shoulder_offset = *v;
            }
            load_f32("yaw_deg", arm.yaw_deg);
            load_f32("pitch_deg", arm.pitch_deg);
            load_f32("min_pitch_deg", arm.min_pitch_deg);
            load_f32("max_pitch_deg", arm.max_pitch_deg);
            load_f32("arm_length", arm.arm_length);
            load_f32("min_arm_length", arm.min_arm_length);
            load_f32("max_arm_length", arm.max_arm_length);
            load_f32("probe_radius", arm.probe_radius);
            load_f32("follow_stiffness", arm.follow_stiffness);
            load_f32("retract_speed", arm.retract_speed);
            load_f32("recover_speed", arm.recover_speed);
            load_f32("mouse_sensitivity", arm.mouse_sensitivity);
            load_f32("gamepad_look_speed_deg", arm.gamepad_look_speed_deg);
            load_f32("zoom_sensitivity", arm.zoom_sensitivity);
            load_bool("accept_input", arm.accept_input);
            load_bool("sync_target_reference_yaw", arm.sync_target_reference_yaw);
            load_bool("preview_in_editor", arm.preview_in_editor);
            load_bool("enable_dynamic_fov", arm.enable_dynamic_fov);
            load_f32("base_fov_deg", arm.base_fov_deg);
            load_f32("sprint_fov_bonus_deg", arm.sprint_fov_bonus_deg);
            load_f32("min_collision_hold_sec", arm.min_collision_hold_sec);
            arm.current_fov_deg = arm.base_fov_deg;
            arm.held_collision_len = arm.arm_length;
            arm.current_arm_length = arm.arm_length;
            arm.smoothed_target_arm_length = arm.arm_length;
            arm.hit_distance = arm.arm_length;
            world.emplace<SpringArmCameraComponent>(e, std::move(arm));
        }

        if (const auto* nav_val = item.find("nav_agent"); nav_val && nav_val->is_object()) {
            NavAgentComponent nav{};
            if (const auto* en = nav_val->find("enabled")) {
                if (auto b = en->as_bool()) nav.enabled = *b;
            }
            if (const auto* ms = nav_val->find("move_speed")) {
                if (auto v = ms->as_f64()) nav.move_speed = static_cast<f32>(*v);
            }
            if (const auto* ar = nav_val->find("arrival_radius")) {
                if (auto v = ar->as_f64()) nav.arrival_radius = static_cast<f32>(*v);
            }
            if (const auto* lp = nav_val->find("loop_patrol")) {
                if (auto b = lp->as_bool()) nav.loop_patrol = *b;
            }
            if (const auto* tp = nav_val->find("target_position")) {
                if (auto v = json_to_vec3(*tp)) nav.target_position = *v;
            }
            nav.repath_requested = true;
            world.emplace<NavAgentComponent>(e, std::move(nav));
        }

        if (const auto* cb_val = item.find("combatant"); cb_val && cb_val->is_object()) {
            CombatantComponent cb{};
            auto load_f32 = [&](std::string_view key, f32& dst) {
                if (const auto* jv = cb_val->find(key)) {
                    if (auto v = jv->as_f64()) dst = static_cast<f32>(*v);
                }
            };
            auto load_bool = [&](std::string_view key, bool& dst) {
                if (const auto* jv = cb_val->find(key)) {
                    if (auto b = jv->as_bool()) dst = *b;
                }
            };
            if (const auto* fac = cb_val->find("faction")) {
                if (auto v = fac->as_i64()) cb.faction = static_cast<CombatFaction>(*v);
            }
            if (const auto* lv = cb_val->find("level")) {
                if (auto v = lv->as_i64()) cb.level = static_cast<i32>(*v);
            }
            load_f32("hp", cb.hp);
            load_f32("max_hp", cb.max_hp);
            load_f32("resource", cb.resource);
            load_f32("max_resource", cb.max_resource);
            load_f32("resource_regen", cb.resource_regen);
            load_f32("armor", cb.armor);
            load_f32("crit_chance", cb.crit_chance);
            load_f32("crit_multiplier", cb.crit_multiplier);
            load_f32("gcd_duration", cb.gcd_duration);
            for (usize i = 0; i < cb.battle.weapons.size(); ++i) {
                auto& clips = cb.battle.weapons[i].clips;
                for (usize j = 0; j < clips.size(); ++j)
                    if (const auto* clip = cb_val->find(std::format("attack_clip_{}_{}", i, j)))
                        clips[j] = std::string{clip->as_string().value_or("")};
            }
            load_bool("battle_enabled", cb.battle.enabled);
            load_bool("show_builtin_frame", cb.battle.show_builtin_frame);
            load_bool("show_builtin_bar", cb.battle.show_builtin_bar);
            if (const auto* list = cb_val->find("hud_widgets"); list && list->is_array()) {
                for (const auto& node : *list->as_array()) {
                    if (!node.is_object()) continue;
                    HudWidget w{};
                    if (const auto* v = node.find("text")) w.text = std::string{v->as_string().value_or("")};
                    if (const auto* v = node.find("skill_id")) w.skill_id = std::string{v->as_string().value_or("")};
                    if (const auto* v = node.find("visible")) w.visible = v->as_bool().value_or(true);
                    if (const auto* v = node.find("kind")) w.kind = static_cast<i32>(std::clamp<i64>(v->as_i64().value_or(0),0,4));
                    if (const auto* v = node.find("tint")) {
                        if (auto color = json_to_color(*v)) w.tint = *color;
                    }
                    auto number = [&](std::string_view name, f32& val, f32 lo, f32 hi) {
                        if (const auto* v = node.find(name))
                            val = std::clamp(static_cast<f32>(v->as_f64().value_or(val)), lo, hi);
                    };
                    number("x", w.x, 0, 1);
                    number("y", w.y, 0, 1);
                    number("width", w.width, 32, 960);
                    number("height", w.height, 20, 320);
                    cb.battle.widgets.push_back(std::move(w));
                }
            }
            load_bool("start_greatsword", cb.battle.start_greatsword);
            visit_battle_settings(cb.battle, [&](std::string_view key, std::string_view, f32& value, int lo, int hi) {
                load_f32(key, value);
                value = std::clamp(value, static_cast<f32>(lo), static_cast<f32>(hi));
            });
            load_f32("nameplate_height", cb.nameplate_height);
            if (const auto* tn = cb_val->find("target_name")) {
                if (auto s = tn->as_string()) cb.target_name = std::string{*s};
            }
            load_bool("allow_respawn", cb.allow_respawn);
            load_f32("respawn_delay_sec", cb.respawn_delay_sec);
            if (const auto* s_arr = cb_val->find("skills"); s_arr && s_arr->is_array()) {
                for (const auto& sv : *s_arr->as_array()) {
                    if (!sv.is_object()) continue;
                    SkillDefinition sk{};
                    auto sf = [&](std::string_view k, f32& d) {
                        if (const auto* j = sv.find(k)) {
                            if (auto v = j->as_f64()) d = static_cast<f32>(*v);
                        }
                    };
                    auto sb = [&](std::string_view k, bool& d) {
                        if (const auto* j = sv.find(k)) {
                            if (auto b = j->as_bool()) d = *b;
                        }
                    };
                    auto ss = [&](std::string_view k, std::string& d) {
                        if (const auto* j = sv.find(k)) {
                            if (auto s = j->as_string()) d = std::string{*s};
                        }
                    };
                    ss("id", sk.id);
                    ss("display_name", sk.display_name);
                    ss("hotkey_label", sk.hotkey_label);
                    ss("cooldown_group", sk.cooldown_group);
                    ss("greatsword_skill", sk.greatsword_skill);
                    if (const auto* tv = sv.find("type")) {
                        if (auto v = tv->as_i64()) sk.type = static_cast<SkillType>(*v);
                    }
                    sf("damage_or_heal", sk.damage_or_heal);
                    sf("resource_cost", sk.resource_cost);
                    sf("cooldown_sec", sk.cooldown_sec);
                    sf("cast_time_sec", sk.cast_time_sec);
                    sf("range", sk.range);
                    sf("radius", sk.radius);
                    sf("arc_deg", sk.arc_deg);
                    sf("projectile_speed", sk.projectile_speed);
                    sb("triggers_gcd", sk.triggers_gcd);
                    sb("requires_target", sk.requires_target);
                    sb("requires_facing", sk.requires_facing);
                    if (const auto* vc = sv.find("vfx_color")) {
                        if (auto c = json_to_color(*vc)) sk.vfx_color = *c;
                    }
                    cb.skills.push_back(std::move(sk));
                }
            }
            world.emplace<CombatantComponent>(e, std::move(cb));
        }

        if (const auto* inv_val = item.find("inventory"); inv_val && inv_val->is_object()) {
            InventoryComponent inv{};
            auto iu = [&](std::string_view k, u32& d) {
                if (const auto* j = inv_val->find(k)) {
                    if (auto v = j->as_f64()) d = static_cast<u32>(std::max(0.0, *v));
                }
            };
            auto inf = [&](std::string_view k, f32& d) {
                if (const auto* j = inv_val->find(k)) {
                    if (auto v = j->as_f64()) d = static_cast<f32>(*v);
                }
            };
            iu("capacity", inv.capacity);
            iu("gold", inv.gold);
            if (const auto* lv = inv_val->find("level")) {
                if (auto v = lv->as_f64()) inv.level = static_cast<i32>(std::max(1.0, *v));
            }
            iu("xp", inv.xp);
            iu("xp_to_next_level", inv.xp_to_next_level);
            iu("skill_points", inv.skill_points);
            inf("hp_per_level", inv.hp_per_level);
            inf("resource_per_level", inv.resource_per_level);
            inf("armor_per_level", inv.armor_per_level);
            inf("attack_power_per_level", inv.attack_power_per_level);
            inv.ensure_slots();
            if (const auto* eq_val = inv_val->find("equipped")) {
                if (const auto* eq_arr = eq_val->as_array()) {
                    for (usize i = 0; i < std::min(eq_arr->size(), inv.equipped.size()); ++i) {
                        if (auto s = (*eq_arr)[i].as_string()) {
                            inv.equipped[i] = std::string{*s};
                        }
                    }
                }
            }
            if (const auto* sl_val = inv_val->find("slots")) {
                if (const auto* sl_arr = sl_val->as_array()) {
                    for (usize i = 0; i < std::min(sl_arr->size(), inv.slots.size()); ++i) {
                        const auto& sv = (*sl_arr)[i];
                        if (!sv.is_object()) continue;
                        ItemStack st{};
                        if (const auto* idv = sv.find("item_id")) {
                            if (auto s = idv->as_string()) st.item_id = std::string{*s};
                        }
                        if (const auto* cv = sv.find("count")) {
                            if (auto v = cv->as_f64()) st.count = static_cast<u32>(std::max(0.0, *v));
                        }
                        if (!st.empty()) {
                            inv.slots[i] = std::move(st);
                        }
                    }
                }
            }
            if (const auto* rk_val = inv_val->find("skill_ranks")) {
                if (const auto* rk_obj = rk_val->as_object()) {
                    for (const auto& [k, v] : *rk_obj) {
                        if (auto num = v.as_f64()) {
                            inv.skill_ranks[k] = static_cast<u32>(std::max(1.0, *num));
                        }
                    }
                }
            }
            world.emplace<InventoryComponent>(e, std::move(inv));
        }

        if (const auto* loot_val = item.find("loot_table"); loot_val && loot_val->is_object()) {
            LootTableComponent loot{};
            auto lu = [&](std::string_view k, u32& d) {
                if (const auto* j = loot_val->find(k)) {
                    if (auto v = j->as_f64()) d = static_cast<u32>(std::max(0.0, *v));
                }
            };
            lu("xp_reward", loot.xp_reward);
            lu("gold_min", loot.gold_min);
            lu("gold_max", loot.gold_max);
            if (const auto* en_val = loot_val->find("entries")) {
                if (const auto* en_arr = en_val->as_array()) {
                    for (const auto& ev : *en_arr) {
                        if (!ev.is_object()) continue;
                        LootDropEntry en{};
                        if (const auto* idv = ev.find("item_id")) {
                            if (auto s = idv->as_string()) en.item_id = std::string{*s};
                        }
                        if (const auto* cv = ev.find("drop_chance")) {
                            if (auto v = cv->as_f64()) en.drop_chance = static_cast<f32>(*v);
                        }
                        if (const auto* mn = ev.find("min_count")) {
                            if (auto v = mn->as_f64()) en.min_count = static_cast<u32>(std::max(1.0, *v));
                        }
                        if (const auto* mx = ev.find("max_count")) {
                            if (auto v = mx->as_f64()) en.max_count = static_cast<u32>(std::max(1.0, *v));
                        }
                        if (!en.item_id.empty()) {
                            loot.entries.push_back(std::move(en));
                        }
                    }
                }
            }
            world.emplace<LootTableComponent>(e, std::move(loot));
        }

        if (const auto* ai_val = item.find("combat_enemy_ai"); ai_val && ai_val->is_object()) {
            CombatEnemyAiComponent ai{};
            auto af = [&](std::string_view k, f32& d) {
                if (const auto* j = ai_val->find(k)) {
                    if (auto v = j->as_f64()) d = static_cast<f32>(*v);
                }
            };
            if (const auto* en = ai_val->find("enabled")) {
                if (auto b = en->as_bool()) ai.enabled = *b;
            }
            af("aggro_radius", ai.aggro_radius);
            af("leash_radius", ai.leash_radius);
            af("attack_range", ai.attack_range);
            af("patrol_speed", ai.patrol_speed);
            af("chase_speed", ai.chase_speed);
            af("attack_interval", ai.attack_interval);
            if (const auto* pts = ai_val->find("patrol_points"); pts && pts->is_array()) {
                for (const auto& pv : *pts->as_array()) {
                    if (auto v = json_to_vec3(pv)) {
                        ai.patrol_points.push_back(*v);
                    }
                }
            }
            world.emplace<CombatEnemyAiComponent>(e, std::move(ai));
        }

        if (const auto* mc_val = item.find("mesh_collider"); mc_val && mc_val->is_object()) {
            MeshColliderComponent mc{};
            if (const auto* en = mc_val->find("enabled")) {
                if (auto b = en->as_bool()) mc.enabled = *b;
            }
            if (const auto* lm = mc_val->find("layer_mask")) {
                if (auto i = lm->as_i64()) mc.layer_mask = static_cast<u32>(*i);
            }
            if (const auto* ma = mc_val->find("mesh_asset")) {
                if (auto s = ma->as_string()) mc.mesh_asset = std::string{*s};
            }
            if (mc.mesh_asset == "landmark:seamless_inn") {
                mc.bvh = build_seamless_inn_mesh().bvh;
            } else if (mc.mesh_asset == "landmark:seamless_cave") {
                mc.bvh = build_seamless_cave_mesh().bvh;
            } else if (mc.mesh_asset == "landmark:underwater_ruins") {
                mc.bvh = build_underwater_ruins_mesh().bvh;
            } else if (mc.mesh_asset == "landmark:floating_island") {
                mc.bvh = build_floating_island_mesh().bvh;
            }
            mc.dirty = true;
            world.emplace<MeshColliderComponent>(e, std::move(mc));
        }

        if (const auto* w_val = item.find("water_volume"); w_val && w_val->is_object()) {
            WaterVolumeComponent w{};
            auto wf = [&](std::string_view k, f32& d) {
                if (const auto* j = w_val->find(k)) {
                    if (auto v = j->as_f64()) d = static_cast<f32>(*v);
                }
            };
            if (const auto* en = w_val->find("enabled")) { if (auto b = en->as_bool()) w.enabled = *b; }
            if (const auto* oc = w_val->find("is_ocean")) { if (auto b = oc->as_bool()) w.is_ocean = *b; }
            if (const auto* he = w_val->find("half_extents")) { if (auto v = json_to_vec3(*he)) w.half_extents = *v; }
            wf("surface_y", w.surface_y);
            wf("floor_y", w.floor_y);
            wf("buoyancy", w.buoyancy);
            wf("wave_amplitude", w.wave_amplitude);
            wf("wave_speed", w.wave_speed);
            if (const auto* sc = w_val->find("shallow_color")) { if (auto c = json_to_color(*sc)) w.shallow_color = *c; }
            if (const auto* dc = w_val->find("deep_color")) { if (auto c = json_to_color(*dc)) w.deep_color = *c; }
            if (const auto* zn = w_val->find("zone_name")) { if (auto s = zn->as_string()) w.zone_name = std::string{*s}; }
            world.emplace<WaterVolumeComponent>(e, std::move(w));
        }

        if (const auto* z_val = item.find("zone_volume"); z_val && z_val->is_object()) {
            ZoneVolumeComponent z{};
            auto zf = [&](std::string_view k, f32& d) {
                if (const auto* j = z_val->find(k)) {
                    if (auto v = j->as_f64()) d = static_cast<f32>(*v);
                }
            };
            auto zb = [&](std::string_view k, bool& d) {
                if (const auto* j = z_val->find(k)) {
                    if (auto b = j->as_bool()) d = *b;
                }
            };
            zb("enabled", z.enabled);
            if (const auto* zn = z_val->find("zone_name")) { if (auto s = zn->as_string()) z.zone_name = std::string{*s}; }
            if (const auto* pr = z_val->find("priority")) { if (auto i = pr->as_i64()) z.priority = static_cast<i32>(*i); }
            if (const auto* he = z_val->find("half_extents")) { if (auto v = json_to_vec3(*he)) z.half_extents = *v; }
            zf("blend_distance", z.blend_distance);
            zb("is_indoor", z.is_indoor);
            zb("is_cave", z.is_cave);
            zb("is_underwater", z.is_underwater);
            zb("is_high_altitude", z.is_high_altitude);
            if (const auto* c = z_val->find("sky_zenith")) { if (auto cv = json_to_color(*c)) z.sky_zenith = *cv; }
            if (const auto* c = z_val->find("sky_horizon")) { if (auto cv = json_to_color(*c)) z.sky_horizon = *cv; }
            if (const auto* c = z_val->find("sky_ground")) { if (auto cv = json_to_color(*c)) z.sky_ground = *cv; }
            if (const auto* c = z_val->find("dir_light_color")) { if (auto cv = json_to_color(*c)) z.dir_light_color = *cv; }
            zf("dir_light_intensity", z.dir_light_intensity);
            zf("ambient_strength", z.ambient_strength);
            zf("env_intensity", z.env_intensity);
            zf("exposure", z.exposure);
            if (const auto* c = z_val->find("screen_tint")) { if (auto cv = json_to_color(*c)) z.screen_tint = *cv; }
            world.emplace<ZoneVolumeComponent>(e, std::move(z));
        }

        if (const auto* bc_val = item.find("bounds"); bc_val && bc_val->is_object() && !world.has<BoundsComponent>(e)) {
            const auto* min_v = bc_val->find("min");
            const auto* max_v = bc_val->find("max");
            if (min_v && max_v) {
                auto bmin = json_to_vec3(*min_v);
                auto bmax = json_to_vec3(*max_v);
                if (bmin && bmax) {
                    world.emplace<BoundsComponent>(e, BoundsComponent{.local_bounds = math::Aabb{*bmin, *bmax}});
                }
            }
        }

        i64 parent_idx = -1;
        if (const auto* p_val = item.find("parent")) {
            if (auto v = p_val->as_i64()) {
                parent_idx = *v;
            }
        }
        created.push_back(e);
        parent_indices.push_back(parent_idx);
    }

    for (usize i = 0; i < created.size(); ++i) {
        const i64 p = parent_indices[i];
        if (p >= 0 && static_cast<usize>(p) < created.size()) {
            if (auto st = scene.set_parent(created[i], created[static_cast<usize>(p)]); !st) {
                return std::unexpected(st.error());
            }
        }
    }

    return created;
}

} // namespace

audio::AudioClipHandle resolve_audio_clip(
    audio::AudioEngine& audio,
    const io::VirtualFileSystem* vfs,
    std::string_view clip_asset) {
    if (clip_asset.empty() || !audio.is_initialized()) {
        return audio::AudioClipHandle::invalid();
    }
    if (auto existing = audio.find_clip(clip_asset); existing.is_valid()) {
        return existing;
    }
    if (clip_asset == "procedural:chime") {
        return audio.register_clip("procedural:chime", audio::make_sine_wave(587.33f, 0.35f, 48000, 0.35f));
    }
    if (clip_asset == "procedural:impact") {
        return audio.register_clip("procedural:impact", audio::make_impact_sfx(0.20f, 48000, 150.0f));
    }
    if (clip_asset == "procedural:sine") {
        return audio.register_clip("procedural:sine", audio::make_sine_wave(440.0f, 0.30f, 48000, 0.30f));
    }
    if (clip_asset.starts_with('/') && vfs != nullptr) {
        if (auto res = audio.load_wav(*vfs, clip_asset)) {
            return *res;
        }
    }
    return audio::AudioClipHandle::invalid();
}

EntityBuilder& EntityBuilder::with_transform(const math::Transform& local) {
    auto& tf = scene_->world().emplace<TransformComponent>(entity_);
    tf.local = local;
    tf.dirty = true;
    return *this;
}

EntityBuilder& EntityBuilder::with_position(math::Vec3 pos) {
    if (auto* tf = scene_->world().try_get<TransformComponent>(entity_)) {
        tf->set_position(pos);
    } else {
        auto& created = scene_->world().emplace<TransformComponent>(entity_);
        created.set_position(pos);
    }
    return *this;
}

EntityBuilder& EntityBuilder::with_rotation(math::Quat rot) {
    if (auto* tf = scene_->world().try_get<TransformComponent>(entity_)) {
        tf->set_rotation(rot);
    } else {
        auto& created = scene_->world().emplace<TransformComponent>(entity_);
        created.set_rotation(rot);
    }
    return *this;
}

EntityBuilder& EntityBuilder::with_scale(math::Vec3 scale) {
    if (auto* tf = scene_->world().try_get<TransformComponent>(entity_)) {
        tf->set_scale(scale);
    } else {
        auto& created = scene_->world().emplace<TransformComponent>(entity_);
        created.set_scale(scale);
    }
    return *this;
}

EntityBuilder& EntityBuilder::with_parent(ecs::Entity parent) {
    (void)scene_->set_parent(entity_, parent);
    return *this;
}

EntityBuilder& EntityBuilder::with_camera(const CameraComponent& camera) {
    scene_->world().emplace<CameraComponent>(entity_, camera);
    return *this;
}

EntityBuilder& EntityBuilder::with_mesh(
    MeshHandle mesh,
    math::Color tint,
    bool visible,
    const math::Aabb& local_bounds) {
    scene_->world().emplace<MeshRendererComponent>(entity_, MeshRendererComponent{
        .mesh = mesh,
        .texture = TextureAssetHandle::invalid(),
        .tint = tint,
        .visible = visible,
    });
    if (local_bounds.is_valid()) {
        scene_->world().emplace<BoundsComponent>(entity_, BoundsComponent{local_bounds});
    }
    return *this;
}

EntityBuilder& EntityBuilder::with_velocity(const VelocityComponent& velocity) {
    scene_->world().emplace<VelocityComponent>(entity_, velocity);
    return *this;
}

EntityBuilder Scene::spawn(std::string name, const math::Transform& local) {
    const ecs::Entity entity = world_.create();
    world_.emplace<NameComponent>(entity, NameComponent{std::move(name)});
    world_.emplace<TransformComponent>(entity, TransformComponent{
        .local = local,
        .world_matrix = local.to_mat4(),
        .dirty = true,
    });
    return EntityBuilder{*this, entity};
}

bool Scene::is_ancestor(ecs::Entity candidate_ancestor, ecs::Entity node) const noexcept {
    ecs::Entity cur = node;
    while (cur.is_valid() && world_.alive(cur)) {
        if (cur == candidate_ancestor) {
            return true;
        }
        const auto* h = world_.try_get<HierarchyComponent>(cur);
        if (!h) {
            break;
        }
        cur = h->parent;
    }
    return false;
}

Status Scene::set_parent(ecs::Entity child, ecs::Entity parent) {
    if (!world_.alive(child) || !world_.alive(parent)) {
        return err(ErrorCode::NotFound, "set_parent 的父实体或子实体无效");
    }
    if (child == parent || is_ancestor(child, parent)) {
        return err(ErrorCode::InvalidArgument, "不能将实体设为自身或其后代的子节点（存在层级环路）");
    }

    detach_parent(child);

    if (!world_.has<HierarchyComponent>(child)) {
        world_.emplace<HierarchyComponent>(child);
    }
    if (!world_.has<HierarchyComponent>(parent)) {
        world_.emplace<HierarchyComponent>(parent);
    }

    auto& child_h = world_.get<HierarchyComponent>(child);
    auto& parent_h = world_.get<HierarchyComponent>(parent);
    child_h.parent = parent;
    parent_h.children.push_back(child);

    if (auto* tf = world_.try_get<TransformComponent>(child)) {
        tf->dirty = true;
    }
    return ok();
}

void Scene::detach_parent(ecs::Entity child) {
    if (!world_.alive(child)) {
        return;
    }
    auto* child_h = world_.try_get<HierarchyComponent>(child);
    if (!child_h || !child_h->parent.is_valid()) {
        return;
    }
    const ecs::Entity old_parent = child_h->parent;
    child_h->parent = ecs::Entity::invalid();

    if (world_.alive(old_parent)) {
        if (auto* parent_h = world_.try_get<HierarchyComponent>(old_parent)) {
            std::erase(parent_h->children, child);
        }
    }
    if (auto* tf = world_.try_get<TransformComponent>(child)) {
        tf->dirty = true;
    }
}

void Scene::collect_subtree(ecs::Entity entity, std::vector<ecs::Entity>& out) const {
    if (!world_.alive(entity)) {
        return;
    }
    out.push_back(entity);
    if (const auto* h = world_.try_get<HierarchyComponent>(entity)) {
        for (ecs::Entity child : h->children) {
            collect_subtree(child, out);
        }
    }
}

bool Scene::destroy_recursive(ecs::Entity entity) {
    if (!world_.alive(entity)) {
        return false;
    }
    detach_parent(entity);

    std::vector<ecs::Entity> to_destroy;
    collect_subtree(entity, to_destroy);
    for (auto it = to_destroy.rbegin(); it != to_destroy.rend(); ++it) {
        (void)world_.destroy(*it);
    }
    return true;
}

ecs::Entity Scene::find_by_name(std::string_view name) const {
    const auto* name_pool = world_.find_pool<NameComponent>();
    if (!name_pool) {
        return ecs::Entity::invalid();
    }
    const auto indices = name_pool->dense_indices();
    const auto values = name_pool->values();
    for (usize i = 0; i < indices.size(); ++i) {
        if (values[i].name == name) {
            const ecs::Entity e = world_.entity_from_index(indices[i]);
            if (e.is_valid()) {
                return e;
            }
        }
    }
    return ecs::Entity::invalid();
}

std::optional<ecs::Entity> Scene::find_primary_camera() const {
    const auto* cam_pool = world_.find_pool<CameraComponent>();
    if (!cam_pool) {
        return std::nullopt;
    }
    const auto indices = cam_pool->dense_indices();
    const auto values = cam_pool->values();
    std::optional<ecs::Entity> fallback;
    for (usize i = 0; i < indices.size(); ++i) {
        const ecs::Entity e = world_.entity_from_index(indices[i]);
        if (!e.is_valid()) {
            continue;
        }
        if (values[i].primary) {
            return e;
        }
        if (!fallback) {
            fallback = e;
        }
    }
    return fallback;
}

void Scene::update_subtree(ecs::Entity entity, const math::Mat4& parent_world, bool parent_dirty,
                        math::Vec3 parent_offset) {
    if (!world_.alive(entity)) {
        return;
    }
    bool current_dirty = parent_dirty;
    math::Mat4 world_mat = parent_world;

    if (auto* tf = world_.try_get<TransformComponent>(entity)) {
        if (tf->dirty || parent_dirty) {
            tf->world_matrix = parent_world * tf->local.to_mat4();
            tf->dirty = false;
            current_dirty = true;
        }
        // 两次物理步之间只有插值系数变化，不能依赖 dirty 标志更新显示偏移。
        tf->inherited_render_offset = parent_offset;
        parent_offset = tf->render_offset();
        world_mat = tf->world_matrix;
    }

    if (auto* h = world_.try_get<HierarchyComponent>(entity)) {
        for (ecs::Entity child : h->children) {
            update_subtree(child, world_mat, current_dirty, parent_offset);
        }
    }
}

void Scene::update_render_transforms(f32 alpha) {
    world_.view<TransformComponent, CharacterControllerComponent>().each(
        [alpha](TransformComponent& tf, const CharacterControllerComponent& cc) {
            tf.render_offset_y = cc.height_offset(tf.local.position.y, alpha);
            tf.render_offset_xz = cc.horizontal_offset(tf.local.position, alpha);
        });
    update_transforms();
}

void Scene::update_transforms() {
    std::vector<ecs::Entity> roots;
    const auto* tf_pool = world_.find_pool<TransformComponent>();
    if (!tf_pool) {
        return;
    }
    const auto indices = tf_pool->dense_indices();
    roots.reserve(indices.size());
    for (u32 idx : indices) {
        const ecs::Entity e = world_.entity_from_index(idx);
        if (!e.is_valid()) {
            continue;
        }
        const auto* h = world_.try_get<HierarchyComponent>(e);
        if (!h || !h->parent.is_valid() || !world_.alive(h->parent)) {
            roots.push_back(e);
        }
    }
    const math::Mat4 identity = math::Mat4::identity();
    for (ecs::Entity root : roots) {
        update_subtree(root, identity, false, {});
    }
}

io::JsonValue Scene::to_json() const {
    io::JsonValue root = io::JsonValue::object();
    std::vector<ecs::Entity> ordered;
    if (const auto* tf_pool = world_.find_pool<TransformComponent>()) {
        const auto indices = tf_pool->dense_indices();
        ordered.reserve(indices.size());
        for (u32 idx : indices) {
            const ecs::Entity e = world_.entity_from_index(idx);
            if (e.is_valid()) {
                ordered.push_back(e);
            }
        }
    }
    root.set("version", 2);
    root.set("entities", serialize_entity_list(world_, ordered));
    return root;
}

Status Scene::from_json(
    const io::JsonValue& root,
    AssetManager* assets,
    audio::AudioEngine* audio,
    const io::VirtualFileSystem* vfs) {
    if (const auto* entities_val = root.find("entities"); !entities_val || !entities_val->is_array()) {
        return err(ErrorCode::InvalidArgument, "场景 JSON 缺少 entities 数组");
    }
    clear();
    auto created = deserialize_entity_list(*this, root, assets, audio, vfs);
    if (!created) {
        return std::unexpected(created.error());
    }
    update_transforms();
    return ok();
}

Result<io::JsonValue> Scene::export_prefab(ecs::Entity root_entity) const {
    if (!root_entity.is_valid() || !world_.alive(root_entity)) {
        return err(ErrorCode::NotFound, "无法导出预制体：目标实体无效或已销毁");
    }
    std::vector<ecs::Entity> subtree;
    collect_subtree(root_entity, subtree);

    io::JsonValue root = io::JsonValue::object();
    root.set("kind", "prefab");
    root.set("version", 2);
    root.set("entities", serialize_entity_list(world_, subtree));
    return root;
}

Result<ecs::Entity> Scene::instantiate_prefab(
    const io::JsonValue& prefab_root,
    AssetManager* assets,
    audio::AudioEngine* audio,
    const io::VirtualFileSystem* vfs,
    ecs::Entity parent,
    std::optional<math::Vec3> position_override) {
    auto created = deserialize_entity_list(*this, prefab_root, assets, audio, vfs);
    if (!created) {
        return std::unexpected(created.error());
    }
    if (created->empty()) {
        return err(ErrorCode::InvalidArgument, "预制体 JSON 不包含任何实体");
    }

    const ecs::Entity root_e = (*created)[0];
    if (parent.is_valid() && world_.alive(parent)) {
        if (auto st = set_parent(root_e, parent); !st) {
            return std::unexpected(st.error());
        }
    }
    if (position_override.has_value()) {
        if (auto* tf = world_.try_get<TransformComponent>(root_e)) {
            tf->set_position(*position_override);
        }
    }
    update_transforms();
    return root_e;
}

void Scene::clear() {
    world_.clear();
}

void Scene::rebuild_nav_grid_from_static_bodies(f32 agent_radius) {
    nav_grid_.clear_obstacles();
    world_.view<TransformComponent, RigidBodyComponent>().each(
        [this, agent_radius](const TransformComponent& tf, const RigidBodyComponent& rb) {
            if (rb.body_type != physics::BodyType::Static || rb.is_trigger) {
                return;
            }
            const math::Vec3 scale{
                std::max(0.01f, std::abs(tf.local.scale.x)),
                std::max(0.01f, std::abs(tf.local.scale.y)),
                std::max(0.01f, std::abs(tf.local.scale.z)),
            };
            const math::Aabb box = rb.shape.compute_world_aabb(tf.world_matrix.cols[3].xyz(), scale);
            const math::Vec3 size = box.size();
            // 跳过大面积地面平板，仅烘焙真正阻挡寻路的墙体/立柱
            if (size.x > 10.0f && size.z > 10.0f && box.max.y <= 0.25f) {
                return;
            }
            nav_grid_.mark_aabb_obstacle(box, agent_radius);
        });
}

void sync_bone_sockets(Scene& scene) {
    auto& world = scene.world();
    bool any_updated = false;
    world.view<TransformComponent, BoneSocketComponent>().each(
        [&](ecs::Entity socket, TransformComponent& tf, BoneSocketComponent& bs) {
            tf.render_offset_xz = {};
            tf.render_offset_y = 0.0f;
            if (!bs.enabled) return;
            if (bs.target_entity.is_valid() && world.alive(bs.target_entity)) {
                if (!bs.target_name.empty()) {
                    const auto* nc = world.try_get<NameComponent>(bs.target_entity);
                    if (!nc || nc->name != bs.target_name) {
                        bs.target_entity = ecs::Entity::invalid();
                    }
                }
            } else {
                bs.target_entity = ecs::Entity::invalid();
            }
            if (!bs.target_entity.is_valid() && !bs.target_name.empty()) {
                bs.target_entity = scene.find_by_name(bs.target_name);
            }
            if (!bs.target_entity.is_valid() || !world.alive(bs.target_entity)) return;

            const auto* target_tf = world.try_get<TransformComponent>(bs.target_entity);
            const auto* anim = world.try_get<AnimatorComponent>(bs.target_entity);
            if (!target_tf || !anim) return;

            if (bs.weapon_set != 0) {
                auto* mesh = world.try_get<MeshRendererComponent>(socket);
                const auto* owner = world.try_get<CombatantComponent>(bs.target_entity);
                if (mesh && owner) mesh->visible = bs.weapon_set == (owner->greatsword() ? 2 : 1);
            }
            const auto bone_pose = anim->find_bone_pose(bs.bone_name);
            if (!bone_pose) return;

            const math::Transform offset{
                .position = bs.local_offset,
                .rotation = math::Quat::from_euler_xyz({
                    math::to_radians(bs.local_euler_deg.x),
                    math::to_radians(bs.local_euler_deg.y),
                    math::to_radians(bs.local_euler_deg.z),
                }),
                .scale = math::Vec3::one(),
            };
            // 骨架可能以厘米保存，武器挂点偏移始终按角色空间的米计算。
            auto socket_pose = *bone_pose;
            for (usize axis=0;axis<3;++axis) {
                const auto direction = math::normalize_safe(socket_pose[axis].xyz(),math::Mat4::identity()[axis].xyz());
                socket_pose[axis] = {direction.x,direction.y,direction.z,0};
            }
            // 挂点继承角色显示偏移，物理和存档仍使用未插值的世界坐标。
            const auto delta = target_tf->render_offset() - tf.inherited_render_offset;
            tf.render_offset_xz = {delta.x, delta.z};
            tf.render_offset_y = delta.y;
            const math::Mat4 world_m = target_tf->world_matrix * socket_pose * offset.to_mat4();
            tf.local.position = world_m.cols[3].xyz();
            if (bs.follow_rotation) {
                const math::Vec3 c0 = math::normalize_safe(world_m.cols[0].xyz(), math::Vec3::right());
                const math::Vec3 c1 = math::normalize_safe(world_m.cols[1].xyz(), math::Vec3::up());
                const math::Vec3 c2 = math::normalize_safe(world_m.cols[2].xyz(), {0.0f, 0.0f, 1.0f});
                math::Mat3 rot_m{};
                rot_m.cols[0] = c0;
                rot_m.cols[1] = c1;
                rot_m.cols[2] = c2;
                tf.local.rotation = math::Quat::from_mat3(rot_m).normalize();
            }
            tf.world_matrix = tf.local.to_mat4();
            tf.dirty = true;
            any_updated = true;
        });
    // 立即传播世界矩阵，确保挂点武器子实体（如剑尖粒子/光源）同帧零延迟同步
    if (any_updated) {
        scene.update_transforms();
    }
}

} // namespace vx::engine
