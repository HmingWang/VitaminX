// ============================================================================
// 模块：vx.test（零宏轻量级单元测试框架）
// 功能：提供基于模块与 RAII 自动注册的单元测试运行时，无任何预处理宏，
//       内置值比较、浮点近似、Result/Status 断言与异常断言，支持源码位置报错。
// 核心接口：
//   TestFn, register_test(), TestRegistrar, TestFailure, run_all(argc, argv)
//   expect_true, expect_false, require_true, expect_eq, expect_ne
//   expect_lt, expect_le, expect_gt, expect_ge, expect_near
//   expect_ok, expect_err, expect_throws
// 依赖：vx.core
// 用法：
//   import vx.test;
//   static const vx::test::TestRegistrar t{"math", "add", [] {
//       vx::test::expect_eq(1 + 2, 3);
//       vx::test::expect_near(0.1 + 0.2, 0.3, 1e-6);
//   }};
//   int main(int argc, char** argv) { return vx::test::run_all(argc, argv); }
// ============================================================================
export module vx.test;

import std;
import vx.core;

export namespace vx::test {

using TestFn = std::function<void()>;

void register_test(std::string suite, std::string name, TestFn fn);

struct TestRegistrar {
    TestRegistrar(std::string_view suite, std::string_view name, TestFn fn) {
        register_test(std::string{suite}, std::string{name}, std::move(fn));
    }
};

struct TestFailure {
    std::string message{};
    std::source_location location{};
};

[[noreturn]] void skip_current_test(std::string reason);
void record_failure(std::string message, std::source_location loc = std::source_location::current());
[[noreturn]] void abort_current_test(std::string message, std::source_location loc = std::source_location::current());

namespace detail {

template <typename T>
std::string format_value(const T& value) {
    if constexpr (std::formattable<T, char>) {
        return std::format("{}", value);
    } else if constexpr (std::is_enum_v<T>) {
        return std::format("enum({})", static_cast<std::underlying_type_t<T>>(value));
    } else {
        return "<value>";
    }
}

} // namespace detail

inline void expect_true(
    bool condition,
    std::string_view message = "Expected true",
    std::source_location loc = std::source_location::current()) {
    if (!condition) {
        record_failure(std::string{message}, loc);
    }
}

inline void expect_false(
    bool condition,
    std::string_view message = "Expected false",
    std::source_location loc = std::source_location::current()) {
    if (condition) {
        record_failure(std::string{message}, loc);
    }
}

inline void require_true(
    bool condition,
    std::string_view message = "Required condition failed",
    std::source_location loc = std::source_location::current()) {
    if (!condition) {
        abort_current_test(std::string{message}, loc);
    }
}

template <typename A, typename B>
void expect_eq(
    const A& actual,
    const B& expected,
    std::string_view message = {},
    std::source_location loc = std::source_location::current()) {
    if (!(actual == expected)) {
        std::string msg = std::format("Expected equal: actual={}, expected={}",
                                      detail::format_value(actual),
                                      detail::format_value(expected));
        if (!message.empty()) {
            msg += std::format(" ({})", message);
        }
        record_failure(std::move(msg), loc);
    }
}

template <typename A, typename B>
void expect_ne(
    const A& actual,
    const B& unexpected,
    std::string_view message = {},
    std::source_location loc = std::source_location::current()) {
    if (!(actual != unexpected)) {
        std::string msg = std::format("Expected not equal: value={}", detail::format_value(actual));
        if (!message.empty()) {
            msg += std::format(" ({})", message);
        }
        record_failure(std::move(msg), loc);
    }
}

template <typename A, typename B>
void expect_lt(
    const A& lhs,
    const B& rhs,
    std::source_location loc = std::source_location::current()) {
    if (!(lhs < rhs)) {
        record_failure(std::format("Expected {} < {}",
                                   detail::format_value(lhs),
                                   detail::format_value(rhs)),
                       loc);
    }
}

template <typename A, typename B>
void expect_le(
    const A& lhs,
    const B& rhs,
    std::source_location loc = std::source_location::current()) {
    if (!(lhs <= rhs)) {
        record_failure(std::format("Expected {} <= {}",
                                   detail::format_value(lhs),
                                   detail::format_value(rhs)),
                       loc);
    }
}

template <typename A, typename B>
void expect_gt(
    const A& lhs,
    const B& rhs,
    std::source_location loc = std::source_location::current()) {
    if (!(lhs > rhs)) {
        record_failure(std::format("Expected {} > {}",
                                   detail::format_value(lhs),
                                   detail::format_value(rhs)),
                       loc);
    }
}

template <typename A, typename B>
void expect_ge(
    const A& lhs,
    const B& rhs,
    std::source_location loc = std::source_location::current()) {
    if (!(lhs >= rhs)) {
        record_failure(std::format("Expected {} >= {}",
                                   detail::format_value(lhs),
                                   detail::format_value(rhs)),
                       loc);
    }
}

inline void expect_near(
    f64 actual,
    f64 expected,
    f64 eps = 1e-6,
    std::source_location loc = std::source_location::current()) {
    if (std::abs(actual - expected) > eps) {
        record_failure(std::format("Expected near: actual={}, expected={}, eps={}, diff={}",
                                   actual, expected, eps, std::abs(actual - expected)),
                       loc);
    }
}

template <typename T>
void expect_ok(
    const Result<T>& result,
    std::source_location loc = std::source_location::current()) {
    if (!result.has_value()) {
        record_failure(std::format("Expected Ok result, got error: {}", result.error().format()), loc);
    }
}

inline void expect_ok(
    const Status& status,
    std::source_location loc = std::source_location::current()) {
    if (!status.has_value()) {
        record_failure(std::format("Expected Ok status, got error: {}", status.error().format()), loc);
    }
}

template <typename T>
void expect_err(
    const Result<T>& result,
    ErrorCode expected_code,
    std::source_location loc = std::source_location::current()) {
    if (result.has_value()) {
        record_failure(std::format("Expected error {}, got Ok result", to_string(expected_code)), loc);
    } else if (result.error().code != expected_code) {
        record_failure(std::format("Expected error {}, got {}",
                                   to_string(expected_code),
                                   to_string(result.error().code)),
                       loc);
    }
}

inline void expect_err(
    const Status& status,
    ErrorCode expected_code,
    std::source_location loc = std::source_location::current()) {
    if (status.has_value()) {
        record_failure(std::format("Expected error {}, got Ok status", to_string(expected_code)), loc);
    } else if (status.error().code != expected_code) {
        record_failure(std::format("Expected error {}, got {}",
                                   to_string(expected_code),
                                   to_string(status.error().code)),
                       loc);
    }
}

template <typename Exception, typename Fn>
void expect_throws(
    Fn&& fn,
    std::source_location loc = std::source_location::current()) {
    try {
        std::invoke(std::forward<Fn>(fn));
    } catch (const Exception&) {
        return;
    } catch (...) {
        record_failure("Expected specific exception type, caught a different exception", loc);
        return;
    }
    record_failure("Expected exception to be thrown, but none was thrown", loc);
}

int run_all(int argc, char** argv);

} // namespace vx::test
