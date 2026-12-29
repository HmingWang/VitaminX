// ============================================================================
// 模块分区：vx.core:memory（内存分配器与对齐工具）
// 功能：提供对齐运算工具、统一分配器接口与自定义删除器 Box<T>，
//       以及带统计功能的系统分配器、线性分配器、定长池分配器与变长空闲链表分配器。
// 核心接口：
//   is_power_of_two, align_up, align_down, is_aligned, align_ptr_up
//   AllocationStats, IAllocator（allocate/deallocate/create/destroy）
//   AllocatorDeleter<T>, Box<T>, make_box<T>()
//   SystemAllocator, LinearAllocator（含 ScopedMark）, PoolAllocator, FreeListAllocator
// 用法：
//   import vx.core;
//   vx::mem::LinearAllocator arena{vx::kib(16)};
//   vx::mem::LinearAllocator::ScopedMark mark{arena};
//   auto obj = vx::mem::make_box<int>(arena, 123);
// ============================================================================
export module vx.core:memory;

import std;
import :types;
import :error;

export namespace vx::mem {

// 对齐辅助函数
constexpr bool is_power_of_two(usize value) noexcept {
    return value != 0 && (value & (value - 1)) == 0;
}

constexpr usize align_up(usize value, usize alignment) noexcept {
    return (value + alignment - 1) & ~(alignment - 1);
}

constexpr usize align_down(usize value, usize alignment) noexcept {
    return value & ~(alignment - 1);
}

inline bool is_aligned(const void* ptr, usize alignment) noexcept {
    return (reinterpret_cast<std::uintptr_t>(ptr) & (alignment - 1)) == 0;
}

inline void* align_ptr_up(void* ptr, usize alignment) noexcept {
    const auto addr = reinterpret_cast<std::uintptr_t>(ptr);
    return reinterpret_cast<void*>(align_up(addr, alignment));
}

struct AllocationStats {
    usize total_allocations{0};
    usize total_deallocations{0};
    usize active_allocations{0};
    usize current_bytes{0};
    usize peak_bytes{0};
};

class IAllocator {
public:
    virtual ~IAllocator() = default;

    virtual void* allocate(usize size, usize alignment = alignof(std::max_align_t)) = 0;
    virtual void deallocate(void* ptr) noexcept = 0;
    virtual AllocationStats stats() const noexcept = 0;

    template <typename T, typename... Args>
    T* create(Args&&... args) {
        void* raw = allocate(sizeof(T), alignof(T));
        if (!raw) {
            return nullptr;
        }
        try {
            return std::construct_at(static_cast<T*>(raw), std::forward<Args>(args)...);
        } catch (...) {
            deallocate(raw);
            throw;
        }
    }

    template <typename T>
    void destroy(T* ptr) noexcept {
        if (ptr) {
            std::destroy_at(ptr);
            deallocate(ptr);
        }
    }
};

template <typename T>
struct AllocatorDeleter {
    IAllocator* allocator{nullptr};

    void operator()(T* ptr) const noexcept {
        if (ptr && allocator) {
            allocator->destroy(ptr);
        }
    }
};

template <typename T>
using Box = std::unique_ptr<T, AllocatorDeleter<T>>;

template <typename T, typename... Args>
Box<T> make_box(IAllocator& allocator, Args&&... args) {
    T* ptr = allocator.create<T>(std::forward<Args>(args)...);
    return Box<T>(ptr, AllocatorDeleter<T>{&allocator});
}

// 基于全局 ::operator new/delete 的堆分配器，内置无锁原子统计
class SystemAllocator final : public IAllocator, public NonMovable {
public:
    SystemAllocator() = default;

    static SystemAllocator& global() noexcept;

    void* allocate(usize size, usize alignment = alignof(std::max_align_t)) override;
    void deallocate(void* ptr) noexcept override;
    AllocationStats stats() const noexcept override;

private:
    std::atomic<usize> total_allocations_{0};
    std::atomic<usize> total_deallocations_{0};
    std::atomic<usize> active_allocations_{0};
    std::atomic<usize> current_bytes_{0};
    std::atomic<usize> peak_bytes_{0};
};

// 支持标记回退的 O(1) 线性（bump）分配器
class LinearAllocator final : public IAllocator, public NonMovable {
public:
    class ScopedMark : public NonCopyable {
    public:
        explicit ScopedMark(LinearAllocator& allocator) noexcept
            : allocator_(allocator), marker_(allocator.mark()) {}

        ~ScopedMark() { allocator_.rewind(marker_); }

    private:
        LinearAllocator& allocator_;
        usize marker_;
    };

    explicit LinearAllocator(usize capacity_bytes);
    explicit LinearAllocator(std::span<byte> external_buffer) noexcept;
    ~LinearAllocator() override;

    void* allocate(usize size, usize alignment = alignof(std::max_align_t)) override;
    void deallocate(void* ptr) noexcept override;
    AllocationStats stats() const noexcept override;

    usize mark() const noexcept { return offset_; }
    void rewind(usize marker) noexcept;
    void reset() noexcept;

    usize capacity() const noexcept { return capacity_; }
    usize used_bytes() const noexcept { return offset_; }
    usize remaining_bytes() const noexcept { return capacity_ - offset_; }

private:
    byte* buffer_{nullptr};
    usize capacity_{0};
    usize offset_{0};
    bool owns_buffer_{false};
    AllocationStats stats_{};
};

// 基于侵入式单向空闲链表的 O(1) 定长块分配器
class PoolAllocator final : public IAllocator, public NonMovable {
public:
    PoolAllocator(usize block_size, usize block_count, usize alignment = alignof(std::max_align_t));
    ~PoolAllocator() override;

    void* allocate(usize size, usize alignment = alignof(std::max_align_t)) override;
    void deallocate(void* ptr) noexcept override;
    AllocationStats stats() const noexcept override;

    usize block_size() const noexcept { return block_size_; }
    usize block_alignment() const noexcept { return alignment_; }
    usize capacity_blocks() const noexcept { return block_count_; }
    usize used_blocks() const noexcept { return used_blocks_; }
    usize free_blocks() const noexcept { return block_count_ - used_blocks_; }
    void reset() noexcept;

private:
    struct FreeNode {
        FreeNode* next;
    };

    byte* buffer_{nullptr};
    usize total_bytes_{0};
    usize block_size_{0};
    usize block_count_{0};
    usize alignment_{0};
    FreeNode* free_head_{nullptr};
    usize used_blocks_{0};
    AllocationStats stats_{};
};

// 基于地址有序空闲链表与双向合并机制的变长首次适应分配器
class FreeListAllocator final : public IAllocator, public NonMovable {
public:
    explicit FreeListAllocator(usize capacity_bytes);
    explicit FreeListAllocator(std::span<byte> external_buffer) noexcept;
    ~FreeListAllocator() override;

    void* allocate(usize size, usize alignment = alignof(std::max_align_t)) override;
    void deallocate(void* ptr) noexcept override;
    AllocationStats stats() const noexcept override;

    usize capacity() const noexcept { return capacity_; }
    usize used_bytes() const noexcept { return used_bytes_; }
    void reset() noexcept;

private:
    struct FreeNode {
        usize size;
        FreeNode* next;
    };

    struct AllocHeader {
        usize block_size;
        usize adjustment;
    };

    byte* buffer_{nullptr};
    usize capacity_{0};
    FreeNode* free_head_{nullptr};
    usize used_bytes_{0};
    bool owns_buffer_{false};
    AllocationStats stats_{};
};

} // namespace vx::mem
