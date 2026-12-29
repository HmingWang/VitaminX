module vx.io;

import std;
import vx.core;
import vx.text;
import :json;

namespace vx::io {

namespace {

constexpr usize kMaxJsonDepth = 256;

class JsonParser {
public:
    explicit JsonParser(std::string_view input) noexcept : input_(input) {}

    Result<JsonValue> parse() {
        skip_ws();
        auto value = parse_value(0);
        if (!value) {
            return value;
        }
        skip_ws();
        if (!eof()) {
            return fail("unexpected trailing characters after JSON value");
        }
        return value;
    }

private:
    bool eof() const noexcept { return pos_ >= input_.size(); }
    char peek() const noexcept { return eof() ? '\0' : input_[pos_]; }

    char advance() noexcept {
        const char c = input_[pos_++];
        if (c == '\n') {
            ++line_;
            col_ = 1;
        } else {
            ++col_;
        }
        return c;
    }

    std::unexpected<Error> fail(std::string_view msg) const {
        return err(ErrorCode::InvalidArgument,
                   std::format("JSON parse error at line {}, col {}: {}", line_, col_, msg));
    }

    void skip_ws() noexcept {
        while (!eof()) {
            const char c = input_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                advance();
            } else {
                break;
            }
        }
    }

    bool consume_literal(std::string_view lit) noexcept {
        if (input_.substr(pos_, lit.size()) != lit) {
            return false;
        }
        for (usize i = 0; i < lit.size(); ++i) {
            advance();
        }
        return true;
    }

    Result<u32> parse_hex4() {
        if (pos_ + 4 > input_.size()) {
            return fail("incomplete \\uXXXX escape");
        }
        u32 value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = advance();
            value <<= 4u;
            if (c >= '0' && c <= '9') {
                value |= static_cast<u32>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                value |= static_cast<u32>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                value |= static_cast<u32>(c - 'A' + 10);
            } else {
                return fail("invalid hex digit in \\uXXXX escape");
            }
        }
        return value;
    }

