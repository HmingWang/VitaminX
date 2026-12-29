// ============================================================================
// 模块：vx.core（核心基础层）
// 功能：VitaminX 的零第三方依赖基础层，提供定宽类型与句柄、跨平台环境检测、
//       错误处理与断言、高精度计时与性能分析、多输出日志以及自定义内存分配器。
// 子分区：
//   :types    — 定宽标量别名、字节单位、不可拷贝/移动基类、Handle/Flags/ScopeExit、FNV-1a 哈希
//   :platform — 编译期 OS/架构/编译器/缓存行检测与运行时宿主环境/目录查询
//   :error    — ErrorCode/Error、Result<T>/Status、ensure/panic 断言机制
//   :time     — Duration、Clock、Stopwatch、FrameTimer 帧计时与 Profiler/ScopedProfile
//   :log      — 分级日志、ConsoleSink/FileSink/MemorySink、Logger 与 CategoryLogger
//   :memory   — IAllocator 接口、Box<T> 智能指针、System/Linear/Pool/FreeList 分配器
// 依赖：无（仅依赖 C++23 标准库 import std;）
// 用法：
//   import vx.core;
//   vx::log::info("OS={}, cache line={}", vx::platform::to_string(vx::platform::kCurrentOS),
//                 vx::platform::kCacheLineSize);
//   vx::mem::LinearAllocator arena{vx::kib(64)};
//   auto* p = arena.create<vx::u32>(42u);
// ============================================================================
export module vx.core;

export import :types;
export import :platform;
export import :error;
export import :time;
export import :log;
export import :memory;
