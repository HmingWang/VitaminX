// ============================================================================
// 模块分区：vx.async:queues（无锁环形队列）
// 功能：按 platform::kCacheLineSize（macOS arm64 为 128B，其余 64B）填充原子游标
//       消除伪共享，提供定长无锁 SPSC 与 Vyukov MPMC 队列。
// 核心接口：
//   SpscQueue<T>（try_emplace/try_push/try_pop/capacity/empty/size_approx）
//   MpmcQueue<T>（try_emplace/try_push/try_pop/capacity）
// 用法：
//   import vx.async;
//   vx::async::SpscQueue<int> q{16};
//   q.try_push(42);
//   auto item = q.try_pop();
// ============================================================================
export module vx.async:queues;

import std;
import vx.core;

export namespace vx::async {

namespace detail {

constexpr usize next_power_of_two(usize value) noexcept {
    if (value <= 2) {
        return 2;
    }
    --value;
    value |= value >> 1;
    value |= value >> 2;
    value |= value >> 4;
    value |= value >> 8;
    value |= value >> 16;
    if constexpr (sizeof(usize) == 8) {
        value |= value >> 32;
    }
    return value + 1;
}

struct alignas(platform::kCacheLineSize) PaddedAtomic {
    std::atomic<usize> value{0};
    byte pad[platform::kCacheLineSize - sizeof(std::atomic<usize>)]{};
};

template <typename Ptr>
struct alignas(platform::kCacheLineSize) QueueMeta {
    Ptr buffer{nullptr};
    usize capacity{0};
    usize mask{0};
    byte pad[platform::kCacheLineSize - sizeof(Ptr) - sizeof(usize) * 2]{};
};

} // namespace detail

// 无锁单生产者单消费者（SPSC）定长环形队列
template <typename T>
class SpscQueue : public NonMovable {
public:
    explicit SpscQueue(usize min_capacity) {
        const usize cap = detail::next_power_of_two(min_capacity);
        void* raw = ::operator new(cap * sizeof(T), std::align_val_t{alignof(T)});
        meta_.buffer = static_cast<T*>(raw);
        meta_.capacity = cap;
        meta_.mask = cap - 1;
    }

    ~SpscQueue() {
        while (try_pop().has_value()) {
        }
        if (meta_.buffer) {
            ::operator delete(meta_.buffer, std::align_val_t{alignof(T)});
            meta_.buffer = nullptr;
        }
    }

    template <typename... Args>
    bool try_emplace(Args&&... args) {
        const usize head = head_.value.load(std::memory_order_relaxed);
        const usize tail = tail_.value.load(std::memory_order_acquire);
        if (head - tail >= meta_.capacity) {
            return false;
        }
        std::construct_at(meta_.buffer + (head & meta_.mask), std::forward<Args>(args)...);
        head_.value.store(head + 1, std::memory_order_release);
        return true;
    }

    bool try_push(const T& value) { return try_emplace(value); }
    bool try_push(T&& value) { return try_emplace(std::move(value)); }

    std::optional<T> try_pop() {
        const usize tail = tail_.value.load(std::memory_order_relaxed);
        const usize head = head_.value.load(std::memory_order_acquire);
        if (tail == head) {
            return std::nullopt;
        }
        T* slot = meta_.buffer + (tail & meta_.mask);
        T value(std::move(*slot));
        std::destroy_at(slot);
        tail_.value.store(tail + 1, std::memory_order_release);
        return value;
    }

    usize capacity() const noexcept { return meta_.capacity; }

    bool empty() const noexcept {
        return head_.value.load(std::memory_order_acquire) ==
               tail_.value.load(std::memory_order_acquire);
    }

    usize size_approx() const noexcept {
        const usize h = head_.value.load(std::memory_order_acquire);
        const usize t = tail_.value.load(std::memory_order_acquire);
        return h >= t ? (h - t) : 0;
    }

private:
    detail::QueueMeta<T*> meta_{};
    detail::PaddedAtomic head_{};
    detail::PaddedAtomic tail_{};
};

// 无锁 Vyukov 多生产者多消费者（MPMC）定长队列
template <typename T>
class MpmcQueue : public NonMovable {
public:
    explicit MpmcQueue(usize min_capacity) {
        const usize cap = detail::next_power_of_two(min_capacity);
        void* raw = ::operator new(cap * sizeof(Cell), std::align_val_t{alignof(Cell)});
        meta_.buffer = static_cast<Cell*>(raw);
        meta_.capacity = cap;
        meta_.mask = cap - 1;
        for (usize i = 0; i < cap; ++i) {
            std::construct_at(meta_.buffer + i, i);
        }
    }

    ~MpmcQueue() {
        while (try_pop().has_value()) {
        }
        if (meta_.buffer) {
            std::destroy_n(meta_.buffer, meta_.capacity);
            ::operator delete(meta_.buffer, std::align_val_t{alignof(Cell)});
            meta_.buffer = nullptr;
        }
    }

    template <typename... Args>
    bool try_emplace(Args&&... args) {
        Cell* cell = nullptr;
        usize pos = enqueue_pos_.value.load(std::memory_order_relaxed);
        while (true) {
            cell = &meta_.buffer[pos & meta_.mask];
            const usize seq = cell->sequence.load(std::memory_order_acquire);
            const auto diff = static_cast<isize>(seq) - static_cast<isize>(pos);
            if (diff == 0) {
                if (enqueue_pos_.value.compare_exchange_weak(
                        pos, pos + 1, std::memory_order_relaxed)) {
                    break;
                }
            } else if (diff < 0) {
                return false;
            } else {
                pos = enqueue_pos_.value.load(std::memory_order_relaxed);
            }
        }

        T* slot = std::launder(reinterpret_cast<T*>(cell->storage));
        std::construct_at(slot, std::forward<Args>(args)...);
        cell->sequence.store(pos + 1, std::memory_order_release);
        return true;
    }

    bool try_push(const T& value) { return try_emplace(value); }
    bool try_push(T&& value) { return try_emplace(std::move(value)); }

    std::optional<T> try_pop() {
        Cell* cell = nullptr;
        usize pos = dequeue_pos_.value.load(std::memory_order_relaxed);
        while (true) {
            cell = &meta_.buffer[pos & meta_.mask];
            const usize seq = cell->sequence.load(std::memory_order_acquire);
            const auto diff = static_cast<isize>(seq) - static_cast<isize>(pos + 1);
            if (diff == 0) {
                if (dequeue_pos_.value.compare_exchange_weak(
                        pos, pos + 1, std::memory_order_relaxed)) {
                    break;
                }
            } else if (diff < 0) {
                return std::nullopt;
            } else {
                pos = dequeue_pos_.value.load(std::memory_order_relaxed);
            }
        }

        T* slot = std::launder(reinterpret_cast<T*>(cell->storage));
        T value(std::move(*slot));
        std::destroy_at(slot);
        cell->sequence.store(pos + meta_.mask + 1, std::memory_order_release);
        return value;
    }

    usize capacity() const noexcept { return meta_.capacity; }

private:
    struct Cell {
        explicit Cell(usize initial_seq) noexcept : sequence(initial_seq) {}

        std::atomic<usize> sequence;
        alignas(T) byte storage[sizeof(T)]{};
    };

    detail::QueueMeta<Cell*> meta_{};
    detail::PaddedAtomic enqueue_pos_{};
    detail::PaddedAtomic dequeue_pos_{};
};

} // namespace vx::async
