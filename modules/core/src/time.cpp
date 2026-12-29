module vx.core;

import std;
import :time;

namespace vx::time {

namespace {

i64 process_start_ns() noexcept {
    static const i64 start = Clock::now_ns();
    return start;
}

} // namespace

i64 Clock::now_ns() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
}

Duration Clock::since_start() noexcept {
    const i64 start = process_start_ns();
    return Duration::from_nanoseconds(std::max<i64>(0, now_ns() - start));
}

void Stopwatch::start() noexcept {
    if (!running_) {
        start_ns_ = Clock::now_ns();
        running_ = true;
    }
}

void Stopwatch::stop() noexcept {
    if (running_) {
        accumulated_ns_ += Clock::now_ns() - start_ns_;
        running_ = false;
    }
}

void Stopwatch::reset() noexcept {
    start_ns_ = 0;
    accumulated_ns_ = 0;
    running_ = false;
}

Duration Stopwatch::restart() noexcept {
    const Duration prev = elapsed();
    accumulated_ns_ = 0;
    start_ns_ = Clock::now_ns();
    running_ = true;
    return prev;
}

Duration Stopwatch::elapsed() const noexcept {
    if (running_) {
        return Duration::from_nanoseconds(accumulated_ns_ + (Clock::now_ns() - start_ns_));
    }
    return Duration::from_nanoseconds(accumulated_ns_);
}

FrameTimer::FrameTimer(f64 fixed_step_sec, f64 max_delta_sec) noexcept
    : fixed_step_sec_(fixed_step_sec > 0.0 ? fixed_step_sec : (1.0 / 60.0)),
      max_delta_sec_(max_delta_sec > 0.0 ? max_delta_sec : 0.25) {}

f64 FrameTimer::tick() noexcept {
    const i64 now = Clock::now_ns();
    if (!initialized_) {
        last_ns_ = now;
        initialized_ = true;
        delta_sec_ = 0.0;
        unclamped_delta_sec_ = 0.0;
        return 0.0;
    }

    const i64 dt_ns = now - last_ns_;
    last_ns_ = now;
    return advance(Duration::from_nanoseconds(dt_ns));
}

f64 FrameTimer::advance(Duration dt) noexcept {
    const f64 raw_sec = std::max(0.0, dt.seconds());
    unclamped_delta_sec_ = raw_sec;
    delta_sec_ = std::min(raw_sec, max_delta_sec_);
    accumulator_sec_ += delta_sec_;
    ++frame_count_;

    if (delta_sec_ > 0.0) {
        const f64 instant_fps = 1.0 / delta_sec_;
        if (fps_ <= 0.0) {
            fps_ = instant_fps;
        }
        fps_accum_sec_ += delta_sec_;
        ++fps_frames_;
        if (fps_accum_sec_ >= 0.25) {
            fps_ = static_cast<f64>(fps_frames_) / fps_accum_sec_;
            fps_accum_sec_ = 0.0;
            fps_frames_ = 0;
        }
    }

    return delta_sec_;
}

bool FrameTimer::consume_fixed_step() noexcept {
    if (accumulator_sec_ >= fixed_step_sec_) {
        accumulator_sec_ -= fixed_step_sec_;
        return true;
    }
    return false;
}

f64 FrameTimer::interpolation_alpha() const noexcept {
    if (fixed_step_sec_ <= 0.0) {
        return 0.0;
    }
    return std::clamp(accumulator_sec_ / fixed_step_sec_, 0.0, 1.0);
}

void FrameTimer::reset() noexcept {
    last_ns_ = 0;
    initialized_ = false;
    delta_sec_ = 0.0;
    unclamped_delta_sec_ = 0.0;
    accumulator_sec_ = 0.0;
    fps_ = 0.0;
    fps_accum_sec_ = 0.0;
    fps_frames_ = 0;
    frame_count_ = 0;
}

Profiler& Profiler::global() {
    static Profiler instance;
    return instance;
}

void Profiler::record(std::string_view name, Duration elapsed) {
    std::lock_guard lock(mutex_);
    auto it = entries_.find(std::string{name});
    if (it == entries_.end()) {
        ProfileEntry entry;
        entry.name = std::string{name};
        entry.total = elapsed;
        entry.min = elapsed;
        entry.max = elapsed;
        entry.call_count = 1;
        entries_.emplace(entry.name, std::move(entry));
    } else {
        auto& entry = it->second;
        entry.total += elapsed;
        if (elapsed < entry.min) {
            entry.min = elapsed;
        }
        if (elapsed > entry.max) {
            entry.max = elapsed;
        }
        ++entry.call_count;
    }
}

std::vector<ProfileEntry> Profiler::snapshot() const {
    std::lock_guard lock(mutex_);
    std::vector<ProfileEntry> out;
    out.reserve(entries_.size());
    for (const auto& [key, entry] : entries_) {
        out.push_back(entry);
    }
    std::sort(out.begin(), out.end(), [](const ProfileEntry& a, const ProfileEntry& b) {
        return a.total > b.total;
    });
    return out;
}

void Profiler::reset() {
    std::lock_guard lock(mutex_);
    entries_.clear();
}

ScopedProfile::ScopedProfile(std::string_view name, Profiler& profiler) noexcept
    : name_(name), profiler_(profiler), start_ns_(Clock::now_ns()) {}

ScopedProfile::~ScopedProfile() {
    const i64 end_ns = Clock::now_ns();
    profiler_.record(name_, Duration::from_nanoseconds(end_ns - start_ns_));
}

} // namespace vx::time
