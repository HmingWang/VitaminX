// ============================================================================
// 模块分区：vx.reflect:registry（运行时类型与属性注册表）
// 功能：为编辑器检查器、序列化与脚本绑定提供零宏属性元数据注册与动态读写，
//       支持直接成员指针、Getter/Setter 回调及只读属性，并可按名称或 TypeId 查询。
// 核心接口：
//   PropertyKind, deduce_property_kind<T>()
//   PropertyInfo（get_as<T>/set_as<T>）, TypeInfo（find_property）
//   TypeBuilder<T>（property/read_only_property）
//   TypeRegistry（global/register_type/find/all_types/clear）
// 用法：
//   import vx.reflect;
//   struct Stats { int hp{10}; };
//   vx::reflect::TypeRegistry reg;
//   reg.register_type<Stats>().property("hp", &Stats::hp);
//   Stats s;
//   auto hp = reg.find<Stats>()->find_property("hp")->get_as<int>(&s);
// ============================================================================
export module vx.reflect:registry;

import std;
import vx.core;
import :type_id;

export namespace vx::reflect {

enum class PropertyKind : u8 {
    Bool,
    Int32,
    Int64,
    UInt32,
    UInt64,
    Float32,
    Float64,
    String,
    Struct,
    Unknown,
};

template <typename T>
consteval PropertyKind deduce_property_kind() noexcept {
    using U = std::remove_cvref_t<T>;
    if constexpr (std::same_as<U, bool>) {
        return PropertyKind::Bool;
    } else if constexpr (std::same_as<U, i32>) {
        return PropertyKind::Int32;
    } else if constexpr (std::same_as<U, i64>) {
        return PropertyKind::Int64;
    } else if constexpr (std::same_as<U, u32>) {
        return PropertyKind::UInt32;
    } else if constexpr (std::same_as<U, u64>) {
        return PropertyKind::UInt64;
    } else if constexpr (std::same_as<U, f32>) {
        return PropertyKind::Float32;
    } else if constexpr (std::same_as<U, f64>) {
        return PropertyKind::Float64;
    } else if constexpr (std::same_as<U, std::string>) {
        return PropertyKind::String;
    } else if constexpr (std::is_class_v<U>) {
        return PropertyKind::Struct;
    } else {
        return PropertyKind::Unknown;
    }
}

struct PropertyInfo {
    std::string name{};
    TypeId type{};
    PropertyKind kind{PropertyKind::Unknown};
    usize size{0};
    bool is_read_only{false};

    std::function<std::any(const void*)> getter{};
    std::function<bool(void*, const std::any&)> setter{};

    template <typename T>
    Result<T> get_as(const void* instance) const {
        if (!instance || !getter) {
            return err(ErrorCode::InvalidArgument, "property getter is unavailable");
        }
        try {
            return std::any_cast<T>(getter(instance));
        } catch (const std::bad_any_cast&) {
            return err(ErrorCode::InvalidArgument,
                       std::format("property '{}' type mismatch on get", name));
        }
    }

    template <typename T>
    Status set_as(void* instance, T value) const {
        if (is_read_only || !instance || !setter) {
            return err(ErrorCode::Unsupported,
                       std::format("property '{}' is read-only or unavailable", name));
        }
        if (!setter(instance, std::any{std::move(value)})) {
            return err(ErrorCode::InvalidArgument,
                       std::format("property '{}' type mismatch on set", name));
        }
        return ok();
    }
};

struct TypeInfo {
    TypeId id{};
    std::string name{};
    usize size{0};
    usize alignment{0};
    std::function<std::any()> construct_default{};
    std::vector<PropertyInfo> properties{};

    const PropertyInfo* find_property(std::string_view prop_name) const noexcept;
};

template <typename T>
class TypeBuilder {
public:
    explicit TypeBuilder(TypeInfo& info) noexcept : info_(info) {}

    template <typename Field>
    TypeBuilder& property(std::string name, Field T::* member_ptr) {
        PropertyInfo prop;
        prop.name = std::move(name);
        prop.type = type_id<Field>();
        prop.kind = deduce_property_kind<Field>();
        prop.size = sizeof(Field);
        prop.is_read_only = false;
        prop.getter = [member_ptr](const void* instance) -> std::any {
            const auto* obj = static_cast<const T*>(instance);
            return std::any{obj->*member_ptr};
        };
        prop.setter = [member_ptr](void* instance, const std::any& val) -> bool {
            const auto* typed = std::any_cast<Field>(&val);
            if (!typed) {
                return false;
            }
            auto* obj = static_cast<T*>(instance);
            obj->*member_ptr = *typed;
            return true;
        };
        info_.properties.push_back(std::move(prop));
        return *this;
    }

    template <typename Field, typename Getter, typename Setter>
    TypeBuilder& property(std::string name, Getter&& getter, Setter&& setter) {
        PropertyInfo prop;
        prop.name = std::move(name);
        prop.type = type_id<Field>();
        prop.kind = deduce_property_kind<Field>();
        prop.size = sizeof(Field);
        prop.is_read_only = false;
        prop.getter = [g = std::forward<Getter>(getter)](const void* instance) -> std::any {
            const auto* obj = static_cast<const T*>(instance);
            return std::any{Field{g(*obj)}};
        };
        prop.setter = [s = std::forward<Setter>(setter)](void* instance, const std::any& val) -> bool {
            const auto* typed = std::any_cast<Field>(&val);
            if (!typed) {
                return false;
            }
            auto* obj = static_cast<T*>(instance);
            s(*obj, *typed);
            return true;
        };
        info_.properties.push_back(std::move(prop));
        return *this;
    }

    template <typename Field, typename Getter>
    TypeBuilder& read_only_property(std::string name, Getter&& getter) {
        PropertyInfo prop;
        prop.name = std::move(name);
        prop.type = type_id<Field>();
        prop.kind = deduce_property_kind<Field>();
        prop.size = sizeof(Field);
        prop.is_read_only = true;
        prop.getter = [g = std::forward<Getter>(getter)](const void* instance) -> std::any {
            const auto* obj = static_cast<const T*>(instance);
            return std::any{Field{g(*obj)}};
        };
        info_.properties.push_back(std::move(prop));
        return *this;
    }

private:
    TypeInfo& info_;
};

class TypeRegistry : public NonMovable {
public:
    TypeRegistry() = default;

    static TypeRegistry& global();

    template <typename T>
    TypeBuilder<T> register_type(std::string_view custom_name = {}) {
        const TypeId id = type_id<T>();
        TypeInfo info;
        info.id = id;
        info.name = custom_name.empty() ? std::string{type_name<T>()} : std::string{custom_name};
        info.size = sizeof(T);
        info.alignment = alignof(T);
        if constexpr (std::default_initializable<T> && std::copy_constructible<T>) {
            info.construct_default = []() -> std::any { return std::any{T{}}; };
        }
        TypeInfo& stored = insert_or_replace(std::move(info));
        return TypeBuilder<T>{stored};
    }

    const TypeInfo* find(TypeId id) const noexcept;
    const TypeInfo* find(std::string_view name) const noexcept;

    template <typename T>
    const TypeInfo* find() const noexcept {
        return find(type_id<T>());
    }

    std::vector<const TypeInfo*> all_types() const;
    void clear();

private:
    TypeInfo& insert_or_replace(TypeInfo info);

    std::unordered_map<TypeId, std::unique_ptr<TypeInfo>> by_id_;
    std::unordered_map<std::string, TypeId> by_name_;
};

} // namespace vx::reflect
