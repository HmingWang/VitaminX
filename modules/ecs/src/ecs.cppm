// ============================================================================
// 模块：vx.ecs（实体组件系统）
// 功能：基于代际句柄与 SparseSet 组件池的数据导向 ECS 框架，提供多组件视图、
//       线程安全延迟命令缓冲以及基于读写冲突波次的并行系统调度器。
// 子分区：
//   :entity   — Entity 代际句柄与创建/销毁事件
//   :storage  — IComponentPool 与 SparseSet 驱动的 ComponentPool<T>
//   :world    — World 容器与最小池驱动查询 View<Cs...>（支持 parallel_each）
//   :commands — 线程安全延迟结构变更 CommandBuffer
//   :schedule — 多阶段读写冲突波次并行调度器 Schedule/SystemBuilder
// 依赖：vx.core, vx.containers, vx.async, vx.event, vx.reflect
// 用法：
//   import vx.ecs;
//   vx::ecs::World world;
//   auto e = world.create();
//   world.emplace<int>(e, 42);
//   world.view<int>().each([](vx::ecs::Entity id, int& v) { v += 1; });
// ============================================================================
export module vx.ecs;

// 聚合导出 ECS 模块的全部子分区
export import :entity;
export import :storage;
export import :world;
export import :commands;
export import :schedule;
