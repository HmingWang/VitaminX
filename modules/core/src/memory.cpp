module vx.core;

import std;
import :memory;

namespace vx::mem {

namespace {

struct SystemHeader {
    void* raw;
    usize size;
};

void update_peak(std::atomic<usize>& peak, usize current) noexcept {
    usize prev = peak.load(std::memory_order_relaxed);
    while (current > prev && !peak.compare_exchange_weak(prev, current, std::memory_order_relaxed)) {
    }
}

usize calc_header_adjustment(const void* ptr, usize alignment, usize header_size) noexcept {
    const auto addr = reinterpret_cast<std::uintptr_t>(ptr);
    const std::uintptr_t aligned = align_up(addr + header_size, alignment);
    return static_cast<usize>(aligned - addr);
}

} // namespace

// ---------------------------------------------------------------------------
// SystemAllocator
// ---------------------------------------------------------------------------

SystemAllocator& SystemAllocator::global() noexcept {
    static SystemAllocator instance;
    return instance;
}

void* SystemAllocator::allocate(usize size, usize alignment) {
    if (size == 0) {
        return nullptr;
    }
    const usize eff_align = std::max(alignment, alignof(SystemHeader));
    ensure(is_power_of_two(eff_align), "Alignment must be a power of two");

    const usize total_size = size + sizeof(SystemHeader) + eff_align;
    void* raw = ::operator new(total_size, std::nothrow);
    if (!raw) {
        return nullptr;
    }

    const usize adjustment = calc_header_adjustment(raw, eff_align, sizeof(SystemHeader));
    auto* user_ptr = static_cast<byte*>(raw) + adjustment;
    auto* header = reinterpret_cast<SystemHeader*>(user_ptr - sizeof(SystemHeader));
    header->raw = raw;
    header->size = size;

    total_allocations_.fetch_add(1, std::memory_order_relaxed);
    active_allocations_.fetch_add(1, std::memory_order_relaxed);
    const usize current = current_bytes_.fetch_add(size, std::memory_order_relaxed) + size;
    update_peak(peak_bytes_, current);

    return user_ptr;
}

void SystemAllocator::deallocate(void* ptr) noexcept {
    if (!ptr) {
        return;
    }

    auto* user_ptr = static_cast<byte*>(ptr);
    auto* header = reinterpret_cast<SystemHeader*>(user_ptr - sizeof(SystemHeader));
    const usize size = header->size;
    void* raw = header->raw;

    ::operator delete(raw);

    total_deallocations_.fetch_add(1, std::memory_order_relaxed);
    active_allocations_.fetch_sub(1, std::memory_order_relaxed);
    current_bytes_.fetch_sub(size, std::memory_order_relaxed);
}

AllocationStats SystemAllocator::stats() const noexcept {
    return AllocationStats{
        .total_allocations = total_allocations_.load(std::memory_order_relaxed),
        .total_deallocations = total_deallocations_.load(std::memory_order_relaxed),
        .active_allocations = active_allocations_.load(std::memory_order_relaxed),
        .current_bytes = current_bytes_.load(std::memory_order_relaxed),
        .peak_bytes = peak_bytes_.load(std::memory_order_relaxed),
    };
}

// ---------------------------------------------------------------------------
// LinearAllocator
// ---------------------------------------------------------------------------

LinearAllocator::LinearAllocator(usize capacity_bytes)
    : capacity_(capacity_bytes), owns_buffer_(true) {
    ensure(capacity_bytes > 0, "LinearAllocator capacity must be > 0");
    buffer_ = static_cast<byte*>(SystemAllocator::global().allocate(capacity_bytes, alignof(std::max_align_t)));
    ensure(buffer_ != nullptr, "Failed to allocate LinearAllocator backing buffer");
}

LinearAllocator::LinearAllocator(std::span<byte> external_buffer) noexcept
    : buffer_(external_buffer.data()),
      capacity_(external_buffer.size()),
      owns_buffer_(false) {}

LinearAllocator::~LinearAllocator() {
    if (owns_buffer_ && buffer_) {
        SystemAllocator::global().deallocate(buffer_);
        buffer_ = nullptr;
    }
}

void* LinearAllocator::allocate(usize size, usize alignment) {
    if (size == 0 || !buffer_) {
        return nullptr;
    }
    ensure(is_power_of_two(alignment), "Alignment must be a power of two");

    const auto current_addr = reinterpret_cast<std::uintptr_t>(buffer_ + offset_);
    const std::uintptr_t aligned_addr = align_up(current_addr, alignment);
    const usize padding = static_cast<usize>(aligned_addr - current_addr);

    if (padding > capacity_ - offset_ || size > capacity_ - offset_ - padding) {
        return nullptr;
    }

    offset_ += padding + size;
    ++stats_.total_allocations;
    ++stats_.active_allocations;
    stats_.current_bytes = offset_;
    if (offset_ > stats_.peak_bytes) {
        stats_.peak_bytes = offset_;
    }

    return reinterpret_cast<void*>(aligned_addr);
}

void LinearAllocator::deallocate(void*) noexcept {
    // 线性分配器仅通过 rewind() 或 reset() 统一回收内存
}

AllocationStats LinearAllocator::stats() const noexcept {
    return stats_;
}

void LinearAllocator::rewind(usize marker) noexcept {
    ensure(marker <= offset_, "LinearAllocator rewind marker cannot exceed current offset");
    offset_ = marker;
    stats_.current_bytes = offset_;
}

void LinearAllocator::reset() noexcept {
    offset_ = 0;
    stats_.active_allocations = 0;
    stats_.current_bytes = 0;
}

// ---------------------------------------------------------------------------
// PoolAllocator
// ---------------------------------------------------------------------------

PoolAllocator::PoolAllocator(usize block_size, usize block_count, usize alignment)
    : block_count_(block_count),
      alignment_(std::max(alignment, alignof(FreeNode))) {
    ensure(block_count > 0, "PoolAllocator block_count must be > 0");
    ensure(is_power_of_two(alignment_), "PoolAllocator alignment must be a power of two");

    const usize min_size = std::max(block_size, sizeof(FreeNode));
    block_size_ = align_up(min_size, alignment_);
    total_bytes_ = block_size_ * block_count_;

    buffer_ = static_cast<byte*>(SystemAllocator::global().allocate(total_bytes_, alignment_));
    ensure(buffer_ != nullptr, "Failed to allocate PoolAllocator backing buffer");
    reset();
}

PoolAllocator::~PoolAllocator() {
    if (buffer_) {
        SystemAllocator::global().deallocate(buffer_);
        buffer_ = nullptr;
    }
}

void* PoolAllocator::allocate(usize size, usize alignment) {
    if (size == 0 || size > block_size_ || alignment > alignment_ || !free_head_) {
        return nullptr;
    }

    FreeNode* node = free_head_;
    free_head_ = node->next;

    ++used_blocks_;
    ++stats_.total_allocations;
    stats_.active_allocations = used_blocks_;
    stats_.current_bytes = used_blocks_ * block_size_;
    if (stats_.current_bytes > stats_.peak_bytes) {
        stats_.peak_bytes = stats_.current_bytes;
    }

    return node;
}

void PoolAllocator::deallocate(void* ptr) noexcept {
    if (!ptr) {
        return;
    }

    const auto* byte_ptr = static_cast<const byte*>(ptr);
    ensure(byte_ptr >= buffer_ && byte_ptr < buffer_ + total_bytes_,
           "PoolAllocator pointer out of range");
    const auto offset = static_cast<usize>(byte_ptr - buffer_);
    ensure(offset % block_size_ == 0, "PoolAllocator pointer is not block-aligned");

    auto* node = static_cast<FreeNode*>(ptr);
    node->next = free_head_;
    free_head_ = node;

    --used_blocks_;
    ++stats_.total_deallocations;
    stats_.active_allocations = used_blocks_;
    stats_.current_bytes = used_blocks_ * block_size_;
}

AllocationStats PoolAllocator::stats() const noexcept {
    return stats_;
}

void PoolAllocator::reset() noexcept {
    free_head_ = nullptr;
    for (usize i = block_count_; i > 0; --i) {
        auto* node = reinterpret_cast<FreeNode*>(buffer_ + (i - 1) * block_size_);
        node->next = free_head_;
        free_head_ = node;
    }
    used_blocks_ = 0;
    stats_.active_allocations = 0;
    stats_.current_bytes = 0;
}

// ---------------------------------------------------------------------------
// FreeListAllocator
// ---------------------------------------------------------------------------

FreeListAllocator::FreeListAllocator(usize capacity_bytes)
    : capacity_(capacity_bytes), owns_buffer_(true) {
    ensure(capacity_bytes >= sizeof(FreeNode), "FreeListAllocator capacity is too small");
    buffer_ = static_cast<byte*>(SystemAllocator::global().allocate(capacity_bytes, alignof(std::max_align_t)));
    ensure(buffer_ != nullptr, "Failed to allocate FreeListAllocator backing buffer");
    reset();
}

FreeListAllocator::FreeListAllocator(std::span<byte> external_buffer) noexcept
    : buffer_(external_buffer.data()),
      capacity_(external_buffer.size()),
      owns_buffer_(false) {
    ensure(capacity_ >= sizeof(FreeNode), "FreeListAllocator capacity is too small");
    reset();
}

FreeListAllocator::~FreeListAllocator() {
    if (owns_buffer_ && buffer_) {
        SystemAllocator::global().deallocate(buffer_);
        buffer_ = nullptr;
    }
}

void* FreeListAllocator::allocate(usize size, usize alignment) {
    if (size == 0 || !buffer_) {
        return nullptr;
    }
    const usize eff_align = std::max(alignment, alignof(AllocHeader));
    ensure(is_power_of_two(eff_align), "Alignment must be a power of two");

    FreeNode* prev = nullptr;
    FreeNode* curr = free_head_;

    while (curr) {
        const usize adjustment = calc_header_adjustment(curr, eff_align, sizeof(AllocHeader));
        usize required_size = adjustment + size;
        // 确保被释放的块始终足够容纳一个 FreeNode
        if (required_size < sizeof(FreeNode)) {
            required_size = sizeof(FreeNode);
        }

        if (curr->size >= required_size) {
            const usize remaining = curr->size - required_size;
            usize allocated_block_size = required_size;

            if (remaining >= sizeof(FreeNode)) {
                auto* split_node = reinterpret_cast<FreeNode*>(reinterpret_cast<byte*>(curr) + required_size);
                split_node->size = remaining;
                split_node->next = curr->next;

                if (prev) {
                    prev->next = split_node;
                } else {
                    free_head_ = split_node;
                }
            } else {
                // 将不足以拆分的尾部零碎字节并入本次分配块
                allocated_block_size = curr->size;
                if (prev) {
                    prev->next = curr->next;
                } else {
                    free_head_ = curr->next;
                }
            }

            auto* user_ptr = reinterpret_cast<byte*>(curr) + adjustment;
            auto* header = reinterpret_cast<AllocHeader*>(user_ptr - sizeof(AllocHeader));
            header->block_size = allocated_block_size;
            header->adjustment = adjustment;

            used_bytes_ += allocated_block_size;
            ++stats_.total_allocations;
            ++stats_.active_allocations;
            stats_.current_bytes = used_bytes_;
            if (used_bytes_ > stats_.peak_bytes) {
                stats_.peak_bytes = used_bytes_;
            }

            return user_ptr;
        }

        prev = curr;
        curr = curr->next;
    }

    return nullptr;
}

void FreeListAllocator::deallocate(void* ptr) noexcept {
    if (!ptr) {
        return;
    }

    auto* user_ptr = static_cast<byte*>(ptr);
    auto* header = reinterpret_cast<AllocHeader*>(user_ptr - sizeof(AllocHeader));
    const usize block_size = header->block_size;
    auto* block_start = user_ptr - header->adjustment;

    ensure(block_start >= buffer_ && block_start + block_size <= buffer_ + capacity_,
           "FreeListAllocator pointer out of range");

    auto* freed = reinterpret_cast<FreeNode*>(block_start);
    freed->size = block_size;
    freed->next = nullptr;

    // 按内存地址升序插入空闲链表
    FreeNode* prev = nullptr;
    FreeNode* curr = free_head_;
    while (curr && curr < freed) {
        prev = curr;
        curr = curr->next;
    }

    if (prev) {
        prev->next = freed;
    } else {
        free_head_ = freed;
    }
    freed->next = curr;

    // 若与后继空闲块相邻则合并
    if (curr && reinterpret_cast<byte*>(freed) + freed->size == reinterpret_cast<byte*>(curr)) {
        freed->size += curr->size;
        freed->next = curr->next;
    }

    // 若与前驱空闲块相邻则合并
    if (prev && reinterpret_cast<byte*>(prev) + prev->size == reinterpret_cast<byte*>(freed)) {
        prev->size += freed->size;
        prev->next = freed->next;
    }

    used_bytes_ -= block_size;
    ++stats_.total_deallocations;
    --stats_.active_allocations;
    stats_.current_bytes = used_bytes_;
}

AllocationStats FreeListAllocator::stats() const noexcept {
    return stats_;
}

void FreeListAllocator::reset() noexcept {
    free_head_ = reinterpret_cast<FreeNode*>(buffer_);
    free_head_->size = capacity_;
    free_head_->next = nullptr;
    used_bytes_ = 0;
    stats_.active_allocations = 0;
    stats_.current_bytes = 0;
}

} // namespace vx::mem
