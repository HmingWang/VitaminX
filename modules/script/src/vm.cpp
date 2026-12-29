module;

// 严格将 Lua C 头文件隔离在模块实现单元的全局模块片段中
#include <lua.hpp>

module vx.script;

import std;
import vx.core;
import vx.math;
import vx.io;

namespace vx::script {

namespace {

u64 fnv1a_hash(std::string_view data) noexcept {
    u64 h = 14695981039346656037ull;
    for (char c : data) {
        h ^= static_cast<u8>(c);
        h *= 1099511628211ull;
    }
    return h;
}

void push_script_value(lua_State* L, const ScriptValue& v) {
    if (std::holds_alternative<std::monostate>(v)) {
        lua_pushnil(L);
    } else if (const auto* b = std::get_if<bool>(&v)) {
        lua_pushboolean(L, *b ? 1 : 0);
    } else if (const auto* d = std::get_if<f64>(&v)) {
        lua_pushnumber(L, *d);
    } else if (const auto* s = std::get_if<std::string>(&v)) {
        lua_pushlstring(L, s->data(), s->size());
    } else if (const auto* vec = std::get_if<math::Vec3>(&v)) {
        lua_createtable(L, 0, 3);
        lua_pushnumber(L, static_cast<lua_Number>(vec->x));
        lua_setfield(L, -2, "x");
        lua_pushnumber(L, static_cast<lua_Number>(vec->y));
        lua_setfield(L, -2, "y");
        lua_pushnumber(L, static_cast<lua_Number>(vec->z));
        lua_setfield(L, -2, "z");
    }
}

ScriptValue pop_script_value(lua_State* L, int idx) {
    const int t = lua_type(L, idx);
    switch (t) {
    case LUA_TBOOLEAN:
        return ScriptValue{lua_toboolean(L, idx) != 0};
    case LUA_TNUMBER:
        return ScriptValue{static_cast<f64>(lua_tonumber(L, idx))};
    case LUA_TSTRING: {
        std::size_t len = 0;
        const char* str = lua_tolstring(L, idx, &len);
        return ScriptValue{std::string{str ? str : "", len}};
    }
    case LUA_TTABLE: {
        lua_getfield(L, idx, "x");
        lua_getfield(L, idx, "y");
        lua_getfield(L, idx, "z");
        const bool is_vec = lua_isnumber(L, -3) && lua_isnumber(L, -2) && lua_isnumber(L, -1);
        math::Vec3 vec{};
        if (is_vec) {
            vec.x = static_cast<f32>(lua_tonumber(L, -3));
            vec.y = static_cast<f32>(lua_tonumber(L, -2));
            vec.z = static_cast<f32>(lua_tonumber(L, -1));
        }
        lua_pop(L, 3);
        if (is_vec) {
            return ScriptValue{vec};
        }
        return ScriptValue{std::monostate{}};
    }
    default:
        return ScriptValue{std::monostate{}};
    }
}

int lua_trampoline(lua_State* L) {
    auto* fn = static_cast<NativeScriptFn*>(lua_touserdata(L, lua_upvalueindex(1)));
    if (!fn || !(*fn)) {
        lua_pushnil(L);
        return 1;
    }
    const int argc = lua_gettop(L);
    std::vector<ScriptValue> args;
    args.reserve(static_cast<usize>(std::max(0, argc)));
    for (int i = 1; i <= argc; ++i) {
        args.push_back(pop_script_value(L, i));
    }
    ScriptValue ret = (*fn)(args);
    push_script_value(L, ret);
    return 1;
}

} // namespace

struct ScriptEngine::Impl {
    lua_State* L{nullptr};
    std::unordered_map<std::string, std::unique_ptr<NativeScriptFn>> bindings{};
    std::unordered_map<std::string, u64> script_hashes{};
};

ScriptEngine::ScriptEngine() : impl_(std::make_unique<Impl>()) {}

ScriptEngine::~ScriptEngine() {
    shutdown();
}

Status ScriptEngine::initialize() {
    if (impl_->L) {
        return ok();
    }
    impl_->L = luaL_newstate();
    if (!impl_->L) {
        return err(ErrorCode::InternalError, "创建 Lua 5.4 状态机失败");
    }
    luaL_openlibs(impl_->L);
    return ok();
}

void ScriptEngine::shutdown() {
    if (!impl_) {
        return;
    }
    if (impl_->L) {
        lua_close(impl_->L);
        impl_->L = nullptr;
    }
    impl_->bindings.clear();
    impl_->script_hashes.clear();
}

bool ScriptEngine::is_initialized() const noexcept {
    return impl_ && impl_->L != nullptr;
}

Status ScriptEngine::execute(std::string_view source, std::string_view chunk_name) {
    if (!impl_->L) {
        if (auto st = initialize(); !st) {
            return st;
        }
    }
    const std::string name_copy{chunk_name};
    const int load_rc = luaL_loadbufferx(impl_->L, source.data(), source.size(), name_copy.c_str(), "t");
    if (load_rc != LUA_OK) {
        const char* msg = lua_tostring(impl_->L, -1);
        std::string err_str = msg ? msg : "Lua 语法错误";
        lua_pop(impl_->L, 1);
        return err(ErrorCode::InvalidArgument, err_str);
    }
    const int call_rc = lua_pcall(impl_->L, 0, LUA_MULTRET, 0);
    if (call_rc != LUA_OK) {
        const char* msg = lua_tostring(impl_->L, -1);
        std::string err_str = msg ? msg : "Lua 运行时错误";
        lua_pop(impl_->L, 1);
        return err(ErrorCode::InternalError, err_str);
    }
    lua_settop(impl_->L, 0);
    return ok();
}

Status ScriptEngine::load_vfs_script(const io::VirtualFileSystem& vfs, std::string_view virtual_path) {
    auto text_res = vfs.read_text(virtual_path);
    if (!text_res) {
        return std::unexpected(text_res.error());
    }
    const u64 h = fnv1a_hash(*text_res);
    auto st = execute(*text_res, virtual_path);
    if (st) {
        impl_->script_hashes[std::string{virtual_path}] = h;
    }
    return st;
}

Result<bool> ScriptEngine::reload_if_changed(const io::VirtualFileSystem& vfs, std::string_view virtual_path) {
    auto text_res = vfs.read_text(virtual_path);
    if (!text_res) {
        return std::unexpected(text_res.error());
    }
    const u64 h = fnv1a_hash(*text_res);
    const std::string key{virtual_path};
    if (auto it = impl_->script_hashes.find(key); it != impl_->script_hashes.end() && it->second == h) {
        return false;
    }
    if (auto st = execute(*text_res, virtual_path); !st) {
        return std::unexpected(st.error());
    }
    impl_->script_hashes[key] = h;
    return true;
}

void ScriptEngine::register_function(std::string name, NativeScriptFn fn) {
    if (!impl_->L) {
        (void)initialize();
    }
    auto holder = std::make_unique<NativeScriptFn>(std::move(fn));
    NativeScriptFn* raw = holder.get();
    impl_->bindings[name] = std::move(holder);
    lua_pushlightuserdata(impl_->L, raw);
    lua_pushcclosure(impl_->L, lua_trampoline, 1);
    lua_setglobal(impl_->L, name.c_str());
}

bool ScriptEngine::has_global(std::string_view name) const {
    if (!impl_->L) {
        return false;
    }
    const std::string copy{name};
    const int t = lua_getglobal(impl_->L, copy.c_str());
    lua_pop(impl_->L, 1);
    return t != LUA_TNIL;
}

Result<ScriptValue> ScriptEngine::call_global(std::string_view name, std::span<const ScriptValue> args) {
    if (!impl_->L) {
        return err(ErrorCode::InternalError, "Lua VM 尚未初始化");
    }
    const std::string copy{name};
    const int t = lua_getglobal(impl_->L, copy.c_str());
    if (t != LUA_TFUNCTION) {
        lua_pop(impl_->L, 1);
        return err(ErrorCode::NotFound, std::format("Lua 全局函数 '{}' 不存在", name));
    }
    for (const auto& a : args) {
        push_script_value(impl_->L, a);
    }
    if (lua_pcall(impl_->L, static_cast<int>(args.size()), 1, 0) != LUA_OK) {
        const char* msg = lua_tostring(impl_->L, -1);
        std::string err_str = msg ? msg : "Lua 函数调用错误";
        lua_pop(impl_->L, 1);
        return err(ErrorCode::InternalError, err_str);
    }
    ScriptValue ret = pop_script_value(impl_->L, -1);
    lua_pop(impl_->L, 1);
    return ret;
}

std::optional<f64> ScriptEngine::get_global_number(std::string_view name) const {
    if (!impl_->L) return std::nullopt;
    const std::string copy{name};
    lua_getglobal(impl_->L, copy.c_str());
    std::optional<f64> out;
    if (lua_isnumber(impl_->L, -1)) {
        out = static_cast<f64>(lua_tonumber(impl_->L, -1));
    }
    lua_pop(impl_->L, 1);
    return out;
}

std::optional<std::string> ScriptEngine::get_global_string(std::string_view name) const {
    if (!impl_->L) return std::nullopt;
    const std::string copy{name};
    lua_getglobal(impl_->L, copy.c_str());
    std::optional<std::string> out;
    if (lua_isstring(impl_->L, -1)) {
        std::size_t len = 0;
        if (const char* s = lua_tolstring(impl_->L, -1, &len)) {
            out = std::string{s, len};
        }
    }
    lua_pop(impl_->L, 1);
    return out;
}

std::optional<bool> ScriptEngine::get_global_bool(std::string_view name) const {
    if (!impl_->L) return std::nullopt;
    const std::string copy{name};
    lua_getglobal(impl_->L, copy.c_str());
    std::optional<bool> out;
    if (lua_isboolean(impl_->L, -1)) {
        out = (lua_toboolean(impl_->L, -1) != 0);
    }
    lua_pop(impl_->L, 1);
    return out;
}

usize ScriptEngine::loaded_script_count() const noexcept {
    return impl_ ? impl_->script_hashes.size() : 0u;
}

u64 ScriptEngine::script_hash(std::string_view virtual_path) const noexcept {
    if (!impl_) return 0u;
    if (auto it = impl_->script_hashes.find(std::string{virtual_path}); it != impl_->script_hashes.end()) {
        return it->second;
    }
    return 0u;
}

} // namespace vx::script
