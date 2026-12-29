// ============================================================================
// 模块分区：vx.core:types（基础类型与通用原语）
// 功能：定义项目通用的定宽标量类型、字节容量换算、拷贝/移动约束基类、
//       带代际校验的强类型句柄、类型安全位标志、作用域守卫及编译期 FNV-1a 哈希。
// 核心接口：
//   u8/u16/u32/u64, i8/i16/i32/i64, f32/f64, usize/isize/byte, kib/mib/gib
//   NonCopyable, NonMovable, Handle<Tag>, Flags<Enum>, ScopeExit/make_scope_exit
//   Overloaded, fnv1a_32/fnv1a_64, StringHash, literals::operator""_h32/_h64
//   std::hash 特化（Handle<Tag>、StringHash）
// 用法：
//   import vx.core;
//   using namespace vx::literals;
//   struct TexTag {};
//   auto h = vx::Handle<TexTag>::make(3, 1);
//   constexpr vx::u64 id = "player_mesh"_h64;
//   auto guard = vx::make_scope_exit([&] { /* 离开作用域时清理 */ });
// ============================================================================
export module vx.core:types;

import std;

export namespace vx {

// 定宽标量类型别名
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;

using f32 = float;
using f64 = double;

using usize = std::size_t;
using isize = std::ptrdiff_t;
using byte = std::byte;

// 字节单位换算辅助函数
constexpr usize kib(usize n) noexcept { return n * 1024ull; }
constexpr usize mib(usize n) noexcept { return n * 1024ull * 1024ull; }
constexpr usize gib(usize n) noexcept { return n * 1024ull * 1024ull * 1024ull; }

// 禁止拷贝 / 禁止移动混入基类
struct NonCopyable {
    constexpr NonCopyable() noexcept = default;
    ~NonCopyable() = default;
    NonCopyable(const NonCopyable&) = delete;
    NonCopyable& operator=(const NonCopyable&) = delete;
    NonCopyable(NonCopyable&&) noexcept = default;
    NonCopyable& operator=(NonCopyable&&) noexcept = default;
};

struct NonMovable {
    constexpr NonMovable() noexcept = default;
    ~NonMovable() = default;
    NonMovable(const NonMovable&) = delete;
    NonMovable& operator=(const NonMovable&) = delete;
    NonMovable(NonMovable&&) = delete;
    NonMovable& operator=(NonMovable&&) = delete;
};

// 带代际校验的强类型句柄：低 32 位为索引，高 32 位为代际号；
// generation == 0 表示无效句柄。
template <typename Tag>
class Handle {
public:
    using tag_type = Tag;

    constexpr Handle() noexcept = default;

    static constexpr Handle invalid() noexcept { return Handle{}; }

    static constexpr Handle make(u32 index, u32 generation) noexcept {
        return Handle{(static_cast<u64>(generation) << 32u) | static_cast<u64>(index)};
    }

    static constexpr Handle from_raw(u64 raw_value) noexcept {
        return Handle{raw_value};
    }

