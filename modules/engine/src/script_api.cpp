module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.reflect;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.platform;
import vx.script;

namespace vx::engine {

namespace {

constexpr std::array<std::string_view, 68> kSupportedKeyNames = {
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
    "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z",
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
    "Space", "Enter", "Escape", "Tab", "Backspace",
    "Up", "Down", "Left", "Right",
    "LeftShift", "RightShift", "LeftCtrl", "RightCtrl", "LeftAlt", "RightAlt",
    "Delete", "Home", "End", "PageUp", "PageDown",
};

std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) {
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string_view short_type_name(std::string_view full_name) noexcept {
    const usize pos = full_name.rfind("::");
    return pos == std::string_view::npos ? full_name : full_name.substr(pos + 2);
}

bool match_component_name(std::string_view query, std::string_view full_name) noexcept {
    return query == full_name || query == short_type_name(full_name);
}

ecs::Entity entity_from_number(f64 raw) noexcept {
    if (!std::isfinite(raw) || raw <= 0.0) {
        return ecs::Entity::invalid();
    }
    return ecs::Entity::from_raw(static_cast<u64>(raw));
}

std::optional<f64> arg_number(std::span<const script::ScriptValue> args, usize idx) noexcept {
    if (idx >= args.size()) {
        return std::nullopt;
    }
    if (const auto* d = std::get_if<f64>(&args[idx])) {
        return *d;
    }
    return std::nullopt;
}

std::optional<bool> arg_bool(std::span<const script::ScriptValue> args, usize idx) noexcept {
    if (idx >= args.size()) {
        return std::nullopt;
    }
    if (const auto* b = std::get_if<bool>(&args[idx])) {
        return *b;
    }
    return std::nullopt;
}

std::optional<std::string> arg_string(std::span<const script::ScriptValue> args, usize idx) {
    if (idx >= args.size()) {
        return std::nullopt;
    }
    if (const auto* s = std::get_if<std::string>(&args[idx])) {
        return *s;
    }
    return std::nullopt;
}

std::optional<math::Vec3> arg_vec3(std::span<const script::ScriptValue> args, usize idx) noexcept {
    if (idx >= args.size()) {
        return std::nullopt;
    }
    if (const auto* v = std::get_if<math::Vec3>(&args[idx])) {
        return *v;
    }
    return std::nullopt;
}

std::string script_value_to_string(const script::ScriptValue& v) {
    if (std::holds_alternative<std::monostate>(v)) {
        return {};
    }
    if (const auto* b = std::get_if<bool>(&v)) {
        return *b ? "true" : "false";
    }
    if (const auto* d = std::get_if<f64>(&v)) {
        return std::format("{}", *d);
    }
    if (const auto* s = std::get_if<std::string>(&v)) {
        return *s;
    }
    if (const auto* vec = std::get_if<math::Vec3>(&v)) {
        return std::format("{}, {}, {}", vec->x, vec->y, vec->z);
    }
    return {};
}

script::ScriptValue read_property_as_script_value(const reflect::PropertyInfo& prop, const void* instance) {
    switch (prop.kind) {
    case reflect::PropertyKind::Bool:
        if (auto v = prop.get_as<bool>(instance)) {
            return script::ScriptValue{*v};
        }
        break;
    case reflect::PropertyKind::Int32:
        if (auto v = prop.get_as<i32>(instance)) {
            return script::ScriptValue{static_cast<f64>(*v)};
        }
        break;
    case reflect::PropertyKind::Int64:
        if (auto v = prop.get_as<i64>(instance)) {
            return script::ScriptValue{static_cast<f64>(*v)};
        }
        break;
    case reflect::PropertyKind::UInt32:
        if (auto v = prop.get_as<u32>(instance)) {
            return script::ScriptValue{static_cast<f64>(*v)};
        }
        break;
    case reflect::PropertyKind::UInt64:
        if (auto v = prop.get_as<u64>(instance)) {
            return script::ScriptValue{static_cast<f64>(*v)};
        }
        break;
    case reflect::PropertyKind::Float32:
        if (auto v = prop.get_as<f32>(instance)) {
            return script::ScriptValue{static_cast<f64>(*v)};
        }
        break;
    case reflect::PropertyKind::Float64:
        if (auto v = prop.get_as<f64>(instance)) {
            return script::ScriptValue{*v};
        }
        break;
    case reflect::PropertyKind::String:
        if (auto v = prop.get_as<std::string>(instance)) {
            return script::ScriptValue{*v};
        }
        break;
    case reflect::PropertyKind::Struct:
        if (prop.type == reflect::type_id<math::Vec3>()) {
            if (auto v = prop.get_as<math::Vec3>(instance)) {
                return script::ScriptValue{*v};
            }
        } else if (prop.type == reflect::type_id<math::Color>()) {
            if (auto v = prop.get_as<math::Color>(instance)) {
                return script::ScriptValue{std::format("{:.4f}, {:.4f}, {:.4f}, {:.4f}", v->r, v->g, v->b, v->a)};
            }
        }
        break;
    case reflect::PropertyKind::Unknown:
        break;
    }
    return script::ScriptValue{std::monostate{}};
}

template <typename T>
bool try_get_prop_if_match(
    const ecs::World& world,
    ecs::Entity entity,
    std::string_view component_name,
    std::string_view prop_name,
    const reflect::TypeRegistry& registry,
    script::ScriptValue& out_val) {
    const reflect::TypeInfo* info = registry.find<T>();
    if (!info || !match_component_name(component_name, info->name)) {
        return false;
    }
    const T* comp = world.try_get<T>(entity);
    if (!comp) {
        out_val = script::ScriptValue{std::monostate{}};
        return true;
    }
    const reflect::PropertyInfo* prop = info->find_property(prop_name);
    if (!prop) {
        out_val = script::ScriptValue{std::monostate{}};
        return true;
    }
    out_val = read_property_as_script_value(*prop, comp);
    return true;
}

std::string_view property_kind_to_lua_type(const reflect::PropertyInfo& prop) noexcept {
    switch (prop.kind) {
    case reflect::PropertyKind::Bool:
        return "boolean";
    case reflect::PropertyKind::Int32:
    case reflect::PropertyKind::Int64:
    case reflect::PropertyKind::UInt32:
    case reflect::PropertyKind::UInt64:
    case reflect::PropertyKind::Float32:
    case reflect::PropertyKind::Float64:
        return "number";
    case reflect::PropertyKind::String:
        return "string";
    case reflect::PropertyKind::Struct:
        if (prop.type == reflect::type_id<math::Vec3>()) {
            return "VxVec3";
        }
        if (prop.type == reflect::type_id<math::Color>()) {
            return "string";
        }
        return "table";
    case reflect::PropertyKind::Unknown:
        return "any";
    }
    return "any";
}

std::optional<math::Vec3> parse_vec3_args(std::span<const script::ScriptValue> args, usize start_idx) noexcept {
    if (auto v = arg_vec3(args, start_idx)) {
        return v;
    }
    auto x = arg_number(args, start_idx);
    auto y = arg_number(args, start_idx + 1);
    auto z = arg_number(args, start_idx + 2);
    if (x && y && z) {
        return math::Vec3{static_cast<f32>(*x), static_cast<f32>(*y), static_cast<f32>(*z)};
    }
    return std::nullopt;
}

} // namespace

// ----------------------------------------------------------------------------
// ScriptEventBus
// ----------------------------------------------------------------------------

void ScriptEventBus::emit(std::string name, std::string payload) {
    if (name.empty()) {
        return;
    }
    queues_[std::move(name)].push_back(std::move(payload));
}

std::optional<std::string> ScriptEventBus::poll(std::string_view name) {
    auto it = queues_.find(std::string{name});
    if (it == queues_.end() || it->second.empty()) {
        return std::nullopt;
    }
    std::string val = std::move(it->second.front());
    it->second.pop_front();
    if (it->second.empty()) {
        queues_.erase(it);
    }
    return val;
}

usize ScriptEventBus::pending_count(std::string_view name) const noexcept {
    const auto it = queues_.find(std::string{name});
    return it == queues_.end() ? 0u : it->second.size();
}

void ScriptEventBus::clear() noexcept {
    queues_.clear();
}

// ----------------------------------------------------------------------------
// parse_key_name
// ----------------------------------------------------------------------------

std::optional<platform::KeyCode> parse_key_name(std::string_view key_name) noexcept {
    if (key_name.empty()) {
        return std::nullopt;
    }
    const std::string lower = to_lower_ascii(key_name);

    // 单字符字母与数字键
    if (lower.size() == 1) {
        const char ch = lower[0];
        if (ch >= 'a' && ch <= 'z') {
            return static_cast<platform::KeyCode>(
                static_cast<u16>(platform::KeyCode::A) + static_cast<u16>(ch - 'a'));
        }
        if (ch >= '0' && ch <= '9') {
            return static_cast<platform::KeyCode>(
                static_cast<u16>(platform::KeyCode::Num0) + static_cast<u16>(ch - '0'));
        }
    }

    // Num0..Num9
    if (lower.size() == 4 && lower.starts_with("num") && lower[3] >= '0' && lower[3] <= '9') {
        return static_cast<platform::KeyCode>(
            static_cast<u16>(platform::KeyCode::Num0) + static_cast<u16>(lower[3] - '0'));
    }

    // F1..F12
    if (lower.size() >= 2 && lower.size() <= 3 && lower[0] == 'f') {
        int fn_num = 0;
        bool valid = true;
        for (usize i = 1; i < lower.size(); ++i) {
            if (lower[i] < '0' || lower[i] > '9') {
                valid = false;
                break;
            }
            fn_num = fn_num * 10 + (lower[i] - '0');
        }
        if (valid && fn_num >= 1 && fn_num <= 12) {
            return static_cast<platform::KeyCode>(
                static_cast<u16>(platform::KeyCode::F1) + static_cast<u16>(fn_num - 1));
        }
    }

    if (lower == "space") return platform::KeyCode::Space;
    if (lower == "enter" || lower == "return") return platform::KeyCode::Enter;
    if (lower == "escape" || lower == "esc") return platform::KeyCode::Escape;
    if (lower == "tab") return platform::KeyCode::Tab;
    if (lower == "backspace") return platform::KeyCode::Backspace;
    if (lower == "up") return platform::KeyCode::Up;
    if (lower == "down") return platform::KeyCode::Down;
    if (lower == "left") return platform::KeyCode::Left;
    if (lower == "right") return platform::KeyCode::Right;
    if (lower == "shift" || lower == "leftshift") return platform::KeyCode::LeftShift;
    if (lower == "rightshift") return platform::KeyCode::RightShift;
    if (lower == "ctrl" || lower == "control" || lower == "leftctrl") return platform::KeyCode::LeftCtrl;
    if (lower == "rightctrl") return platform::KeyCode::RightCtrl;
    if (lower == "alt" || lower == "leftalt") return platform::KeyCode::LeftAlt;
    if (lower == "rightalt") return platform::KeyCode::RightAlt;
    if (lower == "delete" || lower == "del") return platform::KeyCode::Delete;
    if (lower == "home") return platform::KeyCode::Home;
    if (lower == "end") return platform::KeyCode::End;
    if (lower == "pageup" || lower == "pgup") return platform::KeyCode::PageUp;
    if (lower == "pagedown" || lower == "pgdn") return platform::KeyCode::PageDown;

    return std::nullopt;
}

// ----------------------------------------------------------------------------
// bind_engine_script_api
// ----------------------------------------------------------------------------

Status bind_engine_script_api(script::ScriptEngine& engine, ScriptApiContext ctx) {
    if (!engine.is_initialized()) {
        if (auto st = engine.initialize(); !st) {
            return st;
        }
    }

    const reflect::TypeRegistry* reg_ptr = ctx.registry ? ctx.registry : &reflect::TypeRegistry::global();

    auto bind = [&](script::ScriptFunctionDoc doc, script::NativeScriptFn fn) -> Status {
        return engine.register_documented_function(std::move(doc), std::move(fn));
    };

    // --- 日志 ---
    if (auto st = bind(
            {"vx_log", "输出信息级别日志到引擎控制台", {{"msg", "any", false}}, "nil"},
            [](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!args.empty()) {
                    log::CategoryLogger{"lua"}.info("{}", script_value_to_string(args[0]));
                }
                return std::monostate{};
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_warn", "输出警告级别日志到引擎控制台", {{"msg", "any", false}}, "nil"},
            [](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!args.empty()) {
                    log::CategoryLogger{"lua"}.warn("{}", script_value_to_string(args[0]));
                }
                return std::monostate{};
            });
        !st) {
        return st;
    }

