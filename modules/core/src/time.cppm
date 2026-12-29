// ============================================================================
// 模块分区：vx.core:time（时间、帧计时与性能分析）
// 功能：提供纳秒精度时长类型、单调时钟、秒表、支持固定步长累加与插值的
//       游戏循环帧计时器，以及线程安全的轻量级作用域性能分析器。
// 核心接口：
//   Duration（from_nanoseconds/microseconds/milliseconds/seconds 及四则运算）
//   Clock（now_ns, since_start）, Stopwatch（start/stop/reset/restart/elapsed）
//   FrameTimer（tick, advance, consume_fixed_step, interpolation_alpha, fps）
//   ProfileEntry, Profiler（global/record/snapshot/reset）, ScopedProfile
// 用法：
//   import vx.core;
//   vx::time::FrameTimer timer{1.0 / 60.0};
//   const double dt = timer.tick();
//   while (timer.consume_fixed_step()) { /* 固定物理步进 */ }
//   { vx::time::ScopedProfile scope{"render"}; /* 统计作用域耗时 */ }
// ============================================================================
export module vx.core:time;

import std;
import :types;

export namespace vx::time {

class Duration {
public:
    constexpr Duration() noexcept = default;

    static constexpr Duration zero() noexcept { return Duration{0}; }
    static constexpr Duration from_nanoseconds(i64 ns) noexcept { return Duration{ns}; }
    static constexpr Duration from_microseconds(f64 us) noexcept {
        return Duration{static_cast<i64>(us * 1'000.0)};
    }
    static constexpr Duration from_milliseconds(f64 ms) noexcept {
        return Duration{static_cast<i64>(ms * 1'000'000.0)};
    }
    static constexpr Duration from_seconds(f64 sec) noexcept {
        return Duration{static_cast<i64>(sec * 1'000'000'000.0)};
    }

    constexpr i64 nanoseconds() const noexcept { return ns_; }
    constexpr f64 microseconds() const noexcept { return static_cast<f64>(ns_) / 1'000.0; }
    constexpr f64 milliseconds() const noexcept { return static_cast<f64>(ns_) / 1'000'000.0; }
    constexpr f64 seconds() const noexcept { return static_cast<f64>(ns_) / 1'000'000'000.0; }
    constexpr f32 seconds_f32() const noexcept { return static_cast<f32>(seconds()); }

    constexpr Duration operator+(Duration rhs) const noexcept { return Duration{ns_ + rhs.ns_}; }
    constexpr Duration operator-(Duration rhs) const noexcept { return Duration{ns_ - rhs.ns_}; }
    constexpr Duration& operator+=(Duration rhs) noexcept {
        ns_ += rhs.ns_;
        return *this;
    }
    constexpr Duration& operator-=(Duration rhs) noexcept {
        ns_ -= rhs.ns_;
        return *this;
    }
    constexpr Duration operator*(f64 factor) const noexcept {
        return Duration{static_cast<i64>(static_cast<f64>(ns_) * factor)};
    }
    constexpr Duration operator/(f64 divisor) const noexcept {
        return Duration{static_cast<i64>(static_cast<f64>(ns_) / divisor)};
    }

    constexpr auto operator<=>(const Duration&) const noexcept = default;
    constexpr bool operator==(const Duration&) const noexcept = default;

private:
    explicit constexpr Duration(i64 ns) noexcept : ns_(ns) {}

    i64 ns_{0};
};

class Clock {
public:
    static i64 now_ns() noexcept;
    static Duration since_start() noexcept;
};

class Stopwatch {
public:
    Stopwatch() noexcept = default;

    void start() noexcept;
    void stop() noexcept;
    void reset() noexcept;
    Duration restart() noexcept;

    Duration elapsed() const noexcept;
    bool is_running() const noexcept { return running_; }

private:
    i64 start_ns_{0};
    i64 accumulated_ns_{0};
    bool running_{false};
};

class FrameTimer {
public:
    explicit FrameTimer(f64 fixed_step_sec = 1.0 / 60.0, f64 max_delta_sec = 0.25) noexcept;

    f64 tick() noexcept;
    f64 advance(Duration dt) noexcept;

    f64 delta_seconds() const noexcept { return delta_sec_; }
    f32 delta_f32() const noexcept { return static_cast<f32>(delta_sec_); }
    f64 unclamped_delta_seconds() const noexcept { return unclamped_delta_sec_; }
    f64 fps() const noexcept { return fps_; }
    u64 frame_count() const noexcept { return frame_count_; }
    f64 fixed_step_seconds() const noexcept { return fixed_step_sec_; }

    bool consume_fixed_step() noexcept;
    f64 interpolation_alpha() const noexcept;
    void reset() noexcept;

private:
    f64 fixed_step_sec_;
    f64 max_delta_sec_;
    i64 last_ns_{0};
    bool initialized_{false};

    f64 delta_sec_{0.0};
    f64 unclamped_delta_sec_{0.0};
    f64 accumulator_sec_{0.0};
    f64 fps_{0.0};
    f64 fps_accum_sec_{0.0};
    u64 fps_frames_{0};
    u64 frame_count_{0};
};

struct ProfileEntry {
    std::string name{};
    Duration total{Duration::zero()};
    Duration min{Duration::zero()};
    Duration max{Duration::zero()};
    u64 call_count{0};

    constexpr Duration average() const noexcept {
        return call_count > 0 ? Duration::from_nanoseconds(total.nanoseconds() / static_cast<i64>(call_count))
                              : Duration::zero();
    }
};

class Profiler : public NonMovable {
public:
    Profiler() = default;

    static Profiler& global();

    void record(std::string_view name, Duration elapsed);
    std::vector<ProfileEntry> snapshot() const;
    void reset();

private:
    mutable std::mutex mutex_;
    std::unordered_map<std::string, ProfileEntry> entries_;
};

class ScopedProfile : public NonMovable {
public:
    explicit ScopedProfile(std::string_view name, Profiler& profiler = Profiler::global()) noexcept;
    ~ScopedProfile();

private:
    std::string name_;
    Profiler& profiler_;
    i64 start_ns_;
};

} // namespace vx::time