    Result<std::string> parse_string() {
        if (peek() != '"') {
            return fail("expected '\"'");
        }
        advance();

        std::string out;
        while (!eof()) {
            const char c = advance();
            if (c == '"') {
                return out;
            }
            if (static_cast<u8>(c) < 0x20u) {
                return fail("unescaped control character in string");
            }
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (eof()) {
                return fail("unterminated escape sequence");
            }
            const char esc = advance();
            switch (esc) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
                const auto hi = parse_hex4();
                if (!hi) {
                    return std::unexpected(hi.error());
                }
                char32_t cp = static_cast<char32_t>(*hi);
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    if (pos_ + 2 > input_.size() || input_[pos_] != '\\' || input_[pos_ + 1] != 'u') {
                        return fail("missing low surrogate after high surrogate");
                    }
                    advance();
                    advance();
                    const auto lo = parse_hex4();
                    if (!lo) {
                        return std::unexpected(lo.error());
                    }
                    if (*lo < 0xDC00u || *lo > 0xDFFFu) {
                        return fail("invalid low surrogate value");
                    }
                    cp = 0x10000u + (((cp - 0xD800u) << 10u) | (static_cast<char32_t>(*lo) - 0xDC00u));
                } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                    return fail("unexpected lone low surrogate");
                }
                if (auto st = text::utf8::append_codepoint(out, cp); !st) {
                    return fail("failed to encode UTF-8 code point");
                }
                break;
            }
            default:
                return fail("invalid escape character");
            }
        }
        return fail("unterminated string literal");
    }

    Result<JsonValue> parse_number() {
        const usize start = pos_;
        bool is_float = false;

        if (peek() == '-') {
            advance();
        }
        if (eof()) {
            return fail("invalid number");
        }
        if (peek() == '0') {
            advance();
            if (!eof() && peek() >= '0' && peek() <= '9') {
                return fail("leading zeros are not permitted in JSON numbers");
            }
        } else if (peek() >= '1' && peek() <= '9') {
            while (!eof() && peek() >= '0' && peek() <= '9') {
                advance();
            }
        } else {
            return fail("expected digit in JSON number");
        }

        if (!eof() && peek() == '.') {
            is_float = true;
            advance();
            if (eof() || peek() < '0' || peek() > '9') {
                return fail("expected digit after decimal point");
            }
            while (!eof() && peek() >= '0' && peek() <= '9') {
                advance();
            }
        }

        if (!eof() && (peek() == 'e' || peek() == 'E')) {
            is_float = true;
            advance();
            if (!eof() && (peek() == '+' || peek() == '-')) {
                advance();
            }
            if (eof() || peek() < '0' || peek() > '9') {
                return fail("expected digit in exponent");
            }
            while (!eof() && peek() >= '0' && peek() <= '9') {
                advance();
            }
        }

        const std::string_view token = input_.substr(start, pos_ - start);
        if (!is_float) {
            if (const auto iv = text::parse_i64(token); iv) {
                return JsonValue{*iv};
            }
        }
        const auto fv = text::parse_f64(token);
        if (!fv) {
            return fail("number out of range");
        }
        return JsonValue{*fv};
    }

    Result<JsonValue> parse_array(usize depth) {
        if (depth >= kMaxJsonDepth) {
            return fail("maximum nesting depth exceeded");
        }
        advance(); // '['
        skip_ws();

        JsonValue::Array arr;
        if (!eof() && peek() == ']') {
            advance();
            return JsonValue{std::move(arr)};
        }

        while (true) {
            skip_ws();
            auto elem = parse_value(depth + 1);
            if (!elem) {
                return elem;
            }
            arr.push_back(std::move(*elem));
            skip_ws();
            if (eof()) {
                return fail("unterminated array");
            }
            if (peek() == ']') {
                advance();
                return JsonValue{std::move(arr)};
            }
            if (peek() != ',') {
                return fail("expected ',' or ']' in array");
            }
            advance();
        }
    }

    Result<JsonValue> parse_object(usize depth) {
        if (depth >= kMaxJsonDepth) {
            return fail("maximum nesting depth exceeded");
        }
        advance(); // '{'
        skip_ws();

        JsonValue::Object obj;
        if (!eof() && peek() == '}') {
            advance();
            return JsonValue{std::move(obj)};
        }

        while (true) {
            skip_ws();
            if (eof() || peek() != '"') {
                return fail("expected string key in object");
            }
            auto key = parse_string();
            if (!key) {
                return std::unexpected(key.error());
            }
            skip_ws();
            if (eof() || peek() != ':') {
                return fail("expected ':' after object key");
            }
            advance();
            skip_ws();
            auto val = parse_value(depth + 1);
            if (!val) {
                return val;
            }
            obj.insert_or_assign(std::move(*key), std::move(*val));
            skip_ws();
            if (eof()) {
                return fail("unterminated object");
            }
            if (peek() == '}') {
                advance();
                return JsonValue{std::move(obj)};
            }
            if (peek() != ',') {
                return fail("expected ',' or '}' in object");
            }
            advance();
        }
    }

    Result<JsonValue> parse_value(usize depth) {
        if (eof()) {
            return fail("unexpected end of JSON input");
        }
        switch (peek()) {
        case 'n':
            if (consume_literal("null")) {
                return JsonValue{nullptr};
            }
            return fail("invalid literal");
        case 't':
            if (consume_literal("true")) {
                return JsonValue{true};
            }
            return fail("invalid literal");
        case 'f':
            if (consume_literal("false")) {
                return JsonValue{false};
            }
            return fail("invalid literal");
        case '"': {
            auto s = parse_string();
            if (!s) {
                return std::unexpected(s.error());
            }
            return JsonValue{std::move(*s)};
        }
        case '[':
            return parse_array(depth);
        case '{':
            return parse_object(depth);
        default:
            if (peek() == '-' || (peek() >= '0' && peek() <= '9')) {
                return parse_number();
            }
            return fail("unexpected character in JSON value");
        }
    }

    std::string_view input_;
    usize pos_{0};
    usize line_{1};
    usize col_{1};
};

void append_escaped_string(std::string& out, std::string_view s) {
    out.push_back('"');
    for (char ch : s) {
        const auto u = static_cast<u8>(ch);
        switch (ch) {
        case '"': out.append("\\\""); break;
        case '\\': out.append("\\\\"); break;
        case '\b': out.append("\\b"); break;
        case '\f': out.append("\\f"); break;
        case '\n': out.append("\\n"); break;
        case '\r': out.append("\\r"); break;
        case '\t': out.append("\\t"); break;
        default:
            if (u < 0x20u) {
                out.append(std::format("\\u{:04x}", u));
            } else {
                out.push_back(ch);
            }
            break;
        }
    }
    out.push_back('"');
}

