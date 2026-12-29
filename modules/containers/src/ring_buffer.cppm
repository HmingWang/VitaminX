// ============================================================================
// 模块分区：vx.containers:ring_buffer（定长环形缓冲区）
// 功能：在单次预分配的连续内存中维护首尾循环队列，支持非默认构造与过对齐类型，
//       既提供满时拒绝（try_push/try_emplace），也提供覆盖最旧元素（push_overwrite）。
// 核心接口：
//   RingBuffer<T>（try_emplace/try_push/push_overwrite/pop）
//   front/back/operator[]/size/capacity/empty/full/clear
// 用法：
//   import vx.containers;
//   vx::RingBuffer<float> samples{16};
//   samples.try_push(1.0f);
//   samples.push_overwrite(2.0f);
//   auto first = samples.pop();
// ============================================================================
export module vx.containers:ring_buffer;

import std;
import vx.core;

export namespace vx {

// 定长环形缓冲区，支持非默认构造与过对齐类型
template <typename T>
class RingBuffer {
public:
    explicit RingBuffer(usize capacity) : capacity_(capacity) {
        if (capacity_ > 0) {
            void* raw = ::operator new(capacity_ * sizeof(T), std::align_val_t{alignof(T)});
            data_ = static_cast<T*>(raw);
        }
    }

    RingBuffer(const RingBuffer&) = delete;
    RingBuffer& operator=(const RingBuffer&) = delete;

    RingBuffer(RingBuffer&& other) noexcept
        : data_(std::exchange(other.data_, nullptr)),
          capacity_(std::exchange(other.capacity_, 0)),
          head_(std::exchange(other.head_, 0)),
          tail_(std::exchange(other.tail_, 0)),
          size_(std::exchange(other.size_, 0)) {}

    RingBuffer& operator=(RingBuffer&& other) noexcept {
        if (this == &other) {
            return *this;
        }
        clear();
        if (data_) {
            ::operator delete(data_, std::align_val_t{alignof(T)});
        }
        data_ = std::exchange(other.data_, nullptr);
        capacity_ = std::exchange(other.capacity_, 0);
        head_ = std::exchange(other.head_, 0);
        tail_ = std::exchange(other.tail_, 0);
        size_ = std::exchange(other.size_, 0);
        return *this;
    }

    ~RingBuffer() {
        clear();
        if (data_) {
            ::operator delete(data_, std::align_val_t{alignof(T)});
            data_ = nullptr;
        }
    }

    template <typename... Args>
    bool try_emplace(Args&&... args) {
        if (full()) {
            return false;
        }
        std::construct_at(data_ + tail_, std::forward<Args>(args)...);
        tail_ = (tail_ + 1) % capacity_;
        ++size_;
        return true;
    }

    bool try_push(const T& value) {
        return try_emplace(value);
    }

    bool try_push(T&& value) {
        return try_emplace(std::move(value));
    }

    void push_overwrite(const T& value) {
        if (capacity_ == 0) {
            return;
        }
        if (full()) {
            data_[tail_] = value;
            head_ = (head_ + 1) % capacity_;
            tail_ = (tail_ + 1) % capacity_;
        } else {
            std::construct_at(data_ + tail_, value);
            tail_ = (tail_ + 1) % capacity_;
            ++size_;
        }
    }

    void push_overwrite(T&& value) {
        if (capacity_ == 0) {
            return;
        }
        if (full()) {
            data_[tail_] = std::move(value);
            head_ = (head_ + 1) % capacity_;
            tail_ = (tail_ + 1) % capacity_;
        } else {
            std::construct_at(data_ + tail_, std::move(value));
            tail_ = (tail_ + 1) % capacity_;
            ++size_;
        }
    }

    std::optional<T> pop() {
        if (empty()) {
            return std::nullopt;
        }
        T value(std::move(data_[head_]));
        std::destroy_at(data_ + head_);
        head_ = (head_ + 1) % capacity_;
        --size_;
        return value;
    }

    T& front() noexcept {
        ensure(!empty(), "RingBuffer::front on empty buffer");
        return data_[head_];
    }

    const T& front() const noexcept {
        ensure(!empty(), "RingBuffer::front on empty buffer");
        return data_[head_];
    }

    T& back() noexcept {
        ensure(!empty(), "RingBuffer::back on empty buffer");
        const usize idx = (tail_ == 0) ? (capacity_ - 1) : (tail_ - 1);
        return data_[idx];
    }

    const T& back() const noexcept {
        ensure(!empty(), "RingBuffer::back on empty buffer");
        const usize idx = (tail_ == 0) ? (capacity_ - 1) : (tail_ - 1);
        return data_[idx];
    }

    T& operator[](usize logical_idx) noexcept {
        ensure(logical_idx < size_, "RingBuffer::operator[] index out of range");
        return data_[(head_ + logical_idx) % capacity_];
    }

    const T& operator[](usize logical_idx) const noexcept {
        ensure(logical_idx < size_, "RingBuffer::operator[] index out of range");
        return data_[(head_ + logical_idx) % capacity_];
    }

    usize size() const noexcept { return size_; }
    usize capacity() const noexcept { return capacity_; }
    bool empty() const noexcept { return size_ == 0; }
    bool full() const noexcept { return size_ == capacity_; }

    void clear() noexcept {
        while (size_ > 0) {
            std::destroy_at(data_ + head_);
            head_ = (head_ + 1) % capacity_;
            --size_;
        }
        head_ = 0;
        tail_ = 0;
    }

private:
    T* data_{nullptr};
    usize capacity_{0};
    usize head_{0};
    usize tail_{0};
    usize size_{0};
};

} // namespace vx
