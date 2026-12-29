// ============================================================================
// 模块：vx.script（可插拔后端的 C++23 模块化热重载脚本系统）
// 功能：在实现单元内严格隔离第三方脚本引擎头文件（默认内建 Lua 5.4.8），
//       对外暴露纯 C++23 模块接口与 IScriptBackend 抽象，支持脚本字符串执行、
//       VFS 内容哈希热重载、强类型原生函数绑定、函数文档元数据（用于 LuaLS
//       自动补全生成）以及数字/字符串/布尔/Vec3 参数互操作。
// 子分区：
//   :vm — ScriptValue、NativeScriptFn、ScriptParamDoc、ScriptFunctionDoc、
//         IScriptBackend、create_default_script_backend() 与 ScriptEngine
// 依赖：vx.core, vx.math, vx.io（内部私有链接 vx_lua）
// 用法：
//   import vx.script;
//   vx::script::ScriptEngine vm;
//   vm.initialize();
//   vm.execute("x = 21 * 2");
//   auto val = vm.get_global_number("x"); // 42.0
// ============================================================================
export module vx.script;

export import :vm;
