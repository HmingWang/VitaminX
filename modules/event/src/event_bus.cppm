// ============================================================================
// 模块分区：vx.event:event_bus（发布/订阅事件总线）
// 功能：按事件静态类型地址索引监听器，线程安全地支持立即广播（publish）
//       与缓冲延迟派发（enqueue + dispatch_queued），适合引擎帧边界统一结算事件。
// 核心接口：
//   EventBus（subscribe/subscribe_scoped/unsubscribe/publish/enqueue）
//   dispatch_queued(), queued_count(), clear_queued()
// 用法：
//   import vx.event;
//   struct Resize { int w, h; };
//   vx::event::EventBus bus;
//   auto c = bus.subscribe_scoped<Resize>([](const Resize& r) { /* 响应尺寸变更 */ });
//   bus.enqueue(Resize{1920, 1080});
//   bus.dispatch_queued();
// ============================================================================
export module vx.event:event_bus;

import std;
import vx.core;
import :signal;

export namespace vx::event {

namespace detail {

template <typename E>
inline const char kEventTypeTag = 0;

template <typename E>
usize event_type_key() noexcept {
    return reinterpret_cast<usize>(&kEventTypeTag<std::decay_t<E>>);
}

} // namespace detail

// 线程安全强类型发布/订阅事件总线，支持立即派发与帧级延迟队列
class EventBus : public NonMovable {
public:
    EventBus() = default;

    template <typename E, typename Fn>
    ConnectionId subscribe(Fn&& fn) {
        using EventType = std::decay_t<E>;
        auto callback = std::make_shared<std::function<void(const void*)>>(
            [handler = std::forward<Fn>(fn)](const void* raw_event) {
                handler(*static_cast<const EventType*>(raw_event));
            });

        std::lock_guard lock(mutex_);
        const u32 idx = next_index_++;
        const ConnectionId id = ConnectionId::make(idx, 1u);
        const usize type_key = detail::event_type_key<EventType>();
        listeners_[type_key].push_back(ListenerEntry{id, std::move(callback)});
        id_to_type_.emplace(id, type_key);
        return id;
    }

    template <typename E, typename Fn>
    ScopedConnection subscribe_scoped(Fn&& fn) {
        const ConnectionId id = subscribe<E>(std::forward<Fn>(fn));
        return ScopedConnection{id, [this](ConnectionId cid) { unsubscribe(cid); }};
    }

    bool unsubscribe(ConnectionId id);

    template <typename E>
    void publish(const E& event) {
        using EventType = std::decay_t<E>;
        dispatch_raw(detail::event_type_key<EventType>(), &event);
    }

    template <typename E>
    void enqueue(E event) {
        using EventType = std::decay_t<E>;
        auto payload = std::make_shared<EventType>(std::move(event));
        const usize type_key = detail::event_type_key<EventType>();
        std::lock_guard lock(mutex_);
        queue_.push_back(QueuedEvent{type_key, std::move(payload)});
    }

    usize dispatch_queued();
    usize queued_count() const;
    void clear_queued();

private:
    using ErasedHandler = std::function<void(const void*)>;

    struct ListenerEntry {
        ConnectionId id;
        std::shared_ptr<ErasedHandler> handler;
    };

    struct QueuedEvent {
        usize type_key{0};
        std::shared_ptr<const void> payload;
    };

    void dispatch_raw(usize type_key, const void* raw_event);

    mutable std::mutex mutex_;
    u32 next_index_{1};
    std::unordered_map<usize, std::vector<ListenerEntry>> listeners_;
    std::unordered_map<ConnectionId, usize> id_to_type_;
    std::vector<QueuedEvent> queue_;
};

} // namespace vx::event
