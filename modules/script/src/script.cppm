// ============================================================================
// 模块：vx.script（基于 Lua 5.4.8 的 C++23 模块化热重载脚本系统）
// 功能：在实现单元内严格隔离 Lua C 头文件，对外暴露纯 C++23 模块接口，
//       支持脚本字符串执行、VFS 内容哈希热重载、强类型原生函数注册与调用，
//       以及数字/字符串/布尔/Vec3 参数互操作。
// 子分区：
//   :vm — ScriptValue、NativeScriptFn 与 ScriptEngine（PIMPL 封装 Lua 5.4 VM）
// 依赖：vx.core, vx.math, vx.io（内部私有链接 vx_lua）
// 用法：
//   import vx.script;
//   vx::script::ScriptEngine vm;
//   vm.execute("x = 21 * 2");
//   auto val = vm.get_global_number("x"); // 42.0
// ============================================================================
export module vx.script;

export import :vm;