    // --- 实体与场景 ---
    if (auto st = bind(
            {"vx_spawn_entity", "创建新实体并可选设置初始位置，返回实体 ID",
             {{"name", "string", false}, {"x", "number", true}, {"y", "number", true}, {"z", "number", true}},
             "number|nil"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return std::monostate{};
                std::string name = arg_string(args, 0).value_or("ScriptEntity");
                auto builder = scene->spawn(std::move(name));
                if (auto pos = parse_vec3_args(args, 1)) {
                    builder.with_position(*pos);
                }
                return static_cast<f64>(builder.entity().raw());
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_destroy_entity", "递归销毁实体及其全部子节点", {{"entity_id", "number", false}}, "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                if (!raw) return false;
                return scene->destroy_recursive(entity_from_number(*raw));
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_find_entity", "按名称查找首个存活实体，未找到返回 nil", {{"name", "string", false}}, "number|nil"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return std::monostate{};
                auto name = arg_string(args, 0);
                if (!name) return std::monostate{};
                const ecs::Entity found = scene->find_by_name(*name);
                if (!found.is_valid() || !scene->world().alive(found)) {
                    return std::monostate{};
                }
                return static_cast<f64>(found.raw());
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_entity_alive", "判断实体当前是否仍然存活", {{"entity_id", "number", false}}, "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                if (!raw) return false;
                const ecs::Entity e = entity_from_number(*raw);
                return e.is_valid() && scene->world().alive(e);
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_entity_count", "返回当前场景中存活实体总数", {}, "number"},
            [scene = ctx.scene](std::span<const script::ScriptValue>) -> script::ScriptValue {
                return scene ? static_cast<f64>(scene->world().entity_count()) : 0.0;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_set_parent", "设置实体父级节点；parent_id 省略或为 0 时解除父级",
             {{"child_id", "number", false}, {"parent_id", "number", true}}, "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto child_raw = arg_number(args, 0);
                if (!child_raw) return false;
                const ecs::Entity child = entity_from_number(*child_raw);
                if (!child.is_valid() || !scene->world().alive(child)) return false;

                auto parent_raw = arg_number(args, 1);
                if (!parent_raw || *parent_raw <= 0.0) {
                    scene->detach_parent(child);
                    return true;
                }
                const ecs::Entity parent = entity_from_number(*parent_raw);
                return scene->set_parent(child, parent).has_value();
            });
        !st) {
        return st;
    }

    // --- 变换 ---
    if (auto st = bind(
            {"vx_get_pos", "读取实体局部坐标", {{"entity_id", "number", false}}, "VxVec3|nil"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return std::monostate{};
                auto raw = arg_number(args, 0);
                if (!raw) return std::monostate{};
                const ecs::Entity e = entity_from_number(*raw);
                if (const auto* tf = scene->world().try_get<TransformComponent>(e)) {
                    return tf->local.position;
                }
                return std::monostate{};
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_set_pos", "设置实体局部坐标（支持传入 x, y, z 或 VxVec3 表）",
             {{"entity_id", "number", false}, {"x", "number|VxVec3", false}, {"y", "number", true}, {"z", "number", true}},
             "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto pos = parse_vec3_args(args, 1);
                if (!raw || !pos) return false;
                const ecs::Entity e = entity_from_number(*raw);
                if (auto* tf = scene->world().try_get<TransformComponent>(e)) {
                    tf->set_position(*pos);
                    return true;
                }
                return false;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_get_scale", "读取实体局部缩放", {{"entity_id", "number", false}}, "VxVec3|nil"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return std::monostate{};
                auto raw = arg_number(args, 0);
                if (!raw) return std::monostate{};
                const ecs::Entity e = entity_from_number(*raw);
                if (const auto* tf = scene->world().try_get<TransformComponent>(e)) {
                    return tf->local.scale;
                }
                return std::monostate{};
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_set_scale", "设置实体局部缩放（支持传入 x, y, z 或 VxVec3 表）",
             {{"entity_id", "number", false}, {"x", "number|VxVec3", false}, {"y", "number", true}, {"z", "number", true}},
             "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto scale = parse_vec3_args(args, 1);
                if (!raw || !scale) return false;
                const ecs::Entity e = entity_from_number(*raw);
                if (auto* tf = scene->world().try_get<TransformComponent>(e)) {
                    tf->set_scale(*scale);
                    return true;
                }
                return false;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_set_euler_deg", "按角度制欧拉角 (rx, ry, rz) 设置实体局部旋转",
             {{"entity_id", "number", false}, {"rx", "number", false}, {"ry", "number", false}, {"rz", "number", false}},
             "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto euler = parse_vec3_args(args, 1);
                if (!raw || !euler) return false;
                const ecs::Entity e = entity_from_number(*raw);
                if (auto* tf = scene->world().try_get<TransformComponent>(e)) {
                    tf->set_rotation(math::Quat::from_euler_xyz({
                        math::to_radians(euler->x),
                        math::to_radians(euler->y),
                        math::to_radians(euler->z),
                    }));
                    return true;
                }
                return false;
            });
        !st) {
        return st;
    }

    // --- 反射属性 ---
    if (auto st = bind(
            {"vx_get_prop", "通过反射读取实体组件属性（component 支持短名或完整反射名）",
             {{"entity_id", "number", false}, {"component", "string", false}, {"prop", "string", false}},
             "any"},
            [scene = ctx.scene, reg_ptr](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene || !reg_ptr) return std::monostate{};
                auto raw = arg_number(args, 0);
                auto comp = arg_string(args, 1);
                auto prop = arg_string(args, 2);
                if (!raw || !comp || !prop) return std::monostate{};
                const ecs::Entity e = entity_from_number(*raw);
                const auto& world = scene->world();
                if (!e.is_valid() || !world.alive(e)) return std::monostate{};

                script::ScriptValue out{std::monostate{}};
                if (try_get_prop_if_match<NameComponent>(world, e, *comp, *prop, *reg_ptr, out) ||
                    try_get_prop_if_match<TransformComponent>(world, e, *comp, *prop, *reg_ptr, out) ||
                    try_get_prop_if_match<CameraComponent>(world, e, *comp, *prop, *reg_ptr, out) ||
                    try_get_prop_if_match<MeshRendererComponent>(world, e, *comp, *prop, *reg_ptr, out) ||
                    try_get_prop_if_match<PointLightComponent>(world, e, *comp, *prop, *reg_ptr, out) ||
                    try_get_prop_if_match<RigidBodyComponent>(world, e, *comp, *prop, *reg_ptr, out) ||
                    try_get_prop_if_match<AudioListenerComponent>(world, e, *comp, *prop, *reg_ptr, out) ||
                    try_get_prop_if_match<AudioSourceComponent>(world, e, *comp, *prop, *reg_ptr, out) ||
                    try_get_prop_if_match<VelocityComponent>(world, e, *comp, *prop, *reg_ptr, out) ||
                    try_get_prop_if_match<ParticleEmitterComponent>(world, e, *comp, *prop, *reg_ptr, out) ||
                    try_get_prop_if_match<ScriptComponent>(world, e, *comp, *prop, *reg_ptr, out) ||
                    try_get_prop_if_match<BoneSocketComponent>(world, e, *comp, *prop, *reg_ptr, out) ||
                    try_get_prop_if_match<NavAgentComponent>(world, e, *comp, *prop, *reg_ptr, out) ||
                    try_get_prop_if_match<CharacterControllerComponent>(world, e, *comp, *prop, *reg_ptr, out) ||
                    try_get_prop_if_match<SpringArmCameraComponent>(world, e, *comp, *prop, *reg_ptr, out)) {
                    return out;
                }
                return std::monostate{};
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_set_prop", "通过反射修改实体组件属性（component 支持短名或完整反射名，value 支持字符串/数字/布尔/VxVec3）",
             {{"entity_id", "number", false}, {"component", "string", false}, {"prop", "string", false}, {"value", "any", false}},
             "boolean"},
            [scene = ctx.scene, reg_ptr](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene || !reg_ptr || args.size() < 4) return false;
                auto raw = arg_number(args, 0);
                auto comp = arg_string(args, 1);
                auto prop = arg_string(args, 2);
                if (!raw || !comp || !prop) return false;
                const ecs::Entity e = entity_from_number(*raw);
                const std::string val_text = script_value_to_string(args[3]);
                return ReflectInspector::edit_entity_property(*scene, e, *comp, *prop, val_text, *reg_ptr).has_value();
            });
        !st) {
        return st;
    }

    // --- 输入 ---
    if (auto st = bind(
            {"vx_is_key_down", "查询指定按键当前是否持续按下（无头模式返回 false）",
             {{"key", "VxKeyName", false}}, "boolean"},
            [window = ctx.window](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!window) return false;
                auto key_name = arg_string(args, 0);
                if (!key_name) return false;
                const auto kc = parse_key_name(*key_name);
                return kc.has_value() && window->input().is_key_down(*kc);
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_is_key_pressed", "查询指定按键在本帧是否刚按下（无头模式返回 false）",
             {{"key", "VxKeyName", false}}, "boolean"},
            [window = ctx.window](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!window) return false;
                auto key_name = arg_string(args, 0);
                if (!key_name) return false;
                const auto kc = parse_key_name(*key_name);
                return kc.has_value() && window->input().is_key_pressed(*kc);
            });
        !st) {
        return st;
    }

    // --- 物理射线 ---
    if (auto st = bind(
            {"vx_raycast", "执行物理世界射线检测，命中时返回世界空间交点坐标",
             {{"ox", "number", false}, {"oy", "number", false}, {"oz", "number", false},
              {"dx", "number", false}, {"dy", "number", false}, {"dz", "number", false},
              {"max_dist", "number", true}},
             "VxVec3|nil"},
            [phys = ctx.physics](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!phys || args.size() < 6) return std::monostate{};
                auto origin = parse_vec3_args(args, 0);
                auto dir = parse_vec3_args(args, 3);
                if (!origin || !dir) return std::monostate{};
                const f32 max_dist = static_cast<f32>(arg_number(args, 6).value_or(100.0));
                const math::Vec3 safe_dir = math::normalize_safe(*dir);
                if (math::length_sq(safe_dir) <= math::kEpsilon * math::kEpsilon) return std::monostate{};
                if (auto hit = phys->raycast(math::Ray{*origin, safe_dir}, max_dist)) {
                    return hit->point;
                }
                return std::monostate{};
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_raycast_entity", "执行物理世界射线检测，命中时返回对应实体 ID",
             {{"ox", "number", false}, {"oy", "number", false}, {"oz", "number", false},
              {"dx", "number", false}, {"dy", "number", false}, {"dz", "number", false},
              {"max_dist", "number", true}},
             "number|nil"},
            [phys = ctx.physics, scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!phys || args.size() < 6) return std::monostate{};
                auto origin = parse_vec3_args(args, 0);
                auto dir = parse_vec3_args(args, 3);
                if (!origin || !dir) return std::monostate{};
                const f32 max_dist = static_cast<f32>(arg_number(args, 6).value_or(100.0));
                const math::Vec3 safe_dir = math::normalize_safe(*dir);
                if (math::length_sq(safe_dir) <= math::kEpsilon * math::kEpsilon) return std::monostate{};
                auto hit = phys->raycast(math::Ray{*origin, safe_dir}, max_dist);
                if (!hit) return std::monostate{};
                if (hit->entity.is_valid() && (!scene || scene->world().alive(hit->entity))) {
                    return static_cast<f64>(hit->entity.raw());
                }
                if (scene) {
                    ecs::Entity found = ecs::Entity::invalid();
                    scene->world().view<RigidBodyComponent>().each([&](ecs::Entity e, const RigidBodyComponent& rb) {
                        if (!found.is_valid() && rb.handle == hit->body) {
                            found = e;
                        }
                    });
                    if (found.is_valid()) {
                        return static_cast<f64>(found.raw());
                    }
                }
                return std::monostate{};
            });
        !st) {
        return st;
    }

    // --- 音频 ---
    if (auto st = bind(
            {"vx_play_audio", "播放音频资产（支持 VFS .wav 与 procedural:chime/impact/sine），带坐标时启用 3D 空间化",
             {{"clip_asset", "string", false}, {"volume", "number", true},
              {"x", "number", true}, {"y", "number", true}, {"z", "number", true}},
             "boolean"},
            [aud = ctx.audio, vfs = ctx.vfs](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!aud || !aud->is_initialized()) return false;
                auto clip_asset = arg_string(args, 0);
                if (!clip_asset || clip_asset->empty()) return false;
                const auto clip = resolve_audio_clip(*aud, vfs, *clip_asset);
                if (!clip.is_valid()) return false;
                audio::PlayParams params{};
                params.volume = static_cast<f32>(arg_number(args, 1).value_or(1.0));
                if (auto pos = parse_vec3_args(args, 2)) {
                    params.spatial = true;
                    params.position = *pos;
                }
                return aud->play(clip, params).is_valid();
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_stop_all_audio", "停止当前正在播放的全部音频声部", {}, "nil"},
            [aud = ctx.audio](std::span<const script::ScriptValue>) -> script::ScriptValue {
                if (aud && aud->is_initialized()) {
                    aud->stop_all();
                }
                return std::monostate{};
            });
        !st) {
        return st;
    }

    // --- 骨骼动画 ---
    if (auto st = bind(
            {"vx_anim_crossfade", "将实体骨骼动画平滑交叉淡入淡出到指定剪辑索引",
             {{"entity_id", "number", false}, {"clip_index", "number", false}, {"duration", "number", true}},
             "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto clip_idx = arg_number(args, 1);
                if (!raw || !clip_idx || *clip_idx < 0.0) return false;
                const f32 duration = static_cast<f32>(arg_number(args, 2).value_or(0.25));
                const ecs::Entity e = entity_from_number(*raw);
                if (auto* anim = scene->world().try_get<AnimatorComponent>(e)) {
                    anim->crossfade_to(static_cast<usize>(*clip_idx), duration);
                    return true;
                }
                return false;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_anim_set_bool", "设置实体动画状态机的布尔条件参数",
             {{"entity_id", "number", false}, {"param", "string", false}, {"value", "boolean", false}},
             "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto param = arg_string(args, 1);
                auto val = arg_bool(args, 2);
                if (!raw || !param || !val) return false;
                const ecs::Entity e = entity_from_number(*raw);
                if (auto* anim = scene->world().try_get<AnimatorComponent>(e)) {
                    anim->state_machine.set_bool(*param, *val);
                    return true;
                }
                return false;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_anim_trigger", "触发实体动画状态机的一次性 Trigger 参数",
             {{"entity_id", "number", false}, {"param", "string", false}},
             "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto param = arg_string(args, 1);
                if (!raw || !param) return false;
                const ecs::Entity e = entity_from_number(*raw);
                if (auto* anim = scene->world().try_get<AnimatorComponent>(e)) {
                    anim->state_machine.fire_trigger(*param);
                    return true;
                }
                return false;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_anim_set_float", "设置实体动画状态机的浮点条件参数",
             {{"entity_id", "number", false}, {"param", "string", false}, {"value", "number", false}},
             "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto param = arg_string(args, 1);
                auto val = arg_number(args, 2);
                if (!raw || !param || !val) return false;
                const ecs::Entity e = entity_from_number(*raw);
                if (auto* anim = scene->world().try_get<AnimatorComponent>(e)) {
                    anim->state_machine.set_float(*param, static_cast<f32>(*val));
                    return true;
                }
                return false;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_anim_get_state", "获取实体动画状态机当前所处状态名称",
             {{"entity_id", "number", false}},
             "string"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return std::string{};
                auto raw = arg_number(args, 0);
                if (!raw) return std::string{};
                const ecs::Entity e = entity_from_number(*raw);
                if (const auto* anim = scene->world().try_get<AnimatorComponent>(e)) {
                    return std::string{anim->state_machine.current_state_name()};
                }
                return std::string{};
            });
        !st) {
        return st;
    }

    // --- 第三人称角色控制器与弹簧臂相机 ---
    if (auto st = bind(
            {"vx_char_set_input", "设置角色控制器的逻辑移动与动作输入（move_x/move_y/sprint/jump）",
             {{"entity_id", "number", false}, {"move_x", "number", false}, {"move_y", "number", false},
              {"sprint", "boolean", true}, {"jump", "boolean", true}},
             "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto mx = arg_number(args, 1);
                auto my = arg_number(args, 2);
                if (!raw || !mx || !my) return false;
                const ecs::Entity e = entity_from_number(*raw);
                if (auto* cc = scene->world().try_get<CharacterControllerComponent>(e)) {
                    cc->move_input = {static_cast<f32>(*mx), static_cast<f32>(*my)};
                    if (auto sp = arg_bool(args, 3)) cc->sprint_requested = *sp;
                    if (auto jp = arg_bool(args, 4); jp && *jp) cc->jump_requested = true;
                    return true;
                }
                return false;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_char_is_grounded", "查询角色控制器当前是否接地",
             {{"entity_id", "number", false}},
             "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                if (!raw) return false;
                const ecs::Entity e = entity_from_number(*raw);
                if (const auto* cc = scene->world().try_get<CharacterControllerComponent>(e)) {
                    return cc->grounded;
                }
                return false;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_char_get_speed", "获取角色控制器当前水平移动速度（m/s）",
             {{"entity_id", "number", false}},
             "number"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return 0.0;
                auto raw = arg_number(args, 0);
                if (!raw) return 0.0;
                const ecs::Entity e = entity_from_number(*raw);
                if (const auto* cc = scene->world().try_get<CharacterControllerComponent>(e)) {
                    return static_cast<f64>(cc->horizontal_speed);
                }
                return 0.0;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_spring_arm_set_angles", "设置弹簧臂相机的偏航角与俯仰角（角度制）",
             {{"entity_id", "number", false}, {"yaw_deg", "number", false}, {"pitch_deg", "number", false}},
             "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto yaw = arg_number(args, 1);
                auto pitch = arg_number(args, 2);
                if (!raw || !yaw || !pitch) return false;
                const ecs::Entity e = entity_from_number(*raw);
                if (auto* arm = scene->world().try_get<SpringArmCameraComponent>(e)) {
                    arm->yaw_deg = static_cast<f32>(*yaw);
                    const f32 lo = std::min(arm->min_pitch_deg, arm->max_pitch_deg);
                    const f32 hi = std::max(arm->min_pitch_deg, arm->max_pitch_deg);
                    arm->pitch_deg = std::clamp(static_cast<f32>(*pitch), lo, hi);
                    return true;
                }
                return false;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_spring_arm_get_distance", "获取弹簧臂相机当前实际生效的臂长（防穿墙后距离）",
             {{"entity_id", "number", false}},
             "number"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return 0.0;
                auto raw = arg_number(args, 0);
                if (!raw) return 0.0;
                const ecs::Entity e = entity_from_number(*raw);
                if (const auto* arm = scene->world().try_get<SpringArmCameraComponent>(e)) {
                    return static_cast<f64>(arm->current_arm_length);
                }
                return 0.0;
            });
        !st) {
        return st;
    }

    // --- 粒子系统 ---
    if (auto st = bind(
            {"vx_particle_set_enabled", "开关实体的粒子发射器组件",
             {{"entity_id", "number", false}, {"enabled", "boolean", false}},
             "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto enabled = arg_bool(args, 1);
                if (!raw || !enabled) return false;
                const ecs::Entity e = entity_from_number(*raw);
                if (auto* pe = scene->world().try_get<ParticleEmitterComponent>(e)) {
                    pe->enabled = *enabled;
                    return true;
                }
                return false;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_particle_set_rate", "设置实体的粒子发射速率（粒/秒）",
             {{"entity_id", "number", false}, {"rate", "number", false}},
             "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto rate = arg_number(args, 1);
                if (!raw || !rate) return false;
                const ecs::Entity e = entity_from_number(*raw);
                if (auto* pe = scene->world().try_get<ParticleEmitterComponent>(e)) {
                    pe->emit_rate = static_cast<f32>(std::max(0.0, *rate));
                    return true;
                }
                return false;
            });
        !st) {
        return st;
    }

    // --- AI 寻路 ---
    if (auto st = bind(
            {"vx_nav_set_target", "为 AI 寻路代理设置新目标点并请求重新规划 A* 路径",
             {{"entity_id", "number", false}, {"x", "number", false}, {"y", "number", false}, {"z", "number", false}},
             "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto target = parse_vec3_args(args, 1);
                if (!raw || !target) return false;
                const ecs::Entity e = entity_from_number(*raw);
                if (auto* nav = scene->world().try_get<NavAgentComponent>(e)) {
                    nav->target_position = *target;
                    nav->current_waypoint = 0;
                    nav->repath_requested = true;
                    return true;
                }
                return false;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_nav_rebuild_grid", "根据场景中的静态刚体重新烘焙 AI A* 导航网格",
             {{"agent_radius", "number", true}}, "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                const f32 radius = static_cast<f32>(arg_number(args, 0).value_or(0.35));
                scene->rebuild_nav_grid_from_static_bodies(radius);
                return true;
            });
        !st) {
        return st;
    }

    // --- 自定义事件总线 ---
    if (auto st = bind(
            {"vx_emit_event", "向脚本事件队列发布自定义事件（FIFO）",
             {{"name", "string", false}, {"payload", "string", true}}, "nil"},
            [bus = ctx.script_events](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!bus) return std::monostate{};
                auto name = arg_string(args, 0);
                if (!name) return std::monostate{};
                std::string payload = args.size() >= 2 ? script_value_to_string(args[1]) : std::string{};
                bus->emit(std::move(*name), std::move(payload));
                return std::monostate{};
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_poll_event", "消费并弹出指定事件名的最早一条负载，无事件时返回 nil",
             {{"name", "string", false}}, "string|nil"},
            [bus = ctx.script_events](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!bus) return std::monostate{};
                auto name = arg_string(args, 0);
                if (!name) return std::monostate{};
                if (auto payload = bus->poll(*name)) {
                    return *payload;
                }
                return std::monostate{};
            });
        !st) {
        return st;
    }

    // ------------------------------------------------------------------------
    // 跨设备输入动作与轴查询（InputActionMap + 键鼠/手柄）
    // ------------------------------------------------------------------------
    if (auto st = bind(
            {"vx_is_action_down", "查询指定逻辑输入动作当前帧是否处于按下状态（兼容键鼠与手柄）",
             {{"action_name", "string", false}}, "boolean"},
            [win = ctx.window, act = ctx.actions](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!win || !act) return false;
                auto name = arg_string(args, 0);
                if (!name) return false;
                return act->is_action_down(win->input(), *name);
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_is_action_pressed", "查询指定逻辑输入动作是否在当前帧刚被按下（边沿脉冲）",
             {{"action_name", "string", false}}, "boolean"},
            [win = ctx.window, act = ctx.actions](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!win || !act) return false;
                auto name = arg_string(args, 0);
                if (!name) return false;
                return act->is_action_pressed(win->input(), *name);
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_get_axis", "查询指定逻辑输入轴的当前值 [-1, 1]（如 MoveX/MoveY，含手柄死区）",
             {{"axis_name", "string", false}}, "number"},
            [win = ctx.window, act = ctx.actions](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!win || !act) return 0.0;
                auto name = arg_string(args, 0);
                if (!name) return 0.0;
                return static_cast<f64>(act->axis_value(win->input(), *name));
            });
        !st) {
        return st;
    }

    // ------------------------------------------------------------------------
    // 魔兽世界风格战斗系统 API（Phase 29）
    // ------------------------------------------------------------------------
    if (auto st = bind(
            {"vx_combat_get_hp", "获取战斗单位当前生命值 HP",
             {{"entity_id", "number", false}}, "number"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return 0.0;
                auto raw = arg_number(args, 0);
                if (!raw) return 0.0;
                if (const auto* cb = scene->world().try_get<CombatantComponent>(entity_from_number(*raw))) {
                    return static_cast<f64>(cb->hp);
                }
                return 0.0;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_combat_get_max_hp", "获取战斗单位最大生命值 Max HP",
             {{"entity_id", "number", false}}, "number"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return 0.0;
                auto raw = arg_number(args, 0);
                if (!raw) return 0.0;
                if (const auto* cb = scene->world().try_get<CombatantComponent>(entity_from_number(*raw))) {
                    return static_cast<f64>(cb->max_hp);
                }
                return 0.0;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_combat_get_target", "获取战斗单位当前锁定目标的实体 ID（无目标返回 0）",
             {{"entity_id", "number", false}}, "number"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return 0.0;
                auto raw = arg_number(args, 0);
                if (!raw) return 0.0;
                if (auto* cb = scene->world().try_get<CombatantComponent>(entity_from_number(*raw))) {
                    const ecs::Entity tgt = resolve_combat_target(scene->world(), *cb);
                    return tgt.is_valid() ? static_cast<f64>(tgt.raw()) : 0.0;
                }
                return 0.0;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_combat_set_target", "设置战斗单位的锁定目标实体（传 0 清除目标）",
             {{"entity_id", "number", false}, {"target_id", "number", false}}, "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto tgt_raw = arg_number(args, 1);
                if (!raw || !tgt_raw) return false;
                const ecs::Entity actor = entity_from_number(*raw);
                auto* cb = scene->world().try_get<CombatantComponent>(actor);
                if (!cb) return false;
                if (*tgt_raw <= 0.0) {
                    clear_combat_target(scene->world(), actor);
                    return true;
                }
                const ecs::Entity tgt = entity_from_number(*tgt_raw);
                if (!scene->world().alive(tgt) || !scene->world().has<CombatantComponent>(tgt)) {
                    return false;
                }
                cb->target_entity = tgt;
                if (const auto* nc = scene->world().try_get<NameComponent>(tgt)) {
                    cb->target_name = nc->name;
                }
                return true;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_combat_cycle_target", "按 Tab 智能逻辑切换最近/下一个敌对目标并返回其 ID",
             {{"entity_id", "number", false}, {"max_range", "number", true}}, "number"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return 0.0;
                auto raw = arg_number(args, 0);
                if (!raw) return 0.0;
                const f32 range = static_cast<f32>(arg_number(args, 1).value_or(28.0));
                const ecs::Entity tgt = cycle_combat_target(scene->world(), entity_from_number(*raw), range);
                return tgt.is_valid() ? static_cast<f64>(tgt.raw()) : 0.0;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_combat_cast_skill", "释放指定槽位索引（0 起始）的战斗技能",
             {{"entity_id", "number", false}, {"skill_index", "number", false}}, "boolean"},
            [scene = ctx.scene, combat = ctx.combat, audio = ctx.audio](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto slot = arg_number(args, 1);
                if (!raw || !slot || *slot < 0.0) return false;
                return try_cast_skill(*scene, entity_from_number(*raw), static_cast<usize>(*slot), combat, audio);
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_combat_apply_damage", "对目标实体直接结算一次伤害或治疗并返回实际生效数值",
             {{"attacker_id", "number", false}, {"target_id", "number", false}, {"amount", "number", false},
              {"is_crit", "boolean", true}, {"is_heal", "boolean", true}},
             "number"},
            [scene = ctx.scene, combat = ctx.combat, audio = ctx.audio](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return 0.0;
                auto att = arg_number(args, 0);
                auto tgt = arg_number(args, 1);
                auto amt = arg_number(args, 2);
                if (!att || !tgt || !amt) return 0.0;
                const bool crit = arg_bool(args, 3).value_or(false);
                const bool heal = arg_bool(args, 4).value_or(false);
                return static_cast<f64>(apply_combat_damage(
                    *scene,
                    entity_from_number(*att),
                    entity_from_number(*tgt),
                    static_cast<f32>(*amt),
                    "lua_script",
                    crit,
                    heal,
                    combat,
                    audio));
            });
        !st) {
        return st;
    }

    // --- 无缝大世界与 3D 游泳/飞行 API ---
    if (auto st = bind(
            {"vx_world_sample_height", "采样无缝大世界指定 (x, z) 坐标的地形高度",
             {{"x", "number", false}, {"z", "number", false}}, "number"},
            [sw = ctx.seamless_world](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!sw) return 0.0;
                auto x = arg_number(args, 0);
                auto z = arg_number(args, 1);
                if (!x || !z) return 0.0;
                return static_cast<f64>(sw->sample_ground_height(static_cast<f32>(*x), static_cast<f32>(*z)));
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_world_is_hole", "查询无缝大世界指定 (x, z) 是否位于地表洞穴挖洞区域",
             {{"x", "number", false}, {"z", "number", false}}, "boolean"},
            [sw = ctx.seamless_world](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!sw) return false;
                auto x = arg_number(args, 0);
                auto z = arg_number(args, 1);
                if (!x || !z) return false;
                return sw->is_hole_at(static_cast<f32>(*x), static_cast<f32>(*z));
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_world_current_zone", "获取当前无缝大世界所处的区域名称", {}, "string"},
            [sw = ctx.seamless_world](std::span<const script::ScriptValue>) -> script::ScriptValue {
                if (!sw) return std::string{};
                return sw->zone_state().active_zone_name;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_world_loaded_tile_count", "获取当前常驻已加载的流式地形地块数量", {}, "number"},
            [sw = ctx.seamless_world](std::span<const script::ScriptValue>) -> script::ScriptValue {
                if (!sw) return 0.0;
                return static_cast<f64>(sw->stats().loaded_tiles);
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_character_set_flying", "切换指定角色实体的自由飞行模式（true 起飞 / false 降落）",
             {{"entity_id", "number", false}, {"enabled", "boolean", false}}, "boolean"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return false;
                auto raw = arg_number(args, 0);
                auto en = arg_bool(args, 1);
                if (!raw || !en) return false;
                const ecs::Entity e = entity_from_number(*raw);
                if (auto* cc = scene->world().try_get<CharacterControllerComponent>(e)) {
                    if (*en && cc->can_fly && cc->movement_mode != MovementMode::Swimming) {
                        cc->movement_mode = MovementMode::Flying;
                        cc->grounded = false;
                        return true;
                    }
                    if (!*en && cc->movement_mode == MovementMode::Flying) {
                        cc->movement_mode = MovementMode::Ground;
                        return true;
                    }
                }
                return false;
            });
        !st) {
        return st;
    }

    if (auto st = bind(
            {"vx_character_movement_mode", "获取角色当前移动形态（ground / swimming / flying）",
             {{"entity_id", "number", false}}, "string"},
            [scene = ctx.scene](std::span<const script::ScriptValue> args) -> script::ScriptValue {
                if (!scene) return std::string{"ground"};
                auto raw = arg_number(args, 0);
                if (!raw) return std::string{"ground"};
                if (const auto* cc = scene->world().try_get<CharacterControllerComponent>(entity_from_number(*raw))) {
                    switch (cc->movement_mode) {
                    case MovementMode::Ground: return std::string{"ground"};
                    case MovementMode::Swimming: return std::string{"swimming"};
                    case MovementMode::Flying: return std::string{"flying"};
                    }
                }
                return std::string{"ground"};
            });
        !st) {
        return st;
    }

    return ok();
}

