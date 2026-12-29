// ============================================================================
// 模块分区：vx.event:signal（强类型信号与连接守卫）
// 功能：通过快照回调列表保证监听器在 emit 期间可安全增删（可重入安全），
//       配合仅可移动的 ScopedConnection 在析构时自动断开监听，避免悬空回调。
// 核心接口：
//   ConnectionTag, ConnectionId, ScopedConnection（disconnect/release/is_connected/id）
//   Signal<Args...>（connect/connect_scoped/disconnect/disconnect_all/emit/listener_count）
// 用法：
//   import vx.event;
//   vx::event::Signal<int> on_score;
//   auto guard = on_score.connect_scoped([](int s) { /* 得分变化 */ });
//   on_score.emit(100);
// ============================================================================
export module vx.event:signal;

import std;
import vx.core;

export namespace vx::event {

struct ConnectionTag {};
using ConnectionId = Handle<ConnectionTag>;

// 仅支持移动的 RAII 连接守卫，析构时自动断开 Signal 或 EventBus 监听器
class ScopedConnection {
public:
    ScopedConnection() noexcept = default;

    ScopedConnection(ConnectionId id, std::function<void(ConnectionId)> disconnect_fn) noexcept
        : id_(id), disconnect_fn_(std::move(disconnect_fn)) {}

    ScopedConnection(const ScopedConnection&) = delete;
    ScopedConnection& operator=(const ScopedConnection&) = delete;

    ScopedConnection(ScopedConnection&& other) noexcept
        : id_(std::exchange(other.id_, ConnectionId::invalid())),
          disconnect_fn_(std::move(other.disconnect_fn_)) {}

    ScopedConnection& operator=(ScopedConnection&& other) noexcept {
        if (this != &other) {
            disconnect();
            id_ = std::exchange(other.id_, ConnectionId::invalid());
            disconnect_fn_ = std::move(other.disconnect_fn_);
        }
        return *this;
    }

    ~ScopedConnection() { disconnect(); }

    void disconnect() {
        if (id_.is_valid() && disconnect_fn_) {
            auto fn = std::move(disconnect_fn_);
            const ConnectionId old = std::exchange(id_, ConnectionId::invalid());
            fn(old);
        }
    }

    void release() noexcept {
        id_ = ConnectionId::invalid();
        disconnect_fn_ = nullptr;
    }

    bool is_connected() const noexcept { return id_.is_valid(); }
    ConnectionId id() const noexcept { return id_; }

private:
    ConnectionId id_{ConnectionId::invalid()};
    std::function<void(ConnectionId)> disconnect_fn_{};
};

// 可重入安全的强类型观察者信号
template <typename... Args>
class Signal {
public:
    using Callback = std::function<void(Args...)>;

    Signal() = default;

    ConnectionId connect(Callback callback) {
        const u32 index = next_index_++;
        const ConnectionId id = ConnectionId::make(index, 1u);
        entries_.push_back(Entry{id, std::make_shared<Callback>(std::move(callback)), true});
        return id;
    }

    ScopedConnection connect_scoped(Callback callback) {
        const ConnectionId id = connect(std::move(callback));
        return ScopedConnection{id, [this](ConnectionId cid) { disconnect(cid); }};
    }

    bool disconnect(ConnectionId id) {
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->id == id && it->active) {
                it->active = false;
                entries_.erase(it);
                return true;
            }
        }
        return false;
    }

    void disconnect_all() {
        for (auto& entry : entries_) {
            entry.active = false;
        }
        entries_.clear();
    }

    void emit(Args... args) {
        // 快照共享回调列表，确保监听器在 emit 期间可安全连接/断开
        std::vector<std::pair<ConnectionId, std::shared_ptr<Callback>>> snapshot;
        snapshot.reserve(entries_.size());
        for (const auto& entry : entries_) {
            if (entry.active) {
                snapshot.emplace_back(entry.id, entry.callback);
            }
        }

        for (const auto& [id, cb] : snapshot) {
            if (is_active(id)) {
                (*cb)(args...);
            }
        }
    }

    usize listener_count() const noexcept { return entries_.size(); }

private:
    struct Entry {
        ConnectionId id;
        std::shared_ptr<Callback> callback;
        bool active{true};
    };

    bool is_active(ConnectionId id) const noexcept {
        for (const auto& entry : entries_) {
            if (entry.id == id) {
                return entry.active;
            }
        }
        return false;
    }

    u32 next_index_{1};
    std::vector<Entry> entries_;
};

} // namespace vx::event
