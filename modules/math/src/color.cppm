// ============================================================================
// 模块分区：vx.math:color（色彩表示与空间转换）
// 功能：提供 RGBA 浮点颜色结构与常用预设色，支持 8 位通道/十六进制打包解包，
//       以及标准 IEC 61966-2-1 sRGB 与线性光空间之间的精确互转。
// 核心接口：
//   Color{r, g, b, a}, 预设色（white/black/red/green/blue/yellow/cyan/magenta/transparent）
//   from_rgba8(), from_hex(), to_rgba8(), to_vec4()
//   srgb_channel_to_linear(), linear_channel_to_srgb(), srgb_to_linear(), linear_to_srgb(), lerp()
// 用法：
//   import vx.math;
//   auto c = vx::math::Color::from_hex(0xFF8040FFu);
//   auto linear = vx::math::srgb_to_linear(c);
// ============================================================================
export module vx.math:color;

import std;
import vx.core;
import :scalar;
import :vec;

export namespace vx::math {

struct Color {
    f32 r{0.0f};
    f32 g{0.0f};
    f32 b{0.0f};
    f32 a{1.0f};

    constexpr Color() noexcept = default;
    constexpr Color(f32 cr, f32 cg, f32 cb, f32 ca = 1.0f) noexcept : r(cr), g(cg), b(cb), a(ca) {}

    static constexpr Color white() noexcept { return {1.0f, 1.0f, 1.0f, 1.0f}; }
    static constexpr Color black() noexcept { return {0.0f, 0.0f, 0.0f, 1.0f}; }
    static constexpr Color red() noexcept { return {1.0f, 0.0f, 0.0f, 1.0f}; }
    static constexpr Color green() noexcept { return {0.0f, 1.0f, 0.0f, 1.0f}; }
    static constexpr Color blue() noexcept { return {0.0f, 0.0f, 1.0f, 1.0f}; }
    static constexpr Color yellow() noexcept { return {1.0f, 1.0f, 0.0f, 1.0f}; }
    static constexpr Color cyan() noexcept { return {0.0f, 1.0f, 1.0f, 1.0f}; }
    static constexpr Color magenta() noexcept { return {1.0f, 0.0f, 1.0f, 1.0f}; }
    static constexpr Color transparent() noexcept { return {0.0f, 0.0f, 0.0f, 0.0f}; }

    static constexpr Color from_rgba8(u8 cr, u8 cg, u8 cb, u8 ca = 255) noexcept {
        constexpr f32 inv = 1.0f / 255.0f;
        return {cr * inv, cg * inv, cb * inv, ca * inv};
    }

    static constexpr Color from_hex(u32 rgba) noexcept {
        return from_rgba8(
            static_cast<u8>((rgba >> 24u) & 0xFFu),
            static_cast<u8>((rgba >> 16u) & 0xFFu),
            static_cast<u8>((rgba >> 8u) & 0xFFu),
            static_cast<u8>(rgba & 0xFFu));
    }

    constexpr u32 to_rgba8() const noexcept {
        const auto pack = [](f32 c) -> u32 {
            return static_cast<u32>(saturate(c) * 255.0f + 0.5f);
        };
        return (pack(r) << 24u) | (pack(g) << 16u) | (pack(b) << 8u) | pack(a);
    }

    constexpr Vec4 to_vec4() const noexcept { return {r, g, b, a}; }
    constexpr bool operator==(const Color&) const noexcept = default;
};

inline f32 srgb_channel_to_linear(f32 c) noexcept {
    c = saturate(c);
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

inline f32 linear_channel_to_srgb(f32 c) noexcept {
    c = saturate(c);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

inline Color srgb_to_linear(Color c) noexcept {
    return {
        srgb_channel_to_linear(c.r),
        srgb_channel_to_linear(c.g),
        srgb_channel_to_linear(c.b),
        c.a,
    };
}

inline Color linear_to_srgb(Color c) noexcept {
    return {
        linear_channel_to_srgb(c.r),
        linear_channel_to_srgb(c.g),
        linear_channel_to_srgb(c.b),
        c.a,
    };
}

constexpr Color lerp(Color a, Color b, f32 t) noexcept {
    return {lerp(a.r, b.r, t), lerp(a.g, b.g, t), lerp(a.b, b.b, t), lerp(a.a, b.a, t)};
}

} // namespace vx::math
