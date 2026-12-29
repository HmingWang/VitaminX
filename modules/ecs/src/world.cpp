module vx.ecs;

import std;
import vx.core;
import :entity;
import :world;

namespace vx::ecs {

Entity World::create() {
    u32 index = 0;
    if (!free_indices_.empty()) {
        index = free_indices_.back();
        free_indices_.pop_back();
    } else {
        ensure(entities_.size() < std::numeric_limits<u32>::max(), "World 实体索引已耗尽");
        index = static_cast<u32>(entities_.size());
        entities_.emplace_back();
    }

    EntitySlot& slot = entities_[index];
    slot.alive = true;
    ++alive_count_;

    const Entity entity = Entity::make(index, slot.generation);
    events_.publish(EntityCreatedEvent{entity});
    return entity;
}

bool World::destroy(Entity entity) {
    if (!alive(entity)) {
        return false;
    }

    // 先通知销毁事件，再清理所有组件与更新代际
    events_.publish(EntityDestroyedEvent{entity});

    const u32 index = entity.index();
    for (auto& [type_id, pool_ptr] : pools_) {
        pool_ptr->remove_index(index);
    }

    EntitySlot& slot = entities_[index];
    slot.alive = false;
    ++slot.generation;
    if (slot.generation == 0) {
        // 保持 0 专用于无效句柄
        slot.generation = 1;
    }
    free_indices_.push_back(index);
    --alive_count_;
    return true;
}

bool World::alive(Entity entity) const noexcept {
    if (!entity.is_valid()) {
        return false;
    }
    const u32 index = entity.index();
    if (index >= entities_.size()) {
        return false;
    }
    const EntitySlot& slot = entities_[index];
    return slot.alive && slot.generation == entity.generation();
}

Entity World::entity_from_index(u32 index) const noexcept {
    if (index >= entities_.size() || !entities_[index].alive) {
        return Entity::invalid();
    }
    return Entity::make(index, entities_[index].generation);
}

void World::clear() {
    for (auto& [type_id, pool_ptr] : pools_) {
        pool_ptr->clear();
    }
    entities_.clear();
    free_indices_.clear();
    resources_.clear();
    events_.clear_queued();
    alive_count_ = 0;
}

} // namespace vx::ecs
