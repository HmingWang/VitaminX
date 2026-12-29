import std;
import vx.core;
import vx.io;
import vx.test;

namespace {

const vx::test::TestRegistrar t_json{"json", "parse_dump_unicode_and_errors", [] {
    constexpr std::string_view src = R"json({
        "name": "VitaminX",
        "version": 2,
        "ratio": 1.5,
        "enabled": true,
        "empty": null,
        "tags": ["cpp23", "modules", "\u4e2d\u6587", "\ud83d\ude80"],
        "nested": { "pi": 3.14 }
    })json";

    const auto parsed = vx::io::parse_json(src);
    vx::test::expect_ok(parsed);
    vx::test::expect_true(parsed->is_object());
    vx::test::expect_eq(*parsed->find("name")->as_string(), std::string_view{"VitaminX"});
    vx::test::expect_eq(*parsed->find("version")->as_i64(), vx::i64{2});
    vx::test::expect_near(*parsed->find("version")->as_f64(), 2.0);
    vx::test::expect_near(*parsed->find("ratio")->as_f64(), 1.5);
    vx::test::expect_eq(*parsed->find("enabled")->as_bool(), true);
    vx::test::expect_true(parsed->find("empty")->is_null());

    const auto* tags = parsed->find("tags")->as_array();
    vx::test::require_true(tags != nullptr && tags->size() == 4, "Expected 4 tags");
    vx::test::expect_eq(*(*tags)[2].as_string(), std::string_view{"\xE4\xB8\xAD\xE6\x96\x87"});
    vx::test::expect_eq(*(*tags)[3].as_string(), std::string_view{"\xF0\x9F\x9A\x80"});

    // 往返序列化与重新解析（紧凑与缩进格式）
    const std::string compact = vx::io::dump_json(*parsed);
    const std::string pretty = vx::io::dump_json(*parsed, 2);
    vx::test::expect_true(pretty.find('\n') != std::string::npos);

    const auto reparsed_compact = vx::io::parse_json(compact);
    const auto reparsed_pretty = vx::io::parse_json(pretty);
    vx::test::expect_ok(reparsed_compact);
    vx::test::expect_ok(reparsed_pretty);
    vx::test::expect_eq(*reparsed_compact, *parsed);
    vx::test::expect_eq(*reparsed_pretty, *parsed);

    // 非法 JSON 输入测试
    vx::test::expect_err(vx::io::parse_json("{bad}"), vx::ErrorCode::InvalidArgument);
    vx::test::expect_err(vx::io::parse_json("01"), vx::ErrorCode::InvalidArgument);
    vx::test::expect_err(vx::io::parse_json("123 trailing"), vx::ErrorCode::InvalidArgument);
    vx::test::expect_err(vx::io::parse_json(R"("\ud800")"), vx::ErrorCode::InvalidArgument);

    // 超出最大嵌套深度限制
    std::string deep(300, '[');
    deep.append(300, ']');
    vx::test::expect_err(vx::io::parse_json(deep), vx::ErrorCode::InvalidArgument);
}};

} // namespace
