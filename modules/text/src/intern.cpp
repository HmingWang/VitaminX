module vx.text;

import std;
import vx.core;
import :intern;

namespace vx::text {

StringInterner& StringInterner::global() {
    static StringInterner instance;
    return instance;
}

StringId StringInterner::intern(std::string_view text) {
    if (text.empty()) {
        return StringId::invalid();
    }

    {
        std::shared_lock lock(mutex_);
        if (const auto it = lookup_.find(text); it != lookup_.end()) {
            return it->second;
        }
    }

    std::unique_lock lock(mutex_);
    if (const auto it = lookup_.find(text); it != lookup_.end()) {
        return it->second;
    }

    ensure(storage_.size() < std::numeric_limits<u32>::max() - 1,
           "StringInterner exhausted u32 string IDs");
    storage_.emplace_back(text);
    const std::string& stored = storage_.back();
    const auto id = StringId::from_raw(static_cast<u32>(storage_.size()));
    lookup_.emplace(std::string_view{stored}, id);
    return id;
}

std::optional<StringId> StringInterner::find(std::string_view text) const {
    if (text.empty()) {
        return StringId::invalid();
    }
    std::shared_lock lock(mutex_);
    if (const auto it = lookup_.find(text); it != lookup_.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::string_view StringInterner::resolve(StringId id) const {
    if (!id.is_valid()) {
        return {};
    }
    std::shared_lock lock(mutex_);
    const auto index = static_cast<usize>(id.raw() - 1);
    if (index >= storage_.size()) {
        return {};
    }
    return storage_[index];
}

usize StringInterner::count() const {
    std::shared_lock lock(mutex_);
    return storage_.size();
}

} // namespace vx::text
