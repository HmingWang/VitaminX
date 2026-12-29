// ============================================================================
// 模块分区：vx.ecs:entity（实体句柄与生命周期事件）
// 功能：定义强类型代际实体句柄 Entity 以及由 World::events() 发布的
//       实体创建/销毁事件类型，避免使用已销毁实体的过期句柄。
// 核心接口：
//   EntityTag, Entity（vx::Handle<EntityTag>）
//   EntityCreatedEvent, EntityDestroyedEvent
// 用法：
//   import vx.ecs;
//   vx::ecs::World world;
//   auto c = world.events().subscribe_scoped<vx::ecs::EntityCreatedEvent>(
//       [](const vx::ecs::EntityCreatedEvent& ev) { /* 记录新建实体 */ });
//   vx::ecs::Entity e = world.create();
// ============================================================================
export module vx.ecs:entity;

import std;
import vx.core;

export namespace vx::ecs {

// 实体句柄标签，用于与其它强类型 Handle 区分
struct EntityTag {};

// 带代际校验的实体句柄，低 32 位为槽位索引，高 32 位为代际号
using Entity = Handle<EntityTag>;

// 实体创建事件（通过 World::events() 发布）
struct EntityCreatedEvent {
    Entity entity{};
};

// 实体销毁事件（通过 World::events() 发布，在组件清理前触发）
struct EntityDestroyedEvent {
    Entity entity{};
};

} // namespace vx::ecs
