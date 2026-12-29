import std;
import vx.core;
import vx.containers;
import vx.test;

namespace {

struct NoDefault {
    int value;
    explicit NoDefault(int v) : value(v) {}
};

const vx::test::TestRegistrar t_ring{"ring_buffer", "push_pop_overwrite_and_non_default", [] {
    vx::RingBuffer<NoDefault> rb(3);
    vx::test::expect_true(rb.empty());
    vx::test::expect_eq(rb.capacity(), vx::usize{3});

    vx::test::expect_true(rb.try_emplace(10));
    vx::test::expect_true(rb.try_emplace(20));
    vx::test::expect_true(rb.try_emplace(30));
    vx::test::expect_true(rb.full());
    vx::test::expect_false(rb.try_emplace(40));

    vx::test::expect_eq(rb.front().value, 10);
    vx::test::expect_eq(rb.back().value, 30);
    vx::test::expect_eq(rb[1].value, 20);

    // 覆写最旧元素
    rb.push_overwrite(NoDefault{40});
    vx::test::expect_eq(rb.size(), vx::usize{3});
    vx::test::expect_eq(rb.front().value, 20);
    vx::test::expect_eq(rb.back().value, 40);

    vx::test::expect_eq(rb.pop()->value, 20);
    vx::test::expect_eq(rb.pop()->value, 30);
    vx::test::expect_eq(rb.pop()->value, 40);
    vx::test::expect_false(rb.pop().has_value());
    vx::test::expect_true(rb.empty());

    // 移动构造测试
    rb.try_emplace(7);
    vx::RingBuffer<NoDefault> moved = std::move(rb);
    vx::test::expect_true(rb.empty());
    vx::test::expect_eq(moved.size(), vx::usize{1});
    vx::test::expect_eq(moved.front().value, 7);
}};

} // namespace
