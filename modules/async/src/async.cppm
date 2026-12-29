// ============================================================================
// 模块：vx.async（并发队列、任务系统与线程通道）
// 功能：提供面向游戏引擎多线程架构的并发原语，包含缓存行对齐的无锁队列、
//       支持工作窃取与 DAG 依赖的任务系统，以及有界/无界 MPMC 消息通道。
// 子分区：
//   :queues     — 无锁 SpscQueue<T> 与 Vyukov MpmcQueue<T> 环形队列
//   :job_system — JobCounter、工作窃取 JobSystem（DAG submit_after / parallel_for）
//   :channel    — 线程安全阻塞/非阻塞 MPMC Channel<T>
// 依赖：vx.core
// 用法：
//   import vx.async;
//   vx::async::JobSystem jobs;
//   auto c = jobs.submit([] { /* 后台任务 */ });
//   jobs.wait(c);
// ============================================================================
export module vx.async;

export import :queues;
export import :job_system;
export import :channel;
