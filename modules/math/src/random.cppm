// ============================================================================
// 模块分区：vx.math:random（确定性伪随机数生成器）
// 功能：基于 PCG32 算法实现轻量、快速、跨平台可复现的伪随机数流，
//       提供整数/浮点区间采样、概率判定以及单位圆/圆盘/球面/球体均匀采样。
// 核心接口：
//   Rng（next_u32/next_u64/next_f32/next_f64）
//   range_i32(lo, hi), range_f32(lo, hi), chance(probability)
//   on_unit_circle(), in_unit_disk(), on_unit_sphere(), in_unit_sphere()
// 用法：
//   import vx.math;
//   vx::math::Rng rng{12345u};
//   vx::i32 roll = rng.range_i32(1, 6);
//   vx::math::Vec3 dir = rng.on_unit_sphere();
// ============================================================================
export module vx.math:random;

import std;
import vx.core;
import :vec;

export namespace vx::math {

// 确定性 PCG32 伪随机数生成器
class Rng {
public:
    explicit Rng(u64 seed = 0x853c49e6748fea9bull, u64 stream = 0xda3e39cb94b95bdbull) noexcept;

    u32 next_u32() noexcept;
    u64 next_u64() noexcept;
    f32 next_f32() noexcept;
    f64 next_f64() noexcept;

    i32 range_i32(i32 lo, i32 hi) noexcept;
    f32 range_f32(f32 lo, f32 hi) noexcept;
    bool chance(f32 probability) noexcept;

    Vec2 on_unit_circle() noexcept;
    Vec2 in_unit_disk() noexcept;
    Vec3 on_unit_sphere() noexcept;
    Vec3 in_unit_sphere() noexcept;

private:
    u64 state_{0};
    u64 inc_{0};
};

} // namespace vx::math
