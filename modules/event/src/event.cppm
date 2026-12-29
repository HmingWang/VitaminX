// ============================================================================
// 模块：vx.event（观察者信号与类型安全事件总线）
// 功能：提供零宏、强类型的事件解耦机制，涵盖可重入安全的 Signal<Args...>
//       以及支持多线程立即派发与帧级延迟队列的 EventBus。
// 子分区：
//   :signal    — ConnectionId、ScopedConnection RAII 守卫与 Signal<Args...>
//   :event_bus — 线程安全 EventBus（subscribe/publish/enqueue/dispatch_queued）
// 依赖：vx.core
// 用法：
//   import vx.event;
//   struct DamageEvent { int amount; };
//   vx::event::EventBus bus;
//   auto conn = bus.subscribe_scoped<DamageEvent>([](const DamageEvent& e) { /* 处理 */ });
//   bus.publish(DamageEvent{10});
// ============================================================================
export module vx.event;

export import :signal;
export import :event_bus;
