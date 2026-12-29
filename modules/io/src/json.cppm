// ============================================================================
// 模块分区：vx.io:json（JSON 解析与序列化）
// 功能：基于 std::variant 实现零外部依赖的 RFC 8259 JSON 值树，支持安全类型
//       提取（返回 Result<T>）、按键查找、紧凑或缩进格式化输出。
// 核心接口：
//   JsonValue（Array, Object, Storage, is_* / as_* / find / set / push / size）
//   parse_json(text), dump_json(value, indent = -1)
// 用法：
//   import vx.io;
//   auto doc = vx::io::parse_json(R"({"name":"VitaminX","ver":1})");
//   if (doc) {
//       auto name = doc->find("name")->as_string();
//       std::string text = vx::io::dump_json(*doc, 2);
//   }
// ============================================================================
export module vx.io:json;

import std;
import vx.core;

export namespace vx::io {

class JsonValue {
public:
    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue, std::less<>>;
    using Storage = std::variant<std::nullptr_t, bool, i64, f64, std::string, Array, Object>;

    JsonValue() noexcept : value_(nullptr) {}
    JsonValue(std::nullptr_t) noexcept : value_(nullptr) {}
    JsonValue(bool v) noexcept : value_(v) {}
    JsonValue(i64 v) noexcept : value_(v) {}
    JsonValue(int v) noexcept : value_(static_cast<i64>(v)) {}
    JsonValue(f64 v) noexcept : value_(v) {}
    JsonValue(std::string v) noexcept : value_(std::move(v)) {}
    JsonValue(std::string_view v) : value_(std::string{v}) {}
    JsonValue(const char* v) : value_(std::string{v ? v : ""}) {}
    JsonValue(Array v) noexcept : value_(std::move(v)) {}
    JsonValue(Object v) noexcept : value_(std::move(v)) {}

    static JsonValue array() { return JsonValue{Array{}}; }
    static JsonValue object() { return JsonValue{Object{}}; }

    bool is_null() const noexcept { return std::holds_alternative<std::nullptr_t>(value_); }
    bool is_bool() const noexcept { return std::holds_alternative<bool>(value_); }
    bool is_int() const noexcept { return std::holds_alternative<i64>(value_); }
    bool is_float() const noexcept { return std::holds_alternative<f64>(value_); }
    bool is_number() const noexcept { return is_int() || is_float(); }
    bool is_string() const noexcept { return std::holds_alternative<std::string>(value_); }
    bool is_array() const noexcept { return std::holds_alternative<Array>(value_); }
    bool is_object() const noexcept { return std::holds_alternative<Object>(value_); }

    Result<bool> as_bool() const;
    Result<i64> as_i64() const;
    Result<f64> as_f64() const;
    Result<std::string_view> as_string() const;

    const Array* as_array() const noexcept { return std::get_if<Array>(&value_); }
    Array* as_array() noexcept { return std::get_if<Array>(&value_); }
    const Object* as_object() const noexcept { return std::get_if<Object>(&value_); }
    Object* as_object() noexcept { return std::get_if<Object>(&value_); }

    const JsonValue* find(std::string_view key) const noexcept;
    JsonValue* find(std::string_view key) noexcept;

    void set(std::string key, JsonValue val);
    void push(JsonValue val);

    usize size() const noexcept;

    const Storage& storage() const noexcept { return value_; }
    bool operator==(const JsonValue& other) const = default;

private:
    Storage value_;
};

Result<JsonValue> parse_json(std::string_view text);
std::string dump_json(const JsonValue& value, int indent = -1);

} // namespace vx::io
