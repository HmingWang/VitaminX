module;

#ifdef _WIN32
#include <stdlib.h>
#endif

module vx.core;

import std;
import :platform;

namespace vx::platform {

u32 hardware_concurrency() noexcept {
    const u32 count = std::thread::hardware_concurrency();
    return count > 0 ? count : 1u;
}

std::optional<std::string> get_env(std::string_view name) {
    if (name.empty()) {
        return std::nullopt;
    }
    const std::string key{name};
#ifdef _WIN32
    char* buffer = nullptr;
    usize length = 0;
    if (::_dupenv_s(&buffer, &length, key.c_str()) != 0 || !buffer) {
        return std::nullopt;
    }
    const auto free_buf = make_scope_exit([buffer] { ::free(buffer); });
    return std::string{buffer};
#else
    const char* value = std::getenv(key.c_str());
    if (!value) {
        return std::nullopt;
    }
    return std::string{value};
#endif
}

std::filesystem::path user_config_dir(std::string_view app_name) {
    if constexpr (kIsWindows) {
        if (auto appdata = get_env("APPDATA"); appdata && !appdata->empty()) {
            return std::filesystem::path{*appdata} / app_name;
        }
        if (auto profile = get_env("USERPROFILE"); profile && !profile->empty()) {
            return std::filesystem::path{*profile} / "AppData" / "Roaming" / app_name;
        }
        return std::filesystem::temp_directory_path() / app_name;
    } else if constexpr (kIsMacOS) {
        if (auto home = get_env("HOME"); home && !home->empty()) {
            return std::filesystem::path{*home} / "Library" / "Application Support" / app_name;
        }
        return std::filesystem::temp_directory_path() / app_name;
    } else {
        if (auto xdg = get_env("XDG_CONFIG_HOME"); xdg && !xdg->empty()) {
            return std::filesystem::path{*xdg} / app_name;
        }
        if (auto home = get_env("HOME"); home && !home->empty()) {
            return std::filesystem::path{*home} / ".config" / app_name;
        }
        return std::filesystem::temp_directory_path() / app_name;
    }
}

std::filesystem::path user_cache_dir(std::string_view app_name) {
    if constexpr (kIsWindows) {
        if (auto local = get_env("LOCALAPPDATA"); local && !local->empty()) {
            return std::filesystem::path{*local} / app_name / "Cache";
        }
        return std::filesystem::temp_directory_path() / app_name / "Cache";
    } else if constexpr (kIsMacOS) {
        if (auto home = get_env("HOME"); home && !home->empty()) {
            return std::filesystem::path{*home} / "Library" / "Caches" / app_name;
        }
        return std::filesystem::temp_directory_path() / app_name / "Cache";
    } else {
        if (auto xdg = get_env("XDG_CACHE_HOME"); xdg && !xdg->empty()) {
            return std::filesystem::path{*xdg} / app_name;
        }
        if (auto home = get_env("HOME"); home && !home->empty()) {
            return std::filesystem::path{*home} / ".cache" / app_name;
        }
        return std::filesystem::temp_directory_path() / app_name;
    }
}

} // namespace vx::platform
