// ============================================================================
// 模块分区：vx.containers:small_vector（内联小缓冲动态数组）
// 功能：元素数量不超过 InlineCapacity 时直接存放在对象内联存储中避免堆分配，
//       超出后自动按对齐要求迁移到堆内存，并完整支持非平凡与过对齐类型。
// 核心接口：
//   SmallVector<T, InlineCapacity>（push_back/emplace_back/pop_back/resize/reserve）
//   operator[]/front/back/data/span/begin/end/is_inline/size/capacity/clear
// 用法：
//   import vx.containers;
//   vx::SmallVector<int, 4> list{1, 2, 3};
//   list.push_back(4); // 仍在栈上（list.is_inline() == true）
//   list.push_back(5); // 自动切换到堆存储
// ============================================================================
export module vx.containers:small_vector;

import std;
import vx.core;

export namespace vx {

// 带栈上内联小缓冲的连续数组（最多 InlineCapacity 个元素免堆分配）
template <typename T, usize InlineCapacity>
    requires (InlineCapacity > 0)
class SmallVector {
public:
    using value_type = T;
    using iterator = T*;
    using const_iterator = const T*;

    SmallVector() noexcept : data_(inline_ptr()) {}

    SmallVector(std::initializer_list<T> init) : data_(inline_ptr()) {
        reserve(init.size());
        for (const auto& item : init) {
            emplace_back(item);
        }
    }

    SmallVector(const SmallVector& other) : data_(inline_ptr()) {
        reserve(other.size_);
        for (usize i = 0; i < other.size_; ++i) {
            std::construct_at(data_ + i, other.data_[i]);
        }
        size_ = other.size_;
    }

    SmallVector(SmallVector&& other) noexcept(std::is_nothrow_move_constructible_v<T>)
        : data_(inline_ptr()) {
        if (other.is_inline()) {
            for (usize i = 0; i < other.size_; ++i) {
                std::construct_at(data_ + i, std::move(other.data_[i]));
            }
            size_ = other.size_;
            other.clear();
        } else {
            data_ = other.data_;
            size_ = other.size_;
            capacity_ = other.capacity_;
            other.data_ = other.inline_ptr();
            other.size_ = 0;
            other.capacity_ = InlineCapacity;
        }
    }

    SmallVector& operator=(const SmallVector& other) {
        if (this == &other) {
            return *this;
        }
        clear();
        reserve(other.size_);
        for (usize i = 0; i < other.size_; ++i) {
            std::construct_at(data_ + i, other.data_[i]);
        }
        size_ = other.size_;
        return *this;
    }

    SmallVector& operator=(SmallVector&& other) noexcept(std::is_nothrow_move_constructible_v<T>) {
        if (this == &other) {
            return *this;
        }
        clear();
        release_heap();
        if (other.is_inline()) {
            data_ = inline_ptr();
            capacity_ = InlineCapacity;
            for (usize i = 0; i < other.size_; ++i) {
                std::construct_at(data_ + i, std::move(other.data_[i]));
            }
            size_ = other.size_;
            other.clear();
        } else {
            data_ = other.data_;
            size_ = other.size_;
            capacity_ = other.capacity_;
            other.data_ = other.inline_ptr();
            other.size_ = 0;
            other.capacity_ = InlineCapacity;
        }
        return *this;
    }

    ~SmallVector() {
        clear();
        release_heap();
    }

    void push_back(const T& value) {
        emplace_back(value);
    }

    void push_back(T&& value) {
        emplace_back(std::move(value));
    }

    template <typename... Args>
    T& emplace_back(Args&&... args) {
        if (size_ == capacity_) {
            const usize new_cap = capacity_ < 4 ? capacity_ * 2 : capacity_ + capacity_ / 2;
            T* new_data = allocate_heap(new_cap);
            usize constructed = 0;
            try {
                std::construct_at(new_data + size_, std::forward<Args>(args)...);
                for (; constructed < size_; ++constructed) {
                    std::construct_at(new_data + constructed, std::move_if_noexcept(data_[constructed]));
                }
            } catch (...) {
                std::destroy_n(new_data, constructed);
                std::destroy_at(new_data + size_);
                deallocate_heap(new_data);
                throw;
            }
            std::destroy_n(data_, size_);
            release_heap();
            data_ = new_data;
            capacity_ = new_cap;
            ++size_;
            return data_[size_ - 1];
        }

        T* slot = std::construct_at(data_ + size_, std::forward<Args>(args)...);
        ++size_;
        return *slot;
    }

