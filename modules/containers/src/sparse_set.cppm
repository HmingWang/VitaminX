// ============================================================================
// 模块分区：vx.containers:sparse_set（分页稀疏集合）
// 功能：按页延迟分配稀疏表（每页 1024 项），通过交换末尾元素实现 O(1) 删除，
//       同时保持底层键与值数组紧凑连续，便于高缓存命中率的线性遍历与 ECS 存储。
// 核心接口：
//   SparseSet<T, Key>（emplace/try_emplace/erase/find/get/contains/swap_dense）
//   keys(), values(), size(), empty(), clear(), reserve()
// 用法：
//   import vx.containers;
//   vx::SparseSet<float> scores;
//   scores.emplace(10u, 98.5f);
//   if (auto* v = scores.find(10u)) { *v += 1.0f; }
// ============================================================================
export module vx.containers:sparse_set;

import std;
import vx.core;

export namespace vx {

// 分页稀疏集合，提供 O(1) 增删查并保持底层数据紧凑连续存储
template <typename T, typename Key = u32>
    requires std::unsigned_integral<Key>
class SparseSet {
public:
    static constexpr usize kPageSize = 1024;
    static constexpr usize kInvalidIndex = std::numeric_limits<usize>::max();

    SparseSet() = default;

    bool contains(Key key) const noexcept {
        return lookup(key) != kInvalidIndex;
    }

    template <typename... Args>
    T& emplace(Key key, Args&&... args) {
        const usize existing = lookup(key);
        if (existing != kInvalidIndex) {
            dense_values_[existing] = T(std::forward<Args>(args)...);
            return dense_values_[existing];
        }

        const usize dense_idx = dense_keys_.size();
        set_sparse(key, dense_idx);
        dense_keys_.push_back(key);
        dense_values_.emplace_back(std::forward<Args>(args)...);
        return dense_values_.back();
    }

    template <typename... Args>
    std::pair<T&, bool> try_emplace(Key key, Args&&... args) {
        const usize existing = lookup(key);
        if (existing != kInvalidIndex) {
            return {dense_values_[existing], false};
        }

        const usize dense_idx = dense_keys_.size();
        set_sparse(key, dense_idx);
        dense_keys_.push_back(key);
        dense_values_.emplace_back(std::forward<Args>(args)...);
        return {dense_values_.back(), true};
    }

    bool erase(Key key) {
        const usize dense_idx = lookup(key);
        if (dense_idx == kInvalidIndex) {
            return false;
        }

        const usize last_idx = dense_keys_.size() - 1;
        if (dense_idx != last_idx) {
            const Key last_key = dense_keys_[last_idx];
            dense_keys_[dense_idx] = last_key;
            dense_values_[dense_idx] = std::move(dense_values_[last_idx]);
            set_sparse(last_key, dense_idx);
        }

        dense_keys_.pop_back();
        dense_values_.pop_back();
        set_sparse(key, kInvalidIndex);
        return true;
    }

    T* find(Key key) noexcept {
        const usize dense_idx = lookup(key);
        return dense_idx != kInvalidIndex ? &dense_values_[dense_idx] : nullptr;
    }

    const T* find(Key key) const noexcept {
        const usize dense_idx = lookup(key);
        return dense_idx != kInvalidIndex ? &dense_values_[dense_idx] : nullptr;
    }

    T& get(Key key) {
        const usize dense_idx = lookup(key);
        ensure(dense_idx != kInvalidIndex, "SparseSet::get key not found");
        return dense_values_[dense_idx];
    }

    const T& get(Key key) const {
        const usize dense_idx = lookup(key);
        ensure(dense_idx != kInvalidIndex, "SparseSet::get key not found");
        return dense_values_[dense_idx];
    }

    void swap_dense(usize lhs, usize rhs) {
        ensure(lhs < dense_keys_.size() && rhs < dense_keys_.size(),
               "SparseSet::swap_dense index out of range");
        if (lhs == rhs) {
            return;
        }
        const Key key_l = dense_keys_[lhs];
        const Key key_r = dense_keys_[rhs];
        std::swap(dense_keys_[lhs], dense_keys_[rhs]);
        std::swap(dense_values_[lhs], dense_values_[rhs]);
        set_sparse(key_l, rhs);
        set_sparse(key_r, lhs);
    }

    std::span<const Key> keys() const noexcept { return dense_keys_; }
    std::span<T> values() noexcept { return dense_values_; }
    std::span<const T> values() const noexcept { return dense_values_; }

    usize size() const noexcept { return dense_keys_.size(); }
    bool empty() const noexcept { return dense_keys_.empty(); }

    void clear() noexcept {
        for (Key key : dense_keys_) {
            set_sparse(key, kInvalidIndex);
        }
        dense_keys_.clear();
        dense_values_.clear();
    }

    void reserve(usize count) {
        dense_keys_.reserve(count);
        dense_values_.reserve(count);
    }

private:
    using Page = std::array<usize, kPageSize>;

    usize lookup(Key key) const noexcept {
        const usize page_idx = static_cast<usize>(key) / kPageSize;
        if (page_idx >= pages_.size() || !pages_[page_idx]) {
            return kInvalidIndex;
        }
        const usize offset = static_cast<usize>(key) % kPageSize;
        return (*pages_[page_idx])[offset];
    }

    void set_sparse(Key key, usize dense_idx) {
        const usize page_idx = static_cast<usize>(key) / kPageSize;
        const usize offset = static_cast<usize>(key) % kPageSize;
        if (page_idx >= pages_.size()) {
            if (dense_idx == kInvalidIndex) {
                return;
            }
            pages_.resize(page_idx + 1);
        }
        if (!pages_[page_idx]) {
            if (dense_idx == kInvalidIndex) {
                return;
            }
            auto page = std::make_unique<Page>();
            page->fill(kInvalidIndex);
            pages_[page_idx] = std::move(page);
        }
        (*pages_[page_idx])[offset] = dense_idx;
    }

    std::vector<std::unique_ptr<Page>> pages_;
    std::vector<Key> dense_keys_;
    std::vector<T> dense_values_;
};

} // namespace vx
