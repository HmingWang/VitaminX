module vx.async;

import std;
import vx.core;
import :job_system;

namespace vx::async {

namespace {

thread_local std::optional<usize> g_worker_index = std::nullopt;

} // namespace

// ---------------------------------------------------------------------------
// JobCounter
// ---------------------------------------------------------------------------

JobCounter::JobCounter() : state_(std::make_shared<State>()) {}

i64 JobCounter::remaining() const noexcept {
    return state_ ? state_->count.load(std::memory_order_acquire) : 0;
}

bool JobCounter::is_complete() const noexcept {
    return remaining() <= 0;
}

void JobCounter::wait() const {
    if (!state_) {
        return;
    }
    std::unique_lock lock(state_->mutex);
    state_->cv.wait(lock, [this] {
        return state_->count.load(std::memory_order_acquire) <= 0;
    });
}

void JobCounter::increment(i64 delta) const noexcept {
    if (state_) {
        state_->count.fetch_add(delta, std::memory_order_acq_rel);
    }
}

void JobCounter::decrement() const {
    if (!state_) {
        return;
    }
    if (state_->count.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        std::vector<std::move_only_function<void()>> conts;
        {
            std::lock_guard lock(state_->mutex);
            conts.swap(state_->continuations);
            state_->cv.notify_all();
        }
        for (auto& fn : conts) {
            fn();
        }
    }
}

void JobCounter::add_continuation(std::move_only_function<void()> fn) const {
    if (!state_) {
        fn();
        return;
    }
    bool run_now = false;
    {
        std::lock_guard lock(state_->mutex);
        if (state_->count.load(std::memory_order_acquire) <= 0) {
            run_now = true;
        } else {
            state_->continuations.push_back(std::move(fn));
        }
    }
    if (run_now) {
        fn();
    }
}

// ---------------------------------------------------------------------------
// JobSystem
// ---------------------------------------------------------------------------

JobSystem::JobSystem(u32 worker_count) {
    const u32 count = worker_count > 0
                          ? worker_count
                          : std::max(1u, platform::hardware_concurrency() > 1
                                             ? platform::hardware_concurrency() - 1u
                                             : 1u);

    queues_.reserve(count);
    for (u32 i = 0; i < count; ++i) {
        queues_.push_back(std::make_unique<WorkerQueue>());
    }

    workers_.reserve(count);
    for (u32 i = 0; i < count; ++i) {
        workers_.emplace_back([this, idx = static_cast<usize>(i)] {
            worker_loop(idx);
        });
    }
}

JobSystem::~JobSystem() {
    shutdown();
}

void JobSystem::enqueue(std::move_only_function<void()> task) {
    if (queues_.empty() || stopping_.load(std::memory_order_acquire)) {
        task();
        return;
    }
    const usize idx = g_worker_index.has_value()
                          ? *g_worker_index
                          : (next_queue_.fetch_add(1, std::memory_order_relaxed) % queues_.size());
    {
        std::lock_guard lock(queues_[idx]->mutex);
        queues_[idx]->tasks.push_back(std::move(task));
    }
    wake_cv_.notify_one();
}

bool JobSystem::try_pop_local(usize worker_index, std::move_only_function<void()>& out_task) {
    auto& q = *queues_[worker_index];
    std::lock_guard lock(q.mutex);
    if (q.tasks.empty()) {
        return false;
    }
    out_task = std::move(q.tasks.back());
    q.tasks.pop_back();
    return true;
}

bool JobSystem::try_steal(usize thief_index, std::move_only_function<void()>& out_task) {
    const usize n = queues_.size();
    for (usize offset = 1; offset <= n; ++offset) {
        const usize victim_idx = (thief_index + offset) % n;
        auto& q = *queues_[victim_idx];
        std::unique_lock lock(q.mutex, std::try_to_lock);
        if (!lock.owns_lock() || q.tasks.empty()) {
            continue;
        }
        out_task = std::move(q.tasks.front());
        q.tasks.pop_front();
        return true;
    }
    return false;
}

bool JobSystem::execute_one_task(std::optional<usize> preferred_worker) {
    std::move_only_function<void()> task;
    bool got = false;
    if (preferred_worker.has_value()) {
        got = try_pop_local(*preferred_worker, task) || try_steal(*preferred_worker, task);
    } else if (!queues_.empty()) {
        got = try_steal(0, task);
    }
    if (got) {
        task();
        return true;
    }
    return false;
}

void JobSystem::worker_loop(usize worker_index) {
    g_worker_index = worker_index;
    while (true) {
        if (execute_one_task(worker_index)) {
            continue;
        }
        if (stopping_.load(std::memory_order_acquire)) {
            // 退出前尽可能排空剩余任务
            if (!execute_one_task(worker_index)) {
                break;
            }
            continue;
        }
        std::unique_lock lock(wake_mutex_);
        wake_cv_.wait_for(lock, std::chrono::milliseconds(1), [this] {
            return stopping_.load(std::memory_order_acquire);
        });
    }
    g_worker_index = std::nullopt;
}

JobCounter JobSystem::submit(std::move_only_function<void()> task) {
    JobCounter counter;
    submit(std::move(task), counter);
    return counter;
}

void JobSystem::submit(std::move_only_function<void()> task, const JobCounter& counter) {
    counter.increment(1);
    enqueue([fn = std::move(task), counter]() mutable {
        const auto done = make_scope_exit([&counter] { counter.decrement(); });
        fn();
    });
}

JobCounter JobSystem::submit_after(const JobCounter& dependency, std::move_only_function<void()> task) {
    JobCounter result;
    result.increment(1);
    dependency.add_continuation([this, fn = std::move(task), result]() mutable {
        enqueue([inner = std::move(fn), result]() mutable {
            const auto done = make_scope_exit([&result] { result.decrement(); });
            inner();
        });
    });
    return result;
}

void JobSystem::parallel_for(
    usize count,
    usize batch_size,
    const std::function<void(usize begin, usize end)>& fn) {
    if (count == 0) {
        return;
    }
    const usize eff_batch = batch_size > 0 ? batch_size : 1;
    const usize num_batches = (count + eff_batch - 1) / eff_batch;

    if (num_batches == 1) {
        fn(0, count);
        return;
    }

    JobCounter counter;
    for (usize b = 0; b < num_batches; ++b) {
        const usize begin = b * eff_batch;
        const usize end = std::min(begin + eff_batch, count);
        submit([begin, end, &fn] { fn(begin, end); }, counter);
    }
    wait(counter);
}

void JobSystem::wait(const JobCounter& counter) {
    while (!counter.is_complete()) {
        if (!execute_one_task(g_worker_index)) {
            std::this_thread::yield();
        }
    }
}

void JobSystem::shutdown() {
    bool expected = false;
    if (!stopping_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return;
    }
    wake_cv_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) {
            t.join();
        }
    }
    workers_.clear();
}

} // namespace vx::async