void dump_indent(std::string& out, int indent, int depth) {
    out.push_back('\n');
    out.append(static_cast<usize>(indent * depth), ' ');
}

void dump_value(std::string& out, const JsonValue& value, int indent, int depth) {
    std::visit(Overloaded{
        [&](std::nullptr_t) { out.append("null"); },
        [&](bool v) { out.append(v ? "true" : "false"); },
        [&](i64 v) { out.append(std::format("{}", v)); },
        [&](f64 v) {
            if (!std::isfinite(v)) {
                out.append("null");
            } else {
                out.append(std::format("{}", v));
            }
        },
        [&](const std::string& v) { append_escaped_string(out, v); },
        [&](const JsonValue::Array& arr) {
            if (arr.empty()) {
                out.append("[]");
                return;
            }
            out.push_back('[');
            for (usize i = 0; i < arr.size(); ++i) {
                if (i > 0) {
                    out.push_back(',');
                }
                if (indent >= 0) {
                    dump_indent(out, indent, depth + 1);
                }
                dump_value(out, arr[i], indent, depth + 1);
            }
            if (indent >= 0) {
                dump_indent(out, indent, depth);
            }
            out.push_back(']');
        },
        [&](const JsonValue::Object& obj) {
            if (obj.empty()) {
                out.append("{}");
                return;
            }
            out.push_back('{');
            usize i = 0;
            for (const auto& [k, v] : obj) {
                if (i++ > 0) {
                    out.push_back(',');
                }
                if (indent >= 0) {
                    dump_indent(out, indent, depth + 1);
                }
                append_escaped_string(out, k);
                out.append(indent >= 0 ? ": " : ":");
                dump_value(out, v, indent, depth + 1);
            }
            if (indent >= 0) {
                dump_indent(out, indent, depth);
            }
            out.push_back('}');
        },
    }, value.storage());
}

} // namespace

Result<bool> JsonValue::as_bool() const {
    if (const auto* p = std::get_if<bool>(&value_)) {
        return *p;
    }
    return err(ErrorCode::InvalidArgument, "JSON value is not a bool");
}

Result<i64> JsonValue::as_i64() const {
    if (const auto* p = std::get_if<i64>(&value_)) {
        return *p;
    }
    return err(ErrorCode::InvalidArgument, "JSON value is not an integer");
}

Result<f64> JsonValue::as_f64() const {
    if (const auto* p = std::get_if<f64>(&value_)) {
        return *p;
    }
    if (const auto* p = std::get_if<i64>(&value_)) {
        return static_cast<f64>(*p);
    }
    return err(ErrorCode::InvalidArgument, "JSON value is not a number");
}

Result<std::string_view> JsonValue::as_string() const {
    if (const auto* p = std::get_if<std::string>(&value_)) {
        return std::string_view{*p};
    }
    return err(ErrorCode::InvalidArgument, "JSON value is not a string");
}

const JsonValue* JsonValue::find(std::string_view key) const noexcept {
    const auto* obj = as_object();
    if (!obj) {
        return nullptr;
    }
    const auto it = obj->find(key);
    return it != obj->end() ? &it->second : nullptr;
}

JsonValue* JsonValue::find(std::string_view key) noexcept {
    auto* obj = as_object();
    if (!obj) {
        return nullptr;
    }
    const auto it = obj->find(key);
    return it != obj->end() ? &it->second : nullptr;
}

void JsonValue::set(std::string key, JsonValue val) {
    if (!is_object()) {
        value_ = Object{};
    }
    std::get<Object>(value_).insert_or_assign(std::move(key), std::move(val));
}

void JsonValue::push(JsonValue val) {
    if (!is_array()) {
        value_ = Array{};
    }
    std::get<Array>(value_).push_back(std::move(val));
}

usize JsonValue::size() const noexcept {
    if (const auto* arr = as_array()) {
        return arr->size();
    }
    if (const auto* obj = as_object()) {
        return obj->size();
    }
    return 0;
}

Result<JsonValue> parse_json(std::string_view text) {
    JsonParser parser(text);
    return parser.parse();
}

std::string dump_json(const JsonValue& value, int indent) {
    std::string out;
    dump_value(out, value, indent, 0);
    return out;
}

} // namespace vx::io
