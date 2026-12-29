// ============================================================================
// 模块分区：vx.async:job_system（工作窃取任务系统）
// 功能：提供基于多线程局部队列与任务窃取的 JobSystem，支持任务计数句柄、
//       submit_after DAG 依赖编排、parallel_for 分批并行，以及防死锁协作式 wait。
// 核心接口：
//   JobCounter（remaining/is_complete/wait）
//   JobSystem（worker_count/submit/submit_with_result/submit_after/parallel_for/wait/shutdown）
// 用法：
//   import vx.async;
//   vx::async::JobSystem jobs{4};
//   auto a = jobs.submit([] { /* 步骤 A */ });
//   auto b = jobs.submit_after(a, [] { /* 依赖 A 的步骤 B */ });
//   jobs.wait(b);
// ============================================================================
export module vx.async:job_system;

import std;
import vx.core;

export namespace vx::async {

class JobSystem;

// 跨平台仅移动可调用封装（兼容尚未实现 std::move_only_function 的 libc++）
class JobFunction {
public:
    JobFunction() noexcept = default;
    JobFunction(std::nullptr_t) noexcept {}
    JobFunction(JobFunction&&) noexcept = default;
    JobFunction& operator=(JobFunction&&) noexcept = default;
    JobFunction(const JobFunction&) = delete;
    JobFunction& operator=(const JobFunction&) = delete;

    template <typename Fn>
        requires (!std::same_as<std::remove_cvref_t<Fn>, JobFunction> &&
                  !std::same_as<std::remove_cvref_t<Fn>, std::nullptr_t> &&
                  std::invocable<std::decay_t<Fn>&>)
    JobFunction(Fn&& fn)
        : impl_(std::make_unique<Model<std::decay_t<Fn>>>(std::forward<Fn>(fn))) {}

    explicit operator bool() const noexcept { return impl_ != nullptr; }

    void operator()() {
        if (impl_) {
            impl_->invoke();
        }
    }

private:
    struct Concept {
        virtual ~Concept() = default;
        virtual void invoke() = 0;
    };

    template <typename Fn>
    struct Model final : Concept {
        template <typename U>
        explicit Model(U&& fn) : fn_(std::forward<U>(fn)) {}
        void invoke() override { std::invoke(fn_); }
        Fn fn_;
    };

    std::unique_ptr<Concept> impl_;
};

// 共享倒计时句柄，用于追踪任务完成并串联 DAG 后续任务
class JobCounter {
public:
    JobCounter();

    i64 remaining() const noexcept;
    bool is_complete() const noexcept;
    void wait() const;

    explicit operator bool() const noexcept { return state_ != nullptr; }

private:
    friend class JobSystem;

    struct State {
        std::atomic<i64> count{0};
        mutable std::mutex mutex;
        mutable std::condition_variable cv;
        std::vector<JobFunction> continuations;
    };

    void increment(i64 delta = 1) const noexcept;
    void decrement() const;
    void add_continuation(JobFunction fn) const;

    std::shared_ptr<State> state_;
};

// 支持工作窃取、DAG 依赖与防嵌套死锁协作式等待的任务系统
class JobSystem : public NonMovable {
public:
    explicit JobSystem(u32 worker_count = 0);
    ~JobSystem();

    u32 worker_count() const noexcept { return static_cast<u32>(workers_.size()); }

    JobCounter submit(JobFunction task);
    void submit(JobFunction task, const JobCounter& counter);

    template <typename Fn>
    auto submit_with_result(Fn&& fn) -> std::future<std::invoke_result_t<Fn>> {
        using ResultType = std::invoke_result_t<Fn>;
        auto promise = std::make_shared<std::promise<ResultType>>();
        auto future = promise->get_future();

        submit([p = std::move(promise), f = std::forward<Fn>(fn)]() mutable {
            try {
                if constexpr (std::is_void_v<ResultType>) {
                    f();
                    p->set_value();
                } else {
                    p->set_value(f());
                }
            } catch (...) {
                p->set_exception(std::current_exception());
            }
        });
        return future;
    }

    JobCounter submit_after(const JobCounter& dependency, JobFunction task);

    void parallel_for(
        usize count,
        usize batch_size,
        const std::function<void(usize begin, usize end)>& fn);

    // 等待期间在调用线程上协作执行队列中的任务，防止嵌套 wait 死锁
    void wait(const JobCounter& counter);
    void shutdown();

private:
    struct WorkerQueue {
        std::mutex mutex;
        std::deque<JobFunction> tasks;
    };

    void enqueue(JobFunction task);
    bool try_pop_local(usize worker_index, JobFunction& out_task);
    bool try_steal(usize thief_index, JobFunction& out_task);
    bool execute_one_task(std::optional<usize> preferred_worker);
    void worker_loop(usize worker_index);

    std::vector<std::unique_ptr<WorkerQueue>> queues_;
    std::vector<std::thread> workers_;

    std::mutex wake_mutex_;
    std::condition_variable wake_cv_;
    std::atomic<bool> stopping_{false};
    std::atomic<usize> next_queue_{0};
};

} // namespace vx::async
