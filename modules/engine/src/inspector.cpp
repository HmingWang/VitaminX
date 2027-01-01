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

// 仅替换显示名称，反射键和序列化字段始终保持原值。
std::string_view inspector_label(std::string_view key) {
    static constexpr std::pair<std::string_view, std::string_view> labels[] = {
        {"MeshRendererComponent", "网格渲染"},
        {"RigidBodyComponent", "刚体"},
        {"CameraComponent", "相机"},
        {"PointLightComponent", "点光源"},
        {"AudioListenerComponent", "音频监听器"},
        {"AudioSourceComponent", "音源"},
        {"VelocityComponent", "速度"},
        {"ParticleEmitterComponent", "粒子发射器"},
        {"ScriptComponent", "脚本"},
        {"NavAgentComponent", "导航代理"},
        {"visible", "可见"},
        {"tint", "基础色"},
        {"metallic", "金属度"},
        {"roughness", "粗糙度"},
        {"ao", "环境遮蔽"},
        {"emissive_strength", "自发光强度"},
        {"normal_scale", "法线强度"},
        {"mass", "质量"},
        {"friction", "摩擦力"},
        {"restitution", "恢复系数"},
        {"volume", "音量"},
        {"pitch", "音高"},
        {"intensity", "强度"},
        {"range", "范围"},
        {"color", "颜色"},
        {"fov_y_deg", "垂直视场角"},
        {"near_plane", "近裁剪面"},
        {"far_plane", "远裁剪面"},
        {"primary", "主相机"},
    };
    for (const auto& [id, label] : labels) {
        if (key == id) return label;
    }
    return key;
}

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
    if (!ui.collapsing_header(inspector_label(short_name), true)) {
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
                if (ui.checkbox(inspector_label(prop.name), b)) {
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
                if (ui.slider_float(inspector_label(prop.name), fv, lo, hi)) {
                    (void)prop.set_as<f32>(comp, fv);
                }
            }
            break;
        }
        case reflect::PropertyKind::String: {
            if (auto v = prop.get_as<std::string>(comp)) {
                std::string s = *v;
                if (ui.text_input(inspector_label(prop.name), s)) {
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
                    if (ui.drag_float3(inspector_label(prop.name), vec, speed, lo, hi)) {
                        (void)prop.set_as<math::Vec3>(comp, vec);
                    }
                }
            } else if (prop.type == reflect::type_id<math::Color>()) {
                if (auto v = prop.get_as<math::Color>(comp)) {
                    math::Color c = *v;
                    if (ui.color_edit3(inspector_label(prop.name), c)) {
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

std::string to_lower_copy_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string entity_display_name(const ecs::World& world, ecs::Entity e) {
    if (!e.is_valid() || !world.alive(e)) {
        return "(无)";
    }
    if (const auto* nc = world.try_get<NameComponent>(e); nc && !nc->name.empty()) {
        return nc->name;
    }
    return std::format("实体 #{}", e.index());
}

void make_camera_primary(ecs::World& world, ecs::Entity cam_entity) {
    if (!cam_entity.is_valid() || !world.alive(cam_entity)) {
        return;
    }
    if (!world.has<CameraComponent>(cam_entity)) {
        world.emplace<CameraComponent>(cam_entity, CameraComponent{.fov_y_deg = 58.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true});
    }
    world.view<CameraComponent>().each([cam_entity](ecs::Entity e, CameraComponent& c) {
        c.primary = (e == cam_entity);
    });
}

bool scene_has_static_ground(ecs::World& world) {
    bool found = false;
    world.view<RigidBodyComponent>().each([&](const RigidBodyComponent& rb) {
        if (!found && rb.body_type == physics::BodyType::Static && !rb.is_trigger) {
            found = true;
        }
    });
    return found;
}

ecs::Entity find_first_character_entity(ecs::World& world) {
    ecs::Entity found = ecs::Entity::invalid();
    world.view<CharacterControllerComponent>().each([&](ecs::Entity e, const CharacterControllerComponent&) {
        if (!found.is_valid()) {
            found = e;
        }
    });
    return found;
}

ecs::Entity find_spring_arm_for_target(ecs::World& world, ecs::Entity target, std::string_view target_name) {
    ecs::Entity found = ecs::Entity::invalid();
    world.view<SpringArmCameraComponent>().each([&](ecs::Entity e, SpringArmCameraComponent& arm) {
        if (found.is_valid()) return;
        const ecs::Entity resolved = resolve_spring_arm_target(world, arm);
        if (resolved == target || (!target_name.empty() && arm.target_name == target_name)) {
            found = e;
        }
    });
    return found;
}

bool try_fit_entity_capsule(ecs::World& world, ecs::Entity entity, CharacterControllerComponent& cc) {
    math::Vec3 scale = math::Vec3::one();
    if (const auto* tf = world.try_get<TransformComponent>(entity)) {
        scale = tf->local.scale;
    }
    if (const auto* bc = world.try_get<BoundsComponent>(entity); bc && bc->local_bounds.is_valid()) {
        return fit_capsule_to_bounds(cc, bc->local_bounds, scale);
    }
    if (const auto* anim = world.try_get<AnimatorComponent>(entity); anim && anim->asset && anim->asset->bounds.is_valid()) {
        return fit_capsule_to_bounds(cc, anim->asset->bounds, scale);
    }
    return false;
}

void ensure_spring_arm_for_character(Scene& scene, ecs::Entity hero_e) {
    auto& world = scene.world();
    const std::string hero_name = entity_display_name(world, hero_e);

    // 优先复用已有且未绑定或已绑定的弹簧臂相机
    ecs::Entity existing_arm = find_spring_arm_for_target(world, hero_e, hero_name);
    if (!existing_arm.is_valid()) {
        world.view<SpringArmCameraComponent>().each([&](ecs::Entity e, SpringArmCameraComponent& arm) {
            if (!existing_arm.is_valid() && !resolve_spring_arm_target(world, arm).is_valid()) {
                existing_arm = e;
            }
        });
    }

    if (existing_arm.is_valid()) {
        auto& arm = world.get<SpringArmCameraComponent>(existing_arm);
        arm.target_entity = hero_e;
        arm.target_name = hero_name;
        make_camera_primary(world, existing_arm);
        if (auto* cam_tf = world.try_get<TransformComponent>(existing_arm)) {
            (void)preview_spring_arm_camera(world, *cam_tf, arm);
        }
        scene.update_transforms();
        return;
    }

    const ecs::Entity cam_e = scene.spawn("弹簧臂主相机 (SpringArm Camera)")
                                  .with_position({0.0f, 2.8f, 6.0f})
                                  .with_camera({.fov_y_deg = 58.0f, .near_plane = 0.1f, .far_plane = 200.0f, .primary = true})
                                  .entity();
    SpringArmCameraComponent arm{
        .target_entity = hero_e,
        .target_name = hero_name,
        .target_offset = {0.0f, 1.45f, 0.0f},
        .shoulder_offset = {0.42f, 0.12f, 0.0f},
        .yaw_deg = 0.0f,
        .pitch_deg = -15.0f,
        .arm_length = 4.4f,
        .probe_radius = 0.25f,
    };
    auto& cam_tf = world.get<TransformComponent>(cam_e);
    (void)preview_spring_arm_camera(world, cam_tf, arm);
    world.emplace<SpringArmCameraComponent>(cam_e, std::move(arm));
    make_camera_primary(world, cam_e);
    scene.update_transforms();
}

void draw_animator_panel(ui::UiContext& ui, AnimatorComponent& anim) {
    if (!ui.collapsing_header("AnimatorComponent", true)) {
        return;
    }
    const usize bone_cnt = anim.asset ? anim.asset->skeleton.joints.size() : 0u;
    const usize clip_cnt = anim.asset ? anim.asset->clips.size() : 0u;
    ui.label(std::format("骨骼: {} | 动作: {}", bone_cnt, clip_cnt), {0.62f, 0.78f, 0.92f, 1.0f});

    ui.checkbox("播放动画", anim.playing);
    ui.same_line();
    ui.checkbox("循环", anim.looping);
    ui.slider_float("播放速度", anim.speed, 0.1f, 3.0f);

    if (anim.asset && !anim.asset->clips.empty()) {
        anim.clip_index = std::min(anim.clip_index, clip_cnt - 1u);
        const f32 cur_dur = std::max(anim.asset->clips[anim.clip_index].duration, 0.01f);
        if (ui.slider_float("时间进度 (s)", anim.time_sec, 0.0f, cur_dur)) {
            const bool was_playing = anim.playing;
            anim.playing = false;
            advance_animator(anim, 0.0f);
            anim.playing = was_playing;
        }

        if (clip_cnt <= 6u) {
            ui.label("交叉切换动作 (0.3s Crossfade):", {0.62f, 0.72f, 0.84f, 1.0f});
            for (usize i = 0; i < clip_cnt; ++i) {
                if (i > 0) ui.same_line();
                const bool active = (anim.clip_index == i);
                if (active) ui.push_button_colors({0.20f, 0.50f, 0.80f, 1.0f}, {0.26f, 0.60f, 0.90f, 1.0f}, {0.16f, 0.42f, 0.70f, 1.0f});
                if (ui.button(anim.asset->clips[i].name)) {
                    anim.crossfade_to(i, 0.3f);
                    advance_animator(anim, 0.0f);
                }
                if (active) ui.pop_button_colors();
            }
        } else {
            const auto& cur_clip = anim.asset->clips[anim.clip_index];
            ui.label(std::format("当前 [{}/{}]: {} ({:.2f}s)",
                                 anim.clip_index + 1u, clip_cnt, cur_clip.name, cur_clip.duration),
                     {0.46f, 0.88f, 0.72f, 1.0f});
            if (ui.button("◀ 上一个")) {
                const usize prev = (anim.clip_index + clip_cnt - 1u) % clip_cnt;
                anim.crossfade_to(prev, 0.25f);
                advance_animator(anim, 0.0f);
            }
            ui.same_line();
            if (ui.button("▶ 下一个")) {
                const usize next = (anim.clip_index + 1u) % clip_cnt;
                anim.crossfade_to(next, 0.25f);
                advance_animator(anim, 0.0f);
            }
            static std::string s_clip_filter{};
            ui.text_input("动作筛选", s_clip_filter);
            const std::string filter_lower = to_lower_copy_ascii(s_clip_filter);
            if (ui.begin_child("anim_clip_list", {0.0f, 150.0f}, true)) {
                for (usize i = 0; i < clip_cnt; ++i) {
                    const auto& cname = anim.asset->clips[i].name;
                    if (!filter_lower.empty() && to_lower_copy_ascii(cname).find(filter_lower) == std::string::npos) {
                        continue;
                    }
                    const bool active = (anim.clip_index == i);
                    ui.push_id(static_cast<i32>(i));
                    if (active) ui.push_button_colors({0.20f, 0.50f, 0.80f, 1.0f}, {0.26f, 0.60f, 0.90f, 1.0f}, {0.16f, 0.42f, 0.70f, 1.0f});
                    if (ui.button(std::format("[{:03}] {} ({:.2f}s)", i, cname, anim.asset->clips[i].duration), {-1.0f, 0.0f})) {
                        anim.crossfade_to(i, 0.25f);
                        advance_animator(anim, 0.0f);
                    }
                    if (active) ui.pop_button_colors();
                    ui.pop_id();
                }
                ui.end_child();
            }
        }
    }
    if (anim.state_machine.active) {
        ui.label(std::format("状态机当前状态: {}", anim.state_machine.current_state_name()),
                 {0.46f, 0.88f, 0.72f, 1.0f});
        if (anim.state_machine.bool_params.contains("alert")) {
            bool alert = anim.state_machine.get_bool("alert");
            if (ui.toggle_switch("警戒状态 (alert)", alert)) {
                anim.state_machine.set_bool("alert", alert);
            }
        }
        if (anim.state_machine.float_params.contains("speed") || anim.state_machine.bool_params.contains("grounded")) {
            ui.label(std::format("移动状态参数: speed={:.2f} | grounded={} | falling={}",
                                 anim.state_machine.get_float("speed"),
                                 anim.state_machine.get_bool("grounded") ? "是" : "否",
                                 anim.state_machine.get_bool("falling") ? "是" : "否"),
                     {0.62f, 0.84f, 0.76f, 1.0f});
        }
    }
    if (anim.blending) {
        ui.label(std::format("混合进度: {:.0f}%",
                             math::saturate(anim.blend_elapsed / std::max(anim.blend_duration, 1e-4f)) * 100.0f));
    } else {
        ui.label(anim.playing ? "播放状态: 播放中" : "播放状态: 已暂停",
                 {0.62f, 0.72f, 0.84f, 1.0f});
    }
    if (!anim.last_event_name.empty()) {
        ui.label(std::format("最近事件: {} (第 {} 次)", anim.last_event_name, anim.event_count),
                 {1.0f, 0.84f, 0.36f, 1.0f});
    } else {
        ui.label("最近事件: (无)", {0.56f, 0.64f, 0.74f, 1.0f});
    }

    ui.slider_float("轮廓背光强度", anim.rim_light_strength, 0.0f, 1.5f);
    if (ui.button("测试受击闪光")) {
        trigger_animator_hit_flash(anim);
    }

    if (anim.asset && !anim.asset->geometry().morph_targets.empty()) {
        if (ui.collapsing_header(std::format("面部表情与自动眨眼 ({} 通道)", anim.asset->geometry().morph_targets.size()), false)) {
            bool changed = false;
            ui.checkbox("自动眨眼", anim.facial.auto_blink);
            ui.same_line();
            ui.checkbox("战斗情绪联动", anim.facial.auto_combat_expression);
            ui.label(std::format("眨眼权重: {:.2f}", anim.facial.current_blink_weight), {0.62f, 0.82f, 0.92f, 1.0f});
            auto preset_btn = [&](const char* lbl, FacialPreset p, bool same) {
                if (ui.tool_button(lbl, anim.facial.active_preset == p)) {
                    set_facial_preset(anim.facial, p, 0.0f);
                    changed = true;
                }
                if (same) ui.same_line(0.0f, 3.0f);
            };
            preset_btn("平静", FacialPreset::Neutral, true);
            preset_btn("微笑", FacialPreset::Happy, true);
            preset_btn("愤怒", FacialPreset::Angry, true);
            preset_btn("惊讶", FacialPreset::Surprised, false);
            preset_btn("痛苦", FacialPreset::Pain, true);
            preset_btn("专注", FacialPreset::Focused, true);
            preset_btn("疲惫", FacialPreset::Exhausted, false);
            bool manual = false;
            manual |= ui.slider_float("微笑 (Smile)", anim.facial.smile, 0.0f, 1.0f);
            manual |= ui.slider_float("张嘴 (JawOpen)", anim.facial.jaw_open, 0.0f, 1.0f);
            manual |= ui.slider_float("抬眉 (BrowUp)", anim.facial.brow_up, 0.0f, 1.0f);
            manual |= ui.slider_float("皱眉 (BrowDown)", anim.facial.brow_down, 0.0f, 1.0f);
            manual |= ui.slider_float("眯眼 (Squint)", anim.facial.squint, 0.0f, 1.0f);
            if (manual) anim.facial.use_preset_smoothing = false;
            if (changed || manual) {
                update_facial_morphs(anim, 0.0f);
            }
        }
    }
    if (ui.collapsing_header("注视 IK (Look-At)", false)) {
        ui.checkbox("启用注视 IK", anim.look_at_ik.enabled);
        ui.slider_float("注视权重", anim.look_at_ik.weight, 0.0f, 1.0f);
        ui.drag_float3("注视目标", anim.look_at_ik.target_world, 0.05f);
        ui.slider_float("最大偏航角 (度)", anim.look_at_ik.max_yaw_deg, 10.0f, 80.0f);
        ui.slider_float("最大俯仰角 (度)", anim.look_at_ik.max_pitch_deg, 10.0f, 60.0f);
    }
    if (ui.collapsing_header("足部贴地 IK (Foot IK)", false)) {
        ui.checkbox("启用足部 IK", anim.foot_ik.enabled);
        ui.slider_float("贴地权重", anim.foot_ik.weight, 0.0f, 1.0f);
        ui.slider_float("最大骨盆下沉 (m)", anim.foot_ik.max_pelvis_drop, 0.05f, 0.60f);
        ui.label(std::format("左脚着地: {} | 右脚着地: {} | 骨盆偏移: {:.3f}m",
                             anim.foot_ik.left_grounded ? "是" : "否",
                             anim.foot_ik.right_grounded ? "是" : "否",
                             anim.foot_ik.smoothed_pelvis_offset),
                 {0.62f, 0.84f, 0.76f, 1.0f});
    }
    if (!anim.springs.empty() || !anim.spring_colliders.empty()) {
        if (ui.collapsing_header(
                std::format("弹簧物理与碰撞体 ({} 骨链 / {} 胶囊)", anim.springs.size(), anim.spring_colliders.size()),
                false)) {
            ui.checkbox("启用弹簧物理", anim.spring_config.enabled);
            ui.checkbox("绘制物理骨链", anim.spring_config.debug_draw_springs);
            ui.same_line();
            ui.checkbox("绘制碰撞胶囊", anim.spring_config.debug_draw_colliders);
            ui.slider_float("刚度倍率 (Stiffness)", anim.spring_config.stiffness_scale, 0.1f, 3.0f);
            ui.slider_float("阻尼倍率 (Damping)", anim.spring_config.damping_scale, 0.2f, 3.0f);
            ui.slider_float("跟随倍率 (Follow)", anim.spring_config.follow_scale, 0.0f, 1.5f);
            ui.slider_float("最大摆角倍率", anim.spring_config.max_angle_scale, 0.2f, 2.0f);
            ui.slider_float("胶囊半径缩放", anim.spring_config.collider_radius_scale, 0.5f, 1.8f);
            if (ui.button("均衡")) apply_spring_material_preset(anim.spring_config, SpringMaterialPreset::Balanced);
            ui.same_line(0.0f, 3.0f);
            if (ui.button("柔顺长发")) apply_spring_material_preset(anim.spring_config, SpringMaterialPreset::SilkyHair);
            ui.same_line(0.0f, 3.0f);
            if (ui.button("厚重披风")) apply_spring_material_preset(anim.spring_config, SpringMaterialPreset::HeavyCloth);
            ui.same_line(0.0f, 3.0f);
            if (ui.button("轻盈丝带")) apply_spring_material_preset(anim.spring_config, SpringMaterialPreset::LightRibbon);
            ui.same_line(0.0f, 3.0f);
            if (ui.button("水下飘动")) apply_spring_material_preset(anim.spring_config, SpringMaterialPreset::Underwater);
            ui.drag_float3("环境风 (m/s)", anim.spring_config.wind_world, 0.1f, -20.0f, 20.0f);
            ui.slider_float("阵风湍流", anim.spring_config.wind_turbulence, 0.0f, 1.5f);
            ui.slider_float("阵风频率 (Hz)", anim.spring_config.wind_frequency, 0.2f, 6.0f);
            ui.slider_float("头发风敏度", anim.spring_config.hair_wind_scale, 0.0f, 3.0f);
            ui.slider_float("衣物风敏度", anim.spring_config.cloth_wind_scale, 0.0f, 3.0f);
            ui.slider_float("迎风惯性倍率", anim.spring_config.motion_inertia_scale, 0.0f, 2.0f);
            ui.checkbox("地板防穿插", anim.spring_config.enable_floor_collision);
            if (anim.spring_config.enable_floor_collision) {
                ui.slider_float("地板局部高度 (m)", anim.spring_config.floor_height_local, -0.5f, 0.5f);
            }
            ui.checkbox("水下飘动模式", anim.spring_config.underwater_mode);
            if (anim.spring_config.underwater_mode) {
                ui.slider_float("水下浮力", anim.spring_config.underwater_buoyancy, 0.0f, 8.0f);
                ui.slider_float("水下流体阻尼", anim.spring_config.underwater_drag_scale, 1.0f, 5.0f);
            }
            if (ui.button("注入冲击测试")) {
                add_spring_impulse(anim, math::Mat4::identity(), {12.0f, 0.0f, 0.0f});
            }
            ui.same_line(0.0f, 6.0f);
            if (ui.button("重置物理参数")) {
                apply_spring_material_preset(anim.spring_config, SpringMaterialPreset::Balanced);
                anim.spring_config.wind_world = math::Vec3::zero();
            }
        }
    }
}

void draw_bone_socket_panel(ui::UiContext& ui, Scene& scene, ecs::Entity selected_entity) {
    auto& world = scene.world();
    auto* bs = world.try_get<BoneSocketComponent>(selected_entity);
    if (!bs) return;

    ui.push_id("BoneSocketComponent");
    if (!ui.collapsing_header("BoneSocketComponent", true)) {
        ui.pop_id();
        return;
    }

    ui.checkbox("启用挂点 (enabled)", bs->enabled);
    ui.same_line();
    ui.checkbox("跟随旋转 (follow_rotation)", bs->follow_rotation);
    constexpr const char* sets[]{"常显", "双刀", "巨剑"};
    if (ui.begin_combo("武器挂点", sets[std::clamp(bs->weapon_set, 0, 2)])) {
        for (int i = 0; i < 3; ++i) {
            if (ui.selectable(sets[i], bs->weapon_set == i)) {
                bs->weapon_set = i;
                if (!i) {
                    if (auto* mesh = world.try_get<MeshRendererComponent>(selected_entity)) mesh->visible = true;
                }
            }
        }
        ui.end_combo();
    }

    // 同步解析当前目标实体
    ecs::Entity target_e = ecs::Entity::invalid();
    if (bs->target_entity.is_valid() && world.alive(bs->target_entity)) {
        if (bs->target_name.empty()) {
            target_e = bs->target_entity;
        } else if (const auto* nc = world.try_get<NameComponent>(bs->target_entity); nc && nc->name == bs->target_name) {
            target_e = bs->target_entity;
        }
    }
    if (!target_e.is_valid() && !bs->target_name.empty()) {
        target_e = scene.find_by_name(bs->target_name);
    }

    const std::string target_preview = target_e.is_valid()
                                           ? entity_display_name(world, target_e)
                                           : (bs->target_name.empty() ? "(未绑定)" : std::format("{} [未找到]", bs->target_name));
    if (ui.begin_combo("目标骨骼实体", target_preview)) {
        if (ui.selectable("(无)", !target_e.is_valid())) {
            bs->target_entity = ecs::Entity::invalid();
            bs->target_name.clear();
        }
        world.view<AnimatorComponent>().each([&](ecs::Entity e, const AnimatorComponent&) {
            if (e == selected_entity) return;
            const std::string name = entity_display_name(world, e);
            ui.push_id(static_cast<i32>(e.index()));
            if (ui.selectable(std::format("[骨骼] {}", name), e == target_e)) {
                bs->target_entity = e;
                bs->target_name = name;
                target_e = e;
            }
            ui.pop_id();
        });
        ui.end_combo();
    }

    std::string tname = bs->target_name;
    if (ui.text_input("目标名称 (target_name)", tname)) {
        bs->target_name = std::move(tname);
        bs->target_entity = ecs::Entity::invalid();
    }

    const auto* target_anim = target_e.is_valid() ? world.try_get<AnimatorComponent>(target_e) : nullptr;
    if (target_anim && target_anim->asset && !target_anim->asset->skeleton.joints.empty()) {
        const auto& joints = target_anim->asset->skeleton.joints;
        static std::string s_bone_filter{};
        if (ui.begin_combo("挂点骨骼 (bone_name)", bs->bone_name.empty() ? "(请选择)" : bs->bone_name)) {
            ui.text_input("筛选骨骼", s_bone_filter);
            const std::string fl = to_lower_copy_ascii(s_bone_filter);
            for (usize i = 0; i < joints.size(); ++i) {
                const auto& jn = joints[i].name;
                if (!fl.empty() && to_lower_copy_ascii(jn).find(fl) == std::string::npos) {
                    continue;
                }
                ui.push_id(static_cast<i32>(i));
                if (ui.selectable(jn, jn == bs->bone_name)) {
                    bs->bone_name = jn;
                }
                ui.pop_id();
            }
            ui.end_combo();
        }
        if (ui.button("自动识别右手骨骼")) {
            bs->bone_name = resolve_socket_bone_name(*target_anim->asset);
        }
        ui.same_line();
        if (ui.button("自动识别左手骨骼")) {
            bs->bone_name = resolve_left_socket_bone_name(*target_anim->asset);
        }
    } else {
        std::string bn = bs->bone_name;
        if (ui.text_input("骨骼名称 (bone_name)", bn)) {
            bs->bone_name = std::move(bn);
        }
    }

    ui.drag_float3("局部偏移 (local_offset)", bs->local_offset, 0.02f, -10.0f, 10.0f);
    ui.drag_float3("局部旋转° (local_euler_deg)", bs->local_euler_deg, 1.0f, -180.0f, 180.0f);
    ui.pop_id();
}

void draw_locomotion_clip_slot(
    ui::UiContext& ui,
    std::string_view label,
    std::string& override_name,
    std::string_view auto_name,
    const SkeletonAsset& asset,
    std::string& shared_filter,
    bool& changed) {
    const auto bound = find_clip_index(asset, override_name);
    const std::string preview = override_name.empty()
                                    ? std::format("[自动] {}", auto_name)
                                    : (bound ? asset.clips[*bound].name : override_name);
    ui.push_id(label);
    if (ui.begin_combo(label, preview)) {
        if (ui.selectable(std::format("[自动] {}", auto_name), override_name.empty())) {
            override_name.clear();
            changed = true;
        }
        ui.text_input("搜索动作", shared_filter);
        const std::string fl = to_lower_copy_ascii(shared_filter);
        for (usize i = 0; i < asset.clips.size(); ++i) {
            const auto& cname = asset.clips[i].name;
            if (!fl.empty() && to_lower_copy_ascii(cname).find(fl) == std::string::npos) {
                continue;
            }
            ui.push_id(static_cast<i32>(i));
            if (ui.selectable(std::format("[{:03}] {}", i, cname), bound == i)) {
                override_name = clip_stable_id(asset.clips[i]);
                changed = true;
            }
            ui.pop_id();
        }
        ui.end_combo();
    }
    ui.pop_id();
}

void draw_character_controller_panel(ui::UiContext& ui, Scene& scene, ecs::Entity selected_entity) {
    auto& world = scene.world();
    auto* cc = world.try_get<CharacterControllerComponent>(selected_entity);
    if (!cc) return;

    ui.push_id("CharacterControllerComponent");
    if (!ui.collapsing_header("CharacterControllerComponent", true)) {
        ui.pop_id();
        return;
    }

    ui.label(std::format("接地: {} | 水平速度: {:.2f} m/s | 滞空: {:.2f}s | 碰撞: {}",
                         cc->grounded ? "是" : "否", cc->horizontal_speed, cc->air_time, cc->collision_count),
             {0.62f, 0.84f, 0.72f, 1.0f});
    ui.label(std::format("跳跃理论: {:.2f} m / {:.3f} s | 上次实测: {:.2f} m / {:.3f} s",
                         cc->theoretical_jump_height(), cc->theoretical_air_time(),
                         cc->last_jump_peak_height, cc->last_air_duration),
             {0.58f, 0.80f, 0.96f, 1.0f});
    ui.label(std::format("坡度: {:.1f}° | 侧倾: {:.1f}° | 落地冲击: {:.2f}{}",
                         cc->current_slope_deg, math::to_degrees(cc->current_lean_rad),
                         cc->landing_impact, cc->is_pivoting ? " [折返]" : ""),
             {0.72f, 0.78f, 0.88f, 1.0f});

    // 控制模式切换与预设应用
    const bool is_wow = (cc->control_mode == CharacterControlMode::WowMmo);
    if (is_wow) ui.push_button_colors({0.20f, 0.50f, 0.80f, 1.0f}, {0.26f, 0.60f, 0.90f, 1.0f}, {0.16f, 0.42f, 0.70f, 1.0f});
    if (ui.button("魔兽世界模式 (WoW)")) {
        apply_wow_character_preset(*cc);
    }
    if (is_wow) ui.pop_button_colors();
    ui.same_line();
    if (!is_wow) ui.push_button_colors({0.20f, 0.50f, 0.80f, 1.0f}, {0.26f, 0.60f, 0.90f, 1.0f}, {0.16f, 0.42f, 0.70f, 1.0f});
    if (ui.button("自由动作模式")) {
        apply_action_character_preset(*cc);
    }
    if (!is_wow) ui.pop_button_colors();

    ui.checkbox("启用控制器", cc->enabled);
    ui.same_line();
    ui.checkbox("接收输入", cc->accept_input);
    ui.checkbox("默认奔跑", cc->default_run);
    ui.same_line();
    ui.checkbox("步行开关", cc->walk_toggle);
    ui.checkbox("起跳惯性锁定", cc->lock_air_momentum);
    ui.same_line();
    ui.checkbox("驱动动画", cc->drive_animator);
    if (!is_wow) {
        ui.checkbox("相机相对移动", cc->camera_relative_movement);
    }

    auto* anim = world.try_get<AnimatorComponent>(selected_entity);
    auto sync_char_rot = [&]() {
        if (auto* tf = world.try_get<TransformComponent>(selected_entity)) {
            apply_character_rotation(*tf, *cc);
            scene.update_transforms();
        }
    };
    if (ui.slider_float("模型偏航修正°", cc->model_yaw_offset_deg, -180.0f, 180.0f)) {
        sync_char_rot();
    }
    if (anim && anim->asset) {
        ui.same_line();
        if (ui.button("自动检测朝向")) {
            cc->model_yaw_offset_deg = estimate_model_yaw_offset_deg(*anim->asset);
            sync_char_rot();
        }
    }

    if (ui.collapsing_header("移动手感参数", false)) {
        ui.slider_float("步行速度", cc->walk_speed, 0.0f, 20.0f);
        ui.slider_float("奔跑速度", cc->run_speed, 0.0f, 25.0f);
        ui.slider_float("冲刺速度", cc->sprint_speed, 1.0f, 30.0f);
        ui.slider_float("倒退速度", cc->backward_speed, 0.0f, 15.0f);
        ui.slider_float("平移速度", cc->strafe_speed, 0.0f, 25.0f);
        ui.checkbox("转弯侧倾", cc->enable_turn_lean);
        if (cc->enable_turn_lean) {
            ui.slider_float("最大侧倾角°", cc->max_lean_angle_deg, 0.0f, 25.0f);
            ui.slider_float("侧倾平滑速度", cc->lean_smooth_speed, 1.0f, 25.0f);
        }
        ui.slider_float("重落地阈值 (m/s)", cc->hard_land_speed_threshold, 4.0f, 30.0f);
        ui.slider_float("加速度", cc->acceleration, 1.0f, 120.0f);
        ui.slider_float("减速度", cc->deceleration, 1.0f, 120.0f);
        ui.slider_float("空中控制率", cc->air_control, 0.0f, 1.0f);
        ui.slider_float("跳跃初速", cc->jump_speed, 0.0f, 20.0f);
        ui.slider_float("重力倍率", cc->gravity_scale, 0.2f, 4.0f);
        ui.slider_float("土狼时间 (s)", cc->coyote_time_sec, 0.0f, 0.4f);
        ui.slider_float("跳跃缓冲 (s)", cc->jump_buffer_sec, 0.0f, 0.4f);
        ui.slider_float("键盘转向速度 (°/s)", cc->key_turn_speed_deg, 30.0f, 360.0f);
        ui.slider_float("动作转向速度 (rad/s)", cc->turn_speed_rad, 0.5f, 30.0f);
    }

    if (ui.collapsing_header("胶囊体与地形", false)) {
        ui.slider_float("胶囊半径", cc->capsule_radius, 0.05f, 2.0f);
        ui.slider_float("胶囊半高", cc->capsule_half_height, 0.1f, 4.0f);
        ui.slider_float("最大坡度 cos", cc->max_slope_cos, 0.1f, 0.99f);
        ui.slider_float("自动上台阶高度 (m)", cc->step_height, 0.0f, 1.0f);
        ui.checkbox("下坡贴地吸附", cc->enable_slope_snap);
        if (cc->enable_slope_snap) {
            ui.slider_float("贴地吸附距离 (m)", cc->slope_snap_distance, 0.05f, 1.0f);
        }
        if (ui.button("按模型包围盒适配胶囊体")) {
            (void)try_fit_entity_capsule(world, selected_entity, *cc);
        }
    }
    if (ui.collapsing_header("无缝大世界 (游泳 / 飞行)", false)) {
        const char* mname = "陆行";
        if (cc->movement_mode == MovementMode::Swimming) mname = "游泳/潜水";
        else if (cc->movement_mode == MovementMode::Flying) mname = "自由飞行";
        ui.label(std::format("当前形态: {} | 氧气: {:.1f}/{:.0f}s", mname, cc->breath_remaining_sec, cc->max_breath_sec),
                 {0.62f, 0.86f, 1.0f, 1.0f});
        ui.checkbox("允许自由飞行 (G)", cc->can_fly);
        ui.same_line();
        if (ui.button(cc->movement_mode == MovementMode::Flying ? "降落" : "起飞")) {
            cc->flight_toggle_requested = true;
        }
        ui.slider_float("游泳速度", cc->swim_speed, 1.0f, 15.0f);
        ui.slider_float("飞行速度", cc->fly_speed, 5.0f, 60.0f);
        ui.slider_float("飞行垂直速度", cc->fly_vertical_speed, 2.0f, 35.0f);
        ui.slider_float("入水游泳深度 (m)", cc->swim_enter_depth, 0.3f, 2.5f);
    }
    if (ui.collapsing_header("动画状态机配置", true)) {
        bool need_rebuild = false;
        if (ui.slider_float("步行阈值 (m/s)", cc->walk_threshold, 0.05f, 5.0f)) {
            need_rebuild = true;
        }
        if (ui.slider_float("奔跑阈值 (m/s)", cc->run_threshold, 0.5f, 12.0f)) {
            need_rebuild = true;
        }
        if (anim && anim->asset && !anim->asset->clips.empty()) {
            const auto auto_binds = resolve_locomotion_clips(*anim->asset);
            auto clip_name_at = [&](usize idx) -> std::string_view {
                return idx < anim->asset->clips.size() ? anim->asset->clips[idx].name : std::string_view{"(无)"};
            };
            static std::string s_loco_filter{};
            draw_locomotion_clip_slot(ui, "待机 (Idle)", cc->idle_clip_name, clip_name_at(auto_binds.idle_clip), *anim->asset, s_loco_filter, need_rebuild);
            draw_locomotion_clip_slot(ui, "步行 (Walk)", cc->walk_clip_name, clip_name_at(auto_binds.walk_clip), *anim->asset, s_loco_filter, need_rebuild);
            draw_locomotion_clip_slot(ui, "奔跑 (Run)", cc->run_clip_name, clip_name_at(auto_binds.run_clip), *anim->asset, s_loco_filter, need_rebuild);
            draw_locomotion_clip_slot(ui, "倒退 (WalkBack)", cc->backward_clip_name, clip_name_at(auto_binds.backward_clip), *anim->asset, s_loco_filter, need_rebuild);
            draw_locomotion_clip_slot(ui, "跳跃 (Jump)", cc->jump_clip_name, clip_name_at(auto_binds.jump_clip), *anim->asset, s_loco_filter, need_rebuild);
            draw_locomotion_clip_slot(ui, "攻击 (Attack)", cc->attack_clip_name, clip_name_at(auto_binds.attack_clip), *anim->asset, s_loco_filter, need_rebuild);
            if (ui.collapsing_header("游泳动作映射", true)) {
                draw_locomotion_clip_slot(ui, "原地踩水", cc->swim_idle_clip_name, clip_name_at(auto_binds.swim_idle_clip), *anim->asset, s_loco_filter, need_rebuild);
                draw_locomotion_clip_slot(ui, "向前游泳", cc->swim_clip_name, clip_name_at(auto_binds.swim_clip), *anim->asset, s_loco_filter, need_rebuild);
                draw_locomotion_clip_slot(ui, "向后游泳", cc->swim_back_clip_name, clip_name_at(auto_binds.swim_back_clip), *anim->asset, s_loco_filter, need_rebuild);
                draw_locomotion_clip_slot(ui, "向左游泳", cc->swim_left_clip_name, clip_name_at(auto_binds.swim_left_clip), *anim->asset, s_loco_filter, need_rebuild);
                draw_locomotion_clip_slot(ui, "向右游泳", cc->swim_right_clip_name, clip_name_at(auto_binds.swim_right_clip), *anim->asset, s_loco_filter, need_rebuild);
            }
            if (ui.collapsing_header("三段跳与战斗动作映射", false)) {
                draw_locomotion_clip_slot(ui, "起跳 (JumpStart)", cc->jump_start_clip_name,
                                          auto_binds.has_jump_start ? clip_name_at(auto_binds.jump_start_clip) : std::string_view{"(未匹配)"},
                                          *anim->asset, s_loco_filter, need_rebuild);
                draw_locomotion_clip_slot(ui, "落地 (JumpEnd)", cc->jump_end_clip_name,
                                          auto_binds.has_jump_end ? clip_name_at(auto_binds.jump_end_clip) : std::string_view{"(未匹配)"},
                                          *anim->asset, s_loco_filter, need_rebuild);
                draw_locomotion_clip_slot(ui, "施法 (Cast)", cc->cast_clip_name,
                                          auto_binds.has_cast ? clip_name_at(auto_binds.cast_clip) : std::string_view{"(回退Attack)"},
                                          *anim->asset, s_loco_filter, need_rebuild);
                draw_locomotion_clip_slot(ui, "受击 (Hit)", cc->hit_clip_name,
                                          auto_binds.has_hit ? clip_name_at(auto_binds.hit_clip) : std::string_view{"(回退Idle)"},
                                          *anim->asset, s_loco_filter, need_rebuild);
                draw_locomotion_clip_slot(ui, "死亡 (Death)", cc->death_clip_name,
                                          auto_binds.has_death ? clip_name_at(auto_binds.death_clip) : std::string_view{"(回退Idle)"},
                                          *anim->asset, s_loco_filter, need_rebuild);
            }

            if (ui.button("重置为自动匹配")) {
                cc->idle_clip_name.clear();
                cc->walk_clip_name.clear();
                cc->run_clip_name.clear();
                cc->backward_clip_name.clear();
                cc->swim_idle_clip_name.clear();
                cc->swim_clip_name.clear();
                cc->swim_back_clip_name.clear();
                cc->swim_left_clip_name.clear();
                cc->swim_right_clip_name.clear();
                cc->jump_clip_name.clear();
                cc->jump_start_clip_name.clear();
                cc->jump_end_clip_name.clear();
                cc->attack_clip_name.clear();
                cc->cast_clip_name.clear();
                cc->hit_clip_name.clear();
                cc->death_clip_name.clear();
                need_rebuild = true;
            }
            ui.same_line();
            if (ui.button("立即应用状态机") || need_rebuild) {
                apply_character_locomotion(*anim, *cc);
            }
        } else {
            if (!anim) {
                ui.label("当前实体没有动画组件。请选中带骨骼动画的根实体。", {0.98f, 0.80f, 0.34f, 1.0f});
                ui.label("静态模型需先绑定骨骼和蒙皮权重，再重新导入。", {0.98f, 0.80f, 0.34f, 1.0f});
            } else if (!anim->asset) {
                ui.label("骨骼资源未加载，请检查模型路径和导入日志。", {0.98f, 0.80f, 0.34f, 1.0f});
            } else {
                ui.label("骨骼资源没有动作剪辑，请检查动画导出设置。", {0.98f, 0.80f, 0.34f, 1.0f});
            }
        }
    }

    // 配置自检与一键修复
    ui.separator();
    ui.label("配置自检:", {0.68f, 0.78f, 0.90f, 1.0f});
    bool all_ok = true;
    if (anim && anim->asset && cc->drive_animator && anim->state_machine.states.empty()) {
        all_ok = false;
        ui.label("⚠ 移动状态机尚未初始化", {1.0f, 0.80f, 0.32f, 1.0f});
        ui.same_line();
        if (ui.button("初始化状态机")) {
            apply_character_locomotion(*anim, *cc);
        }
    }
    if (anim && anim->asset) {
        const f32 suggested_yaw = estimate_model_yaw_offset_deg(*anim->asset);
        f32 yaw_diff = cc->model_yaw_offset_deg - suggested_yaw;
        while (yaw_diff > 180.0f) yaw_diff -= 360.0f;
        while (yaw_diff <= -180.0f) yaw_diff += 360.0f;
        if (std::abs(yaw_diff) > 5.0f) {
            all_ok = false;
            ui.label(std::format("⚠ 模型偏航修正建议 {:.0f}°（当前 {:.0f}°），否则移动会侧身/反向",
                                 suggested_yaw, cc->model_yaw_offset_deg),
                     {1.0f, 0.80f, 0.32f, 1.0f});
            ui.same_line();
            if (ui.button("一键修正朝向")) {
                cc->model_yaw_offset_deg = suggested_yaw;
                sync_char_rot();
            }
        }
    }
    if (!scene_has_static_ground(world)) {
        all_ok = false;
        ui.label("⚠ 场景内未检测到 Static 刚体地面，播放时角色会持续下坠", {1.0f, 0.48f, 0.34f, 1.0f});
    }
    const std::string self_name = entity_display_name(world, selected_entity);
    if (!find_spring_arm_for_target(world, selected_entity, self_name).is_valid()) {
        all_ok = false;
        ui.label("⚠ 尚未绑定弹簧臂第三人称相机", {1.0f, 0.80f, 0.32f, 1.0f});
        if (ui.button("一键创建/绑定第三人称相机")) {
            ensure_spring_arm_for_character(scene, selected_entity);
        }
    }
    if (all_ok) {
        ui.label("✓ 第三人称角色配置就绪", {0.36f, 0.92f, 0.56f, 1.0f});
    }
    ui.pop_id();
}

void draw_combatant_panel(ui::UiContext& ui, Scene& scene, ecs::Entity selected_entity) {
    auto& world = scene.world();
    auto* cb = world.try_get<CombatantComponent>(selected_entity);
    if (!cb) return;

    ui.push_id("CombatantComponent");
    if (!ui.collapsing_header("CombatantComponent", true)) {
        ui.pop_id();
        return;
    }

    const char* faction_name = "中立";
    switch (cb->faction) {
    case CombatFaction::Player: faction_name = "玩家"; break;
    case CombatFaction::Enemy: faction_name = "敌对"; break;
    case CombatFaction::Friendly: faction_name = "友善"; break;
    case CombatFaction::Neutral: faction_name = "中立"; break;
    }
    ui.label(std::format("阵营: {} | 状态: {} | 击杀: {} | 总伤害: {:.0f}",
                         faction_name,
                         cb->dead ? "阵亡" : (cb->in_combat ? "战斗中" : "脱战"),
                         cb->kills, cb->total_damage_dealt),
             cb->dead ? math::Color{1.0f, 0.36f, 0.32f, 1.0f} : math::Color{0.64f, 0.86f, 0.72f, 1.0f});

    ui.progress_bar(cb->hp_ratio(), std::format("HP {:.0f} / {:.0f}", cb->hp, cb->max_hp), 16.0f,
                    cb->faction == CombatFaction::Enemy ? math::Color{0.84f, 0.22f, 0.20f, 1.0f}
                                                        : math::Color{0.20f, 0.76f, 0.36f, 1.0f});
    ui.progress_bar(cb->resource_ratio(), std::format("能量 {:.0f} / {:.0f}", cb->resource, cb->max_resource), 14.0f,
                    {0.24f, 0.56f, 0.96f, 1.0f});

    if (ui.button("玩家阵营")) cb->faction = CombatFaction::Player;
    ui.same_line();
    if (ui.button("敌对阵营")) cb->faction = CombatFaction::Enemy;
    ui.same_line();
    if (ui.button("友善")) cb->faction = CombatFaction::Friendly;
    ui.same_line();
    if (ui.button("中立")) cb->faction = CombatFaction::Neutral;

    ui.slider_int("等级", cb->level, 1, 80);
    ui.slider_float("最大生命", cb->max_hp, 10.0f, 5000.0f);
    ui.slider_float("当前生命", cb->hp, 0.0f, std::max(cb->max_hp, 1.0f));
    ui.slider_float("护甲", cb->armor, 0.0f, 500.0f);
    ui.slider_float("暴击率", cb->crit_chance, 0.0f, 1.0f);
    ui.slider_float("姓名板高度", cb->nameplate_height, 0.5f, 5.0f);
    ui.checkbox("死亡自动复活", cb->allow_respawn);
    if (cb->allow_respawn) {
        ui.slider_float("复活延迟 (s)", cb->respawn_delay_sec, 0.5f, 30.0f);
    }

    if (ui.button("装填默认 WoW 技能")) {
        cb->skills = make_default_wow_skills();
    }
    ui.same_line();
    if (ui.button("满血复活")) {
        cb->dead = false;
        cb->death_timer = 0.0f;
        cb->hp = cb->max_hp;
        cb->resource = cb->max_resource;
        if (auto* anim = world.try_get<AnimatorComponent>(selected_entity)) {
            anim->state_machine.set_bool("dead", false);
        }
    }
    ui.label(std::format("已装配技能: {} 个 | 当前锁定: {}",
                         cb->skills.size(),
                         cb->target_name.empty() ? "(无)" : cb->target_name),
             {0.62f, 0.78f, 0.92f, 1.0f});
    ui.pop_id();
}

void draw_combat_enemy_ai_panel(ui::UiContext& ui, Scene& scene, ecs::Entity selected_entity) {
    auto& world = scene.world();
    auto* ai = world.try_get<CombatEnemyAiComponent>(selected_entity);
    if (!ai) return;

    ui.push_id("CombatEnemyAiComponent");
    if (!ui.collapsing_header("CombatEnemyAiComponent", true)) {
        ui.pop_id();
        return;
    }

    const char* st_name = "巡逻";
    switch (ai->state) {
    case EnemyAiState::Patrol: st_name = "巡逻 (Patrol)"; break;
    case EnemyAiState::Alert: st_name = "警戒 (Alert)"; break;
    case EnemyAiState::Chase: st_name = "追击 (Chase)"; break;
    case EnemyAiState::Attack: st_name = "攻击 (Attack)"; break;
    case EnemyAiState::ReturnHome: st_name = "脱战回巢 (ReturnHome)"; break;
    case EnemyAiState::Dead: st_name = "已阵亡 (Dead)"; break;
    }
    ui.label(std::format("AI 状态: {} | 巡逻点: {}", st_name, ai->patrol_points.size()),
             {0.96f, 0.80f, 0.42f, 1.0f});
    ui.checkbox("启用敌怪 AI", ai->enabled);
    ui.slider_float("警戒半径 (m)", ai->aggro_radius, 1.0f, 35.0f);
    ui.slider_float("脱战半径 (m)", ai->leash_radius, 3.0f, 60.0f);
    ui.slider_float("攻击距离 (m)", ai->attack_range, 0.8f, 20.0f);
    ui.slider_float("巡逻速度", ai->patrol_speed, 0.5f, 10.0f);
    ui.slider_float("追击速度", ai->chase_speed, 1.0f, 15.0f);
    ui.slider_float("攻击间隔 (s)", ai->attack_interval, 0.4f, 6.0f);
    if (ui.button("将当前位置设为巡逻点")) {
        if (const auto* tf = world.try_get<TransformComponent>(selected_entity)) {
            ai->patrol_points.push_back(tf->local.position);
        }
    }
    ui.same_line();
    if (ui.button("清空巡逻点")) {
        ai->patrol_points.clear();
        ai->current_patrol_index = 0;
    }
    ui.pop_id();
}

void draw_inventory_panel(ui::UiContext& ui, Scene& scene, ecs::Entity selected_entity) {
    auto& world = scene.world();
    auto* inv = world.try_get<InventoryComponent>(selected_entity);
    if (!inv) return;

    ui.push_id("InventoryComponent");
    if (!ui.collapsing_header("InventoryComponent（RPG 背包与成长）", true)) {
        ui.pop_id();
        return;
    }

    static const ItemDatabase kDefaultDb = make_default_rpg_item_database();
    ui.label(std::format("Lv.{} | XP {}/{} | 金币 {} | 技能点 {} | 攻击力 +{:.1f}",
                         inv->level, inv->xp, inv->xp_to_next_level,
                         inv->gold, inv->skill_points, inv->attack_power),
             {0.96f, 0.88f, 0.56f, 1.0f});
    if (inv->consumable_cooldown_remaining > 0.01f) {
        ui.label(std::format("消耗品冷却: {:.1f}s", inv->consumable_cooldown_remaining),
                 {0.92f, 0.68f, 0.36f, 1.0f});
    }

    if (ui.button("+100 经验")) {
        (void)add_experience(world, selected_entity, 100u, kDefaultDb);
    }
    ui.same_line();
    if (ui.button("+ 生命药水")) {
        (void)inventory_add_item(*inv, kDefaultDb, "health_potion", 1u);
    }
    ui.same_line();
    if (ui.button("+ 铁剑")) {
        (void)inventory_add_item(*inv, kDefaultDb, "iron_blade", 1u);
    }

    ui.separator();
    ui.label("已穿戴装备:", {0.72f, 0.86f, 1.0f, 1.0f});
    constexpr std::array<EquipmentSlot, kEquipmentSlotCount> kSlots{
        EquipmentSlot::MainHand, EquipmentSlot::OffHand, EquipmentSlot::Head,
        EquipmentSlot::Chest, EquipmentSlot::Legs, EquipmentSlot::Boots, EquipmentSlot::Accessory,
    };
    for (usize i = 0; i < kSlots.size(); ++i) {
        const auto slot = kSlots[i];
        const auto& eq_id = inv->equipped_item(slot);
        if (eq_id.empty()) continue;
        const auto* def = kDefaultDb.find(eq_id);
        const std::string label = std::format("{}: {}", equipment_slot_name(slot), def ? def->display_name : eq_id);
        ui.label(label, def ? item_rarity_color(def->rarity) : math::Color::white());
        ui.same_line();
        ui.push_id(static_cast<i32>(i));
        if (ui.button("卸下")) {
            (void)unequip_item(world, selected_entity, slot, kDefaultDb);
        }
        ui.pop_id();
    }

    inv->ensure_slots();
    ui.separator();
    ui.label(std::format("背包格子 ({})", inv->capacity), {0.72f, 0.86f, 1.0f, 1.0f});
    for (usize i = 0; i < inv->slots.size(); ++i) {
        const auto& st = inv->slots[i];
        if (st.empty()) continue;
        const auto* def = kDefaultDb.find(st.item_id);
        ui.push_id(static_cast<i32>(100 + i));
        ui.label(std::format("[{}] {} x{}", i, def ? def->display_name : st.item_id, st.count),
                 def ? item_rarity_color(def->rarity) : math::Color::white());
        if (def && def->slot != EquipmentSlot::None) {
            ui.same_line();
            if (ui.button("穿戴")) {
                (void)equip_item_from_slot(world, selected_entity, i, kDefaultDb);
            }
        } else if (def && def->type == ItemType::Consumable) {
            ui.same_line();
            if (ui.button("使用")) {
                (void)use_consumable_from_slot(scene, selected_entity, i, kDefaultDb);
            }
        }
        ui.pop_id();
    }

    ui.pop_id();
}

void draw_loot_table_panel(ui::UiContext& ui, Scene& scene, ecs::Entity selected_entity) {
    auto& world = scene.world();
    auto* loot = world.try_get<LootTableComponent>(selected_entity);
    if (!loot) return;

    ui.push_id("LootTableComponent");
    if (!ui.collapsing_header("LootTableComponent（战利品掉落表）", true)) {
        ui.pop_id();
        return;
    }

    i32 xp = static_cast<i32>(loot->xp_reward);
    if (ui.slider_int("经验奖励", xp, 0, 2000)) {
        loot->xp_reward = static_cast<u32>(std::max(0, xp));
    }
    i32 gmin = static_cast<i32>(loot->gold_min);
    i32 gmax = static_cast<i32>(loot->gold_max);
    if (ui.slider_int("最小金币", gmin, 0, 1000)) {
        loot->gold_min = static_cast<u32>(std::max(0, gmin));
    }
    if (ui.slider_int("最大金币", gmax, 0, 1000)) {
        loot->gold_max = static_cast<u32>(std::max(gmin, gmax));
    }
    ui.label(std::format("掉落条目数: {}", loot->entries.size()), {0.72f, 0.80f, 0.90f, 1.0f});
    for (usize i = 0; i < loot->entries.size(); ++i) {
        const auto& en = loot->entries[i];
        ui.label(std::format("  - {} ({:.0f}%, {}-{})", en.item_id, en.drop_chance * 100.0f, en.min_count, en.max_count),
                 {0.84f, 0.88f, 0.94f, 1.0f});
    }
    ui.pop_id();
}

void draw_spring_arm_camera_panel(ui::UiContext& ui, Scene& scene, ecs::Entity selected_entity) {
    auto& world = scene.world();
    auto* arm = world.try_get<SpringArmCameraComponent>(selected_entity);
    if (!arm) return;

    ui.push_id("SpringArmCameraComponent");
    if (!ui.collapsing_header("SpringArmCameraComponent", true)) {
        ui.pop_id();
        return;
    }

    ui.label(std::format("当前臂长: {:.2f} m | 防穿墙: {}",
                         arm->current_arm_length, arm->collision_hit ? "已回缩" : "畅通"),
             arm->collision_hit ? math::Color{1.0f, 0.80f, 0.32f, 1.0f} : math::Color{0.62f, 0.80f, 0.94f, 1.0f});

    bool changed = false;
    changed |= ui.checkbox("启用弹簧臂", arm->enabled);
    ui.same_line();
    changed |= ui.checkbox("编辑态实时预览", arm->preview_in_editor);
    ui.checkbox("魔兽世界相机模式", arm->wow_camera_mode);
    ui.same_line();
    ui.checkbox("移动时自动回正", arm->auto_follow_behind);

    // 目标实体下拉选择（角色控制器置顶）
    ecs::Entity target_e = resolve_spring_arm_target(world, *arm);
    const std::string target_preview = target_e.is_valid()
                                           ? entity_display_name(world, target_e)
                                           : (arm->target_name.empty() ? "(未绑定)" : std::format("{} [未找到]", arm->target_name));
    if (ui.begin_combo("跟随目标", target_preview)) {
        if (ui.selectable("(无)", !target_e.is_valid())) {
            arm->target_entity = ecs::Entity::invalid();
            arm->target_name.clear();
            target_e = ecs::Entity::invalid();
        }
        world.view<TransformComponent>().each([&](ecs::Entity e, const TransformComponent&) {
            if (e == selected_entity || !world.has<CharacterControllerComponent>(e)) return;
            const std::string name = entity_display_name(world, e);
            ui.push_id(static_cast<i32>(e.index()));
            if (ui.selectable(std::format("[角色] {}", name), e == target_e)) {
                arm->target_entity = e;
                arm->target_name = name;
                target_e = e;
                changed = true;
            }
            ui.pop_id();
        });
        world.view<TransformComponent>().each([&](ecs::Entity e, const TransformComponent&) {
            if (e == selected_entity || world.has<CharacterControllerComponent>(e)) return;
            const std::string name = entity_display_name(world, e);
            ui.push_id(static_cast<i32>(e.index()));
            if (ui.selectable(name, e == target_e)) {
                arm->target_entity = e;
                arm->target_name = name;
                target_e = e;
                changed = true;
            }
            ui.pop_id();
        });
        ui.end_combo();
    }

    std::string tname = arm->target_name;
    if (ui.text_input("目标名称 (target_name)", tname)) {
        arm->target_name = std::move(tname);
        arm->target_entity = ecs::Entity::invalid();
        changed = true;
    }

    // 常用机位预设
    ui.label("视角预设:", {0.68f, 0.78f, 0.90f, 1.0f});
    if (ui.button("魔兽世界经典")) {
        apply_wow_camera_preset(*arm);
        changed = true;
    }
    ui.same_line();
    if (ui.button("标准背后")) {
        arm->target_offset = {0.0f, 1.45f, 0.0f};
        arm->shoulder_offset = {0.0f, 0.0f, 0.0f};
        arm->arm_length = 4.4f;
        arm->pitch_deg = -16.0f;
        changed = true;
    }
    ui.same_line();
    if (ui.button("右侧过肩")) {
        arm->target_offset = {0.0f, 1.50f, 0.0f};
        arm->shoulder_offset = {0.58f, 0.14f, 0.0f};
        arm->arm_length = 3.1f;
        arm->pitch_deg = -10.0f;
        changed = true;
    }
    ui.same_line();
    if (ui.button("远景广角")) {
        arm->target_offset = {0.0f, 1.60f, 0.0f};
        arm->shoulder_offset = {0.0f, 0.35f, 0.0f};
        arm->arm_length = 7.5f;
        arm->pitch_deg = -24.0f;
        changed = true;
    }

    if (ui.collapsing_header("机位与偏移", true)) {
        changed |= ui.drag_float3("目标枢轴偏移", arm->target_offset, 0.04f, -5.0f, 5.0f);
        changed |= ui.drag_float3("过肩偏移", arm->shoulder_offset, 0.02f, -3.0f, 3.0f);
        changed |= ui.slider_float("偏航角 (yaw°)", arm->yaw_deg, -180.0f, 180.0f);
        changed |= ui.slider_float("俯仰角 (pitch°)", arm->pitch_deg, -89.0f, 89.0f);
        ui.slider_float("最小俯仰角°", arm->min_pitch_deg, -89.0f, 0.0f);
        ui.slider_float("最大俯仰角°", arm->max_pitch_deg, 0.0f, 89.0f);
        changed |= ui.slider_float("臂长 (m)", arm->arm_length, 0.3f, 25.0f);
        ui.slider_float("最小臂长 (m)", arm->min_arm_length, 0.3f, 12.0f);
        ui.slider_float("最大臂长 (m)", arm->max_arm_length, 1.0f, 25.0f);
    }

    if (ui.collapsing_header("防穿墙与输入灵敏度", false)) {
        ui.slider_float("探针半径 (m)", arm->probe_radius, 0.05f, 2.0f);
        ui.slider_float("跟随刚度", arm->follow_stiffness, 1.0f, 40.0f);
        ui.slider_float("回缩速度", arm->retract_speed, 1.0f, 60.0f);
        ui.slider_float("恢复速度", arm->recover_speed, 1.0f, 30.0f);
        ui.slider_float("自动回正速度", arm->auto_follow_speed, 0.5f, 20.0f);
        ui.slider_float("缩放平滑速度", arm->zoom_smooth_speed, 2.0f, 30.0f);
        ui.slider_float("鼠标灵敏度", arm->mouse_sensitivity, 0.02f, 1.0f);
        ui.slider_float("手柄转速 (°/s)", arm->gamepad_look_speed_deg, 20.0f, 300.0f);
        ui.slider_float("滚轮缩放灵敏度", arm->zoom_sensitivity, 0.1f, 2.5f);
        ui.slider_float("防穿墙脱离缓冲 (s)", arm->min_collision_hold_sec, 0.0f, 0.5f);
        ui.checkbox("动态速度 FOV", arm->enable_dynamic_fov);
        if (arm->enable_dynamic_fov) {
            ui.slider_float("基础 FOV°", arm->base_fov_deg, 35.0f, 95.0f);
            ui.slider_float("冲刺 FOV 增量°", arm->sprint_fov_bonus_deg, 0.0f, 25.0f);
        }
        ui.checkbox("接收视角输入", arm->accept_input);
        ui.same_line();
        ui.checkbox("同步目标朝向", arm->sync_target_reference_yaw);
    }

    if (ui.button("设为唯一主相机")) {
        make_camera_primary(world, selected_entity);
    }
    ui.same_line();
    if (ui.button("立即同步机位预览") || (changed && arm->enabled && arm->preview_in_editor)) {
        if (auto* cam_tf = world.try_get<TransformComponent>(selected_entity)) {
            (void)preview_spring_arm_camera(world, *cam_tf, *arm);
            scene.update_transforms();
        }
    }

    // 配置自检与一键修复
    ui.separator();
    ui.label("配置自检:", {0.68f, 0.78f, 0.90f, 1.0f});
    bool all_ok = true;
    auto* cam = world.try_get<CameraComponent>(selected_entity);
    if (!cam) {
        all_ok = false;
        ui.label("⚠ 当前实体缺少 CameraComponent", {1.0f, 0.48f, 0.34f, 1.0f});
        ui.same_line();
        if (ui.button("补齐主相机")) {
            make_camera_primary(world, selected_entity);
        }
    } else if (!cam->primary) {
        all_ok = false;
        ui.label("⚠ 当前相机不是 primary 主相机", {1.0f, 0.80f, 0.32f, 1.0f});
        ui.same_line();
        if (ui.button("设为主相机")) {
            make_camera_primary(world, selected_entity);
        }
    }
    if (!resolve_spring_arm_target(world, *arm).is_valid()) {
        all_ok = false;
        ui.label("⚠ 尚未绑定有效跟随目标", {1.0f, 0.80f, 0.32f, 1.0f});
    }
    if (all_ok) {
        ui.label("✓ 弹簧臂相机配置就绪", {0.36f, 0.92f, 0.56f, 1.0f});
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
        if (ui.collapsing_header("变换##TransformComponent", true)) {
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
            f32 overall = editor_scale_magnitude(scl);
            if (ui.drag_float("等比缩放", overall, std::max(0.00001f, overall * 0.005f),
                              kMinEditorScale, kMaxEditorScale, "%.5f")) {
                scl = rescale_proportionally(scl, overall);
                tf->set_scale(scl);
            }
            const f32 smallest = std::min({std::abs(scl.x), std::abs(scl.y), std::abs(scl.z)});
            if (ui.drag_float3("缩放 (Scale)", scl, std::max(0.00001f, smallest * 0.005f),
                               kMinEditorScale, kMaxEditorScale, "%.5f")) {
                for (usize i = 0; i < 3; ++i) {
                    if (scl[i] != tf->local.scale[i])
                        scl[i] = std::clamp(scl[i], kMinEditorScale, kMaxEditorScale);
                }
                tf->set_scale(scl);
            }
            if (ui.button("重置缩放")) tf->set_scale(math::Vec3::one());
            if (const auto* bounds = world.try_get<BoundsComponent>(selected_entity);
                bounds && bounds->local_bounds.is_valid()) {
                ui.same_line();
                if (ui.button("厘米转米 (0.01)")) tf->set_scale(math::Vec3{0.01f});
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
        draw_animator_panel(ui, *anim);
    }

    draw_bone_socket_panel(ui, scene, selected_entity);
    draw_character_controller_panel(ui, scene, selected_entity);
    draw_spring_arm_camera_panel(ui, scene, selected_entity);
    draw_combatant_panel(ui, scene, selected_entity);
    draw_combat_enemy_ai_panel(ui, scene, selected_entity);
    draw_inventory_panel(ui, scene, selected_entity);
    draw_loot_table_panel(ui, scene, selected_entity);
    draw_component_ui_if_present<MeshColliderComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<WaterVolumeComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<ZoneVolumeComponent>(ui, world, selected_entity, registry);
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
                    .script_path = "/workspace/editor/demo_pulse.lua",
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
                CharacterControllerComponent cc{};
                (void)try_fit_entity_capsule(world, selected_entity, cc);
                if (auto* anim = world.try_get<AnimatorComponent>(selected_entity); anim && anim->asset) {
                    cc.model_yaw_offset_deg = estimate_model_yaw_offset_deg(*anim->asset);
                    apply_character_locomotion(*anim, cc);
                }
                if (auto* tf = world.try_get<TransformComponent>(selected_entity)) {
                    apply_character_rotation(*tf, cc);
                }
                world.emplace<CharacterControllerComponent>(selected_entity, std::move(cc));
                scene.update_transforms();
            }
        } else if (ui.button("- 移除 CharacterController", {-1.0f, 0.0f})) {
            world.remove<CharacterControllerComponent>(selected_entity);
        }

        if (!world.has<SpringArmCameraComponent>(selected_entity)) {
            if (ui.button("+ 添加弹簧臂相机 (SpringArmCamera)", {-1.0f, 0.0f})) {
                make_camera_primary(world, selected_entity);
                SpringArmCameraComponent arm{};
                const ecs::Entity hero_e = find_first_character_entity(world);
                if (hero_e.is_valid() && hero_e != selected_entity) {
                    arm.target_entity = hero_e;
                    arm.target_name = entity_display_name(world, hero_e);
                }
                if (auto* cam_tf = world.try_get<TransformComponent>(selected_entity)) {
                    (void)preview_spring_arm_camera(world, *cam_tf, arm);
                }
                world.emplace<SpringArmCameraComponent>(selected_entity, std::move(arm));
                scene.update_transforms();
            }
        } else if (ui.button("- 移除 SpringArmCamera", {-1.0f, 0.0f})) {
            world.remove<SpringArmCameraComponent>(selected_entity);
        }

        if (!world.has<CombatantComponent>(selected_entity)) {
            if (ui.button("+ 添加战斗单位 (Combatant)", {-1.0f, 0.0f})) {
                world.emplace<CombatantComponent>(selected_entity, CombatantComponent{
                    .faction = CombatFaction::Enemy,
                    .skills = make_default_enemy_skills(),
                    .allow_respawn = true,
                });
            }
        } else if (ui.button("- 移除 Combatant", {-1.0f, 0.0f})) {
            world.remove<CombatantComponent>(selected_entity);
        }

        if (!world.has<CombatEnemyAiComponent>(selected_entity)) {
            if (ui.button("+ 添加敌怪 AI (CombatEnemyAi)", {-1.0f, 0.0f})) {
                world.emplace<CombatEnemyAiComponent>(selected_entity, CombatEnemyAiComponent{});
            }
        } else if (ui.button("- 移除 CombatEnemyAi", {-1.0f, 0.0f})) {
            world.remove<CombatEnemyAiComponent>(selected_entity);
        }

        if (!world.has<InventoryComponent>(selected_entity)) {
            if (ui.button("+ 添加背包与成长 (Inventory)", {-1.0f, 0.0f})) {
                InventoryComponent inv{};
                inv.ensure_slots();
                world.emplace<InventoryComponent>(selected_entity, std::move(inv));
            }
        } else if (ui.button("- 移除 Inventory", {-1.0f, 0.0f})) {
            world.remove<InventoryComponent>(selected_entity);
        }

        if (!world.has<LootTableComponent>(selected_entity)) {
            if (ui.button("+ 添加战利品表 (LootTable)", {-1.0f, 0.0f})) {
                world.emplace<LootTableComponent>(selected_entity, LootTableComponent{});
            }
        } else if (ui.button("- 移除 LootTable", {-1.0f, 0.0f})) {
            world.remove<LootTableComponent>(selected_entity);
        }

        if (!world.has<WaterVolumeComponent>(selected_entity)) {
            if (ui.button("+ 添加水体体积 (WaterVolume)", {-1.0f, 0.0f})) {
                world.emplace<WaterVolumeComponent>(selected_entity, WaterVolumeComponent{});
            }
        } else if (ui.button("- 移除 WaterVolume", {-1.0f, 0.0f})) {
            world.remove<WaterVolumeComponent>(selected_entity);
        }

        if (!world.has<ZoneVolumeComponent>(selected_entity)) {
            if (ui.button("+ 添加环境区域 (ZoneVolume)", {-1.0f, 0.0f})) {
                world.emplace<ZoneVolumeComponent>(selected_entity, ZoneVolumeComponent{});
            }
        } else if (ui.button("- 移除 ZoneVolume", {-1.0f, 0.0f})) {
            world.remove<ZoneVolumeComponent>(selected_entity);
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
        draw_animator_panel(ui, *anim);
    }

    draw_bone_socket_panel(ui, scene, selected_entity);
    draw_character_controller_panel(ui, scene, selected_entity);
    draw_spring_arm_camera_panel(ui, scene, selected_entity);
    draw_combatant_panel(ui, scene, selected_entity);
    draw_combat_enemy_ai_panel(ui, scene, selected_entity);
    draw_inventory_panel(ui, scene, selected_entity);
    draw_loot_table_panel(ui, scene, selected_entity);
    draw_component_ui_if_present<MeshColliderComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<WaterVolumeComponent>(ui, world, selected_entity, registry);
    draw_component_ui_if_present<ZoneVolumeComponent>(ui, world, selected_entity, registry);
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
