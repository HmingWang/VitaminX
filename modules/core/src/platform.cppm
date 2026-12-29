// ============================================================================
// 模块分区：vx.core:platform（跨平台环境抽象）
// 功能：在编译期识别目标操作系统、CPU 架构、编译器、构建模式与缓存行大小
//       （macOS arm64 为 128 字节，其余平台为 64 字节），并提供宿主环境运行时查询。
// 核心接口：
//   OperatingSystem, Architecture, Compiler, BuildConfig, to_string(...)
//   kCurrentOS, kCurrentArch, kCurrentCompiler, kBuildConfig
//   kIsWindows, kIsMacOS, kIsLinux, kIsPosix, kIsDebug, kIsRelease
//   kCacheLineSize, kNativePathSeparator
//   hardware_concurrency(), get_env(), user_config_dir(), user_cache_dir()
// 用法：
//   import vx.core;
//   const vx::u32 threads = vx::platform::hardware_concurrency();
//   auto cfg = vx::platform::user_config_dir("VitaminX");
//   if constexpr (vx::platform::kIsMacOS) { /* macOS 专属路径 */ }
// ============================================================================
export module vx.core:platform;

import std;
import :types;

export namespace vx::platform {

enum class OperatingSystem : u8 {
    Windows,
    macOS,
    Linux,
    Unknown,
};

enum class Architecture : u8 {
    X86_64,
    Arm64,
    Unknown,
};

enum class Compiler : u8 {
    Msvc,
    Clang,
    Gcc,
    Unknown,
};

enum class BuildConfig : u8 {
    Debug,
    Release,
};

constexpr std::string_view to_string(OperatingSystem os) noexcept {
    switch (os) {
    case OperatingSystem::Windows: return "Windows";
    case OperatingSystem::macOS: return "macOS";
    case OperatingSystem::Linux: return "Linux";
    case OperatingSystem::Unknown: return "Unknown";
    }
    return "Unknown";
}

constexpr std::string_view to_string(Architecture arch) noexcept {
    switch (arch) {
    case Architecture::X86_64: return "x86_64";
    case Architecture::Arm64: return "arm64";
    case Architecture::Unknown: return "Unknown";
    }
    return "Unknown";
}

constexpr std::string_view to_string(Compiler compiler) noexcept {
    switch (compiler) {
    case Compiler::Msvc: return "MSVC";
    case Compiler::Clang: return "Clang";
    case Compiler::Gcc: return "GCC";
    case Compiler::Unknown: return "Unknown";
    }
    return "Unknown";
}

constexpr std::string_view to_string(BuildConfig cfg) noexcept {
    switch (cfg) {
    case BuildConfig::Debug: return "Debug";
    case BuildConfig::Release: return "Release";
    }
    return "Unknown";
}

inline constexpr OperatingSystem kCurrentOS =
#if defined(_WIN32)
    OperatingSystem::Windows;
#elif defined(__APPLE__) && defined(__MACH__)
    OperatingSystem::macOS;
#elif defined(__linux__)
    OperatingSystem::Linux;
#else
    OperatingSystem::Unknown;
#endif

inline constexpr Architecture kCurrentArch =
#if defined(_M_ARM64) || defined(__aarch64__)
    Architecture::Arm64;
#elif defined(_M_X64) || defined(__x86_64__)
    Architecture::X86_64;
#else
    Architecture::Unknown;
#endif

inline constexpr Compiler kCurrentCompiler =
#if defined(__clang__)
    Compiler::Clang;
#elif defined(_MSC_VER)
    Compiler::Msvc;
#elif defined(__GNUC__)
    Compiler::Gcc;
#else
    Compiler::Unknown;
#endif

inline constexpr BuildConfig kBuildConfig =
#if defined(NDEBUG)
    BuildConfig::Release;
#else
    BuildConfig::Debug;
#endif

inline constexpr bool kIsWindows = (kCurrentOS == OperatingSystem::Windows);
inline constexpr bool kIsMacOS = (kCurrentOS == OperatingSystem::macOS);
inline constexpr bool kIsLinux = (kCurrentOS == OperatingSystem::Linux);
inline constexpr bool kIsPosix = (kIsMacOS || kIsLinux);
inline constexpr bool kIsDebug = (kBuildConfig == BuildConfig::Debug);
inline constexpr bool kIsRelease = (kBuildConfig == BuildConfig::Release);

// Apple Silicon（macOS arm64）缓存行为 128 字节；x86_64 与大多数 Linux arm64 为 64 字节
inline constexpr usize kCacheLineSize = (kIsMacOS && kCurrentArch == Architecture::Arm64) ? 128 : 64;
inline constexpr char kNativePathSeparator = kIsWindows ? '\\' : '/';

// 运行时宿主环境查询接口
u32 hardware_concurrency() noexcept;
std::optional<std::string> get_env(std::string_view name);
std::filesystem::path user_config_dir(std::string_view app_name);
std::filesystem::path user_cache_dir(std::string_view app_name);

} // namespace vx::platform
