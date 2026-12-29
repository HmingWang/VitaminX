// ============================================================================
// 模块分区：vx.text:intern（字符串驻留池）
// 功能：将重复字符串去重后存入稳定性链表（std::deque），返回轻量级 StringId，
//       使高频标识比较与哈希查找退化为单整数 O(1) 操作，并支持多线程并发读写。
// 核心接口：
//   StringId（invalid/from_raw/raw/is_valid/比较运算）及 std::hash<StringId>
//   StringInterner（global/intern/find/resolve/count）
// 用法：
//   import vx.text;
//   auto& interner = vx::text::StringInterner::global();
//   vx::text::StringId a = interner.intern("Transform");
//   vx::text::StringId b = interner.intern("Transform"); // a == b
//   std::string_view text = interner.resolve(a);
// ============================================================================
export module vx.text:intern;

import std;
import vx.core;

export namespace vx::text {

class StringId {
public:
    constexpr StringId() noexcept = default;

    static constexpr StringId invalid() noexcept { return StringId{0}; }
    static constexpr StringId from_raw(u32 raw_id) noexcept { return StringId{raw_id}; }

    constexpr u32 raw() const noexcept { return id_; }
    constexpr bool is_valid() const noexcept { return id_ != 0; }
    explicit constexpr operator bool() const noexcept { return is_valid(); }

    constexpr auto operator<=>(const StringId&) const noexcept = default;
    constexpr bool operator==(const StringId&) const noexcept = default;

private:
    explicit constexpr StringId(u32 id) noexcept : id_(id) {}

    u32 id_{0};
};

// 线程安全字符串驻留池，返回可 O(1) 比较的 StringId
class StringInterner : public NonMovable {
public:
    StringInterner() = default;

    static StringInterner& global();

    StringId intern(std::string_view text);
    std::optional<StringId> find(std::string_view text) const;
    std::string_view resolve(StringId id) const;
    usize count() const;

private:
    mutable std::shared_mutex mutex_;
    std::deque<std::string> storage_;
    std::unordered_map<std::string_view, StringId> lookup_;
};

} // namespace vx::text

// 对已导出的主模板 std::hash 进行特化时无需再写 export（会隐式导出）
namespace std {

template <>
struct hash<vx::text::StringId> {
    constexpr vx::usize operator()(vx::text::StringId id) const noexcept {
        return hash<vx::u32>{}(id.raw());
    }
};

} // namespace std
