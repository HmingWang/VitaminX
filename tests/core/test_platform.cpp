import std;
import vx.core;
import vx.test;

namespace {

const vx::test::TestRegistrar t_platform{"platform", "constants_and_host_queries", [] {
    using namespace vx::platform;

    vx::test::expect_ne(kCurrentOS, OperatingSystem::Unknown);
    vx::test::expect_ne(kCurrentArch, Architecture::Unknown);
    vx::test::expect_ne(kCurrentCompiler, Compiler::Unknown);
    vx::test::expect_false(to_string(kCurrentOS).empty());
    vx::test::expect_false(to_string(kCurrentArch).empty());
    vx::test::expect_false(to_string(kCurrentCompiler).empty());
    vx::test::expect_false(to_string(kBuildConfig).empty());
    vx::test::expect_ge(kCacheLineSize, vx::usize{64});
    vx::test::expect_ge(hardware_concurrency(), vx::u32{1});

    vx::test::expect_false(get_env("VITAMINX_DEFINITELY_UNSET_ENV_VAR_12345").has_value());
    vx::test::expect_false(get_env("").has_value());

    const auto path_env = get_env("PATH");
    vx::test::expect_true(path_env.has_value() && !path_env->empty(), "PATH environment variable should exist");

    const auto cfg_dir = user_config_dir("VitaminX");
    const auto cache_dir = user_cache_dir("VitaminX");
    vx::test::expect_false(cfg_dir.empty());
    vx::test::expect_false(cache_dir.empty());
    vx::test::expect_eq(cfg_dir.filename().string(), std::string{"VitaminX"});
    const std::string cache_leaf = cache_dir.filename().string();
    vx::test::expect_true(cache_leaf == "VitaminX" || cache_leaf == "Cache",
                          "cache dir should end with VitaminX or Cache");
}};

} // namespace
