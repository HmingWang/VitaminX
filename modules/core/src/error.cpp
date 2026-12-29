module vx.core;

import std;
import :error;

namespace vx {

namespace {

[[noreturn]] void default_assert_handler(std::string_view message, std::source_location loc) {
    std::println(std::cerr, "[FATAL] Assertion failed: {} ({}:{} in {})",
                 message, loc.file_name(), loc.line(), loc.function_name());
    std::cerr.flush();
    std::abort();
}

std::atomic<AssertHandler> g_assert_handler{&default_assert_handler};

} // namespace

std::string Error::format() const {
    if (message.empty()) {
        return std::format("[{}] ({}:{})", to_string(code), location.file_name(), location.line());
    }
    return std::format("[{}] {} ({}:{})", to_string(code), message, location.file_name(), location.line());
}

void set_assert_handler(AssertHandler handler) noexcept {
    g_assert_handler.store(handler ? handler : &default_assert_handler, std::memory_order_release);
}

AssertHandler get_assert_handler() noexcept {
    return g_assert_handler.load(std::memory_order_acquire);
}

void ensure(bool condition, std::string_view message, std::source_location loc) {
    if (!condition) {
        get_assert_handler()(message, loc);
    }
}

[[noreturn]] void panic(std::string_view message, std::source_location loc) {
    std::println(std::cerr, "[PANIC] {} ({}:{} in {})",
                 message, loc.file_name(), loc.line(), loc.function_name());
    std::cerr.flush();
    std::abort();
}

} // namespace vx
