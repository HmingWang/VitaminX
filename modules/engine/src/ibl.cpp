module vx.engine;

import std;
import vx.core;
import vx.math;

namespace vx::engine {

namespace {

math::Vec3 equirect_uv_to_dir(f32 u, f32 v) noexcept {
    const f32 phi = (u - 0.5f) * math::kTwoPi;
    const f32 theta = v * math::kPi;
    const f32 sin_t = std::sin(theta);
    return {
        std::sin(phi) * sin_t,
        std::cos(theta),
        -std::cos(phi) * sin_t,
    };
}

math::Vec2 dir_to_equirect_uv(math::Vec3 d) noexcept {
    const math::Vec3 n = math::normalize_safe(d, math::Vec3::up());
    const f32 u = std::atan2(n.x, -n.z) / math::kTwoPi + 0.5f;
    const f32 v = std::acos(std::clamp(n.y, -1.0f, 1.0f)) / math::kPi;
    return {u, v};
}

math::Vec3 sample_equirect_bilinear(const HdrImageData& env, math::Vec3 dir) noexcept {
    if (!env.is_valid()) return math::Vec3::zero();
    const math::Vec2 uv = dir_to_equirect_uv(dir);
    f32 u = uv.x - std::floor(uv.x);
    f32 v = std::clamp(uv.y, 0.0f, 1.0f);

    const f32 fx = u * static_cast<f32>(env.width) - 0.5f;
    const f32 fy = v * static_cast<f32>(env.height) - 0.5f;
    const i32 x0 = static_cast<i32>(std::floor(fx));
    const i32 y0 = static_cast<i32>(std::floor(fy));
    const f32 tx = fx - static_cast<f32>(x0);
    const f32 ty = fy - static_cast<f32>(y0);

    const i32 w = static_cast<i32>(env.width);
    const i32 h = static_cast<i32>(env.height);
    auto wrap_x = [w](i32 x) {
        const i32 m = x % w;
        return m < 0 ? m + w : m;
    };
    auto clamp_y = [h](i32 y) { return std::clamp(y, 0, h - 1); };
    auto fetch = [&](i32 x, i32 y) -> math::Vec3 {
        const usize idx = (static_cast<usize>(clamp_y(y)) * env.width + static_cast<usize>(wrap_x(x))) * 4u;
        return {env.rgba32f[idx + 0u], env.rgba32f[idx + 1u], env.rgba32f[idx + 2u]};
    };

    const math::Vec3 c00 = fetch(x0, y0);
    const math::Vec3 c10 = fetch(x0 + 1, y0);
    const math::Vec3 c01 = fetch(x0, y0 + 1);
    const math::Vec3 c11 = fetch(x0 + 1, y0 + 1);
    const math::Vec3 top = math::lerp(c00, c10, tx);
    const math::Vec3 bot = math::lerp(c01, c11, tx);
    return math::lerp(top, bot, ty);
}

f32 radical_inverse_vdc(u32 bits) noexcept {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return static_cast<f32>(bits) * 2.3283064365386963e-10f;
}

math::Vec2 hammersley(u32 i, u32 n) noexcept {
    return {static_cast<f32>(i) / static_cast<f32>(n), radical_inverse_vdc(i)};
}

void build_basis(math::Vec3 n, math::Vec3& out_t, math::Vec3& out_b) noexcept {
    const math::Vec3 up = (std::abs(n.z) < 0.999f) ? math::Vec3{0.0f, 0.0f, 1.0f} : math::Vec3{1.0f, 0.0f, 0.0f};
    out_t = math::normalize_safe(math::cross(up, n), math::Vec3::right());
    out_b = math::cross(n, out_t);
}

math::Vec3 importance_sample_ggx(math::Vec2 xi, math::Vec3 n, f32 roughness) noexcept {
    const f32 a = roughness * roughness;
    const f32 phi = math::kTwoPi * xi.x;
    const f32 cos_theta = std::sqrt((1.0f - xi.y) / std::max(1.0f + (a * a - 1.0f) * xi.y, 1e-6f));
    const f32 sin_theta = std::sqrt(std::max(0.0f, 1.0f - cos_theta * cos_theta));

    const math::Vec3 h_tan{std::cos(phi) * sin_theta, std::sin(phi) * sin_theta, cos_theta};
    math::Vec3 tangent{}, bitangent{};
    build_basis(n, tangent, bitangent);
    return math::normalize_safe(tangent * h_tan.x + bitangent * h_tan.y + n * h_tan.z, n);
}

f32 geometry_schlick_ggx_ibl(f32 n_dot_v, f32 roughness) noexcept {
    const f32 a = roughness;
    const f32 k = (a * a) * 0.5f;
    return n_dot_v / std::max(n_dot_v * (1.0f - k) + k, 1e-6f);
}

f32 geometry_smith_ibl(math::Vec3 n, math::Vec3 v, math::Vec3 l, f32 roughness) noexcept {
    const f32 ndotv = std::max(math::dot(n, v), 0.0f);
    const f32 ndotl = std::max(math::dot(n, l), 0.0f);
    return geometry_schlick_ggx_ibl(ndotv, roughness) * geometry_schlick_ggx_ibl(ndotl, roughness);
}

} // namespace

HdrImageData make_procedural_sky_hdr(
    u32 width,
    u32 height,
    math::Vec3 sun_dir,
    f32 sun_intensity,
    math::Color zenith,
    math::Color horizon,
    math::Color ground) {
    HdrImageData out{};
    out.width = std::max<u32>(width, 8u);
    out.height = std::max<u32>(height, 4u);
    out.rgba32f.resize(static_cast<usize>(out.width) * static_cast<usize>(out.height) * 4u, 1.0f);

    const math::Vec3 sun = math::normalize_safe(sun_dir, math::Vec3::up());
    const math::Vec3 zc{zenith.r, zenith.g, zenith.b};
    const math::Vec3 hc{horizon.r, horizon.g, horizon.b};
    const math::Vec3 gc{ground.r, ground.g, ground.b};

    for (u32 y = 0; y < out.height; ++y) {
        const f32 v = (static_cast<f32>(y) + 0.5f) / static_cast<f32>(out.height);
        for (u32 x = 0; x < out.width; ++x) {
            const f32 u = (static_cast<f32>(x) + 0.5f) / static_cast<f32>(out.width);
            const math::Vec3 d = math::normalize_safe(equirect_uv_to_dir(u, v), math::Vec3::up());
            const f32 up = std::clamp(d.y, -1.0f, 1.0f);

            math::Vec3 col = (up >= 0.0f)
                                 ? math::lerp(hc, zc, std::pow(std::clamp(up, 0.0f, 1.0f), 0.55f))
                                 : math::lerp(hc * 0.55f, gc, std::clamp(-up * 3.0f, 0.0f, 1.0f));
            const f32 s = std::max(math::dot(d, sun), 0.0f);
            const f32 glow = std::pow(s, 10.0f) * 0.25f + std::pow(s, 256.0f) * 6.0f;
            col += math::Vec3{1.0f, 0.92f, 0.78f} * (glow * std::max(sun_intensity * 0.35f, 0.0f));

            const usize idx = (static_cast<usize>(y) * out.width + static_cast<usize>(x)) * 4u;
            out.rgba32f[idx + 0u] = col.x;
            out.rgba32f[idx + 1u] = col.y;
            out.rgba32f[idx + 2u] = col.z;
            out.rgba32f[idx + 3u] = 1.0f;
        }
    }
    return out;
}

HdrImageData bake_irradiance_map(const HdrImageData& env, u32 width, u32 height) {
    HdrImageData out{};
    out.width = std::max<u32>(width, 8u);
    out.height = std::max<u32>(height, 4u);
    out.rgba32f.resize(static_cast<usize>(out.width) * static_cast<usize>(out.height) * 4u, 1.0f);
    if (!env.is_valid()) return out;

    constexpr u32 kPhiSteps = 16;
    constexpr u32 kThetaSteps = 8;
    for (u32 y = 0; y < out.height; ++y) {
        const f32 v = (static_cast<f32>(y) + 0.5f) / static_cast<f32>(out.height);
        for (u32 x = 0; x < out.width; ++x) {
            const f32 u = (static_cast<f32>(x) + 0.5f) / static_cast<f32>(out.width);
            const math::Vec3 n = math::normalize_safe(equirect_uv_to_dir(u, v), math::Vec3::up());
            math::Vec3 tangent{}, bitangent{};
            build_basis(n, tangent, bitangent);

            math::Vec3 irr = math::Vec3::zero();
            f32 weight_sum = 0.0f;
            for (u32 ti = 0; ti < kThetaSteps; ++ti) {
                const f32 theta = (static_cast<f32>(ti) + 0.5f) / static_cast<f32>(kThetaSteps) * (math::kHalfPi);
                const f32 sin_t = std::sin(theta);
                const f32 cos_t = std::cos(theta);
                const f32 w = cos_t * sin_t;
                for (u32 pi = 0; pi < kPhiSteps; ++pi) {
                    const f32 phi = (static_cast<f32>(pi) + 0.5f) / static_cast<f32>(kPhiSteps) * math::kTwoPi;
                    const math::Vec3 s_tan{sin_t * std::cos(phi), sin_t * std::sin(phi), cos_t};
                    const math::Vec3 s_world = tangent * s_tan.x + bitangent * s_tan.y + n * s_tan.z;
                    irr += sample_equirect_bilinear(env, s_world) * w;
                    weight_sum += w;
                }
            }
            if (weight_sum > 1e-6f) {
                irr = irr * (1.0f / weight_sum);
            }
            const usize idx = (static_cast<usize>(y) * out.width + static_cast<usize>(x)) * 4u;
            out.rgba32f[idx + 0u] = irr.x;
            out.rgba32f[idx + 1u] = irr.y;
            out.rgba32f[idx + 2u] = irr.z;
            out.rgba32f[idx + 3u] = 1.0f;
        }
    }
    return out;
}

HdrImageData bake_prefiltered_env_map(
    const HdrImageData& env,
    u32 width,
    u32 height_per_band,
    u32 bands) {
    const u32 bcount = std::max<u32>(bands, 2u);
    const u32 w = std::max<u32>(width, 8u);
    const u32 hb = std::max<u32>(height_per_band, 4u);

    HdrImageData out{};
    out.width = w;
    out.height = hb * bcount;
    out.rgba32f.resize(static_cast<usize>(out.width) * static_cast<usize>(out.height) * 4u, 1.0f);
    if (!env.is_valid()) return out;

    for (u32 b = 0; b < bcount; ++b) {
        const f32 roughness = static_cast<f32>(b) / static_cast<f32>(bcount - 1u);
        const u32 sample_count = (b == 0) ? 1u : 24u;
        const u32 y_offset = b * hb;

        for (u32 y = 0; y < hb; ++y) {
            const f32 v = (static_cast<f32>(y) + 0.5f) / static_cast<f32>(hb);
            for (u32 x = 0; x < w; ++x) {
                const f32 u = (static_cast<f32>(x) + 0.5f) / static_cast<f32>(w);
                const math::Vec3 n = math::normalize_safe(equirect_uv_to_dir(u, v), math::Vec3::up());
                const math::Vec3 r = n;
                const math::Vec3 vdir = r;

                math::Vec3 color = math::Vec3::zero();
                if (sample_count == 1u) {
                    color = sample_equirect_bilinear(env, r);
                } else {
                    f32 total_w = 0.0f;
                    for (u32 i = 0; i < sample_count; ++i) {
                        const math::Vec2 xi = hammersley(i, sample_count);
                        const math::Vec3 h = importance_sample_ggx(xi, n, std::max(roughness, 0.04f));
                        const math::Vec3 l = math::normalize_safe(h * (2.0f * math::dot(vdir, h)) - vdir, r);
                        const f32 ndotl = std::max(math::dot(n, l), 0.0f);
                        if (ndotl > 0.0f) {
                            color += sample_equirect_bilinear(env, l) * ndotl;
                            total_w += ndotl;
                        }
                    }
                    if (total_w > 1e-6f) {
                        color = color * (1.0f / total_w);
                    }
                }
                const usize idx = (static_cast<usize>(y_offset + y) * w + static_cast<usize>(x)) * 4u;
                out.rgba32f[idx + 0u] = color.x;
                out.rgba32f[idx + 1u] = color.y;
                out.rgba32f[idx + 2u] = color.z;
                out.rgba32f[idx + 3u] = 1.0f;
            }
        }
    }
    return out;
}

HdrImageData bake_brdf_lut(u32 size) {
    const u32 sz = std::max<u32>(size, 8u);
    HdrImageData out{};
    out.width = sz;
    out.height = sz;
    out.rgba32f.resize(static_cast<usize>(sz) * static_cast<usize>(sz) * 4u, 0.0f);

    constexpr u32 kSamples = 64;
    const math::Vec3 n{0.0f, 0.0f, 1.0f};
    for (u32 y = 0; y < sz; ++y) {
        const f32 roughness = std::clamp((static_cast<f32>(y) + 0.5f) / static_cast<f32>(sz), 0.04f, 1.0f);
        for (u32 x = 0; x < sz; ++x) {
            const f32 n_dot_v = std::clamp((static_cast<f32>(x) + 0.5f) / static_cast<f32>(sz), 0.001f, 1.0f);
            const math::Vec3 v{std::sqrt(std::max(0.0f, 1.0f - n_dot_v * n_dot_v)), 0.0f, n_dot_v};

            f32 scale = 0.0f;
            f32 bias = 0.0f;
            for (u32 i = 0; i < kSamples; ++i) {
                const math::Vec2 xi = hammersley(i, kSamples);
                const math::Vec3 h = importance_sample_ggx(xi, n, roughness);
                const math::Vec3 l = math::normalize_safe(h * (2.0f * math::dot(v, h)) - v, n);

                const f32 ndotl = std::max(l.z, 0.0f);
                const f32 ndoth = std::max(h.z, 0.0f);
                const f32 vdoth = std::max(math::dot(v, h), 0.0f);
                if (ndotl > 0.0f) {
                    const f32 g = geometry_smith_ibl(n, v, l, roughness);
                    const f32 g_vis = (g * vdoth) / std::max(ndoth * n_dot_v, 1e-6f);
                    const f32 fc = std::pow(1.0f - vdoth, 5.0f);
                    scale += (1.0f - fc) * g_vis;
                    bias += fc * g_vis;
                }
            }
            scale /= static_cast<f32>(kSamples);
            bias /= static_cast<f32>(kSamples);
            const usize idx = (static_cast<usize>(y) * sz + static_cast<usize>(x)) * 4u;
            out.rgba32f[idx + 0u] = std::clamp(scale, 0.0f, 1.0f);
            out.rgba32f[idx + 1u] = std::clamp(bias, 0.0f, 1.0f);
            out.rgba32f[idx + 2u] = 0.0f;
            out.rgba32f[idx + 3u] = 1.0f;
        }
    }
    return out;
}

IblBakedData bake_ibl_from_hdr(const HdrImageData& env) {
    IblBakedData baked{};
    baked.env_map = env;
    baked.irradiance_map = bake_irradiance_map(env, 48, 24);
    baked.prefiltered_map = bake_prefiltered_env_map(env, 96, 48, kIblPrefilterBands);
    baked.brdf_lut = bake_brdf_lut(64);
    baked.prefilter_bands = kIblPrefilterBands;
    return baked;
}

std::array<CsmCascade, kMaxShadowCascades> compute_csm_cascades(
    const math::Mat4& cam_view,
    f32 fov_y_rad,
    f32 aspect,
    f32 near_plane,
    f32 max_shadow_dist,
    const math::Vec3& light_dir,
    u32 tile_size,
    bool flip_y_for_vulkan) {
    std::array<CsmCascade, kMaxShadowCascades> cascades{};
    const f32 safe_near = std::max(near_plane, 0.05f);
    const f32 safe_far = std::max(max_shadow_dist, safe_near + 4.0f);
    const f32 safe_aspect = aspect > 0.01f ? aspect : 16.0f / 9.0f;
    const f32 safe_fov = std::clamp(fov_y_rad, math::to_radians(15.0f), math::to_radians(120.0f));
    const f32 res = static_cast<f32>(std::max<u32>(tile_size, 64u));

    // Practical Split Scheme（λ=0.72 混合对数与均匀切分）
    constexpr f32 kLambda = 0.72f;
    std::array<f32, kMaxShadowCascades + 1> splits{};
    splits[0] = safe_near;
    for (usize i = 1; i <= kMaxShadowCascades; ++i) {
        const f32 p = static_cast<f32>(i) / static_cast<f32>(kMaxShadowCascades);
        const f32 log_d = safe_near * std::pow(safe_far / safe_near, p);
        const f32 uni_d = safe_near + (safe_far - safe_near) * p;
        splits[i] = math::lerp(uni_d, log_d, kLambda);
    }

    const math::Mat4 inv_view = cam_view.inverse().value_or(math::Mat4::identity());
    const math::Vec3 l_dir = math::normalize_safe(light_dir, math::Vec3::up());
    const math::Vec3 l_up = (std::abs(l_dir.y) > 0.98f) ? math::Vec3{0.0f, 0.0f, 1.0f} : math::Vec3::up();

    for (usize c = 0; c < kMaxShadowCascades; ++c) {
        const f32 zn = splits[c];
        const f32 zf = splits[c + 1];
        const math::Mat4 slice_proj = math::Mat4::perspective_rh_zo(safe_fov, safe_aspect, zn, zf);
        const math::Mat4 inv_vp = (slice_proj * cam_view).inverse().value_or(inv_view);

        std::array<math::Vec3, 8> corners{};
        usize idx = 0;
        for (int z = 0; z < 2; ++z) {
            const f32 ndc_z = (z == 0) ? 0.0f : 1.0f;
            for (int y = 0; y < 2; ++y) {
                const f32 ndc_y = (y == 0) ? -1.0f : 1.0f;
                for (int x = 0; x < 2; ++x) {
                    const f32 ndc_x = (x == 0) ? -1.0f : 1.0f;
                    const math::Vec4 pt = inv_vp * math::Vec4{ndc_x, ndc_y, ndc_z, 1.0f};
                    const f32 inv_w = (std::abs(pt.w) > 1e-6f) ? (1.0f / pt.w) : 1.0f;
                    corners[idx++] = {pt.x * inv_w, pt.y * inv_w, pt.z * inv_w};
                }
            }
        }

        math::Vec3 center = math::Vec3::zero();
        for (const auto& p : corners) center += p;
        center = center * (1.0f / 8.0f);

        f32 radius = 1.0f;
        for (const auto& p : corners) {
            radius = std::max(radius, math::length(p - center));
        }
        radius = std::ceil(radius * 16.0f) / 16.0f;

        // 纹素对齐防抖动（snap center in light space）
        math::Mat4 light_view = math::Mat4::look_at_rh(center + l_dir * (radius * 2.0f), center, l_up);
        const math::Vec3 center_ls = light_view.transform_point(center);
        const f32 texel_world = (radius * 2.0f) / res;
        const f32 snapped_x = std::floor(center_ls.x / texel_world) * texel_world;
        const f32 snapped_y = std::floor(center_ls.y / texel_world) * texel_world;
        const math::Vec3 delta_ls{snapped_x - center_ls.x, snapped_y - center_ls.y, 0.0f};
        const math::Mat4 inv_lv = light_view.inverse().value_or(math::Mat4::identity());
        const math::Vec3 snapped_center = center + inv_lv.transform_vector(delta_ls);

        const f32 depth_pad = std::max(18.0f, radius * 1.5f);
        light_view = math::Mat4::look_at_rh(
            snapped_center + l_dir * (radius + depth_pad), snapped_center, l_up);
        math::Mat4 light_proj = math::Mat4::ortho_rh_zo(
            -radius, radius, -radius, radius, 0.1f, radius * 2.0f + depth_pad * 2.0f);
        if (flip_y_for_vulkan) {
            light_proj[1].y = -light_proj[1].y;
        }

        cascades[c] = CsmCascade{
            .light_view_proj = light_proj * light_view,
            .split_depth = zf,
        };
    }

    return cascades;
}

} // namespace vx::engine
