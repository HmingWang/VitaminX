// ============================================================================
// 模块分区：vx.containers:bit_set（动态位集）
// 功能：基于 64 位字向量存储任意长度位掩码，始终将尾字中多余高位清零，
//       支持高效集合运算（交/并/异或/子集判断）以及快速查找置位比特索引。
// 核心接口：
//   BitSet（resize/set/reset/flip/set_all/reset_all/test/count/any/none/all）
//   find_first_set(), find_next_set(), is_subset_of(), operator&/|/^/&= /|= /^=
// 用法：
//   import vx.containers;
//   vx::BitSet bits{128};
//   bits.set(3); bits.set(65);
//   for (auto i = bits.find_first_set(); i; i = bits.find_next_set(*i)) { /* 3, 65 */ }
// ============================================================================
export module vx.containers:bit_set;

import std;
import vx.core;

export namespace vx {

// 基于 64 位字的动态位集，尾字中未使用的多余高位始终掩码为 0
class BitSet {
public:
    BitSet() = default;
    explicit BitSet(usize bit_count, bool initial = false);

    void resize(usize bit_count, bool value = false);
    void set(usize index);
    void reset(usize index);
    void flip(usize index);
    void set_all();
    void reset_all() noexcept;

    bool test(usize index) const noexcept;
    usize count() const noexcept;
    bool any() const noexcept;
    bool none() const noexcept { return !any(); }
    bool all() const noexcept;
    usize size() const noexcept { return bit_count_; }

    std::optional<usize> find_first_set() const noexcept;
    std::optional<usize> find_next_set(usize after_index) const noexcept;

    bool is_subset_of(const BitSet& other) const noexcept;

    BitSet operator&(const BitSet& rhs) const;
    BitSet operator|(const BitSet& rhs) const;
    BitSet operator^(const BitSet& rhs) const;

    BitSet& operator&=(const BitSet& rhs);
    BitSet& operator|=(const BitSet& rhs);
    BitSet& operator^=(const BitSet& rhs);

    bool operator==(const BitSet& rhs) const noexcept = default;

private:
    static constexpr usize kWordBits = 64;

    static constexpr usize word_count_for(usize bits) noexcept {
        return (bits + kWordBits - 1) / kWordBits;
    }

    void mask_tail() noexcept;

    std::vector<u64> words_;
    usize bit_count_{0};
};

} // namespace vx
