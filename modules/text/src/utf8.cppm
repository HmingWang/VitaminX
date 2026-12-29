// ============================================================================
// 模块分区：vx.text:utf8（UTF-8 编解码与校验）
// 功能：实现 RFC 3629 规范的 UTF-8 单码点解码/编码、字节序列合法性验证、
//       码点统计，以及 UTF-8 与 UTF-32 字符串之间的无损互转。
// 核心接口：
//   DecodeResult{codepoint, bytes_consumed}
//   decode_next(), is_valid(), codepoint_count()
//   append_codepoint(), encode_codepoint(), to_utf32(), from_utf32()
// 用法：
//   import vx.text;
//   if (vx::text::utf8::is_valid("你好VX")) {
//       auto u32s = vx::text::utf8::to_utf32("你好VX");
//   }
// ============================================================================
export module vx.text:utf8;

import std;
import vx.core;

export namespace vx::text::utf8 {

struct DecodeResult {
    char32_t codepoint{0};
    usize bytes_consumed{0};
};

Result<DecodeResult> decode_next(std::string_view bytes);
bool is_valid(std::string_view bytes) noexcept;
Result<usize> codepoint_count(std::string_view bytes);

Status append_codepoint(std::string& out, char32_t cp);
Result<std::string> encode_codepoint(char32_t cp);

Result<std::u32string> to_utf32(std::string_view utf8);
Result<std::string> from_utf32(std::u32string_view utf32);

} // namespace vx::text::utf8
