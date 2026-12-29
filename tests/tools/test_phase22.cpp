import std;
import vx.core;
import vx.io;
import vx.math;
import vx.rhi;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

const test::TestRegistrar kPhase22HdrCodecAndFp16{"tools", "phase22_hdr_rgbe_codec_and_fp16", [] {
    HdrImageData src{};
    src.width = 16;
    src.height = 8;
    src.rgba32f.resize(static_cast<usize>(src.width) * src.height * 4u, 1.0f);
    for (u32 y = 0; y < src.height; ++y) {
        for (u32 x = 0; x < src.width; ++x) {
            const usize idx = (static_cast<usize>(y) * src.width + x) * 4u;
            src.rgba32f[idx + 0u] = static_cast<f32>(x) * 0.8f;
            src.rgba32f[idx + 1u] = static_cast<f32>(y) * 0.5f + 0.1f;
            src.rgba32f[idx + 2u] = (x == 10 && y == 3) ? 14.0f : 0.25f;
            src.rgba32f[idx + 3u] = 1.0f;
        }
    }

    auto encoded = encode_hdr(src);
    test::expect_ok(encoded);
    test::expect_gt(encoded->size(), 64u);

    auto decoded = decode_hdr(*encoded);
    test::expect_ok(decoded);
    test::expect_eq(decoded->width, src.width);
    test::expect_eq(decoded->height, src.height);

    // 高亮 HDR 像素 (14.0) 应保真通过 RGBE 往返
    const usize bright_idx = (3u * 16u + 10u) * 4u;
    test::expect_near(decoded->rgba32f[bright_idx + 2u], 14.0, 0.25);

    const auto half_buf = pack_hdr_to_rgba16f(*decoded);
    test::expect_eq(half_buf.size(), static_cast<usize>(src.width) * src.height * 4u);
}};

const test::TestRegistrar kPhase22IblBakingAndRhiUpload{"tools", "phase22_ibl_baking_and_rhi_upload", [] {
    const HdrImageData sky = make_procedural_sky_hdr(
        64, 32, {0.45f, 0.82f, 0.35f}, 2.4f,
        {0.08f, 0.22f, 0.50f, 1.0f},
        {0.50f, 0.66f, 0.86f, 1.0f},
        {0.08f, 0.09f, 0.12f, 1.0f});
    test::expect_true(sky.is_valid());

    const IblBakedData baked = bake_ibl_from_hdr(sky);
    test::expect_true(baked.irradiance_map.is_valid());
    test::expect_true(baked.prefiltered_map.is_valid());
    test::expect_true(baked.brdf_lut.is_valid());
    test::expect_eq(baked.prefiltered_map.height, 48u * baked.prefilter_bands);

    // 数值完整性检查：BRDF LUT 应无 NaN，且正对视角下具有正响应
    for (f32 v : baked.brdf_lut.rgba32f) {
        test::expect_true(std::isfinite(v));
    }
    const usize center_idx = (16u * baked.brdf_lut.width + 48u) * 4u;
    test::expect_true(baked.brdf_lut.rgba32f[center_idx] > 0.2f);

    // 验证 R16G16B16A16_Float 多格式纹理上传
    auto dev = rhi::create_null_device("NullFp16Test");
    auto half = pack_hdr_to_rgba16f(baked.irradiance_map);
    auto tex = dev->create_texture({
        .width = baked.irradiance_map.width,
        .height = baked.irradiance_map.height,
        .format = rhi::Format::R16G16B16A16_Float,
        .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::Sampled},
    });
    test::expect_ok(tex);
    test::expect_ok(dev->write_texture(*tex, std::as_bytes(std::span{half})));
}};

const test::TestRegistrar kPhase22CsmCascadesAndRendererNull{"tools", "phase22_csm_cascades_and_renderer_null", [] {
    const math::Mat4 view = math::Mat4::look_at_rh({0.0f, 4.0f, 10.0f}, math::Vec3::zero(), math::Vec3::up());
    const auto cascades = compute_csm_cascades(
        view, math::to_radians(55.0f), 16.0f / 9.0f, 0.1f, 60.0f, {0.45f, 0.82f, 0.35f}, 1024, true);

    test::expect_true(cascades[0].split_depth > 0.1f);
    test::expect_true(cascades[1].split_depth > cascades[0].split_depth);
    test::expect_true(cascades[2].split_depth > cascades[1].split_depth);
    test::expect_near(cascades[2].split_depth, 60.0, 0.05);

    auto dev = rhi::create_null_device("NullPhase22Renderer");
    io::VirtualFileSystem vfs;
    AssetManager assets(*dev, vfs);
    SceneRenderer renderer;
    test::expect_ok(renderer.initialize(*dev, assets, {}));
    test::expect_ok(renderer.rebuild_procedural_ibl(*dev));
    test::expect_true(renderer.has_ibl_textures());

    Scene scene;
    (void)scene.spawn("Cam").with_position({0, 2, 6}).with_camera({.primary = true});
    auto cmd = dev->begin_frame();
    test::expect_ok(cmd);
    const auto stats = renderer.render_scene(*dev, assets, scene, *cmd, {1280, 720});
    test::expect_ok(stats);
    test::expect_ok(dev->end_frame());
    renderer.shutdown(*dev);
}};

} // namespace
