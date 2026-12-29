import std;
import vx.core;
import vx.math;
import vx.io;
import vx.script;
import vx.test;

namespace {

using namespace vx;
using namespace vx::script;

const test::TestRegistrar kLuaExecAndBinding{"script", "lua_exec_callbacks_and_hot_reload", [] {
    ScriptEngine vm;
    test::expect_ok(vm.initialize());
    test::expect_true(vm.is_initialized());

    // 1) 执行基础 Lua 脚本与全局变量读取
    test::expect_ok(vm.execute("answer = 21 * 2; greeting = '你好 VitaminX'; ok_flag = true"));
    auto num = vm.get_global_number("answer");
    test::expect_true(num.has_value());
    test::expect_near(*num, 42.0, 1e-6);

    auto str = vm.get_global_string("greeting");
    test::expect_true(str.has_value());
    test::expect_eq(*str, std::string{"你好 VitaminX"});

    auto flag = vm.get_global_bool("ok_flag");
    test::expect_true(flag.has_value() && *flag);

    // 2) 注册原生 C++ 回调并从 Lua 调用（含 Vec3 表返回）
    vm.register_function("vx_add", [](std::span<const ScriptValue> args) {
        if (args.size() >= 2) {
            return ScriptValue{std::get<f64>(args[0]) + std::get<f64>(args[1])};
        }
        return ScriptValue{0.0};
    });
    vm.register_function("vx_make_vec", [](std::span<const ScriptValue>) {
        return ScriptValue{math::Vec3{1.0f, 2.0f, 3.0f}};
    });
    test::expect_ok(vm.execute("sum_val = vx_add(12, 30); v = vx_make_vec(); vy = v.y"));
    test::expect_near(*vm.get_global_number("sum_val"), 42.0, 1e-6);
    test::expect_near(*vm.get_global_number("vy"), 2.0, 1e-6);

    // 3) VFS 脚本加载与 FNV-1a 内容哈希热重载
    io::VirtualFileSystem vfs;
    auto mem = std::make_shared<io::MemoryMount>();
    test::expect_ok(vfs.mount("/scripts", mem));
    test::expect_ok(vfs.write_text("/scripts/test.lua", "function calc(x) return x * 2 end"));

    test::expect_ok(vm.load_vfs_script(vfs, "/scripts/test.lua"));
    const std::array<ScriptValue, 1> args = {ScriptValue{5.0}};
    auto r1 = vm.call_global("calc", args);
    test::expect_ok(r1);
    test::expect_near(std::get<f64>(*r1), 10.0, 1e-6);

    // 内容未变更时不应触发重载
    auto unchanged = vm.reload_if_changed(vfs, "/scripts/test.lua");
    test::expect_ok(unchanged);
    test::expect_true(!(*unchanged));

    // 修改脚本内容后应自动热重载
    test::expect_ok(vfs.write_text("/scripts/test.lua", "function calc(x) return x * 10 end"));
    auto reloaded = vm.reload_if_changed(vfs, "/scripts/test.lua");
    test::expect_ok(reloaded);
    test::expect_true(*reloaded);
    auto r2 = vm.call_global("calc", args);
    test::expect_ok(r2);
    test::expect_near(std::get<f64>(*r2), 50.0, 1e-6);

    vm.shutdown();
    test::expect_true(!vm.is_initialized());
}};

class MockScriptBackend final : public IScriptBackend {
public:
    std::string_view backend_name() const noexcept override { return "mock-vm"; }
    Status initialize() override {
        initialized_ = true;
        return ok();
    }
    void shutdown() noexcept override {
        initialized_ = false;
        registered_.clear();
        executed_count_ = 0;
    }
    bool is_initialized() const noexcept override { return initialized_; }

    Status execute(std::string_view source, std::string_view chunk_name) override {
        last_source_ = std::string{source};
        last_chunk_ = std::string{chunk_name};
        ++executed_count_;
        return ok();
    }

