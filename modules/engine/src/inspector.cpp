module vx.engine;

import std;
import vx.core;
import vx.text;
import vx.math;
import vx.io;
import vx.reflect;
import vx.ecs;
import vx.audio;
import vx.ui;

namespace vx::engine {

namespace {

std::string_view short_type_name(std::string_view full_name) noexcept {
    const usize pos = full_name.rfind("::");
    return pos == std::string_view::npos ? full_name : full_name.substr(pos + 2);
}

bool match_component_name(std::string_view query, std::string_view full_name) noexcept {
    return query == full_name || query == short_type_name(full_name);
}

std::string format_property_value(const reflect::PropertyInfo& prop, const void* instance) {
    switch (prop.kind) {
    case reflect::PropertyKind::Bool:
        if (auto v = prop.get_as<bool>(instance)) {
            return *v ? "true" : "false";
        }
        break;
    case reflect::PropertyKind::Int32:
        if (auto v = prop.get_as<i32>(instance)) {
            return std::to_string(*v);
        }
        break;
    case reflect::PropertyKind::Int64:
        if (auto v = prop.get_as<i64>(instance)) {
            return std::to_string(*v);
        }
        break;
    case reflect::PropertyKind::UInt32:
        if (auto v = prop.get_as<u32>(instance)) {
            return std::to_string(*v);
        }
        break;
    case reflect::PropertyKind::UInt64:
        if (auto v = prop.get_as<u64>(instance)) {
            return std::to_string(*v);
        }
        break;
    case reflect::PropertyKind::Float32:
        if (auto v = prop.get_as<f32>(instance)) {
            return std::format("{:.2f}", *v);
        }
        break;
    case reflect::PropertyKind::Float64:
        if (auto v = prop.get_as<f64>(instance)) {
            return std::format("{:.2f}", *v);
        }
        break;
    case reflect::PropertyKind::String:
        if (auto v = prop.get_as<std::string>(instance)) {
            return *v;
        }
        break;
    case reflect::PropertyKind::Struct:
        if (prop.type == reflect::type_id<math::Vec3>()) {
            if (auto v = prop.get_as<math::Vec3>(instance)) {
                return std::format("{:.2f}, {:.2f}, {:.2f}", v->x, v->y, v->z);
            }
        } else if (prop.type == reflect::type_id<math::Color>()) {
            if (auto v = prop.get_as<math::Color>(instance)) {
                return std::format("{:.2f}, {:.2f}, {:.2f}, {:.2f}", v->r, v->g, v->b, v->a);
            }
        }
        return "<struct>";
    case reflect::PropertyKind::Unknown:
        break;
    }
    return "<unreadable>";
}

template <typename T>
void inspect_if_present(
    const ecs::World& world,
    ecs::Entity entity,
    const reflect::TypeRegistry& registry,
    std::vector<InspectedComponent>& out) {
    const T* comp = world.try_get<T>(entity);
    if (!comp) {
        return;
    }
    const reflect::TypeInfo* info = registry.find<T>();
    if (!info) {
        return;
    }
    out.push_back(ReflectInspector::inspect_component(*info, comp));
}

template <typename T>
bool try_edit_if_match(
    ecs::World& world,
    ecs::Entity entity,
    std::string_view component_type,
    std::string_view prop_name,
    std::string_view value_text,
    const reflect::TypeRegistry& registry,
    Status& out_status) {
    const reflect::TypeInfo* info = registry.find<T>();
    if (!info || !match_component_name(component_type, info->name)) {
        return false;
    }
    T* comp = world.try_get<T>(entity);
    if (!comp) {
        out_status = err(ErrorCode::NotFound,
                         std::format("实体未挂载组件 '{}'", info->name));
        return true;
    }
    out_status = ReflectInspector::set_property_from_string(*info, comp, prop_name, value_text);
    return true;
}

} // namespace

InspectedComponent ReflectInspector::inspect_component(
    const reflect::TypeInfo& type,
    const void* instance) {
    InspectedComponent out{};
    out.type_name = type.name;
    if (!instance) {
        return out;
    }
    out.properties.reserve(type.properties.size());
    for (const auto& prop : type.properties) {
        out.properties.push_back(InspectedProperty{
            .name = prop.name,
            .kind = prop.kind,
            .value_text = format_property_value(prop, instance),
            .read_only = prop.is_read_only,
        });
    }
    return out;
}

Status ReflectInspector::set_property_from_string(
    const reflect::TypeInfo& type,
    void* instance,
    std::string_view prop_name,
    std::string_view value_text) {
    if (!instance) {
        return err(ErrorCode::InvalidArgument, "组件实例指针为空");
    }
    const reflect::PropertyInfo* prop = type.find_property(prop_name);
    if (!prop) {
        return err(ErrorCode::NotFound,
                   std::format("类型 '{}' 不存在属性 '{}'", type.name, prop_name));
    }
    if (prop->is_read_only) {
        return err(ErrorCode::Unsupported,
                   std::format("属性 '{}' 为只读属性", prop_name));
    }

    const std::string_view trimmed = text::trim(value_text);

    switch (prop->kind) {
    case reflect::PropertyKind::Bool: {
        auto parsed = text::parse_bool(trimmed);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        return prop->set_as<bool>(instance, *parsed);
    }
    case reflect::PropertyKind::Int32: {
        auto parsed = text::parse_i64(trimmed);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        if (*parsed < std::numeric_limits<i32>::min() || *parsed > std::numeric_limits<i32>::max()) {
            return err(ErrorCode::OutOfRange, "i32 属性数值超出范围");
        }
        return prop->set_as<i32>(instance, static_cast<i32>(*parsed));
    }
    case reflect::PropertyKind::Int64: {
        auto parsed = text::parse_i64(trimmed);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        return prop->set_as<i64>(instance, *parsed);
    }
    case reflect::PropertyKind::UInt32: {
        auto parsed = text::parse_u64(trimmed);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        if (*parsed > std::numeric_limits<u32>::max()) {
            return err(ErrorCode::OutOfRange, "u32 属性数值超出范围");
        }
        return prop->set_as<u32>(instance, static_cast<u32>(*parsed));
    }
    case reflect::PropertyKind::UInt64: {
        auto parsed = text::parse_u64(trimmed);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        return prop->set_as<u64>(instance, *parsed);
    }
    case reflect::PropertyKind::Float32: {
        auto parsed = text::parse_f64(trimmed);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        return prop->set_as<f32>(instance, static_cast<f32>(*parsed));
    }
    case reflect::PropertyKind::Float64: {
        auto parsed = text::parse_f64(trimmed);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        return prop->set_as<f64>(instance, *parsed);
    }
    case reflect::PropertyKind::String:
        return prop->set_as<std::string>(instance, std::string{value_text});
    case reflect::PropertyKind::Struct: {
        const auto parts = text::split(trimmed, ',', true);
        if (prop->type == reflect::type_id<math::Vec3>()) {
            if (parts.size() != 3) {
                return err(ErrorCode::InvalidArgument, "Vec3 属性格式须为 'x, y, z'");
            }
            auto x = text::parse_f64(text::trim(parts[0]));
            auto y = text::parse_f64(text::trim(parts[1]));
            auto z = text::parse_f64(text::trim(parts[2]));
            if (!x || !y || !z) {
                return err(ErrorCode::InvalidArgument, "Vec3 分量解析失败");
            }
            return prop->set_as<math::Vec3>(
                instance,
                math::Vec3{static_cast<f32>(*x), static_cast<f32>(*y), static_cast<f32>(*z)});
        }
        if (prop->type == reflect::type_id<math::Color>()) {
            if (parts.size() != 3 && parts.size() != 4) {
                return err(ErrorCode::InvalidArgument, "Color 属性格式须为 'r, g, b[, a]'");
            }
            auto r = text::parse_f64(text::trim(parts[0]));
            auto g = text::parse_f64(text::trim(parts[1]));
            auto b = text::parse_f64(text::trim(parts[2]));
            f64 a = 1.0;
            if (parts.size() == 4) {
                auto a_res = text::parse_f64(text::trim(parts[3]));
                if (!a_res) {
                    return err(ErrorCode::InvalidArgument, "Color alpha 分量解析失败");
                }
                a = *a_res;
            }
            if (!r || !g || !b) {
                return err(ErrorCode::InvalidArgument, "Color 分量解析失败");
            }
            return prop->set_as<math::Color>(
                instance,
                math::Color{static_cast<f32>(*r), static_cast<f32>(*g),
                            static_cast<f32>(*b), static_cast<f32>(a)});
        }
        return err(ErrorCode::Unsupported,
                   std::format("暂不支持字符串编辑结构体属性 '{}'", prop_name));
    }
    case reflect::PropertyKind::Unknown:
        return err(ErrorCode::Unsupported,
                   std::format("未知属性类型 '{}'", prop_name));
    }
    return err(ErrorCode::Unsupported, "不支持的属性编辑");
}

Result<EntityInspection> ReflectInspector::inspect_entity(
    const Scene& scene,
    ecs::Entity entity,
    const reflect::TypeRegistry& registry) {
    const auto& world = scene.world();
    if (!entity.is_valid() || !world.alive(entity)) {
        return err(ErrorCode::NotFound, "目标实体不存在或已销毁");
    }

    EntityInspection out{};
    out.entity = entity;
    if (const auto* nc = world.try_get<NameComponent>(entity)) {
        out.name = nc->name;
    }
    if (const auto* tf = world.try_get<TransformComponent>(entity)) {
        out.local_position = tf->local.position;
        out.world_position = {
            tf->world_matrix.cols[3].x,
            tf->world_matrix.cols[3].y,
            tf->world_matrix.cols[3].z,
        };
    }

    inspect_if_present<NameComponent>(world, entity, registry, out.components);
    inspect_if_present<TransformComponent>(world, entity, registry, out.components);
    inspect_if_present<CameraComponent>(world, entity, registry, out.components);
    inspect_if_present<MeshRendererComponent>(world, entity, registry, out.components);
    inspect_if_present<PointLightComponent>(world, entity, registry, out.components);
    inspect_if_present<RigidBodyComponent>(world, entity, registry, out.components);
    inspect_if_present<AudioListenerComponent>(world, entity, registry, out.components);
    inspect_if_present<AudioSourceComponent>(world, entity, registry, out.components);
    inspect_if_present<VelocityComponent>(world, entity, registry, out.components);
    inspect_if_present<ParticleEmitterComponent>(world, entity, registry, out.components);
    inspect_if_present<ScriptComponent>(world, entity, registry, out.components);
    inspect_if_present<BoneSocketComponent>(world, entity, registry, out.components);
    inspect_if_present<NavAgentComponent>(world, entity, registry, out.components);
    inspect_if_present<CharacterControllerComponent>(world, entity, registry, out.components);
    inspect_if_present<SpringArmCameraComponent>(world, entity, registry, out.components);

    return out;
}

Status ReflectInspector::edit_entity_property(
    Scene& scene,
    ecs::Entity entity,
    std::string_view component_type,
    std::string_view prop_name,
    std::string_view value_text,
    const reflect::TypeRegistry& registry) {
    auto& world = scene.world();
    if (!entity.is_valid() || !world.alive(entity)) {
        return err(ErrorCode::NotFound, "目标实体不存在或已销毁");
    }

    Status status = ok();
    if (try_edit_if_match<NameComponent>(world, entity, component_type, prop_name, value_text, registry, status) ||
        try_edit_if_match<TransformComponent>(world, entity, component_type, prop_name, value_text, registry, status) ||
        try_edit_if_match<CameraComponent>(world, entity, component_type, prop_name, value_text, registry, status) ||
        try_edit_if_match<MeshRendererComponent>(world, entity, component_type, prop_name, value_text, registry, status) ||
        try_edit_if_match<PointLightComponent>(world, entity, component_type, prop_name, value_text, registry, status) ||
        try_edit_if_match<RigidBodyComponent>(world, entity, component_type, prop_name, value_text, registry, status) ||
        try_edit_if_match<AudioListenerComponent>(world, entity, component_type, prop_name, value_text, registry, status) ||
        try_edit_if_match<AudioSourceComponent>(world, entity, component_type, prop_name, value_text, registry, status) ||
        try_edit_if_match<VelocityComponent>(world, entity, component_type, prop_name, value_text, registry, status) ||
        try_edit_if_match<ParticleEmitterComponent>(world, entity, component_type, prop_name, value_text, registry, status) ||
        try_edit_if_match<ScriptComponent>(world, entity, component_type, prop_name, value_text, registry, status) ||
        try_edit_if_match<BoneSocketComponent>(world, entity, component_type, prop_name, value_text, registry, status) ||
        try_edit_if_match<NavAgentComponent>(world, entity, component_type, prop_name, value_text, registry, status) ||
        try_edit_if_match<CharacterControllerComponent>(world, entity, component_type, prop_name, value_text, registry, status) ||
        try_edit_if_match<SpringArmCameraComponent>(world, entity, component_type, prop_name, value_text, registry, status)) {
        return status;
    }

    return err(ErrorCode::NotFound,
               std::format("未找到已注册的内置组件类型 '{}'", component_type));
}

io::JsonValue ReflectInspector::to_json(const EntityInspection& inspection) {
    io::JsonValue::Object root{};
    root["name"] = inspection.name;
    root["entity_index"] = static_cast<f64>(inspection.entity.index());
    root["entity_generation"] = static_cast<f64>(inspection.entity.generation());

    io::JsonValue::Array lpos{};
    lpos.emplace_back(static_cast<f64>(inspection.local_position.x));
    lpos.emplace_back(static_cast<f64>(inspection.local_position.y));
    lpos.emplace_back(static_cast<f64>(inspection.local_position.z));
    root["local_position"] = std::move(lpos);

    io::JsonValue::Array wpos{};
    wpos.emplace_back(static_cast<f64>(inspection.world_position.x));
    wpos.emplace_back(static_cast<f64>(inspection.world_position.y));
    wpos.emplace_back(static_cast<f64>(inspection.world_position.z));
    root["world_position"] = std::move(wpos);

    io::JsonValue::Array comps{};
    for (const auto& c : inspection.components) {
        io::JsonValue::Object c_obj{};
        c_obj["type"] = c.type_name;
        io::JsonValue::Object props{};
        for (const auto& p : c.properties) {
            props[p.name] = p.value_text;
        }
        c_obj["properties"] = std::move(props);
        comps.emplace_back(std::move(c_obj));
    }
    root["components"] = std::move(comps);
    return io::JsonValue{std::move(root)};
}

namespace {

template <typename T>
void draw_component_ui_if_present(
    ui::UiContext& ui,
    ecs::World& world,
    ecs::Entity entity,
    const reflect::TypeRegistry& registry) {
    T* comp = world.try_get<T>(entity);
    if (!comp) {
        return;
    }
    const reflect::TypeInfo* info = registry.find<T>();
    if (!info) {
        return;
    }

    const std::string_view short_name = short_type_name(info->name);
    ui.push_id(info->name);
    if (!ui.collapsing_header(std::format("{}", short_name), true)) {
        ui.pop_id();
        return;
    }

    constexpr math::Color kMutedText{0.62f, 0.70f, 0.80f, 1.0f};
    for (const auto& prop : info->properties) {
        if (prop.is_read_only) {
            ui.label(std::format("{}: {}", prop.name, format_property_value(prop, comp)), kMutedText);
            continue;
        }
        ui.push_id(prop.name);
        switch (prop.kind) {
        case reflect::PropertyKind::Bool: {
            if (auto v = prop.get_as<bool>(comp)) {
                bool b = *v;
                if (ui.checkbox(prop.name, b)) {
                    (void)prop.set_as<bool>(comp, b);
                }
            }
            break;
        }
        case reflect::PropertyKind::Float32: {
            if (auto v = prop.get_as<f32>(comp)) {
                f32 fv = *v;
                f32 lo = -20.0f;
                f32 hi = 20.0f;
                if (prop.name == "metallic" || prop.name == "roughness" || prop.name == "ao" || prop.name == "volume") {
                    lo = 0.0f;
                    hi = 1.0f;
                } else if (prop.name == "intensity" || prop.name == "range" || prop.name == "mass") {
                    lo = 0.0f;
                    hi = 25.0f;
                } else if (prop.name == "fov_y_deg") {
                    lo = 20.0f;
                    hi = 120.0f;
                } else if (prop.name == "pitch") {
                    lo = 0.25f;
                    hi = 2.5f;
                } else if (prop.name == "walk_speed" || prop.name == "run_speed" || prop.name == "jump_speed") {
                    lo = 0.0f;
                    hi = 20.0f;
                } else if (prop.name == "capsule_radius" || prop.name == "probe_radius") {
                    lo = 0.05f;
                    hi = 2.0f;
                } else if (prop.name == "capsule_half_height") {
                    lo = 0.1f;
                    hi = 4.0f;
                } else if (prop.name == "arm_length" || prop.name == "min_arm_length" || prop.name == "max_arm_length") {
                    lo = 0.3f;
                    hi = 25.0f;
                } else if (prop.name == "yaw_deg" || prop.name == "model_yaw_offset_deg") {
                    lo = -180.0f;
                    hi = 180.0f;
                } else if (prop.name == "pitch_deg") {
                    lo = -89.0f;
                    hi = 89.0f;
                } else if (prop.name == "turn_speed_rad") {
                    lo = 0.5f;
                    hi = 30.0f;
                }
                if (ui.slider_float(prop.name, fv, lo, hi)) {
                    (void)prop.set_as<f32>(comp, fv);
                }
            }
            break;
        }
        case reflect::PropertyKind::String: {
            if (auto v = prop.get_as<std::string>(comp)) {
                std::string s = *v;
                if (ui.text_input(prop.name, s)) {
                    (void)prop.set_as<std::string>(comp, s);
                }
            }
            break;
        }
        case reflect::PropertyKind::Struct: {
            if (prop.type == reflect::type_id<math::Vec3>()) {
                if (auto v = prop.get_as<math::Vec3>(comp)) {
                    math::Vec3 vec = *v;
                    const f32 speed = (prop.name == "scale") ? 0.02f : 0.05f;
                    const f32 lo = (prop.name == "scale") ? 0.05f : -50.0f;
                    const f32 hi = (prop.name == "scale") ? 10.0f : 50.0f;
                    if (ui.drag_float3(prop.name, vec, speed, lo, hi)) {
                        (void)prop.set_as<math::Vec3>(comp, vec);
                    }
                }
            } else if (prop.type == reflect::type_id<math::Color>()) {
                if (auto v = prop.get_as<math::Color>(comp)) {
                    math::Color c = *v;
                    if (ui.color_edit3(prop.name, c)) {
                        (void)prop.set_as<math::Color>(comp, c);
                    }
                }
            }
            break;
        }
        default:
            ui.label(std::format("{}: {}", prop.name, format_property_value(prop, comp)), kMutedText);
            break;
        }
        ui.pop_id();
    }
    ui.pop_id();
}

} // namespace

void ReflectInspector::draw_entity_inspector(
    ui::UiContext& ui,
    Scene& scene,
    ecs::Entity selected_entity,
    AssetManager* assets,
    audio::AudioEngine* audio,
    const io::VirtualFileSystem* vfs,
    const reflect::TypeRegistry& registry) {
    auto& world = scene.world();
    if (!selected_entity.is_valid() || !world.alive(selected_entity)) {
        ui.label("请在左侧层级树或 3D 视口中选择实体", {0.62f, 0.70f, 0.80f, 1.0f});
        return;
    }

    auto to_lower_ext = [](std::string_view p) {
        std::string out;
        const usize dot = p.rfind('.');
        if (dot == std::string_view::npos) return out;
        out.reserve(p.size() - dot);
        for (char c : p.substr(dot)) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        return out;
    };

    // 实体名称与句柄摘要
    if (auto* nc = world.try_get<NameComponent>(selected_entity)) {
        std::string name_buf = nc->name;
        ui.push_id("entity_name");
        if (ui.text_input("名称", name_buf)) {
            nc->name = std::move(name_buf);
        }
        ui.pop_id();
    }
    ui.label(std::format("句柄: #{} (gen {})", selected_entity.index(), selected_entity.generation()),
             {0.56f, 0.64f, 0.74f, 1.0f});
    ui.separator();

    // Transform（额外支持直观的欧拉角旋转编辑）
    if (auto* tf = world.try_get<TransformComponent>(selected_entity)) {
        if (ui.collapsing_header("TransformComponent", true)) {
            math::Vec3 pos = tf->local.position;
            if (ui.drag_float3("位置 (Position)", pos, 0.05f, -200.0f, 200.0f)) {
                tf->set_position(pos);
            }
            math::Vec3 euler_rad = tf->local.rotation.to_euler_xyz();
            math::Vec3 euler_deg{
                math::to_degrees(euler_rad.x),
                math::to_degrees(euler_rad.y),
                math::to_degrees(euler_rad.z),
            };
            if (ui.drag_float3("旋转 (Euler °)", euler_deg, 0.5f, -360.0f, 360.0f)) {
                tf->set_rotation(math::Quat::from_euler_xyz({
                    math::to_radians(euler_deg.x),
                    math::to_radians(euler_deg.y),
                    math::to_radians(euler_deg.z),
                }));
            }
            math::Vec3 scl = tf->local.scale;
            if (ui.drag_float3("缩放 (Scale)", scl, 0.02f, 0.05f, 20.0f)) {
                tf->set_scale(scl);
            }
        }
    }

    draw_component_ui_if_present<MeshRendererComponent>(ui, world, selected_entity, registry);
    if (auto* mr = world.try_get<MeshRendererComponent>(selected_entity); mr && assets != nullptr) {
        ui.push_id("mr_drop_slots");
        ui.label(std::format("网格资产: {}", mr->mesh_asset.empty() ? "(无)" : mr->mesh_asset), {0.62f, 0.72f, 0.84f, 1.0f});
        if (ui.begin_drag_drop_target()) {
            if (auto path = ui.accept_drag_drop_payload_string(kAssetDragDropPayload)) {
                const auto ext = to_lower_ext(*path);
                if (ext == ".gltf" || ext == ".glb") {
                    if (auto mh = assets->load_gltf_mesh(*path)) {
                        mr->mesh = *mh;
                        mr->mesh_asset = *path;
                        if (const auto* gm = assets->get_mesh(*mh); gm && gm->bounds.is_valid()) {
                            world.emplace<BoundsComponent>(selected_entity, BoundsComponent{.local_bounds = gm->bounds});
                        }
                    }
                }
            }
            ui.end_drag_drop_target();
        }
        ui.label(std::format("反照率贴图: {} [可拖入图片]", mr->texture_asset.empty() ? "(默认)" : mr->texture_asset),
                 {0.62f, 0.72f, 0.84f, 1.0f});
        if (ui.begin_drag_drop_target()) {
            if (auto path = ui.accept_drag_drop_payload_string(kAssetDragDropPayload)) {
                const auto ext = to_lower_ext(*path);
                if (ext == ".png" || ext == ".tga" || ext == ".bmp") {
                    if (auto th = assets->load_texture(*path)) {
                        mr->texture = *th;
                        mr->texture_asset = *path;
                    }
                }
            }
            ui.end_drag_drop_target();
        }
        ui.label(std::format("法线贴图: {} [可拖入图片]", mr->normal_texture_asset.empty() ? "(平坦)" : mr->normal_texture_asset),
                 {0.62f, 0.72f, 0.84f, 1.0f});
        if (ui.begin_drag_drop_target()) {
            if (auto path = ui.accept_drag_drop_payload_string(kAssetDragDropPayload)) {
                const auto ext = to_lower_ext(*path);
                if (ext == ".png" || ext == ".tga" || ext == ".bmp") {
                    if (auto th = assets->load_texture(*path)) {
                        mr->normal_texture = *th;
                        mr->normal_texture_asset = *path;
                    }
                }
            }
            ui.end_drag_drop_target();
        }
        ui.pop_id();
    }

    draw_component_ui_if_present<PointLightComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<CameraComponent>(ui, world, selected_entity, registry);

    draw_component_ui_if_present<AudioSourceComponent>(ui, world, selected_entity, registry);
    if (auto* as = world.try_get<AudioSourceComponent>(selected_entity)) {
        ui.push_id("audio_source_controls");
        if (ui.begin_drag_drop_target()) {
            if (auto path = ui.accept_drag_drop_payload_string(kAssetDragDropPayload)) {
                if (to_lower_ext(*path) == ".wav") {
                    as->clip_asset = *path;
                    as->clip = audio ? resolve_audio_clip(*audio, vfs, as->clip_asset) : audio::AudioClipHandle::invalid();
                }
            }
            ui.end_drag_drop_target();
        }
        if (audio != nullptr && audio->is_initialized()) {
            if (ui.button("▶ 试听音频")) {
                if (!as->clip.is_valid() && !as->clip_asset.empty()) {
                    as->clip = resolve_audio_clip(*audio, vfs, as->clip_asset);
                }
                if (as->clip.is_valid()) {
                    math::Vec3 pos = math::Vec3::zero();
                    if (const auto* tf = world.try_get<TransformComponent>(selected_entity)) {
                        pos = tf->world_matrix.cols[3].xyz();
                    }
                    if (as->active_voice.is_valid()) {
                        (void)audio->stop(as->active_voice);
                    }
                    as->active_voice = audio->play(as->clip, {
                        .bus = as->bus,
                        .volume = as->volume,
                        .pitch = as->pitch,
                        .looping = as->looping,
                        .spatial = as->spatial,
                        .position = pos,
                        .min_distance = as->min_distance,
                        .max_distance = as->max_distance,
                    });
                }
            }
            ui.same_line();
            if (ui.button("■ 停止")) {
                if (as->active_voice.is_valid()) {
                    (void)audio->stop(as->active_voice);
                    as->active_voice = audio::VoiceHandle::invalid();
                } else {
                    audio->stop_all();
                }
            }
            ui.same_line();
            if (ui.button("示例提示音")) {
                as->clip_asset = "procedural:chime";
                as->clip = resolve_audio_clip(*audio, vfs, as->clip_asset);
            }
        }
        ui.pop_id();
    }
    draw_component_ui_if_present<AudioListenerComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<RigidBodyComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<VelocityComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<ParticleEmitterComponent>(ui, world, selected_entity, registry);

    // 骨骼动画播放器控制面板（支持 256 骨骼、多动作搜索浏览、时间轴预览、Crossfade 与状态机）
    if (auto* anim = world.try_get<AnimatorComponent>(selected_entity)) {
        if (ui.collapsing_header("AnimatorComponent", true)) {
            const usize bone_cnt = anim->asset ? anim->asset->skeleton.joints.size() : 0u;
            const usize clip_cnt = anim->asset ? anim->asset->clips.size() : 0u;
            ui.label(std::format("骨骼: {} | 动作: {}", bone_cnt, clip_cnt), {0.62f, 0.78f, 0.92f, 1.0f});

            ui.checkbox("播放动画", anim->playing);
            ui.same_line();
            ui.checkbox("循环", anim->looping);
            ui.slider_float("播放速度", anim->speed, 0.1f, 3.0f);

            if (anim->asset && !anim->asset->clips.empty()) {
                anim->clip_index = std::min(anim->clip_index, clip_cnt - 1u);
                const f32 cur_dur = std::max(anim->asset->clips[anim->clip_index].duration, 0.01f);
                if (ui.slider_float("时间进度 (s)", anim->time_sec, 0.0f, cur_dur)) {
                    const bool was_playing = anim->playing;
                    anim->playing = false;
                    advance_animator(*anim, 0.0f);
                    anim->playing = was_playing;
                }

                if (clip_cnt <= 6u) {
                    ui.label("交叉切换动作 (0.3s Crossfade):", {0.62f, 0.72f, 0.84f, 1.0f});
                    for (usize i = 0; i < clip_cnt; ++i) {
                        if (i > 0) ui.same_line();
                        const bool active = (anim->clip_index == i);
                        if (active) ui.push_button_colors({0.20f, 0.50f, 0.80f, 1.0f}, {0.26f, 0.60f, 0.90f, 1.0f}, {0.16f, 0.42f, 0.70f, 1.0f});
                        if (ui.button(anim->asset->clips[i].name)) {
                            anim->crossfade_to(i, 0.3f);
                            advance_animator(*anim, 0.0f);
                        }
                        if (active) ui.pop_button_colors();
                    }
                } else {
                    const auto& cur_clip = anim->asset->clips[anim->clip_index];
                    ui.label(std::format("当前 [{}/{}]: {} ({:.2f}s)",
                                         anim->clip_index + 1u, clip_cnt, cur_clip.name, cur_clip.duration),
                             {0.46f, 0.88f, 0.72f, 1.0f});
                    if (ui.button("◀ 上一个")) {
                        const usize prev = (anim->clip_index + clip_cnt - 1u) % clip_cnt;
                        anim->crossfade_to(prev, 0.25f);
                        advance_animator(*anim, 0.0f);
                    }
                    ui.same_line();
                    if (ui.button("▶ 下一个")) {
                        const usize next = (anim->clip_index + 1u) % clip_cnt;
                        anim->crossfade_to(next, 0.25f);
                        advance_animator(*anim, 0.0f);
                    }
                    static std::string s_clip_filter{};
                    ui.text_input("动作筛选", s_clip_filter);
                    std::string filter_lower;
                    filter_lower.reserve(s_clip_filter.size());
                    for (char c : s_clip_filter) {
                        filter_lower.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
                    }
                    if (ui.begin_child("anim_clip_list", {0.0f, 150.0f}, true)) {
                        for (usize i = 0; i < clip_cnt; ++i) {
                            const auto& cname = anim->asset->clips[i].name;
                            if (!filter_lower.empty()) {
                                std::string name_lower;
                                name_lower.reserve(cname.size());
                                for (char c : cname) {
                                    name_lower.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
                                }
                                if (name_lower.find(filter_lower) == std::string::npos) {
                                    continue;
                                }
                            }
                            const bool active = (anim->clip_index == i);
                            ui.push_id(static_cast<i32>(i));
                            if (active) ui.push_button_colors({0.20f, 0.50f, 0.80f, 1.0f}, {0.26f, 0.60f, 0.90f, 1.0f}, {0.16f, 0.42f, 0.70f, 1.0f});
                            if (ui.button(std::format("[{:03}] {} ({:.2f}s)", i, cname, anim->asset->clips[i].duration), {-1.0f, 0.0f})) {
                                anim->crossfade_to(i, 0.25f);
                                advance_animator(*anim, 0.0f);
                            }
                            if (active) ui.pop_button_colors();
                            ui.pop_id();
                        }
                        ui.end_child();
                    }
                }
            }
            if (anim->state_machine.active) {
                ui.label(std::format("状态机当前状态: {}", anim->state_machine.current_state_name()),
                         {0.46f, 0.88f, 0.72f, 1.0f});
                bool alert = anim->state_machine.get_bool("alert");
                if (ui.toggle_switch("警戒状态 (alert)", alert)) {
                    anim->state_machine.set_bool("alert", alert);
                }
            }
            if (anim->blending) {
                ui.label(std::format("混合进度: {:.0f}%",
                                     math::saturate(anim->blend_elapsed / std::max(anim->blend_duration, 1e-4f)) * 100.0f));
            } else {
                ui.label(anim->playing ? "播放状态: 播放中" : "播放状态: 已暂停",
                         {0.62f, 0.72f, 0.84f, 1.0f});
            }
            if (!anim->last_event_name.empty()) {
                ui.label(std::format("最近事件: {} (第 {} 次)", anim->last_event_name, anim->event_count),
                         {1.0f, 0.84f, 0.36f, 1.0f});
            } else {
                ui.label("最近事件: (无)", {0.56f, 0.64f, 0.74f, 1.0f});
            }
        }
    }

    draw_component_ui_if_present<BoneSocketComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<CharacterControllerComponent>(ui, world, selected_entity, registry);
    if (const auto* cc = world.try_get<CharacterControllerComponent>(selected_entity)) {
        ui.label(std::format("接地: {} | 水平速度: {:.2f} m/s | 滞空: {:.2f}s",
                             cc->grounded ? "是" : "否", cc->horizontal_speed, cc->air_time),
                 {0.62f, 0.84f, 0.72f, 1.0f});
    }
    draw_component_ui_if_present<SpringArmCameraComponent>(ui, world, selected_entity, registry);
    if (const auto* arm = world.try_get<SpringArmCameraComponent>(selected_entity)) {
        ui.label(std::format("当前臂长: {:.2f} m | 防穿墙: {}",
                             arm->current_arm_length, arm->collision_hit ? "已回缩" : "畅通"),
                 arm->collision_hit ? math::Color{1.0f, 0.80f, 0.32f, 1.0f} : math::Color{0.62f, 0.80f, 0.94f, 1.0f});
    }
    draw_component_ui_if_present<NavAgentComponent>(ui, world, selected_entity, registry);
    if (auto* nav = world.try_get<NavAgentComponent>(selected_entity)) {
        ui.push_id("nav_agent_actions");
        ui.label(std::format("当前航点: {}/{}", nav->current_waypoint, nav->path.waypoints.size()),
                 {0.62f, 0.78f, 0.92f, 1.0f});
        if (ui.button("重新规划 A* 路径")) {
            scene.rebuild_nav_grid_from_static_bodies(0.45f);
            nav->repath_requested = true;
        }
        ui.pop_id();
    }

    draw_component_ui_if_present<ScriptComponent>(ui, world, selected_entity, registry);
    if (auto* sc = world.try_get<ScriptComponent>(selected_entity)) {
        ui.push_id("script_drop_zone");
        ui.label("拖入 .lua 文件可快速绑定脚本", {0.56f, 0.66f, 0.78f, 1.0f});
        if (ui.begin_drag_drop_target()) {
            if (auto path = ui.accept_drag_drop_payload_string(kAssetDragDropPayload)) {
                if (to_lower_ext(*path) == ".lua") {
                    sc->script_path = *path;
                    sc->loaded_hash = 0;
                    sc->enabled = true;
                }
            }
            ui.end_drag_drop_target();
        }
        ui.pop_id();
    }

    // 添加 / 移除常用组件工具区
    ui.separator();
    if (ui.collapsing_header("组件管理", false)) {
        if (!world.has<MeshRendererComponent>(selected_entity) && assets != nullptr) {
            if (ui.button("+ 添加立方体网格 (MeshRenderer)", {-1.0f, 0.0f})) {
                auto data = make_cube(1.0f);
                if (auto mh = assets->get_or_create_mesh("primitive:cube", data)) {
                    world.emplace<MeshRendererComponent>(selected_entity, MeshRendererComponent{
                        .mesh = *mh,
                        .mesh_asset = "primitive:cube",
                        .tint = math::Color::white(),
                        .visible = true,
                        .material = {.metallic = 0.2f, .roughness = 0.45f, .ao = 1.0f},
                    });
                    if (!world.has<BoundsComponent>(selected_entity)) {
                        world.emplace<BoundsComponent>(selected_entity, BoundsComponent{.local_bounds = data.bounds});
                    }
                }
            }
        } else if (world.has<MeshRendererComponent>(selected_entity)) {
            if (ui.button("- 移除 MeshRenderer", {-1.0f, 0.0f})) {
                world.remove<MeshRendererComponent>(selected_entity);
            }
        }

        if (!world.has<PointLightComponent>(selected_entity)) {
            if (ui.button("+ 添加点光源 (PointLight)", {-1.0f, 0.0f})) {
                world.emplace<PointLightComponent>(selected_entity, PointLightComponent{
                    .color = {1.0f, 0.90f, 0.72f, 1.0f},
                    .intensity = 4.0f,
                    .range = 10.0f,
                    .enabled = true,
                });
            }
        } else if (ui.button("- 移除 PointLight", {-1.0f, 0.0f})) {
            world.remove<PointLightComponent>(selected_entity);
        }

        if (!world.has<RigidBodyComponent>(selected_entity)) {
            if (ui.button("+ 添加刚体 (RigidBody)", {-1.0f, 0.0f})) {
                world.emplace<RigidBodyComponent>(selected_entity, RigidBodyComponent{
                    .body_type = physics::BodyType::Dynamic,
                    .shape = physics::ColliderShape::make_box({0.5f, 0.5f, 0.5f}),
                    .mass = 1.0f,
                });
            }
        } else if (ui.button("- 移除 RigidBody", {-1.0f, 0.0f})) {
            world.remove<RigidBodyComponent>(selected_entity);
        }

        if (!world.has<AudioSourceComponent>(selected_entity)) {
            if (ui.button("+ 添加音频源 (AudioSource)", {-1.0f, 0.0f})) {
                world.emplace<AudioSourceComponent>(selected_entity, AudioSourceComponent{
                    .clip_asset = "procedural:chime",
                    .volume = 0.7f,
                    .spatial = true,
                    .play_on_start = false,
                });
            }
        } else if (ui.button("- 移除 AudioSource", {-1.0f, 0.0f})) {
            world.remove<AudioSourceComponent>(selected_entity);
        }

        if (!world.has<AudioListenerComponent>(selected_entity)) {
            if (ui.button("+ 添加音频听者 (AudioListener)", {-1.0f, 0.0f})) {
                world.emplace<AudioListenerComponent>(selected_entity, AudioListenerComponent{.primary = true});
            }
        } else if (ui.button("- 移除 AudioListener", {-1.0f, 0.0f})) {
            world.remove<AudioListenerComponent>(selected_entity);
        }

        if (!world.has<VelocityComponent>(selected_entity)) {
            if (ui.button("+ 添加速度 (Velocity)", {-1.0f, 0.0f})) {
                world.emplace<VelocityComponent>(selected_entity, VelocityComponent{});
            }
        } else if (ui.button("- 移除 Velocity", {-1.0f, 0.0f})) {
            world.remove<VelocityComponent>(selected_entity);
        }

        if (!world.has<CameraComponent>(selected_entity)) {
            if (ui.button("+ 添加相机 (Camera)", {-1.0f, 0.0f})) {
                world.emplace<CameraComponent>(selected_entity, CameraComponent{.primary = false});
            }
        } else if (ui.button("- 移除 Camera", {-1.0f, 0.0f})) {
            world.remove<CameraComponent>(selected_entity);
        }

        if (!world.has<ParticleEmitterComponent>(selected_entity)) {
            if (ui.button("+ 添加粒子发射器 (Particles)", {-1.0f, 0.0f})) {
                world.emplace<ParticleEmitterComponent>(selected_entity, ParticleEmitterComponent{});
            }
        } else if (ui.button("- 移除 ParticleEmitter", {-1.0f, 0.0f})) {
            world.remove<ParticleEmitterComponent>(selected_entity);
        }

        if (!world.has<ScriptComponent>(selected_entity)) {
            if (ui.button("+ 添加 Lua 脚本 (Script)", {-1.0f, 0.0f})) {
                world.emplace<ScriptComponent>(selected_entity, ScriptComponent{
                    .script_path = "/workspace/examples/editor/demo_pulse.lua",
                    .enabled = true,
                });
            }
        } else if (ui.button("- 移除 Script", {-1.0f, 0.0f})) {
            world.remove<ScriptComponent>(selected_entity);
        }

        if (!world.has<BoneSocketComponent>(selected_entity)) {
            if (ui.button("+ 添加骨骼挂点 (BoneSocket)", {-1.0f, 0.0f})) {
                world.emplace<BoneSocketComponent>(selected_entity, BoneSocketComponent{
                    .target_name = "骨骼灯塔 (Skinned)",
                    .bone_name = "Crown",
                    .local_offset = {0.0f, 0.72f, 0.0f},
                });
            }
        } else if (ui.button("- 移除 BoneSocket", {-1.0f, 0.0f})) {
            world.remove<BoneSocketComponent>(selected_entity);
        }

        if (!world.has<NavAgentComponent>(selected_entity)) {
            if (ui.button("+ 添加 AI 寻路 (NavAgent)", {-1.0f, 0.0f})) {
                world.emplace<NavAgentComponent>(selected_entity, NavAgentComponent{
                    .target_position = {4.0f, 0.55f, -4.0f},
                    .repath_requested = true,
                });
            }
        } else if (ui.button("- 移除 NavAgent", {-1.0f, 0.0f})) {
            world.remove<NavAgentComponent>(selected_entity);
        }

        if (!world.has<CharacterControllerComponent>(selected_entity)) {
            if (ui.button("+ 添加角色控制器 (CharacterController)", {-1.0f, 0.0f})) {
                world.emplace<CharacterControllerComponent>(selected_entity, CharacterControllerComponent{});
            }
        } else if (ui.button("- 移除 CharacterController", {-1.0f, 0.0f})) {
            world.remove<CharacterControllerComponent>(selected_entity);
        }

        if (!world.has<SpringArmCameraComponent>(selected_entity)) {
            if (ui.button("+ 添加弹簧臂相机 (SpringArmCamera)", {-1.0f, 0.0f})) {
                world.emplace<SpringArmCameraComponent>(selected_entity, SpringArmCameraComponent{});
            }
        } else if (ui.button("- 移除 SpringArmCamera", {-1.0f, 0.0f})) {
            world.remove<SpringArmCameraComponent>(selected_entity);
        }
    }
}

void ReflectInspector::draw_ui(
    ui::UiContext& ui,
    Scene& scene,
    ecs::Entity& selected_entity,
    std::span<const ecs::Entity> candidates,
    bool* open,
    const reflect::TypeRegistry& registry) {
    if (!ui.begin_window("属性检查器 [F2]", {16.0f, 240.0f}, {300.0f, 400.0f}, open)) {
        return;
    }

    auto& world = scene.world();
    if (!candidates.empty() && ui.collapsing_header("场景实体", true)) {
        for (usize i = 0; i < candidates.size(); ++i) {
            const ecs::Entity ce = candidates[i];
            if (!ce.is_valid() || !world.alive(ce)) {
                continue;
            }
            std::string_view ename = "未命名";
            if (const auto* nc = world.try_get<NameComponent>(ce); nc && !nc->name.empty()) {
                ename = nc->name;
            }
            ui.push_id(static_cast<i32>(i));
            if (ui.selectable(ename, ce == selected_entity)) {
                selected_entity = ce;
            }
            ui.pop_id();
        }
    }

    if (!selected_entity.is_valid() || !world.alive(selected_entity)) {
        ui.separator();
        ui.label("当前未选中存活实体", {0.62f, 0.70f, 0.80f, 1.0f});
        ui.end_window();
        return;
    }

    draw_component_ui_if_present<NameComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<TransformComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<MeshRendererComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<PointLightComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<CameraComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<AudioSourceComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<RigidBodyComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<VelocityComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<ParticleEmitterComponent>(ui, world, selected_entity, registry);

    // 骨骼动画播放器控制面板（支持 256 骨骼、多动作搜索浏览、时间轴预览、Crossfade 与状态机）
    if (auto* anim = world.try_get<AnimatorComponent>(selected_entity)) {
        if (ui.collapsing_header("AnimatorComponent", true)) {
            const usize bone_cnt = anim->asset ? anim->asset->skeleton.joints.size() : 0u;
            const usize clip_cnt = anim->asset ? anim->asset->clips.size() : 0u;
            ui.label(std::format("骨骼: {} | 动作: {}", bone_cnt, clip_cnt), {0.62f, 0.78f, 0.92f, 1.0f});

            ui.checkbox("播放动画", anim->playing);
            ui.same_line();
            ui.checkbox("循环", anim->looping);
            ui.slider_float("播放速度", anim->speed, 0.1f, 3.0f);

            if (anim->asset && !anim->asset->clips.empty()) {
                anim->clip_index = std::min(anim->clip_index, clip_cnt - 1u);
                const f32 cur_dur = std::max(anim->asset->clips[anim->clip_index].duration, 0.01f);
                if (ui.slider_float("时间进度 (s)", anim->time_sec, 0.0f, cur_dur)) {
                    const bool was_playing = anim->playing;
                    anim->playing = false;
                    advance_animator(*anim, 0.0f);
                    anim->playing = was_playing;
                }

                if (clip_cnt <= 6u) {
                    ui.label("交叉切换动作 (0.3s Crossfade):", {0.62f, 0.72f, 0.84f, 1.0f});
                    for (usize i = 0; i < clip_cnt; ++i) {
                        if (i > 0) ui.same_line();
                        const bool active = (anim->clip_index == i);
                        if (active) ui.push_button_colors({0.20f, 0.50f, 0.80f, 1.0f}, {0.26f, 0.60f, 0.90f, 1.0f}, {0.16f, 0.42f, 0.70f, 1.0f});
                        if (ui.button(anim->asset->clips[i].name)) {
                            anim->crossfade_to(i, 0.3f);
                            advance_animator(*anim, 0.0f);
                        }
                        if (active) ui.pop_button_colors();
                    }
                } else {
                    const auto& cur_clip = anim->asset->clips[anim->clip_index];
                    ui.label(std::format("当前 [{}/{}]: {} ({:.2f}s)",
                                         anim->clip_index + 1u, clip_cnt, cur_clip.name, cur_clip.duration),
                             {0.46f, 0.88f, 0.72f, 1.0f});
                    if (ui.button("◀ 上一个")) {
                        const usize prev = (anim->clip_index + clip_cnt - 1u) % clip_cnt;
                        anim->crossfade_to(prev, 0.25f);
                        advance_animator(*anim, 0.0f);
                    }
                    ui.same_line();
                    if (ui.button("▶ 下一个")) {
                        const usize next = (anim->clip_index + 1u) % clip_cnt;
                        anim->crossfade_to(next, 0.25f);
                        advance_animator(*anim, 0.0f);
                    }
                    static std::string s_clip_filter{};
                    ui.text_input("动作筛选", s_clip_filter);
                    std::string filter_lower;
                    filter_lower.reserve(s_clip_filter.size());
                    for (char c : s_clip_filter) {
                        filter_lower.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
                    }
                    if (ui.begin_child("anim_clip_list", {0.0f, 150.0f}, true)) {
                        for (usize i = 0; i < clip_cnt; ++i) {
                            const auto& cname = anim->asset->clips[i].name;
                            if (!filter_lower.empty()) {
                                std::string name_lower;
                                name_lower.reserve(cname.size());
                                for (char c : cname) {
                                    name_lower.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
                                }
                                if (name_lower.find(filter_lower) == std::string::npos) {
                                    continue;
                                }
                            }
                            const bool active = (anim->clip_index == i);
                            ui.push_id(static_cast<i32>(i));
                            if (active) ui.push_button_colors({0.20f, 0.50f, 0.80f, 1.0f}, {0.26f, 0.60f, 0.90f, 1.0f}, {0.16f, 0.42f, 0.70f, 1.0f});
                            if (ui.button(std::format("[{:03}] {} ({:.2f}s)", i, cname, anim->asset->clips[i].duration), {-1.0f, 0.0f})) {
                                anim->crossfade_to(i, 0.25f);
                                advance_animator(*anim, 0.0f);
                            }
                            if (active) ui.pop_button_colors();
                            ui.pop_id();
                        }
                        ui.end_child();
                    }
                }
            }
            if (anim->state_machine.active) {
                ui.label(std::format("状态机当前状态: {}", anim->state_machine.current_state_name()),
                         {0.46f, 0.88f, 0.72f, 1.0f});
                bool alert = anim->state_machine.get_bool("alert");
                if (ui.toggle_switch("警戒状态 (alert)", alert)) {
                    anim->state_machine.set_bool("alert", alert);
                }
            }
            if (anim->blending) {
                ui.label(std::format("混合进度: {:.0f}%",
                                     math::saturate(anim->blend_elapsed / std::max(anim->blend_duration, 1e-4f)) * 100.0f));
            } else {
                ui.label(anim->playing ? "播放状态: 播放中" : "播放状态: 已暂停",
                         {0.62f, 0.72f, 0.84f, 1.0f});
            }
            if (!anim->last_event_name.empty()) {
                ui.label(std::format("最近事件: {} (第 {} 次)", anim->last_event_name, anim->event_count),
                         {1.0f, 0.84f, 0.36f, 1.0f});
            } else {
                ui.label("最近事件: (无)", {0.56f, 0.64f, 0.74f, 1.0f});
            }
        }
    }

    draw_component_ui_if_present<BoneSocketComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<CharacterControllerComponent>(ui, world, selected_entity, registry);
    if (const auto* cc = world.try_get<CharacterControllerComponent>(selected_entity)) {
        ui.label(std::format("接地: {} | 水平速度: {:.2f} m/s | 滞空: {:.2f}s",
                             cc->grounded ? "是" : "否", cc->horizontal_speed, cc->air_time),
                 {0.62f, 0.84f, 0.72f, 1.0f});
    }
    draw_component_ui_if_present<SpringArmCameraComponent>(ui, world, selected_entity, registry);
    if (const auto* arm = world.try_get<SpringArmCameraComponent>(selected_entity)) {
        ui.label(std::format("当前臂长: {:.2f} m | 防穿墙: {}",
                             arm->current_arm_length, arm->collision_hit ? "已回缩" : "畅通"),
                 arm->collision_hit ? math::Color{1.0f, 0.80f, 0.32f, 1.0f} : math::Color{0.62f, 0.80f, 0.94f, 1.0f});
    }
    draw_component_ui_if_present<NavAgentComponent>(ui, world, selected_entity, registry);
    if (auto* nav = world.try_get<NavAgentComponent>(selected_entity)) {
        ui.push_id("nav_agent_actions");
        ui.label(std::format("当前航点: {}/{}", nav->current_waypoint, nav->path.waypoints.size()),
                 {0.62f, 0.78f, 0.92f, 1.0f});
        if (ui.button("重新规划 A* 路径")) {
            scene.rebuild_nav_grid_from_static_bodies(0.45f);
            nav->repath_requested = true;
        }
        ui.pop_id();
    }
    draw_component_ui_if_present<ScriptComponent>(ui, world, selected_entity, registry);

    ui.end_window();
}

} // namespace vx::engine
