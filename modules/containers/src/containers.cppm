// ============================================================================
// 模块：vx.containers（高性能通用容器库）
// 功能：提供面向游戏引擎与数据导向设计的常用容器，涵盖紧凑稀疏集合、
//       代际句柄对象池、栈内联小数组、环形缓冲区与动态位集。
// 子分区：
//   :sparse_set   — 分页稀疏集合 SparseSet<T, Key>，O(1) 增删查与紧凑连续存储
//   :slot_map     — 代际句柄对象池 SlotMap<T, Tag>，安全避免悬空句柄
//   :small_vector — 带栈上内联缓冲的 SmallVector<T, N>
//   :ring_buffer  — 定长环形缓冲区 RingBuffer<T>，支持非默认构造与过对齐类型
//   :bit_set      — 基于 64 位字的动态位集 BitSet，支持位运算与快速置位搜索
// 依赖：vx.core
// 用法：
//   import vx.containers;
//   vx::SlotMap<int> pool;
//   auto h = pool.emplace(42);
//   vx::SmallVector<vx::u32, 8> ids{1, 2, 3};
// ============================================================================
export module vx.containers;

export import :sparse_set;
export import :slot_map;
export import :small_vector;
export import :ring_buffer;
export import :bit_set;
