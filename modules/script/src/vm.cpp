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

class LuaScriptBackend final : public IScriptBackend {
public:
    LuaScriptBackend() = default;
    ~LuaScriptBackend() override { shutdown(); }

    std::string_view backend_name() const noexcept override { return "lua-5.4"; }

    Status initialize() override {
        if (L_) {
            return ok();
        }
        L_ = luaL_newstate();
        if (!L_) {
            return err(ErrorCode::InternalError, "创建 Lua 5.4 状态机失败");
        }
        luaL_openlibs(L_);
        return ok();
    }

    void shutdown() noexcept override {
        if (L_) {
            lua_close(L_);
            L_ = nullptr;
        }
        bindings_.clear();
    }

    bool is_initialized() const noexcept override { return L_ != nullptr; }

    Status execute(std::string_view source, std::string_view chunk_name) override {
        if (!L_) {
            if (auto st = initialize(); !st) {
                return st;
            }
        }
        const std::string name_copy{chunk_name};
        const int load_rc = luaL_loadbufferx(L_, source.data(), source.size(), name_copy.c_str(), "t");
        if (load_rc != LUA_OK) {
            const char* msg = lua_tostring(L_, -1);
            std::string err_str = msg ? msg : "Lua 语法错误";
            lua_pop(L_, 1);
            return err(ErrorCode::InvalidArgument, err_str);
        }
        const int call_rc = lua_pcall(L_, 0, LUA_MULTRET, 0);
        if (call_rc != LUA_OK) {
            const char* msg = lua_tostring(L_, -1);
            std::string err_str = msg ? msg : "Lua 运行时错误";
            lua_pop(L_, 1);
            return err(ErrorCode::InternalError, err_str);
        }
        lua_settop(L_, 0);
        return ok();
    }

    void register_function(std::string name, NativeScriptFn fn) override {
        if (!L_) {
            (void)initialize();
        }
        auto holder = std::make_unique<NativeScriptFn>(std::move(fn));
        NativeScriptFn* raw = holder.get();
        bindings_[name] = std::move(holder);
        lua_pushlightuserdata(L_, raw);
        lua_pushcclosure(L_, lua_trampoline, 1);
        lua_setglobal(L_, name.c_str());
    }

    bool has_global(std::string_view name) const override {
        if (!L_) {
            return false;
        }
        const std::string copy{name};
        const int t = lua_getglobal(L_, copy.c_str());
        lua_pop(L_, 1);
        return t != LUA_TNIL;
    }

    Result<ScriptValue> call_global(std::string_view name, std::span<const ScriptValue> args) override {
        if (!L_) {
            return err(ErrorCode::InternalError, "Lua VM 尚未初始化");
        }
        const std::string copy{name};
        const int t = lua_getglobal(L_, copy.c_str());
        if (t != LUA_TFUNCTION) {
            lua_pop(L_, 1);
            return err(ErrorCode::NotFound, std::format("Lua 全局函数 '{}' 不存在", name));
        }
        for (const auto& a : args) {
            push_script_value(L_, a);
        }
        if (lua_pcall(L_, static_cast<int>(args.size()), 1, 0) != LUA_OK) {
            const char* msg = lua_tostring(L_, -1);
            std::string err_str = msg ? msg : "Lua 函数调用错误";
            lua_pop(L_, 1);
            return err(ErrorCode::InternalError, err_str);
        }
        ScriptValue ret = pop_script_value(L_, -1);
        lua_pop(L_, 1);
        return ret;
    }

    std::optional<f64> get_global_number(std::string_view name) const override {
        if (!L_) return std::nullopt;
        const std::string copy{name};
        lua_getglobal(L_, copy.c_str());
        std::optional<f64> out;
        if (lua_isnumber(L_, -1)) {
            out = static_cast<f64>(lua_tonumber(L_, -1));
        }
        lua_pop(L_, 1);
        return out;
    }

    std::optional<std::string> get_global_string(std::string_view name) const override {
        if (!L_) return std::nullopt;
        const std::string copy{name};
        lua_getglobal(L_, copy.c_str());
        std::optional<std::string> out;
        if (lua_isstring(L_, -1)) {
            std::size_t len = 0;
            if (const char* s = lua_tolstring(L_, -1, &len)) {
                out = std::string{s, len};
            }
        }
        lua_pop(L_, 1);
        return out;
    }

