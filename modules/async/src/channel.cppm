// ============================================================================
// 模块分区：vx.async:channel（多生产者多消费者通道）
// 功能：提供带条件变量同步的线程安全 MPMC 队列通道，支持有界背压（max_capacity > 0）
//       与无界模式（max_capacity == 0），以及优雅关闭（close）语义。
// 核心接口：
//   Channel<T>（send/try_send/receive/try_receive/close/is_closed/size）
// 用法：
//   import vx.async;
//   vx::async::Channel<std::string> ch{8};
//   ch.send("ping");
//   auto msg = ch.receive();
//   ch.close();
// ============================================================================
export module vx.async:channel;

import std;
import vx.core;

export namespace vx::async {

// 线程安全 MPMC 通道，支持可选容量上限（0 表示无界）
template <typename T>
class Channel : public NonMovable {
public:
    explicit Channel(usize max_capacity = 0) : max_capacity_(max_capacity) {}

    ~Channel() { close(); }

    bool send(T value) {
        std::unique_lock lock(mutex_);
        if (max_capacity_ > 0) {
            not_full_.wait(lock, [this] {
                return closed_ || queue_.size() < max_capacity_;
            });
        }
        if (closed_) {
            return false;
        }
        queue_.push_back(std::move(value));
        not_empty_.notify_one();
        return true;
    }

    bool try_send(T value) {
        std::lock_guard lock(mutex_);
        if (closed_ || (max_capacity_ > 0 && queue_.size() >= max_capacity_)) {
            return false;
        }
        queue_.push_back(std::move(value));
        not_empty_.notify_one();
        return true;
    }

    std::optional<T> receive() {
        std::unique_lock lock(mutex_);
        not_empty_.wait(lock, [this] {
            return closed_ || !queue_.empty();
        });
        if (queue_.empty()) {
            return std::nullopt;
        }
        T value(std::move(queue_.front()));
        queue_.pop_front();
        not_full_.notify_one();
        return value;
    }

    std::optional<T> try_receive() {
        std::lock_guard lock(mutex_);
        if (queue_.empty()) {
            return std::nullopt;
        }
        T value(std::move(queue_.front()));
        queue_.pop_front();
        not_full_.notify_one();
        return value;
    }

    void close() {
        std::lock_guard lock(mutex_);
        closed_ = true;
        not_empty_.notify_all();
        not_full_.notify_all();
    }

    bool is_closed() const {
        std::lock_guard lock(mutex_);
        return closed_;
    }

    usize size() const {
        std::lock_guard lock(mutex_);
        return queue_.size();
    }

private:
    usize max_capacity_;
    mutable std::mutex mutex_;
    std::condition_variable not_empty_;
    std::condition_variable not_full_;
    std::deque<T> queue_;
    bool closed_{false};
};

} // namespace vx::async
