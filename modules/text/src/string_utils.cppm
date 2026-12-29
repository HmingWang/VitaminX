// ============================================================================
// 模块分区：vx.text:string_utils（字符串工具与数值解析）
// 功能：提供零拷贝视图裁剪与切分、拼接、ASCII 大小写转换与忽略大小写比较、
//       子串全局替换，以及基于 std::from_chars 的严格数值/布尔解析。
// 核心接口：
//   trim_left/trim_right/trim, split, join, replace_all
//   to_lower_ascii/to_upper_ascii, iequals_ascii
//   parse_i64/parse_u64/parse_f64/parse_bool（返回 vx::Result<T>）
// 用法：
//   import vx.text;
//   auto n = vx::text::parse_i64("  42 ");
//   auto s = vx::text::replace_all("a/b/c", "/", "\\");
//   bool same = vx::text::iequals_ascii("Hello", "hello");
// ============================================================================
export module vx.text:string_utils;

import std;
import vx.core;

export namespace vx::text {

std::string_view trim_left(std::string_view sv) noexcept;
std::string_view trim_right(std::string_view sv) noexcept;
std::string_view trim(std::string_view sv) noexcept;

std::vector<std::string_view> split(std::string_view sv, char delim, bool skip_empty = false);
std::vector<std::string_view> split(std::string_view sv, std::string_view delim, bool skip_empty = false);

std::string join(std::span<const std::string_view> parts, std::string_view separator);
std::string join(std::span<const std::string> parts, std::string_view separator);

std::string to_lower_ascii(std::string_view sv);
std::string to_upper_ascii(std::string_view sv);
bool iequals_ascii(std::string_view lhs, std::string_view rhs) noexcept;

std::string replace_all(std::string_view text, std::string_view from, std::string_view to);

Result<i64> parse_i64(std::string_view sv, int base = 10);
Result<u64> parse_u64(std::string_view sv, int base = 10);
Result<f64> parse_f64(std::string_view sv);
Result<bool> parse_bool(std::string_view sv);

} // namespace vx::text
