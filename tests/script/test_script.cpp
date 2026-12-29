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

} // namespace
