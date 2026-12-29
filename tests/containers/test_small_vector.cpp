import std;
import vx.core;
import vx.containers;
import vx.test;

namespace {

struct alignas(64) Aligned64 {
    vx::u64 v{0};
    vx::u64 pad[7]{};
    explicit Aligned64(vx::u64 val = 0) : v(val) {}
};

struct TrackedItem {
    static inline int alive = 0;
    int id{0};

    explicit TrackedItem(int v = 0) : id(v) { ++alive; }
    TrackedItem(const TrackedItem& o) : id(o.id) { ++alive; }
    TrackedItem(TrackedItem&& o) noexcept : id(o.id) { ++alive; }
    TrackedItem& operator=(const TrackedItem& o) = default;
    TrackedItem& operator=(TrackedItem&& o) noexcept = default;
    ~TrackedItem() { --alive; }
};

const vx::test::TestRegistrar t_inline_spill{"small_vector", "inline_and_heap_spill", [] {
    vx::SmallVector<int, 4> vec;
    vx::test::expect_true(vec.is_inline());
    vx::test::expect_true(vec.empty());

    for (int i = 0; i < 4; ++i) {
        vec.push_back(i * 10);
    }
    vx::test::expect_true(vec.is_inline());
    vx::test::expect_eq(vec.size(), vx::usize{4});

    // 触发堆内存溢出扩容
    vec.push_back(40);
    vx::test::expect_false(vec.is_inline());
    vx::test::expect_eq(vec.size(), vx::usize{5});
    vx::test::expect_eq(vec.front(), 0);
    vx::test::expect_eq(vec.back(), 40);

    // 拷贝与移动语义测试
    auto copy = vec;
    vx::test::expect_eq(copy, vec);
    auto moved = std::move(vec);
    vx::test::expect_eq(moved, copy);
    vx::test::expect_true(vec.empty());

    moved.resize(2);
    vx::test::expect_eq(moved.size(), vx::usize{2});
    moved.resize(5, 7);
    vx::test::expect_eq(moved[4], 7);
    moved.pop_back();
    vx::test::expect_eq(moved.size(), vx::usize{4});
}};

const vx::test::TestRegistrar t_lifecycle{"small_vector", "lifetime_and_overaligned", [] {
    TrackedItem::alive = 0;
    {
        vx::SmallVector<TrackedItem, 2> v;
        v.emplace_back(1);
        v.emplace_back(2);
        vx::test::expect_eq(TrackedItem::alive, 2);
        v.emplace_back(3);
        v.emplace_back(4);
        vx::test::expect_eq(TrackedItem::alive, 4);
    }
    vx::test::expect_eq(TrackedItem::alive, 0);

    vx::SmallVector<Aligned64, 2> aligned;
    aligned.emplace_back(1);
    aligned.emplace_back(2);
    vx::test::expect_true(vx::mem::is_aligned(aligned.data(), 64));
    aligned.emplace_back(3);
    vx::test::expect_false(aligned.is_inline());
    vx::test::expect_true(vx::mem::is_aligned(aligned.data(), 64));
    vx::test::expect_eq(aligned[2].v, vx::u64{3});
}};

} // namespace
