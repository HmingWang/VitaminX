// ============================================================================
// 模块分区：vx.core:error（错误处理与断言）
// 功能：基于 std::expected 提供无异常风格的结果返回机制（Result<T>/Status），
//       携带源位置信息（std::source_location），并支持自定义断言处理器。
// 核心接口：
//   ErrorCode, to_string(ErrorCode), Error{code, message, location}
//   Result<T>, Status, ok(), err(code, msg, loc)
//   AssertHandler, set_assert_handler(), get_assert_handler(), ensure(), panic()
// 用法：
//   import vx.core;
//   vx::Result<int> parse(bool valid) {
//       if (!valid) return vx::err(vx::ErrorCode::InvalidArgument, "参数无效");
//       return 42;
//   }
//   auto r = parse(true);
//   vx::ensure(r.has_value(), "解析必须成功");
// ============================================================================
export module vx.core:error;

import std;
import :types;

export namespace vx {

enum class ErrorCode : u32 {
    Ok = 0,
    InvalidArgument,
    OutOfRange,
    OutOfMemory,
    NotFound,
    AlreadyExists,
    IoError,
    Unsupported,
    Timeout,
    InternalError,
    AssertionFailed,
};

constexpr std::string_view to_string(ErrorCode code) noexcept {
    switch (code) {
    case ErrorCode::Ok: return "Ok";
    case ErrorCode::InvalidArgument: return "InvalidArgument";
    case ErrorCode::OutOfRange: return "OutOfRange";
    case ErrorCode::OutOfMemory: return "OutOfMemory";
    case ErrorCode::NotFound: return "NotFound";
    case ErrorCode::AlreadyExists: return "AlreadyExists";
    case ErrorCode::IoError: return "IoError";
    case ErrorCode::Unsupported: return "Unsupported";
    case ErrorCode::Timeout: return "Timeout";
    case ErrorCode::InternalError: return "InternalError";
    case ErrorCode::AssertionFailed: return "AssertionFailed";
    }
    return "Unknown";
}

struct Error {
    ErrorCode code{ErrorCode::InternalError};
    std::string message{};
    std::source_location location{std::source_location::current()};

    std::string format() const;
};

template <typename T>
using Result = std::expected<T, Error>;

using Status = std::expected<void, Error>;

inline constexpr Status ok() noexcept {
    return {};
}

inline std::unexpected<Error> err(
    ErrorCode code,
    std::string msg = {},
    std::source_location loc = std::source_location::current()) {
    return std::unexpected<Error>(Error{code, std::move(msg), loc});
}

using AssertHandler = void (*)(std::string_view message, std::source_location loc);

void set_assert_handler(AssertHandler handler) noexcept;
AssertHandler get_assert_handler() noexcept;

void ensure(
    bool condition,
    std::string_view message = "Assertion failed",
    std::source_location loc = std::source_location::current());

[[noreturn]] void panic(
    std::string_view message,
    std::source_location loc = std::source_location::current());

} // namespace vx
