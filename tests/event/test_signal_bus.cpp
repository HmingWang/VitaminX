import std;
import vx.core;
import vx.event;
import vx.test;

namespace {

struct DamageEvent {
    int amount{0};
};

struct PingEvent {
    int id{0};
};

const vx::test::TestRegistrar t_signal{"event", "signal_scoped_and_reentrant", [] {
    vx::event::Signal<int> sig;
    int sum = 0;

    vx::event::ConnectionId c1 = sig.connect([&](int v) { sum += v; });
    {
        auto scoped = sig.connect_scoped([&](int v) { sum += v * 10; });
        vx::test::expect_eq(sig.listener_count(), vx::usize{2});
        sig.emit(2);
        vx::test::expect_eq(sum, 22);
    }

    vx::test::expect_eq(sig.listener_count(), vx::usize{1});
    sig.emit(3);
    vx::test::expect_eq(sum, 25);

    // 在 emit 回调中可重入地断开自身连接
    vx::event::ConnectionId self_id;
    self_id = sig.connect([&](int v) {
        sum += v * 100;
        sig.disconnect(self_id);
    });
    sig.emit(1);
    vx::test::expect_eq(sum, 126);
    sig.emit(1);
    vx::test::expect_eq(sum, 127);

    vx::test::expect_true(sig.disconnect(c1));
    vx::test::expect_false(sig.disconnect(c1));
}};

const vx::test::TestRegistrar t_bus{"event", "event_bus_publish_and_deferred_queue", [] {
    vx::event::EventBus bus;
    int damage_total = 0;
    int ping_count = 0;

    auto sub_dmg = bus.subscribe_scoped<DamageEvent>([&](const DamageEvent& e) {
        damage_total += e.amount;
        // 处理 DamageEvent 期间可重入地向延迟队列追加 PingEvent
        bus.enqueue(PingEvent{e.amount});
    });
    auto sub_ping = bus.subscribe_scoped<PingEvent>([&](const PingEvent&) {
        ++ping_count;
    });

    bus.publish(DamageEvent{15});
    vx::test::expect_eq(damage_total, 15);
    vx::test::expect_eq(ping_count, 0);
    vx::test::expect_eq(bus.queued_count(), vx::usize{1});

    bus.enqueue(DamageEvent{25});
    vx::test::expect_eq(bus.queued_count(), vx::usize{2});

    // 首次派发处理原有 2 条事件；派发期间新入队的事件保留至下次 dispatch_queued
    vx::test::expect_eq(bus.dispatch_queued(), vx::usize{2});
    vx::test::expect_eq(damage_total, 40);
    vx::test::expect_eq(ping_count, 1);
    vx::test::expect_eq(bus.queued_count(), vx::usize{1});

    vx::test::expect_eq(bus.dispatch_queued(), vx::usize{1});
    vx::test::expect_eq(ping_count, 2);
    vx::test::expect_eq(bus.queued_count(), vx::usize{0});

    sub_dmg.disconnect();
    bus.publish(DamageEvent{100});
    vx::test::expect_eq(damage_total, 40);
}};

} // namespace
