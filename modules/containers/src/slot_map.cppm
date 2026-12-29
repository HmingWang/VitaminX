// ============================================================================
// 模块分区：vx.containers:slot_map（代际句柄对象池）
// 功能：将槽位代际号编码进 vx::Handle<Tag>，每次删除递增代际以防止旧句柄误访问
//       复用槽位；内部使用紧凑数组保存实体值，兼顾 O(1) 随机访问与高速遍历。
// 核心接口：
//   SlotMap<T, Tag>（HandleType, emplace/insert/contains/get/erase）
//   values(), for_each(), size(), empty(), clear(), reserve()
// 用法：
//   import vx.containers;
//   vx::SlotMap<std::string> assets;
//   auto id = assets.emplace("hero.mesh");
//   if (auto* name = assets.get(id)) { /* 安全访问 */ }
//   assets.erase(id); // 旧 id 自动失效
// ============================================================================
export module vx.containers:slot_map;

import std;
import vx.core;

export namespace vx {

// 基于代际句柄的紧凑对象池，提供 O(1) 插入、查找与安全删除
template <typename T, typename Tag = T>
class SlotMap {
public:
    using HandleType = Handle<Tag>;

    SlotMap() = default;

    template <typename... Args>
    HandleType emplace(Args&&... args) {
        u32 slot_idx = 0;
        if (!free_slots_.empty()) {
            slot_idx = free_slots_.back();
            free_slots_.pop_back();
        } else {
            ensure(slots_.size() < std::numeric_limits<u32>::max(), "SlotMap exhausted u32 slot indices");
            slot_idx = static_cast<u32>(slots_.size());
            slots_.emplace_back();
        }

        const auto dense_idx = static_cast<u32>(dense_values_.size());
        Slot& slot = slots_[slot_idx];
        slot.dense_index = dense_idx;
        slot.occupied = true;

        dense_values_.emplace_back(std::forward<Args>(args)...);
        dense_to_slot_.push_back(slot_idx);

        return HandleType::make(slot_idx, slot.generation);
    }

    HandleType insert(const T& value) {
        return emplace(value);
    }

    HandleType insert(T&& value) {
        return emplace(std::move(value));
    }

    bool contains(HandleType handle) const noexcept {
        if (!handle.is_valid()) {
            return false;
        }
        const u32 idx = handle.index();
        if (idx >= slots_.size()) {
            return false;
        }
        const Slot& slot = slots_[idx];
        return slot.occupied && slot.generation == handle.generation();
    }

    T* get(HandleType handle) noexcept {
        if (!contains(handle)) {
            return nullptr;
        }
        return &dense_values_[slots_[handle.index()].dense_index];
    }

    const T* get(HandleType handle) const noexcept {
        if (!contains(handle)) {
            return nullptr;
        }
        return &dense_values_[slots_[handle.index()].dense_index];
    }

    bool erase(HandleType handle) {
        if (!contains(handle)) {
            return false;
        }

        const u32 slot_idx = handle.index();
        Slot& slot = slots_[slot_idx];
        const usize dense_idx = slot.dense_index;
        const usize last_idx = dense_values_.size() - 1;

        if (dense_idx != last_idx) {
            dense_values_[dense_idx] = std::move(dense_values_[last_idx]);
            const u32 moved_slot_idx = dense_to_slot_[last_idx];
            dense_to_slot_[dense_idx] = moved_slot_idx;
            slots_[moved_slot_idx].dense_index = static_cast<u32>(dense_idx);
        }

        dense_values_.pop_back();
        dense_to_slot_.pop_back();

        slot.occupied = false;
        ++slot.generation;
        if (slot.generation == 0) {
            slot.generation = 1;
        }
        free_slots_.push_back(slot_idx);
        return true;
    }

    std::span<T> values() noexcept { return dense_values_; }
    std::span<const T> values() const noexcept { return dense_values_; }

    template <typename Fn>
    void for_each(Fn&& fn) {
        for (usize i = 0; i < dense_values_.size(); ++i) {
            const u32 slot_idx = dense_to_slot_[i];
            fn(HandleType::make(slot_idx, slots_[slot_idx].generation), dense_values_[i]);
        }
    }

    template <typename Fn>
    void for_each(Fn&& fn) const {
        for (usize i = 0; i < dense_values_.size(); ++i) {
            const u32 slot_idx = dense_to_slot_[i];
            fn(HandleType::make(slot_idx, slots_[slot_idx].generation), dense_values_[i]);
        }
    }

    usize size() const noexcept { return dense_values_.size(); }
    bool empty() const noexcept { return dense_values_.empty(); }

    void clear() noexcept {
        for (u32 slot_idx : dense_to_slot_) {
            Slot& slot = slots_[slot_idx];
            slot.occupied = false;
            ++slot.generation;
            if (slot.generation == 0) {
                slot.generation = 1;
            }
            free_slots_.push_back(slot_idx);
        }
        dense_values_.clear();
        dense_to_slot_.clear();
    }

    void reserve(usize count) {
        dense_values_.reserve(count);
        dense_to_slot_.reserve(count);
        slots_.reserve(count);
    }

private:
    struct Slot {
        u32 dense_index{0};
        u32 generation{1};
        bool occupied{false};
    };

    std::vector<Slot> slots_;
    std::vector<u32> free_slots_;
    std::vector<T> dense_values_;
    std::vector<u32> dense_to_slot_;
};

} // namespace vx
