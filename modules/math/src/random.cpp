module vx.math;

import std;
import vx.core;
import :scalar;
import :vec;
import :random;

namespace vx::math {

Rng::Rng(u64 seed, u64 stream) noexcept {
    state_ = 0u;
    inc_ = (stream << 1u) | 1u;
    (void)next_u32();
    state_ += seed;
    (void)next_u32();
}

u32 Rng::next_u32() noexcept {
    const u64 old_state = state_;
    state_ = old_state * 6364136223846793005ull + inc_;
    const auto xorshifted = static_cast<u32>(((old_state >> 18u) ^ old_state) >> 27u);
    const auto rot = static_cast<u32>(old_state >> 59u);
    return (xorshifted >> rot) | (xorshifted << ((0u - rot) & 31u));
}

u64 Rng::next_u64() noexcept {
    return (static_cast<u64>(next_u32()) << 32u) | static_cast<u64>(next_u32());
}

f32 Rng::next_f32() noexcept {
    constexpr f32 kScale = 1.0f / 16777216.0f; // 2^-24
    return static_cast<f32>(next_u32() >> 8u) * kScale;
}

f64 Rng::next_f64() noexcept {
    constexpr f64 kScale = 1.0 / 9007199254740992.0; // 2^-53
    return static_cast<f64>(next_u64() >> 11u) * kScale;
}

i32 Rng::range_i32(i32 lo, i32 hi) noexcept {
    if (lo >= hi) {
        return lo;
    }
    const auto span = static_cast<u64>(static_cast<i64>(hi) - static_cast<i64>(lo) + 1);
    return static_cast<i32>(static_cast<i64>(lo) + static_cast<i64>(next_u32() % span));
}

f32 Rng::range_f32(f32 lo, f32 hi) noexcept {
    return lo + (hi - lo) * next_f32();
}

bool Rng::chance(f32 probability) noexcept {
    return next_f32() < probability;
}

Vec2 Rng::on_unit_circle() noexcept {
    const f32 angle = range_f32(0.0f, kTwoPi);
    return {std::cos(angle), std::sin(angle)};
}

Vec2 Rng::in_unit_disk() noexcept {
    while (true) {
        const Vec2 p{range_f32(-1.0f, 1.0f), range_f32(-1.0f, 1.0f)};
        if (length_sq(p) <= 1.0f) {
            return p;
        }
    }
}

Vec3 Rng::on_unit_sphere() noexcept {
    const f32 z = range_f32(-1.0f, 1.0f);
    const f32 a = range_f32(0.0f, kTwoPi);
    const f32 r = std::sqrt(std::max(0.0f, 1.0f - z * z));
    return {r * std::cos(a), r * std::sin(a), z};
}

Vec3 Rng::in_unit_sphere() noexcept {
    while (true) {
        const Vec3 p{range_f32(-1.0f, 1.0f), range_f32(-1.0f, 1.0f), range_f32(-1.0f, 1.0f)};
        if (length_sq(p) <= 1.0f) {
            return p;
        }
    }
}

} // namespace vx::math
