// ============================================================================
// 模块分区：vx.ecs:storage（组件存储池）
// 功能：以类型擦除接口 IComponentPool 统一管理异构组件生命周期，底层采用
//       vx::SparseSet 驱动的 ComponentPool<T> 实现 O(1) 增删查与紧凑内存遍历。
// 核心接口：
//   IComponentPool（component_type/contains_index/remove_index/size/dense_indices/clear）
//   ComponentPool<T>（emplace/try_emplace/find/get/values）
// 用法：
//   import vx.ecs;
//   vx::ecs::ComponentPool<float> hp;
//   hp.emplace(0u, 100.0f);
//   for (float& v : hp.values()) { v *= 0.5f; }
// ============================================================================
export module vx.ecs:storage;

import std;
import vx.core;
import vx.containers;
import vx.reflect;

export namespace vx::ecs {

// 类型擦除的组件存储池接口，供 World 统一管理与清理组件
class IComponentPool {
public:
    virtual ~IComponentPool() = default;

    // 返回组件编译期类型标识
    virtual reflect::TypeId component_type() const noexcept = 0;

    // 判断指定实体索引是否拥有该组件
    virtual bool contains_index(u32 entity_index) const noexcept = 0;

    // 移除指定实体索引上的组件，返回是否实际删除
    virtual bool remove_index(u32 entity_index) = 0;

    // 返回当前存储的组件数量
    virtual usize size() const noexcept = 0;

    // 返回紧凑排列的所有实体索引
    virtual std::span<const u32> dense_indices() const noexcept = 0;

    // 清空池内全部组件
    virtual void clear() noexcept = 0;
};

// 基于 SparseSet 的具体类型组件池，保证同类型组件在内存中紧凑连续
template <typename T>
class ComponentPool final : public IComponentPool {
public:
    ComponentPool() = default;

    reflect::TypeId component_type() const noexcept override {
        return reflect::type_id<T>();
    }

    bool contains_index(u32 entity_index) const noexcept override {
        return storage_.contains(entity_index);
    }

    bool remove_index(u32 entity_index) override {
        return storage_.erase(entity_index);
    }

    usize size() const noexcept override {
        return storage_.size();
    }

    std::span<const u32> dense_indices() const noexcept override {
        return storage_.keys();
    }

    void clear() noexcept override {
        storage_.clear();
    }

    // 在指定实体索引处构造或覆盖组件
    template <typename... Args>
    T& emplace(u32 entity_index, Args&&... args) {
        return storage_.emplace(entity_index, std::forward<Args>(args)...);
    }

    // 仅当组件不存在时构造，返回组件引用与是否新插入
    template <typename... Args>
    std::pair<T&, bool> try_emplace(u32 entity_index, Args&&... args) {
        return storage_.try_emplace(entity_index, std::forward<Args>(args)...);
    }

    // 查找组件指针，不存在时返回 nullptr
    T* find(u32 entity_index) noexcept {
        return storage_.find(entity_index);
    }

    const T* find(u32 entity_index) const noexcept {
        return storage_.find(entity_index);
    }

    // 获取组件引用（调用前需确保组件存在）
    T& get(u32 entity_index) {
        return storage_.get(entity_index);
    }

    const T& get(u32 entity_index) const {
        return storage_.get(entity_index);
    }

    // 访问紧凑连续的组件数组
    std::span<T> values() noexcept {
        return storage_.values();
    }

    std::span<const T> values() const noexcept {
        return storage_.values();
    }

private:
    SparseSet<T, u32> storage_;
};

} // namespace vx::ecs
