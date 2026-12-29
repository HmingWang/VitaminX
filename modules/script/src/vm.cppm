// ============================================================================
// 模块分区：vx.script:vm（Lua 5.4 虚拟机与热重载封装）
// 功能：以 PIMPL 彻底隐藏 lua.h，提供安全的多实例 Lua 5.4 VM、FNV-1a VFS
//       脚本热重载、原生 C++ 回调绑定以及全局变量读写与全局函数调用。
// 核心接口：
//   ScriptValue（monostate/bool/f64/std::string/math::Vec3）
//   NativeScriptFn, ScriptEngine（initialize/shutdown/execute/load_vfs_script）
//   reload_if_changed/register_function/call_global/get_global_*/has_global
// 依赖：vx.core, vx.math, vx.io
// 用法：
//   import vx.script;
//   vx::script::ScriptEngine vm;
//   vm.register_function("add", [](std::span<const vx::script::ScriptValue> args) {
//       return vx::script::ScriptValue{std::get<vx::f64>(args[0]) + std::get<vx::f64>(args[1])};
//   });
// ============================================================================
export module vx.script:vm;

import std;
import vx.core;
import vx.math;
import vx.io;

export namespace vx::script {

// 脚本与 C++ 交互的轻量值类型
using ScriptValue = std::variant<std::monostate, bool, f64, std::string, math::Vec3>;

// 原生 C++ 绑定函数签名
using NativeScriptFn = std::function<ScriptValue(std::span<const ScriptValue>)>;

// Lua 5.4 虚拟机封装（严格零 lua.h 头文件泄漏）
class ScriptEngine : public NonMovable {
public:
    ScriptEngine();
    ~ScriptEngine();

    Status initialize();
    void shutdown();
    bool is_initialized() const noexcept;

    // 执行内存 Lua 源码
    Status execute(std::string_view source, std::string_view chunk_name = "chunk");

    // 从 VFS 加载并执行脚本（自动记录内容哈希以便热重载）
    Status load_vfs_script(const io::VirtualFileSystem& vfs, std::string_view virtual_path);

    // 检测 VFS 脚本内容哈希变化，若变化则自动重载并返回 true
    Result<bool> reload_if_changed(const io::VirtualFileSystem& vfs, std::string_view virtual_path);

    // 注册原生 C++ 全局函数到 Lua
    void register_function(std::string name, NativeScriptFn fn);

    // 查询/调用 Lua 全局函数
    bool has_global(std::string_view name) const;
    Result<ScriptValue> call_global(std::string_view name, std::span<const ScriptValue> args = {});

    // 读取常用类型全局变量
    std::optional<f64> get_global_number(std::string_view name) const;
    std::optional<std::string> get_global_string(std::string_view name) const;
    std::optional<bool> get_global_bool(std::string_view name) const;

    usize loaded_script_count() const noexcept;
    u64 script_hash(std::string_view virtual_path) const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace vx::script
