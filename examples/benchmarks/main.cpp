import std;
import vx.core;
import vx.containers;
import vx.math;
import vx.async;
import vx.ecs;
import vx.physics;
import vx.audio;

namespace {

struct PosComp {
    vx::math::Vec3 p{};
};

struct VelComp {
    vx::math::Vec3 v{};
};

struct BenchResult {
    std::string name;
    vx::f64 elapsed_ms;
    std::string metric;
};

volatile vx::u64 g_sink_u64 = 0;
volatile vx::f64 g_sink_f64 = 0.0;

template <typename Fn>
vx::f64 measure_ms(Fn&& fn) {
    vx::time::Stopwatch sw;
    sw.start();
    fn();
    sw.stop();
    return sw.elapsed().milliseconds();
}

} // namespace

int main(int argc, char** argv) {
    bool quick = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view{argv[i]} == "--quick") {
            quick = true;
        }
    }

    const vx::usize alloc_ops = quick ? 200'000u : 2'000'000u;
    const vx::usize slot_ops = quick ? 20'000u : 200'000u;
    const vx::usize math_ops = quick ? 100'000u : 1'000'000u;
    const vx::usize job_items = quick ? 200'000u : 2'000'000u;
    const vx::usize ecs_entities = quick ? 2'000u : 10'000u;
    const vx::u32 ecs_frames = quick ? 20u : 100u;
    const vx::usize phys_bodies = quick ? 48u : 120u;
    const vx::u32 phys_steps = quick ? 30u : 120u;
    const vx::u32 audio_blocks = quick ? 60u : 400u;

    std::vector<BenchResult> results;
    vx::u64 checksum = 0;
    vx::f64 f_checksum = 0.0;

    // 1. 内存分配器：LinearAllocator & PoolAllocator
    {
        vx::mem::LinearAllocator linear(vx::mib(8));
        const vx::f64 ms = measure_ms([&] {
            for (vx::usize i = 0; i < alloc_ops; ++i) {
                void* p = linear.allocate(32, 16);
                if (!p) {
                    linear.reset();
                    p = linear.allocate(32, 16);
                }
                checksum += reinterpret_cast<vx::usize>(p) & 0xFFu;
            }
        });
        const vx::f64 ns_per_op = (ms * 1e6) / static_cast<vx::f64>(alloc_ops);
        const vx::f64 mops = static_cast<vx::f64>(alloc_ops) / (std::max(ms, 0.001) * 1e3);
        results.push_back({"LinearAllocator::allocate(32B)", ms, std::format("{:.2f} ns/op ({:.1f} M/s)", ns_per_op, mops)});
    }
    {
        vx::mem::PoolAllocator pool(64, 1024);
        const vx::f64 ms = measure_ms([&] {
            for (vx::usize i = 0; i < alloc_ops; ++i) {
                void* p = pool.allocate(64, 8);
                checksum += reinterpret_cast<vx::usize>(p) & 0xFFu;
                pool.deallocate(p);
            }
        });
        const vx::f64 ns_per_op = (ms * 1e6) / static_cast<vx::f64>(alloc_ops);
        const vx::f64 mops = static_cast<vx::f64>(alloc_ops) / (std::max(ms, 0.001) * 1e3);
        results.push_back({"PoolAllocator::alloc+free(64B)", ms, std::format("{:.2f} ns/op ({:.1f} M/s)", ns_per_op, mops)});
    }

    // 2. 代际句柄容器：SlotMap
    {
        struct Tag {};
        vx::SlotMap<vx::u64, Tag> map;
        map.reserve(slot_ops);
        std::vector<vx::Handle<Tag>> handles;
        handles.reserve(slot_ops);

        const vx::f64 ms = measure_ms([&] {
            for (vx::usize i = 0; i < slot_ops; ++i) {
                handles.push_back(map.insert(static_cast<vx::u64>(i)));
            }
            for (auto h : handles) {
                if (auto* v = map.get(h)) {
                    checksum += *v;
                }
            }
            map.for_each([&](vx::Handle<Tag>, vx::u64& v) { checksum += v; });
        });
        const vx::f64 total_ops = static_cast<vx::f64>(slot_ops) * 3.0;
        const vx::f64 mops = total_ops / (std::max(ms, 0.001) * 1e3);
        results.push_back({"SlotMap (insert+get+iter)", ms, std::format("{:.2f} M ops/s", mops)});
    }

    // 3. 数学与视锥剔除
    {
        const auto view = vx::math::Mat4::look_at_rh({0.0f, 3.0f, 10.0f}, {0.0f, 0.0f, 0.0f}, vx::math::Vec3::up());
        const auto proj = vx::math::Mat4::perspective_rh_zo(vx::math::to_radians(60.0f), 16.0f / 9.0f, 0.1f, 200.0f);
        const auto vp = proj * view;
        const auto frustum = vx::math::Frustum::from_view_projection_zo(vp);
        const auto aabb = vx::math::Aabb::from_center_extents({0.5f, 0.2f, -2.0f}, {1.0f, 1.0f, 1.0f});

        vx::math::Mat4 acc = vp;
        const vx::f64 ms = measure_ms([&] {
            for (vx::usize i = 0; i < math_ops; ++i) {
                if (frustum.intersects_aabb(aabb)) {
                    ++checksum;
                }
                if ((i & 7u) == 0u) {
                    acc = acc * view;
                }
            }
        });
        f_checksum += static_cast<vx::f64>(acc.cols[3].x);
        const vx::f64 mops = static_cast<vx::f64>(math_ops) / (std::max(ms, 0.001) * 1e3);
        results.push_back({"Frustum::intersects + Mat4*Mat4", ms, std::format("{:.2f} M checks/s", mops)});
    }

    // 4. 工作窃取并发任务系统
    vx::async::JobSystem jobs(0);
    {
        std::vector<vx::f32> data(job_items, 1.0f);
        const vx::f64 ms = measure_ms([&] {
            jobs.parallel_for(job_items, 4096, [&](vx::usize begin, vx::usize end) {
                for (vx::usize i = begin; i < end; ++i) {
                    data[i] = data[i] * 1.0001f + 0.5f;
                }
            });
        });
        f_checksum += static_cast<vx::f64>(data[job_items / 2]);
        const vx::f64 mops = static_cast<vx::f64>(job_items) / (std::max(ms, 0.001) * 1e3);
        results.push_back({"JobSystem::parallel_for", ms, std::format("{:.2f} M items/s", mops)});
    }

    // 5. ECS 遍历（串行 vs 并行）
    {
        vx::ecs::World world;
        vx::math::Rng rng{42u};
        for (vx::usize i = 0; i < ecs_entities; ++i) {
            const auto e = world.create();
            world.emplace<PosComp>(e, PosComp{{rng.range_f32(-10.0f, 10.0f), 0.0f, rng.range_f32(-10.0f, 10.0f)}});
            world.emplace<VelComp>(e, VelComp{{rng.range_f32(-1.0f, 1.0f), 0.0f, rng.range_f32(-1.0f, 1.0f)}});
        }

        const vx::f64 ms_serial = measure_ms([&] {
            for (vx::u32 f = 0; f < ecs_frames; ++f) {
                world.view<PosComp, VelComp>().each([](PosComp& p, const VelComp& v) {
                    p.p += v.v * (1.0f / 60.0f);
                });
            }
        });
        const vx::f64 ms_par = measure_ms([&] {
            for (vx::u32 f = 0; f < ecs_frames; ++f) {
                world.view<PosComp, VelComp>().parallel_each(jobs, 512, [](PosComp& p, const VelComp& v) {
                    p.p += v.v * (1.0f / 60.0f);
                });
            }
        });
        world.view<PosComp>().each([&](const PosComp& p) { f_checksum += static_cast<vx::f64>(p.p.x); });
        results.push_back({
            std::format("ECS view::each ({} ents x {})", ecs_entities, ecs_frames),
            ms_serial,
            std::format("{:.3f} ms/frame", ms_serial / ecs_frames),
        });
        results.push_back({
            std::format("ECS parallel_each ({} ents x {})", ecs_entities, ecs_frames),
            ms_par,
            std::format("{:.3f} ms/frame", ms_par / ecs_frames),
        });
    }

    // 6. 物理世界步进 + 射线检测
    {
        vx::physics::PhysicsWorld world;
        (void)world.create_body({
            .type = vx::physics::BodyType::Static,
            .shape = vx::physics::ColliderShape::make_box({30.0f, 0.5f, 30.0f}),
            .position = {0.0f, -0.5f, 0.0f},
        });
        vx::math::Rng rng{99u};
        for (vx::usize i = 0; i < phys_bodies; ++i) {
            (void)world.create_body({
                .type = vx::physics::BodyType::Dynamic,
                .shape = vx::physics::ColliderShape::make_sphere(0.45f),
                .material = {.restitution = 0.4f, .friction = 0.5f},
                .position = {rng.range_f32(-8.0f, 8.0f), rng.range_f32(1.0f, 8.0f), rng.range_f32(-8.0f, 8.0f)},
                .mass = 1.0f,
            });
        }

        const vx::f64 ms = measure_ms([&] {
            for (vx::u32 s = 0; s < phys_steps; ++s) {
                const auto st = world.step(1.0f / 60.0f, nullptr);
                checksum += st.active_contacts;
                const auto hit = world.raycast({{0.0f, 12.0f, 0.0f}, vx::math::Vec3::down()}, 20.0f);
                if (hit) {
                    f_checksum += static_cast<vx::f64>(hit->distance);
                }
            }
        });
        results.push_back({
            std::format("PhysicsWorld::step+ray ({} bodies)", phys_bodies),
            ms,
            std::format("{:.3f} ms/step", ms / phys_steps),
        });
    }

    // 7. 3D 软件混音器（16 路同步空间声源 @ 48 kHz）
    {
        vx::audio::SoftwareMixer mixer;
        const auto clip = mixer.add_clip(
            std::make_shared<vx::audio::AudioClip>(vx::audio::make_sine_wave(440.0f, 0.5f, 48000, 0.25f)));
        for (vx::u32 i = 0; i < 16; ++i) {
            const vx::f32 a = (static_cast<vx::f32>(i) / 16.0f) * vx::math::kTwoPi;
            (void)mixer.play(clip, {
                .looping = true,
                .spatial = true,
                .position = {std::cos(a) * 4.0f, 0.0f, std::sin(a) * 4.0f},
                .min_distance = 1.0f,
                .max_distance = 20.0f,
            });
        }

        constexpr vx::u32 kFramesPerBlock = 512;
        std::vector<vx::f32> pcm(kFramesPerBlock * 2u, 0.0f);
        const vx::f64 ms = measure_ms([&] {
            for (vx::u32 b = 0; b < audio_blocks; ++b) {
                mixer.mix_interleaved_f32(pcm, 48000, 2);
                f_checksum += static_cast<vx::f64>(pcm[b % pcm.size()]);
            }
        });
        const vx::f64 audio_dur_ms = (static_cast<vx::f64>(audio_blocks) * kFramesPerBlock / 48000.0) * 1000.0;
        const vx::f64 realtime_x = audio_dur_ms / std::max(ms, 0.001);
        results.push_back({
            "SoftwareMixer (16x3D voices, 48kHz)",
            ms,
            std::format("{:.1f}x realtime", realtime_x),
        });
    }

    g_sink_u64 = checksum;
    g_sink_f64 = f_checksum;

    std::cout << std::format(
        "\n=== VitaminX 核心性能基准 ({}, {} / {}) ===\n",
        quick ? "Quick" : "Full",
        vx::platform::to_string(vx::platform::kCurrentOS),
        vx::platform::to_string(vx::platform::kCurrentCompiler));
    std::cout << std::format("{:<40} {:>10}  {}\n", "Benchmark", "Total ms", "Throughput");
    std::cout << std::string(78, '-') << '\n';
    for (const auto& r : results) {
        std::cout << std::format("{:<40} {:>10.2f}  {}\n", r.name, r.elapsed_ms, r.metric);
    }
    std::cout << std::format("(checksum={} f={:.2f})\n\n", static_cast<vx::u64>(g_sink_u64), static_cast<vx::f64>(g_sink_f64));
    return 0;
}
