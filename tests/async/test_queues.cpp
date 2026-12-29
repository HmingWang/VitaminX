import std;
import vx.core;
import vx.async;
import vx.test;

namespace {

const vx::test::TestRegistrar t_spsc{"async", "spsc_queue_concurrent", [] {
    vx::async::SpscQueue<int> q(64);
    vx::test::expect_true(q.empty());
    vx::test::expect_eq(q.capacity(), vx::usize{64});

    constexpr int kCount = 5000;
    std::atomic<vx::i64> sum{0};

    std::jthread producer([&] {
        for (int i = 1; i <= kCount; ++i) {
            while (!q.try_push(i)) {
                std::this_thread::yield();
            }
        }
    });

    std::jthread consumer([&] {
        int received = 0;
        while (received < kCount) {
            if (auto v = q.try_pop()) {
                sum.fetch_add(*v, std::memory_order_relaxed);
                ++received;
            } else {
                std::this_thread::yield();
            }
        }
    });

    producer.join();
    consumer.join();

    vx::test::expect_true(q.empty());
    vx::test::expect_eq(sum.load(), vx::i64{kCount} * (kCount + 1) / 2);
}};

const vx::test::TestRegistrar t_mpmc{"async", "mpmc_queue_stress", [] {
    vx::async::MpmcQueue<int> q(128);
    constexpr int kProducers = 3;
    constexpr int kConsumers = 3;
    constexpr int kPerProducer = 1000;
    constexpr int kTotal = kProducers * kPerProducer;

    std::atomic<int> consumed{0};
    std::atomic<vx::i64> sum{0};

    std::vector<std::jthread> producers;
    for (int p = 0; p < kProducers; ++p) {
        producers.emplace_back([&, p] {
            const int base = p * kPerProducer;
            for (int i = 0; i < kPerProducer; ++i) {
                while (!q.try_push(base + i + 1)) {
                    std::this_thread::yield();
                }
            }
        });
    }

    std::vector<std::jthread> consumers;
    for (int c = 0; c < kConsumers; ++c) {
        consumers.emplace_back([&] {
            while (consumed.load(std::memory_order_relaxed) < kTotal) {
                if (auto v = q.try_pop()) {
                    sum.fetch_add(*v, std::memory_order_relaxed);
                    consumed.fetch_add(1, std::memory_order_relaxed);
                } else {
                    std::this_thread::yield();
                }
            }
        });
    }

    producers.clear();
    consumers.clear();

    vx::test::expect_eq(consumed.load(), kTotal);
    vx::test::expect_eq(sum.load(), vx::i64{kTotal} * (kTotal + 1) / 2);
}};

const vx::test::TestRegistrar t_channel{"async", "channel_bounded_and_close", [] {
    vx::async::Channel<int> ch(4);
    vx::test::expect_true(ch.try_send(1));
    vx::test::expect_true(ch.try_send(2));
    vx::test::expect_true(ch.try_send(3));
    vx::test::expect_true(ch.try_send(4));
    vx::test::expect_false(ch.try_send(5));

    ch.close();
    vx::test::expect_true(ch.is_closed());
    vx::test::expect_false(ch.send(6));

    // 关闭后缓冲中剩余数据仍可继续读出，读空后再返回 nullopt
    vx::test::expect_eq(*ch.receive(), 1);
    vx::test::expect_eq(*ch.receive(), 2);
    vx::test::expect_eq(*ch.receive(), 3);
    vx::test::expect_eq(*ch.receive(), 4);
    vx::test::expect_false(ch.receive().has_value());
}};

} // namespace
