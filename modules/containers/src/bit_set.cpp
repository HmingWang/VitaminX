module vx.containers;

import std;
import vx.core;
import :bit_set;

namespace vx {

BitSet::BitSet(usize bit_count, bool initial)
    : words_(word_count_for(bit_count), initial ? ~u64{0} : u64{0}),
      bit_count_(bit_count) {
    mask_tail();
}

void BitSet::resize(usize bit_count, bool value) {
    const usize old_bits = bit_count_;
    const usize new_words = word_count_for(bit_count);

    if (bit_count > old_bits && value && !words_.empty()) {
        const usize rem = old_bits % kWordBits;
        if (rem != 0) {
            words_.back() |= (~u64{0}) << rem;
        }
    }

    words_.resize(new_words, value ? ~u64{0} : u64{0});
    bit_count_ = bit_count;
    mask_tail();
}

void BitSet::set(usize index) {
    ensure(index < bit_count_, "BitSet::set index out of range");
    words_[index / kWordBits] |= (u64{1} << (index % kWordBits));
}

void BitSet::reset(usize index) {
    ensure(index < bit_count_, "BitSet::reset index out of range");
    words_[index / kWordBits] &= ~(u64{1} << (index % kWordBits));
}

void BitSet::flip(usize index) {
    ensure(index < bit_count_, "BitSet::flip index out of range");
    words_[index / kWordBits] ^= (u64{1} << (index % kWordBits));
}

void BitSet::set_all() {
    std::fill(words_.begin(), words_.end(), ~u64{0});
    mask_tail();
}

void BitSet::reset_all() noexcept {
    std::fill(words_.begin(), words_.end(), u64{0});
}

bool BitSet::test(usize index) const noexcept {
    ensure(index < bit_count_, "BitSet::test index out of range");
    return (words_[index / kWordBits] & (u64{1} << (index % kWordBits))) != 0;
}

usize BitSet::count() const noexcept {
    usize total = 0;
    for (u64 w : words_) {
        total += static_cast<usize>(std::popcount(w));
    }
    return total;
}

bool BitSet::any() const noexcept {
    for (u64 w : words_) {
        if (w != 0) {
            return true;
        }
    }
    return false;
}

bool BitSet::all() const noexcept {
    if (bit_count_ == 0) {
        return true;
    }
    const usize full_words = bit_count_ / kWordBits;
    for (usize i = 0; i < full_words; ++i) {
        if (words_[i] != ~u64{0}) {
            return false;
        }
    }
    const usize rem = bit_count_ % kWordBits;
    if (rem != 0) {
        const u64 mask = (u64{1} << rem) - 1;
        return words_[full_words] == mask;
    }
    return true;
}

std::optional<usize> BitSet::find_first_set() const noexcept {
    for (usize i = 0; i < words_.size(); ++i) {
        if (words_[i] != 0) {
            return i * kWordBits + static_cast<usize>(std::countr_zero(words_[i]));
        }
    }
    return std::nullopt;
}

std::optional<usize> BitSet::find_next_set(usize after_index) const noexcept {
    const usize start = after_index + 1;
    if (start >= bit_count_) {
        return std::nullopt;
    }

    usize word_idx = start / kWordBits;
    const usize bit_idx = start % kWordBits;

    const u64 first_word = words_[word_idx] & ((~u64{0}) << bit_idx);
    if (first_word != 0) {
        return word_idx * kWordBits + static_cast<usize>(std::countr_zero(first_word));
    }

    for (++word_idx; word_idx < words_.size(); ++word_idx) {
        if (words_[word_idx] != 0) {
            return word_idx * kWordBits + static_cast<usize>(std::countr_zero(words_[word_idx]));
        }
    }
    return std::nullopt;
}

bool BitSet::is_subset_of(const BitSet& other) const noexcept {
    const usize common = std::min(words_.size(), other.words_.size());
    for (usize i = 0; i < common; ++i) {
        if ((words_[i] & ~other.words_[i]) != 0) {
            return false;
        }
    }
    for (usize i = common; i < words_.size(); ++i) {
        if (words_[i] != 0) {
            return false;
        }
    }
    return true;
}

BitSet BitSet::operator&(const BitSet& rhs) const {
    BitSet out(std::max(bit_count_, rhs.bit_count_));
    const usize common = std::min(words_.size(), rhs.words_.size());
    for (usize i = 0; i < common; ++i) {
        out.words_[i] = words_[i] & rhs.words_[i];
    }
    out.mask_tail();
    return out;
}

BitSet BitSet::operator|(const BitSet& rhs) const {
    BitSet out(std::max(bit_count_, rhs.bit_count_));
    for (usize i = 0; i < words_.size(); ++i) {
        out.words_[i] |= words_[i];
    }
    for (usize i = 0; i < rhs.words_.size(); ++i) {
        out.words_[i] |= rhs.words_[i];
    }
    out.mask_tail();
    return out;
}

BitSet BitSet::operator^(const BitSet& rhs) const {
    BitSet out(std::max(bit_count_, rhs.bit_count_));
    for (usize i = 0; i < words_.size(); ++i) {
        out.words_[i] ^= words_[i];
    }
    for (usize i = 0; i < rhs.words_.size(); ++i) {
        out.words_[i] ^= rhs.words_[i];
    }
    out.mask_tail();
    return out;
}

BitSet& BitSet::operator&=(const BitSet& rhs) {
    ensure(bit_count_ == rhs.bit_count_, "BitSet::operator&= requires equal sizes");
    for (usize i = 0; i < words_.size(); ++i) {
        words_[i] &= rhs.words_[i];
    }
    mask_tail();
    return *this;
}

BitSet& BitSet::operator|=(const BitSet& rhs) {
    ensure(bit_count_ == rhs.bit_count_, "BitSet::operator|= requires equal sizes");
    for (usize i = 0; i < words_.size(); ++i) {
        words_[i] |= rhs.words_[i];
    }
    mask_tail();
    return *this;
}

BitSet& BitSet::operator^=(const BitSet& rhs) {
    ensure(bit_count_ == rhs.bit_count_, "BitSet::operator^= requires equal sizes");
    for (usize i = 0; i < words_.size(); ++i) {
        words_[i] ^= rhs.words_[i];
    }
    mask_tail();
    return *this;
}

void BitSet::mask_tail() noexcept {
    if (words_.empty()) {
        return;
    }
    const usize rem = bit_count_ % kWordBits;
    if (rem != 0) {
        words_.back() &= (u64{1} << rem) - 1;
    }
}

} // namespace vx
