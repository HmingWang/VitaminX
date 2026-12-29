module vx.engine;

import std;
import vx.core;
import vx.text;
import vx.math;
import vx.io;
import vx.reflect;
import vx.ecs;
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
        try_edit_if_match<VelocityComponent>(world, entity, component_type, prop_name, value_text, registry, status)) {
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
    ui.separator();
    ui.label(std::format("[{}]", short_name), {0.42f, 0.88f, 0.68f, 1.0f});

    for (const auto& prop : info->properties) {
        if (prop.is_read_only) {
            ui.label(std::format("{}: {}", prop.name, format_property_value(prop, comp)), ui.theme().text_muted);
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
                    const f32 lo = (prop.name == "scale") ? 0.1f : -15.0f;
                    const f32 hi = (prop.name == "scale") ? 5.0f : 15.0f;
                    bool ch = false;
                    ch = ui.slider_float(std::format("{}.X", prop.name), vec.x, lo, hi) || ch;
                    ch = ui.slider_float(std::format("{}.Y", prop.name), vec.y, lo, hi) || ch;
                    ch = ui.slider_float(std::format("{}.Z", prop.name), vec.z, lo, hi) || ch;
                    if (ch) {
                        (void)prop.set_as<math::Vec3>(comp, vec);
                    }
                }
            } else if (prop.type == reflect::type_id<math::Color>()) {
                if (auto v = prop.get_as<math::Color>(comp)) {
                    math::Color c = *v;
                    bool ch = false;
                    ch = ui.slider_float(std::format("{}.R", prop.name), c.r, 0.0f, 1.0f) || ch;
                    ch = ui.slider_float(std::format("{}.G", prop.name), c.g, 0.0f, 1.0f) || ch;
                    ch = ui.slider_float(std::format("{}.B", prop.name), c.b, 0.0f, 1.0f) || ch;
                    if (ch) {
                        (void)prop.set_as<math::Color>(comp, c);
                    }
                }
            }
            break;
        }
        default:
            ui.label(std::format("{}: {}", prop.name, format_property_value(prop, comp)), ui.theme().text_muted);
            break;
        }
        ui.pop_id();
    }
    ui.pop_id();
}

} // namespace

void ReflectInspector::draw_ui(
    ui::UiContext& ui,
    Scene& scene,
    ecs::Entity& selected_entity,
    std::span<const ecs::Entity> candidates,
    bool* open,
    const reflect::TypeRegistry& registry) {
    if (!ui.begin_window("属性检查器 [F2]", {16.0f, 250.0f}, {336.0f, 440.0f}, open)) {
        return;
    }

    auto& world = scene.world();
    if (!candidates.empty()) {
        ui.label("选择实体：", ui.theme().text_muted);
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
            if (ui.selectable(ename, ce == selected_entity, 304.0f)) {
                selected_entity = ce;
            }
            ui.pop_id();
        }
    }

    if (!selected_entity.is_valid() || !world.alive(selected_entity)) {
        ui.separator();
        ui.label("当前未选中存活实体", ui.theme().text_muted);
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

    ui.end_window();
}

} // namespace vx::engine
