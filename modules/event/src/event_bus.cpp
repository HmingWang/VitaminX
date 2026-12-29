module vx.event;

import std;
import vx.core;
import :event_bus;

namespace vx::event {

bool EventBus::unsubscribe(ConnectionId id) {
    std::lock_guard lock(mutex_);
    const auto map_it = id_to_type_.find(id);
    if (map_it == id_to_type_.end()) {
        return false;
    }
    const usize type_key = map_it->second;
    id_to_type_.erase(map_it);

    if (auto list_it = listeners_.find(type_key); list_it != listeners_.end()) {
        std::erase_if(list_it->second, [id](const ListenerEntry& entry) {
            return entry.id == id;
        });
    }
    return true;
}

void EventBus::dispatch_raw(usize type_key, const void* raw_event) {
    std::vector<std::shared_ptr<ErasedHandler>> snapshot;
    {
        std::lock_guard lock(mutex_);
        const auto it = listeners_.find(type_key);
        if (it == listeners_.end() || it->second.empty()) {
            return;
        }
        snapshot.reserve(it->second.size());
        for (const auto& entry : it->second) {
            snapshot.push_back(entry.handler);
        }
    }

    for (const auto& handler : snapshot) {
        (*handler)(raw_event);
    }
}

usize EventBus::dispatch_queued() {
    std::vector<QueuedEvent> batch;
    {
        std::lock_guard lock(mutex_);
        batch.swap(queue_);
    }

    for (const auto& ev : batch) {
        dispatch_raw(ev.type_key, ev.payload.get());
    }
    return batch.size();
}

usize EventBus::queued_count() const {
    std::lock_guard lock(mutex_);
    return queue_.size();
}

void EventBus::clear_queued() {
    std::lock_guard lock(mutex_);
    queue_.clear();
}

} // namespace vx::event
