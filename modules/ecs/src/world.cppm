// ============================================================================
// 模块分区：vx.ecs:world（ECS 世界容器与查询视图）
// 功能：World 集中管理实体生命周期、组件池、全局单例资源与内置事件总线；
//       View<Cs...> 自动选取最小组件池作为驱动，支持顺序与 JobSystem 并行遍历。
// 核心接口：
//   View<Cs...>（size_hint/each/parallel_each）
//   World（create/destroy/alive/emplace/remove/has/try_get/get/pool/find_pool/view）
//   World 全局资源（emplace_resource/has_resource/try_resource/resource/remove_resource）
//   World::events(), World::clear()
// 用法：
//   import vx.ecs;
//   struct Pos { float x, y; };
//   vx::ecs::World world;
//   auto e = world.create();
//   world.emplace<Pos>(e, 1.0f, 2.0f);
//   world.view<Pos>().each([](Pos& p) { p.x += 1.0f; });
// ============================================================================
export module vx.ecs:world;

import std;
import vx.core;
import vx.async;
import vx.event;
import vx.reflect;
import :entity;
import :storage;

export namespace vx::ecs {

class World;

// 多组件查询视图，自动选择元素最少的组件池作为驱动池以减少遍历开销
// 构造过程仅执行只读查找，不修改 World 的组件池映射，适合并行系统使用
template <typename... Cs>
class View {
public:
    static_assert(sizeof...(Cs) > 0, "View 至少需要指定一个组件类型");

    explicit View(World& world) noexcept;

    // 返回驱动池的组件数量（作为匹配实体数上界估计）
    usize size_hint() const noexcept {
        return driver_ ? driver_->size() : 0;
    }

    // 顺序遍历同时拥有全部指定组件的实体
    // 回调函数支持 fn(Entity, Cs&...) 或 fn(Cs&...) 两种签名
    template <typename Fn>
    void each(Fn&& fn) {
        if (!driver_) {
            return;
        }
        const auto indices = driver_->dense_indices();
        for (u32 entity_idx : indices) {
            invoke_if_match(entity_idx, std::forward<Fn>(fn));
        }
    }

    // 使用 JobSystem 并行遍历匹配的实体，适用于计算密集型组件更新
    template <typename Fn>
    void parallel_each(async::JobSystem& jobs, usize batch_size, Fn&& fn) {
        if (!driver_) {
            return;
        }
        const auto indices = driver_->dense_indices();
        jobs.parallel_for(indices.size(), batch_size, [&](usize begin, usize end) {
            for (usize i = begin; i < end; ++i) {
                invoke_if_match(indices[i], fn);
            }
        });
    }

private:
    void init_driver() noexcept {
        bool all_present = true;
        usize min_size = std::numeric_limits<usize>::max();
        IComponentPool* chosen = nullptr;

        std::apply([&](auto*... pool_ptrs) {
            ((pool_ptrs == nullptr ? (all_present = false) : false), ...);
            if (all_present) {
                (([&](auto* p) {
                    const usize sz = p->size();
                    if (sz < min_size) {
                        min_size = sz;
                        chosen = p;
                    }
                })(pool_ptrs), ...);
            }
        }, pools_);

        driver_ = all_present ? chosen : nullptr;
    }

    template <typename Fn>
    void invoke_if_match(u32 entity_idx, Fn&& fn);

    World* world_{nullptr};
    std::tuple<ComponentPool<Cs>*...> pools_{};
    IComponentPool* driver_{nullptr};
};

// ECS 世界容器，统一管理实体生命周期、组件存储池、全局资源与内置事件总线
class World : public NonMovable {
public:
    World() = default;

    // 创建新实体并发布 EntityCreatedEvent
    Entity create();

    // 销毁实体、移除其全部组件并发布 EntityDestroyedEvent
    bool destroy(Entity entity);

    // 判断实体句柄当前是否存活
    bool alive(Entity entity) const noexcept;

    // 当前存活实体数量
    usize entity_count() const noexcept { return alive_count_; }

    // 根据槽位索引构造当前存活实体的句柄（无效时返回 invalid）
    Entity entity_from_index(u32 index) const noexcept;

    // 为存活实体添加或覆盖组件
    template <typename T, typename... Args>
    T& emplace(Entity entity, Args&&... args) {
        ensure(alive(entity), "World::emplace 操作了已销毁或无效的实体");
        return pool<T>().emplace(entity.index(), std::forward<Args>(args)...);
    }

    // 移除实体上的指定组件
    template <typename T>
    bool remove(Entity entity) {
        if (!alive(entity)) {
            return false;
        }
        auto* p = find_pool<T>();
        return p ? p->remove_index(entity.index()) : false;
    }

    // 判断实体是否拥有指定组件
    template <typename T>
    bool has(Entity entity) const noexcept {
        if (!alive(entity)) {
            return false;
        }
        const auto* p = find_pool<T>();
        return p ? p->contains_index(entity.index()) : false;
    }

    // 安全获取组件指针，不存在或实体无效时返回 nullptr
    template <typename T>
    T* try_get(Entity entity) noexcept {
        if (!alive(entity)) {
            return nullptr;
        }
        auto* p = find_pool<T>();
        return p ? p->find(entity.index()) : nullptr;
    }