    constexpr u64 raw() const noexcept { return value_; }
    constexpr u32 index() const noexcept { return static_cast<u32>(value_ & 0xFFFF'FFFFull); }
    constexpr u32 generation() const noexcept { return static_cast<u32>(value_ >> 32u); }
    constexpr bool is_valid() const noexcept { return generation() != 0u; }
    explicit constexpr operator bool() const noexcept { return is_valid(); }

    constexpr auto operator<=>(const Handle&) const noexcept = default;
    constexpr bool operator==(const Handle&) const noexcept = default;

private:
    explicit constexpr Handle(u64 value) noexcept : value_(value) {}

    u64 value_{0};
};

// 面向强类型枚举的类型安全位标志封装
template <typename Enum>
    requires std::is_enum_v<Enum>
class Flags {
public:
    using enum_type = Enum;
    using underlying_type = std::underlying_type_t<Enum>;

    constexpr Flags() noexcept = default;
    constexpr Flags(Enum flag) noexcept : bits_(static_cast<underlying_type>(flag)) {}

    static constexpr Flags from_raw(underlying_type raw_bits) noexcept {
        Flags f;
        f.bits_ = raw_bits;
        return f;
    }

    constexpr Flags& set(Enum flag) noexcept {
        bits_ |= static_cast<underlying_type>(flag);
        return *this;
    }

    constexpr Flags& clear(Enum flag) noexcept {
        bits_ &= static_cast<underlying_type>(~static_cast<underlying_type>(flag));
        return *this;
    }

    constexpr Flags& toggle(Enum flag) noexcept {
        bits_ ^= static_cast<underlying_type>(flag);
        return *this;
    }

    constexpr bool has(Enum flag) const noexcept {
        const auto mask = static_cast<underlying_type>(flag);
        return (bits_ & mask) == mask;
    }

    constexpr bool has_any(Flags other) const noexcept {
        return (bits_ & other.bits_) != underlying_type{0};
    }

    constexpr bool empty() const noexcept { return bits_ == underlying_type{0}; }
    constexpr underlying_type raw() const noexcept { return bits_; }
    explicit constexpr operator bool() const noexcept { return !empty(); }

    constexpr Flags operator|(Flags rhs) const noexcept { return from_raw(bits_ | rhs.bits_); }
    constexpr Flags operator&(Flags rhs) const noexcept { return from_raw(bits_ & rhs.bits_); }
    constexpr Flags operator^(Flags rhs) const noexcept { return from_raw(bits_ ^ rhs.bits_); }
    constexpr Flags operator~() const noexcept { return from_raw(static_cast<underlying_type>(~bits_)); }

    constexpr Flags& operator|=(Flags rhs) noexcept {
        bits_ |= rhs.bits_;
        return *this;
    }

    constexpr Flags& operator&=(Flags rhs) noexcept {
        bits_ &= rhs.bits_;
        return *this;
    }

    constexpr Flags& operator^=(Flags rhs) noexcept {
        bits_ ^= rhs.bits_;
        return *this;
    }

    constexpr bool operator==(const Flags&) const noexcept = default;

private:
    underlying_type bits_{0};
};

// 仅支持移动的 RAII 作用域守卫
template <typename Fn>
class ScopeExit {
public:
    explicit constexpr ScopeExit(Fn&& fn) noexcept(std::is_nothrow_move_constructible_v<Fn>)
        : fn_(std::move(fn)), active_(true) {}

    ScopeExit(ScopeExit&& other) noexcept(std::is_nothrow_move_constructible_v<Fn>)
        : fn_(std::move(other.fn_)), active_(std::exchange(other.active_, false)) {}

    ScopeExit(const ScopeExit&) = delete;
    ScopeExit& operator=(const ScopeExit&) = delete;
    ScopeExit& operator=(ScopeExit&&) = delete;

    ~ScopeExit() {
        if (active_) {
            fn_();
        }
    }

    constexpr void dismiss() noexcept { active_ = false; }

private:
    Fn fn_;
    bool active_;
};

template <typename Fn>
constexpr ScopeExit<std::decay_t<Fn>> make_scope_exit(Fn&& fn) {
    return ScopeExit<std::decay_t<Fn>>(std::forward<Fn>(fn));
}

// 用于 std::visit 聚合多个 lambda 的辅助重载器
template <typename... Ts>
struct Overloaded : Ts... {
    using Ts::operator()...;
};

template <typename... Ts>
Overloaded(Ts...) -> Overloaded<Ts...>;

// 编译期 FNV-1a 哈希函数
constexpr u32 fnv1a_32(std::string_view sv) noexcept {
    u32 hash = 2166136261u;
    for (char c : sv) {
        hash ^= static_cast<u32>(static_cast<u8>(c));
        hash *= 16777619u;
    }
    return hash;
}

constexpr u64 fnv1a_64(std::string_view sv) noexcept {
    u64 hash = 14695981039346656037ull;
    for (char c : sv) {
        hash ^= static_cast<u64>(static_cast<u8>(c));
        hash *= 1099511628211ull;
    }
    return hash;
}

// 轻量级 64 位字符串哈希标识
struct StringHash {
    u64 value{0};

    constexpr StringHash() noexcept = default;
    constexpr explicit StringHash(u64 raw_value) noexcept : value(raw_value) {}
    constexpr explicit StringHash(std::string_view text) noexcept : value(fnv1a_64(text)) {}

    constexpr auto operator<=>(const StringHash&) const noexcept = default;
    constexpr bool operator==(const StringHash&) const noexcept = default;
};

namespace literals {

consteval u32 operator""_h32(const char* str, usize len) noexcept {
    return fnv1a_32(std::string_view{str, len});
}

consteval u64 operator""_h64(const char* str, usize len) noexcept {
    return fnv1a_64(std::string_view{str, len});
}

} // namespace literals

} // namespace vx

// 对已导出的主模板 std::hash 进行特化时无需再写 export（会隐式导出）
namespace std {

template <typename Tag>
struct hash<vx::Handle<Tag>> {
    constexpr vx::usize operator()(vx::Handle<Tag> h) const noexcept {
        return hash<vx::u64>{}(h.raw());
    }
};

template <>
struct hash<vx::StringHash> {
    constexpr vx::usize operator()(vx::StringHash h) const noexcept {
        return hash<vx::u64>{}(h.value);
    }
};

} // namespace std