    void pop_back() noexcept {
        ensure(size_ > 0, "SmallVector::pop_back on empty vector");
        --size_;
        std::destroy_at(data_ + size_);
    }

    void clear() noexcept {
        std::destroy_n(data_, size_);
        size_ = 0;
    }

    void reserve(usize new_cap) {
        if (new_cap <= capacity_) {
            return;
        }
        T* new_data = allocate_heap(new_cap);
        usize constructed = 0;
        try {
            for (; constructed < size_; ++constructed) {
                std::construct_at(new_data + constructed, std::move_if_noexcept(data_[constructed]));
            }
        } catch (...) {
            std::destroy_n(new_data, constructed);
            deallocate_heap(new_data);
            throw;
        }
        std::destroy_n(data_, size_);
        release_heap();
        data_ = new_data;
        capacity_ = new_cap;
    }

    void resize(usize new_size) {
        if (new_size < size_) {
            std::destroy_n(data_ + new_size, size_ - new_size);
            size_ = new_size;
        } else if (new_size > size_) {
            reserve(new_size);
            while (size_ < new_size) {
                std::construct_at(data_ + size_);
                ++size_;
            }
        }
    }

    void resize(usize new_size, const T& value) {
        if (new_size < size_) {
            std::destroy_n(data_ + new_size, size_ - new_size);
            size_ = new_size;
        } else if (new_size > size_) {
            reserve(new_size);
            while (size_ < new_size) {
                std::construct_at(data_ + size_, value);
                ++size_;
            }
        }
    }

    T& operator[](usize index) noexcept {
        ensure(index < size_, "SmallVector::operator[] index out of range");
        return data_[index];
    }

    const T& operator[](usize index) const noexcept {
        ensure(index < size_, "SmallVector::operator[] index out of range");
        return data_[index];
    }

    T& front() noexcept {
        ensure(size_ > 0, "SmallVector::front on empty vector");
        return data_[0];
    }

    const T& front() const noexcept {
        ensure(size_ > 0, "SmallVector::front on empty vector");
        return data_[0];
    }

    T& back() noexcept {
        ensure(size_ > 0, "SmallVector::back on empty vector");
        return data_[size_ - 1];
    }

    const T& back() const noexcept {
        ensure(size_ > 0, "SmallVector::back on empty vector");
        return data_[size_ - 1];
    }

    T* data() noexcept { return data_; }
    const T* data() const noexcept { return data_; }

    usize size() const noexcept { return size_; }
    usize capacity() const noexcept { return capacity_; }
    bool empty() const noexcept { return size_ == 0; }
    bool is_inline() const noexcept { return data_ == inline_ptr(); }

    iterator begin() noexcept { return data_; }
    iterator end() noexcept { return data_ + size_; }
    const_iterator begin() const noexcept { return data_; }
    const_iterator end() const noexcept { return data_ + size_; }
    const_iterator cbegin() const noexcept { return data_; }
    const_iterator cend() const noexcept { return data_ + size_; }

    std::span<T> span() noexcept { return {data_, size_}; }
    std::span<const T> span() const noexcept { return {data_, size_}; }

    bool operator==(const SmallVector& other) const {
        if (size_ != other.size_) {
            return false;
        }
        return std::equal(begin(), end(), other.begin());
    }

private:
    T* inline_ptr() noexcept {
        return std::launder(reinterpret_cast<T*>(inline_storage_));
    }

    const T* inline_ptr() const noexcept {
        return std::launder(reinterpret_cast<const T*>(inline_storage_));
    }

    static T* allocate_heap(usize count) {
        void* raw = ::operator new(count * sizeof(T), std::align_val_t{alignof(T)});
        return static_cast<T*>(raw);
    }

    static void deallocate_heap(T* ptr) noexcept {
        ::operator delete(ptr, std::align_val_t{alignof(T)});
    }

    void release_heap() noexcept {
        if (!is_inline()) {
            deallocate_heap(data_);
        }
    }

    alignas(T) byte inline_storage_[sizeof(T) * InlineCapacity]{};
    T* data_{nullptr};
    usize size_{0};
    usize capacity_{InlineCapacity};
};

} // namespace vx
