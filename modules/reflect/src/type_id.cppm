// ============================================================================
// 模块分区：vx.reflect:type_id（编译期类型名与 TypeId）
// 功能：兼容 MSVC/Clang/GCC 的 std::source_location::function_name() 解析，
//       在编译期剥离 struct/class/enum 前缀并生成稳定的 64 位 FNV-1a TypeId。
// 核心接口：
//   type_name<T>()（consteval std::string_view）
//   TypeId（invalid/from_raw/raw/is_valid/比较运算）及 std::hash<TypeId>
//   type_id<T>()（consteval TypeId）
// 用法：
//   import vx.reflect;
//   constexpr auto name = vx::reflect::type_name<int>();
//   constexpr auto id = vx::reflect::type_id<int>();
// ============================================================================
export module vx.reflect:type_id;

import std;
import vx.core;

export namespace vx::reflect {

namespace detail {

consteval std::string_view strip_type_prefix(std::string_view name) noexcept {
    while (!name.empty() && name.front() == ' ') {
        name.remove_prefix(1);
    }
    while (!name.empty() && name.back() == ' ') {
        name.remove_suffix(1);
    }
    constexpr std::string_view kPrefixes[] = {"struct ", "class ", "enum ", "union "};
    for (std::string_view prefix : kPrefixes) {
        if (name.starts_with(prefix)) {
            name.remove_prefix(prefix.size());
            break;
        }
    }
    return name;
}

template <typename T>
consteval std::string_view extract_type_name() noexcept {
    const std::string_view sig = std::source_location::current().function_name();
#if defined(__clang__) || defined(__GNUC__)
    constexpr std::string_view kMarker = "T = ";
    const usize start = sig.find(kMarker);
    if (start != std::string_view::npos) {
        const usize begin = start + kMarker.size();
        const usize end = sig.find_first_of(";]", begin);
        if (end != std::string_view::npos) {
            return strip_type_prefix(sig.substr(begin, end - begin));
        }
    }
#elif defined(_MSC_VER)
    constexpr std::string_view kMarker = "extract_type_name<";
    const usize start = sig.find(kMarker);
    if (start != std::string_view::npos) {
        const usize begin = start + kMarker.size();
        const usize end = sig.rfind('>');
        if (end != std::string_view::npos && end > begin) {
            return strip_type_prefix(sig.substr(begin, end - begin));
        }
    }
#endif
    return sig;
}

} // namespace detail

template <typename T>
consteval std::string_view type_name() noexcept {
    return detail::extract_type_name<std::remove_cvref_t<T>>();
}

class TypeId {
public:
    constexpr TypeId() noexcept = default;

    static constexpr TypeId invalid() noexcept { return TypeId{0}; }
    static constexpr TypeId from_raw(u64 raw_id) noexcept { return TypeId{raw_id}; }

    constexpr u64 raw() const noexcept { return value_; }
    constexpr bool is_valid() const noexcept { return value_ != 0; }
    explicit constexpr operator bool() const noexcept { return is_valid(); }

    constexpr auto operator<=>(const TypeId&) const noexcept = default;
    constexpr bool operator==(const TypeId&) const noexcept = default;

private:
    explicit constexpr TypeId(u64 v) noexcept : value_(v) {}

    u64 value_{0};
};

template <typename T>
consteval TypeId type_id() noexcept {
    return TypeId::from_raw(fnv1a_64(type_name<T>()));
}

} // namespace vx::reflect

namespace std {

template <>
struct hash<vx::reflect::TypeId> {
    constexpr vx::usize operator()(vx::reflect::TypeId id) const noexcept {
        return hash<vx::u64>{}(id.raw());
    }
};

} // namespace std