// ----------------------------------------------------------------------------
// LuaLS (---@meta) 自动生成器
// ----------------------------------------------------------------------------

std::string generate_luals_definitions(
    const script::ScriptEngine& engine,
    const reflect::TypeRegistry& registry) {
    std::string out;
    out.reserve(8192);

    out += "---@meta\n";
    out += "-- ============================================================================\n";
    out += "-- VitaminX 引擎 LuaLS 智能补全定义文件（由 vx.engine:script_api 自动生成）\n";
    out += "-- 将本文件置于脚本工作区目录（如 editor/），VS Code Lua 插件将自动\n";
    out += "-- 提供完整的 API 参数提示、返回类型校验与反射组件字段文档。\n";
    out += "-- ============================================================================\n\n";

    // 基础数学表类型
    out += "---@class VxVec3 三维向量（Lua 表形式）\n";
    out += "---@field x number\n";
    out += "---@field y number\n";
    out += "---@field z number\n\n";

    // 支持的按键别名
    out += "---@alias VxKeyName\n";
    for (const auto key_name : kSupportedKeyNames) {
        out += std::format("---| '\"{}\"' \n", key_name);
    }
    out += "\n";

    // 从 TypeRegistry 自动导出反射组件定义
    auto types = registry.all_types();
    std::sort(types.begin(), types.end(), [](const reflect::TypeInfo* a, const reflect::TypeInfo* b) {
        return a->name < b->name;
    });

    if (!types.empty()) {
        out += "-- ----------------------------------------------------------------------------\n";
        out += "-- 已注册的反射组件类型（用于 vx_get_prop / vx_set_prop 参考）\n";
        out += "-- ----------------------------------------------------------------------------\n\n";
        for (const reflect::TypeInfo* ti : types) {
            if (!ti) continue;
            const std::string_view short_name = short_type_name(ti->name);
            out += std::format("---@class {} 完整反射名：{}\n", short_name, ti->name);
            for (const auto& prop : ti->properties) {
                const std::string_view lua_type = property_kind_to_lua_type(prop);
                const std::string_view ro_note = prop.is_read_only ? " (只读)" : "";
                out += std::format("---@field {} {}{}\n", prop.name, lua_type, ro_note);
            }
            out += "\n";
        }
    }

    // 导出脚本全局函数定义
    const auto docs = engine.documented_functions();
    out += "-- ----------------------------------------------------------------------------\n";
    out += std::format("-- 引擎全局脚本 API（共 {} 个函数）\n", docs.size());
    out += "-- ----------------------------------------------------------------------------\n\n";
    for (const auto& fn : docs) {
        if (!fn.summary.empty()) {
            out += std::format("---{}\n", fn.summary);
        }
        std::string param_list;
        for (usize i = 0; i < fn.params.size(); ++i) {
            const auto& p = fn.params[i];
            const char* opt_suffix = p.optional ? "?" : "";
            out += std::format("---@param {}{} {}\n", p.name, opt_suffix, p.lua_type);
            if (i > 0) {
                param_list += ", ";
            }
            param_list += p.name;
        }
        if (!fn.return_type.empty() && fn.return_type != "nil") {
            out += std::format("---@return {}\n", fn.return_type);
        }
        out += std::format("function {}({}) end\n\n", fn.name, param_list);
    }

    out += "-- ----------------------------------------------------------------------------\n";
    out += "-- 实体脚本生命周期回调约定\n";
    out += "-- function on_update(entity_id, dt) end\n";
    out += "--   entity_id: number  当前挂载脚本的实体 ID\n";
    out += "--   dt: number         本帧时间增量（秒）\n";
    out += "-- ----------------------------------------------------------------------------\n";

    return out;
}

Status export_luals_definitions(
    const script::ScriptEngine& engine,
    io::VirtualFileSystem& vfs,
    std::string_view virtual_path,
    const reflect::TypeRegistry& registry) {
    const std::string content = generate_luals_definitions(engine, registry);
    return vfs.write_text(virtual_path, content);
}

} // namespace vx::engine
