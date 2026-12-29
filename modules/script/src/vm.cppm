// ============================================================================
// 模块分区：vx.script:vm（可插拔脚本虚拟机抽象、Lua 5.4 后端与热重载封装）
// 功能：定义纯 C++23 的 IScriptBackend 抽象接口与脚本 API 文档元数据，默认内置
//       Lua 5.4.8 后端并严格隐藏 lua.h，同时提供 FNV-1a VFS 脚本热重载、强类型
//       原生回调绑定以及全局变量读写与全局函数调用。
// 核心接口：
//   ScriptValue（monostate/bool/f64/std::string/math::Vec3）
//   NativeScriptFn, ScriptParamDoc, ScriptFunctionDoc
//   IScriptBackend, create_default_script_backend()
//   ScriptEngine（initialize/shutdown/backend_name/execute/load_vfs_script）
//   reload_if_changed/register_function/register_documented_function/documented_functions
//   call_global/get_global_*/has_global
// 依赖：vx.core, vx.math, vx.io
// 用法：
//   import vx.script;
//   vx::script::ScriptEngine vm;
//   vm.initialize();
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

// 脚本函数参数文档元数据（用于生成 LuaLS 智能补全与调试文档）
struct ScriptParamDoc {
    std::string name{};
    std::string lua_type{"any"};
    bool optional{false};
};

// 脚本函数文档元数据
struct ScriptFunctionDoc {
    std::string name{};
    std::string summary{};
    std::vector<ScriptParamDoc> params{};
    std::string return_type{"nil"};
};

// 可插拔脚本后端抽象接口（彻底解耦 ScriptEngine 与具体虚拟机实现）
class IScriptBackend : public NonMovable {
public:
    virtual ~IScriptBackend() = default;

    virtual std::string_view backend_name() const noexcept = 0;
    virtual Status initialize() = 0;
    virtual void shutdown() noexcept = 0;
    virtual bool is_initialized() const noexcept = 0;

    virtual Status execute(std::string_view source, std::string_view chunk_name = "chunk") = 0;
    virtual void register_function(std::string name, NativeScriptFn fn) = 0;

    virtual bool has_global(std::string_view name) const = 0;
    virtual Result<ScriptValue> call_global(std::string_view name, std::span<const ScriptValue> args = {}) = 0;

    virtual std::optional<f64> get_global_number(std::string_view name) const = 0;
    virtual std::optional<std::string> get_global_string(std::string_view name) const = 0;
    virtual std::optional<bool> get_global_bool(std::string_view name) const = 0;
};

// 创建默认内建脚本后端（当前为 Lua 5.4.8）
std::unique_ptr<IScriptBackend> create_default_script_backend();

// 通用脚本虚拟机封装（默认使用 Lua 5.4.8，严格零 lua.h 头文件泄漏，可注入自定义后端）
class ScriptEngine : public NonMovable {
public:
    ScriptEngine() = default;
    ~ScriptEngine();

    // 初始化脚本后端；传入 custom_backend 可替换为自定义实现（如测试桩或其他语言 VM）
    Status initialize(std::unique_ptr<IScriptBackend> custom_backend = nullptr);
    void shutdown();
    bool is_initialized() const noexcept;
    std::string_view backend_name() const noexcept;

    // 执行内存脚本源码
    Status execute(std::string_view source, std::string_view chunk_name = "chunk");

    // 从 VFS 加载并执行脚本（自动记录内容哈希以便热重载）
    Status load_vfs_script(const io::VirtualFileSystem& vfs, std::string_view virtual_path);

    // 检测 VFS 脚本内容哈希变化，若变化则自动重载并返回 true
    Result<bool> reload_if_changed(const io::VirtualFileSystem& vfs, std::string_view virtual_path);

    // 注册原生 C++ 全局函数到脚本后端
    void register_function(std::string name, NativeScriptFn fn);

    // 注册带文档元数据的原生全局函数（同时供 LuaLS vx_api.lua 生成器读取）
    Status register_documented_function(ScriptFunctionDoc doc, NativeScriptFn fn);

    // 获取已登记文档的脚本函数元数据列表
    std::span<const ScriptFunctionDoc> documented_functions() const noexcept;

    // 查询/调用脚本全局函数
    bool has_global(std::string_view name) const;
    Result<ScriptValue> call_global(std::string_view name, std::span<const ScriptValue> args = {});

    // 读取常用类型全局变量
    std::optional<f64> get_global_number(std::string_view name) const;
    std::optional<std::string> get_global_string(std::string_view name) const;
    std::optional<bool> get_global_bool(std::string_view name) const;

    usize loaded_script_count() const noexcept;
    u64 script_hash(std::string_view virtual_path) const noexcept;

private:
    std::unique_ptr<IScriptBackend> backend_{};
    std::unordered_map<std::string, u64> script_hashes_{};
    std::vector<ScriptFunctionDoc> docs_{};
};

} // namespace vx::script
