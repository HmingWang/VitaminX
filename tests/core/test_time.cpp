import std;
import vx.core;
import vx.test;

namespace {

const vx::test::TestRegistrar t_duration{"time", "duration_conversions_and_ops", [] {
    using vx::time::Duration;

    const auto a = Duration::from_seconds(1.5);
    const auto b = Duration::from_milliseconds(500.0);
    const auto c = a + b;

    vx::test::expect_near(c.seconds(), 2.0);
    vx::test::expect_near(c.milliseconds(), 2000.0);
    vx::test::expect_near(c.microseconds(), 2'000'000.0);
    vx::test::expect_eq(c.nanoseconds(), vx::i64{2'000'000'000});

    const auto d = (c - b) / 3.0;
    vx::test::expect_near(d.milliseconds(), 500.0);
    vx::test::expect_lt(b, a);
    vx::test::expect_eq(Duration::from_seconds(0.0), Duration::zero());
}};

const vx::test::TestRegistrar t_stopwatch{"time", "stopwatch_monotonic", [] {
    vx::time::Stopwatch sw;
    vx::test::expect_false(sw.is_running());
    vx::test::expect_eq(sw.elapsed(), vx::time::Duration::zero());

    sw.start();
    vx::test::expect_true(sw.is_running());
    const auto t1 = sw.elapsed();
    volatile vx::u64 sink = 0;
    for (vx::u64 i = 0; i < 50'000; ++i) {
        sink += i;
    }
    const auto t2 = sw.elapsed();
    vx::test::expect_ge(t2, t1);

    sw.stop();
    vx::test::expect_false(sw.is_running());
    const auto stopped = sw.elapsed();
    vx::test::expect_ge(stopped, t2);

    const auto prev = sw.restart();
    vx::test::expect_true(sw.is_running());
    vx::test::expect_ge(prev, stopped);

    sw.reset();
    vx::test::expect_false(sw.is_running());
    vx::test::expect_eq(sw.elapsed(), vx::time::Duration::zero());
}};

const vx::test::TestRegistrar t_frame_timer{"time", "frame_timer_deterministic", [] {
    using vx::time::Duration;

    vx::time::FrameTimer timer(1.0 / 60.0, 0.1);

    // 首帧钳制异常大的时间尖峰（0.5s -> 0.1s）
    const vx::f64 dt = timer.advance(Duration::from_seconds(0.5));
    vx::test::expect_near(dt, 0.1);
    vx::test::expect_near(timer.unclamped_delta_seconds(), 0.5);
    vx::test::expect_eq(timer.frame_count(), vx::u64{1});

    int steps = 0;
    while (timer.consume_fixed_step()) {
        ++steps;
    }
    // 0.1 / (1/60) == 6.0 步（考虑浮点误差允许 5 或 6 步）
    vx::test::expect_ge(steps, 5);
    vx::test::expect_le(steps, 6);
    vx::test::expect_ge(timer.interpolation_alpha(), 0.0);
    vx::test::expect_le(timer.interpolation_alpha(), 1.0);

    // 以 1/50s 推进多帧以触发平滑 FPS 更新
    timer.reset();
    for (int i = 0; i < 20; ++i) {
        timer.advance(Duration::from_milliseconds(20.0));
    }
    vx::test::expect_near(timer.fps(), 50.0, 1e-3);
}};

const vx::test::TestRegistrar t_profiler{"time", "profiler_and_scoped", [] {
    vx::time::Profiler profiler;

    profiler.record("physics", vx::time::Duration::from_milliseconds(4.0));
    profiler.record("physics", vx::time::Duration::from_milliseconds(8.0));
    {
        vx::time::ScopedProfile scope("render", profiler);
        volatile vx::u64 x = 0;
        for (vx::u64 i = 0; i < 10'000; ++i) {
            x += i;
        }
    }

    const auto snap = profiler.snapshot();
    vx::test::expect_eq(snap.size(), vx::usize{2});

    const auto it = std::find_if(snap.begin(), snap.end(), [](const auto& e) {
        return e.name == "physics";
    });
    vx::test::require_true(it != snap.end(), "physics entry missing");
    vx::test::expect_eq(it->call_count, vx::u64{2});
    vx::test::expect_near(it->total.milliseconds(), 12.0);
    vx::test::expect_near(it->min.milliseconds(), 4.0);
    vx::test::expect_near(it->max.milliseconds(), 8.0);
    vx::test::expect_near(it->average().milliseconds(), 6.0);

    profiler.reset();
    vx::test::expect_true(profiler.snapshot().empty());
}};

} // namespace
