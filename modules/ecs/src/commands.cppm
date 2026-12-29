// ============================================================================
// 模块分区：vx.ecs:commands（延迟结构变更命令缓冲）
// 功能：提供线程安全的延迟命令队列，允许并行系统在遍历期间安全录制创建/销毁
//       实体与增删组件操作，再于阶段边界由主线程统一 apply 提交。
// 核心接口：
//   CommandBuffer（spawn/destroy/emplace/remove/defer/apply/pending_count/clear）
// 用法：
//   import vx.ecs;
//   vx::ecs::World world;
//   vx::ecs::CommandBuffer cmd;
//   cmd.spawn([](vx::ecs::World& w, vx::ecs::Entity e) { w.emplace<int>(e, 7); });
//   cmd.apply(world);
// ============================================================================
export module vx.ecs:commands;

import std;
import vx.core;
import :entity;
import :world;

export namespace vx::ecs {

// 线程安全的延迟结构变更命令缓冲，可在并行系统中安全录制，并在阶段边界统一提交
class CommandBuffer : public NonMovable {
public:
    CommandBuffer() = default;

    // 延迟创建实体，可选在创建后立即执行初始化回调
    void spawn(std::function<void(World&, Entity)> on_created = {}) {
        defer([init = std::move(on_created)](World& world) mutable {
            const Entity entity = world.create();
            if (init) {
                init(world, entity);
            }
        });
    }

    // 延迟销毁实体
    void destroy(Entity entity) {
        defer([entity](World& world) {
            (void)world.destroy(entity);
        });
    }

    // 延迟为实体添加或覆盖组件
    template <typename T>
    void emplace(Entity entity, T component) {
        defer([entity, comp = std::move(component)](World& world) mutable {
            if (world.alive(entity)) {
                world.emplace<T>(entity, std::move(comp));
            }
        });
    }

    // 延迟移除实体上的指定组件
    template <typename T>
    void remove(Entity entity) {
        defer([entity](World& world) {
            (void)world.remove<T>(entity);
        });
    }

    // 延迟执行任意结构修改闭包
    void defer(std::function<void(World&)> fn) {
        if (!fn) {
            return;
        }
        std::lock_guard lock(mutex_);
        commands_.push_back(std::move(fn));
    }

    // 在主线程安全应用全部待处理命令，返回实际执行条数
    usize apply(World& world) {
        std::vector<std::function<void(World&)>> batch;
        {
            std::lock_guard lock(mutex_);
            batch.swap(commands_);
        }
        for (auto& cmd : batch) {
            cmd(world);
        }
        return batch.size();
    }

    // 返回当前尚未提交的命令数量
    usize pending_count() const {
        std::lock_guard lock(mutex_);
        return commands_.size();
    }

    // 丢弃所有尚未提交的命令
    void clear() {
        std::lock_guard lock(mutex_);
        commands_.clear();
    }

private:
    mutable std::mutex mutex_;
    std::vector<std::function<void(World&)>> commands_;
};

} // namespace vx::ecs
