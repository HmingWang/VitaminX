import std;
import vx.core;
import vx.async;
import vx.io;
import vx.math;
import vx.rhi;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

const test::TestRegistrar kPngAndNormalMap{"tools", "png_roundtrip_and_procedural_normal", [] {
    const ImageData src = make_checkerboard_image(
        32, 32, 8, {0.9f, 0.2f, 0.1f, 1.0f}, {0.1f, 0.6f, 0.9f, 0.8f});
    auto encoded = encode_png(src);
    test::expect_ok(encoded);
    test::expect_gt(encoded->size(), 64u);

    auto decoded = decode_png(*encoded);
    test::expect_ok(decoded);
    test::expect_eq(decoded->width, src.width);
    test::expect_eq(decoded->height, src.height);
    test::expect_eq(decoded->rgba8.size(), src.rgba8.size());
    test::expect_eq(decoded->rgba8[0], src.rgba8[0]);
    test::expect_eq(decoded->rgba8[1], src.rgba8[1]);
    test::expect_eq(decoded->rgba8[2], src.rgba8[2]);
    test::expect_eq(decoded->rgba8[3], src.rgba8[3]);

    const ImageData nrm = make_bevel_normal_image(32, 32, 8, 2.0f);
    test::expect_true(nrm.is_valid());
    // 中心平坦处应接近 (128, 128, 255)
    const usize mid = (static_cast<usize>(4) * 32u + 4u) * 4u;
    test::expect_true(nrm.rgba8[mid + 2u] > 200u);
}};

const test::TestRegistrar kSkeletalAnimationAndParticles{"tools", "skeletal_animation_and_particles", [] {
    SkeletonAsset beacon = make_demo_skinned_beacon();
    test::expect_eq(beacon.skeleton.joints.size(), 3u);
    test::expect_true(!beacon.clips.empty());
    test::expect_gt(beacon.vertices.size(), 10u);

    std::array<math::Mat4, kMaxSkinJoints> p0{};
    std::array<math::Mat4, kMaxSkinJoints> p1{};
    evaluate_animation(beacon.skeleton, beacon.clips[0], 0.0f, p0);
    evaluate_animation(beacon.skeleton, beacon.clips[0], 0.6f, p1);
    // 动画推进后顶层骨骼矩阵应发生变化
    const f32 diff = std::abs(p0[2].cols[0].x - p1[2].cols[0].x) +
                     std::abs(p0[2].cols[0].y - p1[2].cols[0].y);
    test::expect_true(diff > 0.01f);

    ParticleEmitterComponent em{};
    em.emit_rate = 60.0f;
    for (int i = 0; i < 10; ++i) {
        update_particle_emitter(em, {0.0f, 1.0f, 0.0f}, 1.0f / 60.0f);
    }
    test::expect_ge(em.particles.size(), 5u);
}};

const test::TestRegistrar kAsyncLoaderAndUndoStack{"tools", "async_loader_and_undo_stack", [] {
    async::JobSystem jobs{2};
    io::VirtualFileSystem vfs;
    auto mem = std::make_shared<io::MemoryMount>();
    test::expect_ok(vfs.mount("/assets", mem));

    const ImageData img = make_solid_image(8, 8, {0.2f, 0.8f, 0.4f, 1.0f});
    auto png = encode_png(img);
    test::expect_ok(png);
    test::expect_ok(vfs.write_bytes("/assets/green.png", *png));

    auto dev = rhi::create_null_device("NullAsyncTest");
    AssetManager assets(*dev, vfs);
    AsyncAssetLoader loader(jobs, vfs, assets);

    auto ticket = loader.request_texture("/assets/green.png");
    for (int i = 0; i < 200 && !ticket->is_ready() && !ticket->is_failed(); ++i) {
        (void)loader.poll_uploads(4);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    test::expect_true(ticket->is_ready());
    test::expect_true(ticket->handle.is_valid());

    // Undo / Redo 命令栈验证
    i32 value = 0;
    UndoStack undo;
    undo.push({"inc", [&] { value -= 10; }, [&] { value += 10; }});
    value += 10;
    test::expect_eq(value, 10);
    test::expect_true(undo.undo());
    test::expect_eq(value, 0);
    test::expect_true(undo.redo());
    test::expect_eq(value, 10);
    test::expect_true(!undo.redo());
}};

} // namespace
