module vx.engine;

import std;
import vx.core;
import vx.rhi;

namespace vx::engine {
namespace {
u8 to_channel(f32 v) { return static_cast<u8>(std::clamp(v + 0.5f, 0.0f, 255.0f)); }
struct MipColors {
    f32 linear[256]{};
    u8 srgb[4097]{};
    MipColors() {
        for (u32 i = 0; i < 256; ++i) {
            const f32 x = static_cast<f32>(i) / 255;
            linear[i] = x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
        }
        for (u32 i = 0; i <= 4096; ++i) {
            const f32 x = static_cast<f32>(i) / 4096;
            srgb[i] = to_channel(255 * (x <= 0.0031308f ? 12.92f * x : 1.055f * std::pow(x, 1.0f / 2.4f) - 0.055f));
        }
    }
};
} // namespace

std::vector<byte> build_mip_chain(u32 w, u32 h, std::span<const byte> rgba, MipKind kind) {
    const usize bytes = rhi::texture_upload_bytes(w, h, 4, std::bit_width(std::max(w, h)));
    if (!bytes || rgba.size() != rhi::texture_upload_bytes(w, h, 4, 1))
        return {};
    std::vector<byte> result(bytes);
    std::memcpy(result.data(), rgba.data(), rgba.size());
    auto *src = reinterpret_cast<u8 *>(result.data());
    static const MipColors tables;
    const bool color = kind == MipKind::Color || kind == MipKind::Coverage;
    f64 coverage = 0;
    if (kind == MipKind::Coverage) {
        usize solid = 0;
        for (usize i = 3; i < rgba.size(); i += 4)
            solid += src[i] >= 230;
        coverage = static_cast<f64>(solid) / static_cast<f64>(rgba.size() / 4);
    }
    while (w > 1 || h > 1) {
        const u32 nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
        auto *dst = src + static_cast<usize>(w) * h * 4;
        usize bins[256]{};
        for (u32 y = 0; y < nh; ++y)
            for (u32 x = 0; x < nw; ++x) {
                // 奇数尺寸保留最右列和最下行。
                const u32 x0 = x * 2, x1 = x + 1 == nw ? w : x0 + 2, y0 = y * 2, y1 = y + 1 == nh ? h : y0 + 2;
                f32 sum[3]{}, alpha = 0;
                for (u32 j = y0; j < y1; ++j)
                    for (u32 i = x0; i < x1; ++i) {
                        const auto *p = src + (static_cast<usize>(j) * w + i) * 4;
                        alpha += p[3];
                        for (int k = 0; k < 3; ++k)
                            sum[k] += color ? tables.linear[p[k]] * p[3] : static_cast<f32>(p[k]);
                    }
                const f32 count = static_cast<f32>((x1 - x0) * (y1 - y0));
                auto *out = dst + (static_cast<usize>(y) * nw + x) * 4;
                out[3] = to_channel(alpha / count);
                ++bins[out[3]];
                if (kind == MipKind::Normal) {
                    for (auto &s : sum)
                        s -= 127.5f * count;
                    const auto len = std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
                    if (len < 1e-5f) {
                        out[0] = out[1] = 128;
                        out[2] = 255;
                    } else
                        for (int k = 0; k < 3; ++k)
                            out[k] = to_channel(127.5f * (1 + sum[k] / len));
                } else {
                    for (int k = 0; k < 3; ++k)
                        out[k] = color ? tables.srgb[static_cast<u32>(4096 * sum[k] / std::max(alpha, 1.0f) + 0.5f)]
                                       : to_channel(sum[k] / count);
                }
            }
        // 保持发片在不透明通道的覆盖率，限制极小层级的过度补偿。
        const usize count = static_cast<usize>(nw) * nh;
        if (count >= 16 && coverage > 0 && coverage < 1) {
            const auto target = static_cast<usize>(coverage * static_cast<f64>(count) + 0.5);
            usize covered = 0;
            int threshold = 255;
            while (threshold > 1 && covered + bins[threshold] < target)
                covered += bins[threshold--];
            usize actual = 0;
            for (int k = 230; k <= 255; ++k) actual += bins[k];
            if (actual != target && target && covered + bins[threshold] != count) {
                const auto gain = std::clamp(230.0f / static_cast<f32>(threshold), 0.85f, 1.4f);
                for (usize i = 0; i < count; ++i)
                    dst[4 * i + 3] = to_channel(dst[4 * i + 3] * gain);
            }
        }
        src = dst;
        w = nw;
        h = nh;
    }
    return result;
}
} // namespace vx::engine
