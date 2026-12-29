import std;
import vx.core;
import vx.text;
import vx.test;

namespace {

const vx::test::TestRegistrar t_utf8{"utf8", "roundtrip_and_strict_validation", [] {
    const std::u32string expected{U'A', 0x00E9, 0x4E2D, 0x6587, 0x1F680};
    const auto encoded = vx::text::utf8::from_utf32(expected);
    vx::test::expect_ok(encoded);
    vx::test::expect_true(vx::text::utf8::is_valid(*encoded));

    const auto count = vx::text::utf8::codepoint_count(*encoded);
    vx::test::expect_ok(count);
    vx::test::expect_eq(*count, vx::usize{5});

    const auto decoded = vx::text::utf8::to_utf32(*encoded);
    vx::test::expect_ok(decoded);
    vx::test::expect_true(*decoded == expected);

    // 拒绝过长 2 字节编码 'A'（0xC1 0x81）
    vx::test::expect_false(vx::text::utf8::is_valid("\xC1\x81"));
    // 拒绝 UTF-16 代理项码点 U+D800（0xED 0xA0 0x80）
    vx::test::expect_false(vx::text::utf8::is_valid("\xED\xA0\x80"));
    // 拒绝被截断的 3 字节序列
    vx::test::expect_false(vx::text::utf8::is_valid("\xE4\xB8"));
    // 拒绝超出 U+10FFFF 的码点（0xF4 0x90 0x80 0x80）
    vx::test::expect_false(vx::text::utf8::is_valid("\xF4\x90\x80\x80"));
    // 拒绝编码代理项或超界标量值
    vx::test::expect_err(vx::text::utf8::encode_codepoint(0xD800), vx::ErrorCode::InvalidArgument);
    vx::test::expect_err(vx::text::utf8::encode_codepoint(0x110000), vx::ErrorCode::InvalidArgument);
}};

} // namespace