    std::optional<bool> get_global_bool(std::string_view name) const override {
        if (!L_) return std::nullopt;
        const std::string copy{name};
        lua_getglobal(L_, copy.c_str());
        std::optional<bool> out;
        if (lua_isboolean(L_, -1)) {
            out = (lua_toboolean(L_, -1) != 0);
        }
        lua_pop(L_, 1);
        return out;
    }

private:
    lua_State* L_{nullptr};
    std::unordered_map<std::string, std::unique_ptr<NativeScriptFn>> bindings_{};
};

std::unique_ptr<IScriptBackend> create_default_script_backend() {
    return std::make_unique<LuaScriptBackend>();
}

ScriptEngine::~ScriptEngine() {
    shutdown();
}

Status ScriptEngine::initialize(std::unique_ptr<IScriptBackend> custom_backend) {
    if (custom_backend) {
        shutdown();
        backend_ = std::move(custom_backend);
    } else if (!backend_) {
        backend_ = create_default_script_backend();
    }
    if (!backend_->is_initialized()) {
        return backend_->initialize();
    }
    return ok();
}

void ScriptEngine::shutdown() {
    if (backend_) {
        backend_->shutdown();
        backend_.reset();
    }
    script_hashes_.clear();
    docs_.clear();
}

bool ScriptEngine::is_initialized() const noexcept {
    return backend_ && backend_->is_initialized();
}

std::string_view ScriptEngine::backend_name() const noexcept {
    return backend_ ? backend_->backend_name() : std::string_view{"none"};
}

Status ScriptEngine::execute(std::string_view source, std::string_view chunk_name) {
    if (!is_initialized()) {
        if (auto st = initialize(); !st) {
            return st;
        }
    }
    return backend_->execute(source, chunk_name);
}

Status ScriptEngine::load_vfs_script(const io::VirtualFileSystem& vfs, std::string_view virtual_path) {
    auto text_res = vfs.read_text(virtual_path);
    if (!text_res) {
        return std::unexpected(text_res.error());
    }
    const u64 h = fnv1a_hash(*text_res);
    auto st = execute(*text_res, virtual_path);
    if (st) {
        script_hashes_[std::string{virtual_path}] = h;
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
    if (auto it = script_hashes_.find(key); it != script_hashes_.end() && it->second == h) {
        return false;
    }
    if (auto st = execute(*text_res, virtual_path); !st) {
        return std::unexpected(st.error());
    }
    script_hashes_[key] = h;
    return true;
}

void ScriptEngine::register_function(std::string name, NativeScriptFn fn) {
    if (!is_initialized()) {
        (void)initialize();
    }
    if (backend_) {
        backend_->register_function(std::move(name), std::move(fn));
    }
}

Status ScriptEngine::register_documented_function(ScriptFunctionDoc doc, NativeScriptFn fn) {
    if (doc.name.empty()) {
        return err(ErrorCode::InvalidArgument, "脚本函数名不能为空");
    }
    if (!is_initialized()) {
        if (auto st = initialize(); !st) {
            return st;
        }
    }
    backend_->register_function(doc.name, std::move(fn));
    auto it = std::find_if(docs_.begin(), docs_.end(), [&](const ScriptFunctionDoc& existing) {
        return existing.name == doc.name;
    });
    if (it != docs_.end()) {
        *it = std::move(doc);
    } else {
        docs_.push_back(std::move(doc));
    }
    return ok();
}

std::span<const ScriptFunctionDoc> ScriptEngine::documented_functions() const noexcept {
    return docs_;
}

bool ScriptEngine::has_global(std::string_view name) const {
    return backend_ && backend_->has_global(name);
}

Result<ScriptValue> ScriptEngine::call_global(std::string_view name, std::span<const ScriptValue> args) {
    if (!backend_) {
        return err(ErrorCode::InternalError, "脚本 VM 尚未初始化");
    }
    return backend_->call_global(name, args);
}

std::optional<f64> ScriptEngine::get_global_number(std::string_view name) const {
    return backend_ ? backend_->get_global_number(name) : std::nullopt;
}

std::optional<std::string> ScriptEngine::get_global_string(std::string_view name) const {
    return backend_ ? backend_->get_global_string(name) : std::nullopt;
}

std::optional<bool> ScriptEngine::get_global_bool(std::string_view name) const {
    return backend_ ? backend_->get_global_bool(name) : std::nullopt;
}

usize ScriptEngine::loaded_script_count() const noexcept {
    return script_hashes_.size();
}

u64 ScriptEngine::script_hash(std::string_view virtual_path) const noexcept {
    if (auto it = script_hashes_.find(std::string{virtual_path}); it != script_hashes_.end()) {
        return it->second;
    }
    return 0u;
}

} // namespace vx::script