    void register_function(std::string name, NativeScriptFn fn) override {
        registered_[std::move(name)] = std::move(fn);
    }

    bool has_global(std::string_view name) const override {
        return name == "mock_ping" || registered_.contains(std::string{name});
    }

    Result<ScriptValue> call_global(std::string_view name, std::span<const ScriptValue> args) override {
        if (auto it = registered_.find(std::string{name}); it != registered_.end()) {
            return it->second(args);
        }
        if (name == "mock_ping") {
            return ScriptValue{std::string{"pong"}};
        }
        return err(ErrorCode::NotFound, "mock global not found");
    }

    std::optional<f64> get_global_number(std::string_view name) const override {
        return name == "mock_ver" ? std::optional<f64>{24.0} : std::nullopt;
    }
    std::optional<std::string> get_global_string(std::string_view name) const override {
        return name == "mock_src" ? std::optional<std::string>{last_source_} : std::nullopt;
    }
    std::optional<bool> get_global_bool(std::string_view name) const override {
        return name == "mock_ok" ? std::optional<bool>{executed_count_ > 0} : std::nullopt;
    }

private:
    bool initialized_{false};
    usize executed_count_{0};
    std::string last_source_{};
    std::string last_chunk_{};
    std::unordered_map<std::string, NativeScriptFn> registered_{};
};

const test::TestRegistrar kPluggableBackendAndDocs{"script", "pluggable_backend_and_function_docs", [] {
    ScriptEngine lua_vm;
    test::expect_ok(lua_vm.initialize());
    test::expect_eq(lua_vm.backend_name(), std::string_view{"lua-5.4"});

    ScriptEngine mock_vm;
    test::expect_eq(mock_vm.backend_name(), std::string_view{"none"});
    test::expect_ok(mock_vm.initialize(std::make_unique<MockScriptBackend>()));
    test::expect_true(mock_vm.is_initialized());
    test::expect_eq(mock_vm.backend_name(), std::string_view{"mock-vm"});

    test::expect_ok(mock_vm.execute("hello()", "mock.script"));
    test::expect_eq(*mock_vm.get_global_string("mock_src"), std::string{"hello()"});
    test::expect_near(*mock_vm.get_global_number("mock_ver"), 24.0, 1e-6);
    test::expect_true(*mock_vm.get_global_bool("mock_ok"));

    auto ping = mock_vm.call_global("mock_ping");
    test::expect_ok(ping);
    test::expect_eq(std::get<std::string>(*ping), std::string{"pong"});

    test::expect_ok(mock_vm.register_documented_function(
        ScriptFunctionDoc{
            .name = "vx_mock_double",
            .summary = "将输入数值乘以 2",
            .params = {{"x", "number", false}},
            .return_type = "number",
        },
        [](std::span<const ScriptValue> args) -> ScriptValue {
            return std::get<f64>(args[0]) * 2.0;
        }));
    // 同名覆盖更新文档不应产生重复条目
    test::expect_ok(mock_vm.register_documented_function(
        ScriptFunctionDoc{
            .name = "vx_mock_double",
            .summary = "将输入数值翻倍",
            .params = {{"x", "number", false}},
            .return_type = "number",
        },
        [](std::span<const ScriptValue> args) -> ScriptValue {
            return std::get<f64>(args[0]) * 2.0;
        }));
    test::expect_eq(mock_vm.documented_functions().size(), usize{1});
    test::expect_eq(mock_vm.documented_functions()[0].summary, std::string{"将输入数值翻倍"});

    const std::array<ScriptValue, 1> args = {ScriptValue{21.0}};
    auto dbl = mock_vm.call_global("vx_mock_double", args);
    test::expect_ok(dbl);
    test::expect_near(std::get<f64>(*dbl), 42.0, 1e-6);

    mock_vm.shutdown();
    test::expect_eq(mock_vm.backend_name(), std::string_view{"none"});
    test::expect_eq(mock_vm.documented_functions().size(), usize{0});
}};

} // namespace
