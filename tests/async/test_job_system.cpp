import std;
import vx.core;
import vx.async;
import vx.test;

namespace {

const vx::test::TestRegistrar t_submit_future{"async", "job_system_submit_and_dag", [] {
    vx::async::JobSystem jobs(4);
    vx::test::expect_eq(jobs.worker_count(), vx::u32{4});

    auto fut = jobs.submit_with_result([] { return 21 * 2; });
    vx::test::expect_eq(fut.get(), 42);

    // DAG 依赖顺序校验：step1 -> step2 -> step3
    std::vector<int> order;
    std::mutex order_mutex;
    auto push_step = [&](int s) {
        std::lock_guard lock(order_mutex);
        order.push_back(s);
    };

    const auto c1 = jobs.submit([&] { push_step(1); });
    const auto c2 = jobs.submit_after(c1, [&] { push_step(2); });
    const auto c3 = jobs.submit_after(c2, [&] { push_step(3); });
    jobs.wait(c3);

    vx::test::require_true(order.size() == 3, "Expected 3 DAG steps");
    vx::test::expect_eq(order[0], 1);
    vx::test::expect_eq(order[1], 2);
    vx::test::expect_eq(order[2], 3);
}};

const vx::test::TestRegistrar t_parallel_for{"async", "job_system_parallel_for_and_nested_wait", [] {
    vx::async::JobSystem jobs(1); // 单工作线程下验证协作式 wait 不会死锁

    constexpr vx::usize kN = 1000;
    std::vector<vx::usize> values(kN, 0);

    jobs.parallel_for(kN, 64, [&](vx::usize begin, vx::usize end) {
        for (vx::usize i = begin; i < end; ++i) {
            values[i] = i + 1;
        }
    });

    vx::usize total = 0;
    for (vx::usize v : values) {
        total += v;
    }
    vx::test::expect_eq(total, kN * (kN + 1) / 2);

    // 在工作任务内部嵌套提交并等待子任务，单线程下也不得死锁
    std::atomic<int> nested_result{0};
    const auto outer = jobs.submit([&] {
        const auto inner = jobs.submit([&] {
            nested_result.store(99, std::memory_order_release);
        });
        jobs.wait(inner);
    });
    jobs.wait(outer);
    vx::test::expect_eq(nested_result.load(std::memory_order_acquire), 99);
}};

} // namespace