    template <typename T>
    const T* try_get(Entity entity) const noexcept {
        if (!alive(entity)) {
            return nullptr;
        }
        const auto* p = find_pool<T>();
        return p ? p->find(entity.index()) : nullptr;
    }

    // 获取组件引用（调用前需确保实体存活且拥有该组件）
    template <typename T>
    T& get(Entity entity) {
        T* ptr = try_get<T>(entity);
        ensure(ptr != nullptr, "World::get 实体缺少指定组件");
        return *ptr;
    }

    template <typename T>
    const T& get(Entity entity) const {
        const T* ptr = try_get<T>(entity);
        ensure(ptr != nullptr, "World::get 实体缺少指定组件");
        return *ptr;
    }

    // 获取指定组件类型的池，若不存在则自动创建
    template <typename T>
    ComponentPool<T>& pool() {
        const reflect::TypeId id = reflect::type_id<T>();
        if (auto it = pools_.find(id); it != pools_.end()) {
            return *static_cast<ComponentPool<T>*>(it->second.get());
        }
        auto created = std::make_unique<ComponentPool<T>>();
        auto* raw = created.get();
        pools_.emplace(id, std::move(created));
        return *raw;
    }

    // 只读查找组件池，不会插入新池，并行系统可安全调用
    template <typename T>
    ComponentPool<T>* find_pool() noexcept {
        const auto it = pools_.find(reflect::type_id<T>());
        return it != pools_.end() ? static_cast<ComponentPool<T>*>(it->second.get()) : nullptr;
    }

    template <typename T>
    const ComponentPool<T>* find_pool() const noexcept {
        const auto it = pools_.find(reflect::type_id<T>());
        return it != pools_.end() ? static_cast<const ComponentPool<T>*>(it->second.get()) : nullptr;
    }

    // 构造多组件查询视图
    template <typename... Cs>
    View<Cs...> view() noexcept {
        return View<Cs...>{*this};
    }

    // 全局资源（单例）管理接口
    template <typename R, typename... Args>
    R& emplace_resource(Args&&... args) {
        const reflect::TypeId id = reflect::type_id<R>();
        auto holder = std::make_shared<R>(std::forward<Args>(args)...);
        auto* raw = holder.get();
        resources_.insert_or_assign(id, std::move(holder));
        return *raw;
    }

    template <typename R>
    bool has_resource() const noexcept {
        return resources_.find(reflect::type_id<R>()) != resources_.end();
    }

    template <typename R>
    R* try_resource() noexcept {
        const auto it = resources_.find(reflect::type_id<R>());
        return it != resources_.end() ? static_cast<R*>(it->second.get()) : nullptr;
    }

    template <typename R>
    const R* try_resource() const noexcept {
        const auto it = resources_.find(reflect::type_id<R>());
        return it != resources_.end() ? static_cast<const R*>(it->second.get()) : nullptr;
    }

    template <typename R>
    R& resource() {
        R* ptr = try_resource<R>();
        ensure(ptr != nullptr, "World::resource 未找到指定全局资源");
        return *ptr;
    }

    template <typename R>
    const R& resource() const {
        const R* ptr = try_resource<R>();
        ensure(ptr != nullptr, "World::resource 未找到指定全局资源");
        return *ptr;
    }

    template <typename R>
    bool remove_resource() {
        return resources_.erase(reflect::type_id<R>()) > 0;
    }

    // 获取世界内置事件总线
    event::EventBus& events() noexcept { return events_; }
    const event::EventBus& events() const noexcept { return events_; }

    // 清空所有实体、组件与全局资源
    void clear();

private:
    struct EntitySlot {
        u32 generation{1};
        bool alive{false};
    };

    std::vector<EntitySlot> entities_;
    std::vector<u32> free_indices_;
    usize alive_count_{0};

    std::unordered_map<reflect::TypeId, std::unique_ptr<IComponentPool>> pools_;
    std::unordered_map<reflect::TypeId, std::shared_ptr<void>> resources_;
    event::EventBus events_;
};

// View 依赖 World 完整定义，在此提供内联实现
template <typename... Cs>
View<Cs...>::View(World& world) noexcept
    : world_(&world),
      pools_{world.template find_pool<Cs>()...} {
    init_driver();
}

template <typename... Cs>
template <typename Fn>
void View<Cs...>::invoke_if_match(u32 entity_idx, Fn&& fn) {
    const auto comps = std::apply([&](auto*... pool_ptrs) {
        return std::tuple<Cs*...>{pool_ptrs->find(entity_idx)...};
    }, pools_);

    const bool matched = std::apply([](auto*... ptrs) {
        return ((ptrs != nullptr) && ...);
    }, comps);
    if (!matched) {
        return;
    }

    if constexpr (std::invocable<Fn&, Entity, Cs&...>) {
        const Entity e = world_->entity_from_index(entity_idx);
        std::apply([&](auto*... ptrs) {
            std::invoke(fn, e, (*ptrs)...);
        }, comps);
    } else {
        static_assert(std::invocable<Fn&, Cs&...>,
                      "View::each 回调签名必须是 (Entity, Cs&...) 或 (Cs&...)");
        std::apply([&](auto*... ptrs) {
            std::invoke(fn, (*ptrs)...);
        }, comps);
    }
}

} // namespace vx::ecs
