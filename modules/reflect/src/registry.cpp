module vx.reflect;

import std;
import vx.core;
import :registry;

namespace vx::reflect {

const PropertyInfo* TypeInfo::find_property(std::string_view prop_name) const noexcept {
    for (const auto& prop : properties) {
        if (prop.name == prop_name) {
            return &prop;
        }
    }
    return nullptr;
}

TypeRegistry& TypeRegistry::global() {
    static TypeRegistry instance;
    return instance;
}

TypeInfo& TypeRegistry::insert_or_replace(TypeInfo info) {
    const TypeId id = info.id;
    const std::string name = info.name;
    auto ptr = std::make_unique<TypeInfo>(std::move(info));
    TypeInfo& ref = *ptr;
    by_id_.insert_or_assign(id, std::move(ptr));
    by_name_.insert_or_assign(name, id);
    return ref;
}

const TypeInfo* TypeRegistry::find(TypeId id) const noexcept {
    const auto it = by_id_.find(id);
    return it != by_id_.end() ? it->second.get() : nullptr;
}

const TypeInfo* TypeRegistry::find(std::string_view name) const noexcept {
    const auto it = by_name_.find(std::string{name});
    if (it == by_name_.end()) {
        return nullptr;
    }
    return find(it->second);
}

std::vector<const TypeInfo*> TypeRegistry::all_types() const {
    std::vector<const TypeInfo*> out;
    out.reserve(by_id_.size());
    for (const auto& [id, ptr] : by_id_) {
        out.push_back(ptr.get());
    }
    std::sort(out.begin(), out.end(), [](const TypeInfo* a, const TypeInfo* b) {
        return a->name < b->name;
    });
    return out;
}

void TypeRegistry::clear() {
    by_id_.clear();
    by_name_.clear();
}

} // namespace vx::reflect
