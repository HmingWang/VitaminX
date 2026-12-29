import std;
import vx.core;
import vx.test;

namespace {

static_assert(vx::mem::is_power_of_two(1));
static_assert(vx::mem::is_power_of_two(64));
static_assert(!vx::mem::is_power_of_two(0));
static_assert(!vx::mem::is_power_of_two(6));
static_assert(vx::mem::align_up(13, 8) == 16);
static_assert(vx::mem::align_up(16, 8) == 16);
static_assert(vx::mem::align_down(19, 8) == 16);

struct TrackedObject {
    static inline int alive = 0;
    int value{0};

    explicit TrackedObject(int v, bool should_throw = false) : value(v) {
        if (should_throw) {
            throw std::runtime_error("ctor boom");
        }
        ++alive;
    }

    ~TrackedObject() { --alive; }
};

const vx::test::TestRegistrar t_system{"memory", "system_allocator_and_box", [] {
    vx::mem::SystemAllocator alloc;
    TrackedObject::alive = 0;

    {
        auto box = vx::mem::make_box<TrackedObject>(alloc, 99);
        vx::test::require_true(box != nullptr, "make_box returned null");
        vx::test::expect_eq(box->value, 99);
        vx::test::expect_eq(TrackedObject::alive, 1);
        vx::test::expect_eq(alloc.stats().active_allocations, vx::usize{1});
    }

    vx::test::expect_eq(TrackedObject::alive, 0);
    vx::test::expect_eq(alloc.stats().active_allocations, vx::usize{0});
    vx::test::expect_eq(alloc.stats().current_bytes, vx::usize{0});

    // 确保构造函数抛异常时能够正确归还内存
    vx::test::expect_throws<std::runtime_error>([&] {
        (void)alloc.create<TrackedObject>(1, true);
    });
    vx::test::expect_eq(alloc.stats().active_allocations, vx::usize{0});
    vx::test::expect_eq(alloc.stats().current_bytes, vx::usize{0});
    vx::test::expect_eq(TrackedObject::alive, 0);

    void* aligned = alloc.allocate(128, 64);
    vx::test::require_true(aligned != nullptr, "64-byte aligned alloc failed");
    vx::test::expect_true(vx::mem::is_aligned(aligned, 64));
    alloc.deallocate(aligned);
    vx::test::expect_eq(alloc.stats().current_bytes, vx::usize{0});
}};

const vx::test::TestRegistrar t_linear{"memory", "linear_allocator_mark_and_alignment", [] {
    vx::mem::LinearAllocator arena(vx::kib(1));
    vx::test::expect_eq(arena.used_bytes(), vx::usize{0});

    void* p1 = arena.allocate(13, 1);
    void* p2 = arena.allocate(32, 32);
    void* p3 = arena.allocate(64, 64);
    vx::test::require_true(p1 && p2 && p3, "Linear allocations failed");
    vx::test::expect_true(vx::mem::is_aligned(p2, 32));
    vx::test::expect_true(vx::mem::is_aligned(p3, 64));

    const auto saved = arena.used_bytes();
    {
        vx::mem::LinearAllocator::ScopedMark mark(arena);
        void* temp = arena.allocate(128, 16);
        vx::test::require_true(temp != nullptr, "Temp allocation failed");
        vx::test::expect_gt(arena.used_bytes(), saved);
    }
    vx::test::expect_eq(arena.used_bytes(), saved);

    // 内存耗尽时应返回 nullptr
    void* too_big = arena.allocate(vx::kib(2), 16);
    vx::test::expect_true(too_big == nullptr);

    arena.reset();
    vx::test::expect_eq(arena.used_bytes(), vx::usize{0});
    vx::test::expect_eq(arena.remaining_bytes(), vx::kib(1));
}};

const vx::test::TestRegistrar t_pool{"memory", "pool_allocator_cycle_and_reuse", [] {
    constexpr vx::usize kCount = 4;
    vx::mem::PoolAllocator pool(32, kCount, 16);

    vx::test::expect_eq(pool.capacity_blocks(), kCount);
    vx::test::expect_eq(pool.free_blocks(), kCount);

    std::array<void*, kCount> ptrs{};
    for (vx::usize i = 0; i < kCount; ++i) {
        ptrs[i] = pool.allocate(24, 16);
        vx::test::require_true(ptrs[i] != nullptr, "Pool allocate failed");
        vx::test::expect_true(vx::mem::is_aligned(ptrs[i], 16));
    }

    vx::test::expect_eq(pool.free_blocks(), vx::usize{0});
    vx::test::expect_true(pool.allocate(24, 16) == nullptr);
    vx::test::expect_true(pool.allocate(128, 16) == nullptr);

    pool.deallocate(ptrs[1]);
    vx::test::expect_eq(pool.free_blocks(), vx::usize{1});
    void* reused = pool.allocate(24, 16);
    vx::test::expect_eq(reused, ptrs[1]);

    pool.reset();
    vx::test::expect_eq(pool.used_blocks(), vx::usize{0});
    vx::test::expect_eq(pool.free_blocks(), kCount);
}};

const vx::test::TestRegistrar t_freelist{"memory", "freelist_split_coalesce_and_stress", [] {
    constexpr vx::usize kCapacity = vx::kib(4);
    vx::mem::FreeListAllocator fl(kCapacity);

    void* a = fl.allocate(256, 16);
    void* b = fl.allocate(512, 32);
    void* c = fl.allocate(128, 64);
    vx::test::require_true(a && b && c, "FreeList initial allocations failed");
    vx::test::expect_true(vx::mem::is_aligned(a, 16));
    vx::test::expect_true(vx::mem::is_aligned(b, 32));
    vx::test::expect_true(vx::mem::is_aligned(c, 64));

    // 按乱序释放以同时覆盖前驱与后继块合并逻辑
    fl.deallocate(b);
    fl.deallocate(a);
    fl.deallocate(c);
    vx::test::expect_eq(fl.used_bytes(), vx::usize{0});
    vx::test::expect_eq(fl.stats().current_bytes, vx::usize{0});

    // 完全合并后，应能成功重新分配整块大内存
    void* big = fl.allocate(kCapacity - 64, 16);
    vx::test::require_true(big != nullptr, "Coalescing failed: cannot reallocate large block");
    fl.deallocate(big);
    vx::test::expect_eq(fl.used_bytes(), vx::usize{0});

    // 多尺寸与多对齐混合压力测试
    struct Entry {
        void* ptr;
        vx::usize size;
        vx::u8 pattern;
    };
    std::vector<Entry> live;
    std::mt19937 rng{1337};
    constexpr std::array<vx::usize, 4> kAligns{8, 16, 32, 64};

    for (int step = 0; step < 300; ++step) {
        const bool do_alloc = live.empty() || (rng() % 2 == 0);
        if (do_alloc) {
            const vx::usize sz = 8 + (rng() % 180);
            const vx::usize al = kAligns[rng() % kAligns.size()];
            void* p = fl.allocate(sz, al);
            if (p) {
                vx::test::expect_true(vx::mem::is_aligned(p, al));
                const auto pat = static_cast<vx::u8>(step & 0xFF);
                std::memset(p, pat, sz);
                live.push_back(Entry{p, sz, pat});
            }
        } else {
            const vx::usize idx = rng() % live.size();
            const Entry e = live[idx];
            auto* bytes = static_cast<const vx::u8*>(e.ptr);
            for (vx::usize i = 0; i < e.size; ++i) {
                vx::test::require_true(bytes[i] == e.pattern, "Memory corruption detected");
            }
            fl.deallocate(e.ptr);
            live[idx] = live.back();
            live.pop_back();
        }
    }

    for (const Entry& e : live) {
        fl.deallocate(e.ptr);
    }
    vx::test::expect_eq(fl.used_bytes(), vx::usize{0});
    vx::test::expect_eq(fl.stats().active_allocations, vx::usize{0});
}};

} // namespace
