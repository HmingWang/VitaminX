import std;
import vx.core;
import vx.text;
import vx.test;

namespace {

const vx::test::TestRegistrar t_ops{"string_utils", "trim_split_join_case_replace", [] {
    vx::test::expect_eq(vx::text::trim("  \t hello world \r\n "), std::string_view{"hello world"});
    vx::test::expect_eq(vx::text::trim_left("  abc  "), std::string_view{"abc  "});
    vx::test::expect_eq(vx::text::trim_right("  abc  "), std::string_view{"  abc"});

    const auto parts = vx::text::split("a,,b,c,", ',', false);
    vx::test::expect_eq(parts.size(), vx::usize{5});
    const auto non_empty = vx::text::split("a,,b,c,", ',', true);
    vx::test::expect_eq(non_empty.size(), vx::usize{3});
    vx::test::expect_eq(vx::text::join(non_empty, " | "), std::string{"a | b | c"});

    const auto multi = vx::text::split("one::two::::three", "::", true);
    vx::test::expect_eq(multi.size(), vx::usize{3});
    vx::test::expect_eq(multi[2], std::string_view{"three"});

    vx::test::expect_eq(vx::text::to_lower_ascii("ViTaMiNx 23"), std::string{"vitaminx 23"});
    vx::test::expect_eq(vx::text::to_upper_ascii("ViTaMiNx 23"), std::string{"VITAMINX 23"});
    vx::test::expect_true(vx::text::iequals_ascii("Vulkan", "vUlKaN"));
    vx::test::expect_false(vx::text::iequals_ascii("Vulkan", "DX12"));

    vx::test::expect_eq(vx::text::replace_all("foo bar foo", "foo", "baz"), std::string{"baz bar baz"});
}};

const vx::test::TestRegistrar t_parse{"string_utils", "number_and_bool_parsing", [] {
    const auto i = vx::text::parse_i64("-42");
    vx::test::expect_ok(i);
    vx::test::expect_eq(*i, vx::i64{-42});
    vx::test::expect_err(vx::text::parse_i64("42x"), vx::ErrorCode::InvalidArgument);
    vx::test::expect_err(vx::text::parse_i64(""), vx::ErrorCode::InvalidArgument);
    vx::test::expect_err(vx::text::parse_i64("999999999999999999999999"), vx::ErrorCode::OutOfRange);

    const auto hex = vx::text::parse_u64("ff", 16);
    vx::test::expect_ok(hex);
    vx::test::expect_eq(*hex, vx::u64{255});

    const auto f = vx::text::parse_f64("3.14159");
    vx::test::expect_ok(f);
    vx::test::expect_near(*f, 3.14159, 1e-6);
    vx::test::expect_err(vx::text::parse_f64(" 1.0"), vx::ErrorCode::InvalidArgument);

    vx::test::expect_eq(*vx::text::parse_bool("TRUE"), true);
    vx::test::expect_eq(*vx::text::parse_bool("off"), false);
    vx::test::expect_err(vx::text::parse_bool("maybe"), vx::ErrorCode::InvalidArgument);
}};

} // namespace
