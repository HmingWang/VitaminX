import std;
import vx.core;

using namespace vx::literals;

struct EntityTag {};
using EntityHandle = vx::Handle<EntityTag>;

struct Transform {
    vx::f32 x{0.0f};
    vx::f32 y{0.0f};
    vx::f32 z{0.0f};
};

vx::Result<EntityHandle> spawn_entity(vx::u32 id, vx::u32 gen) {
    if (gen == 0) {
        return vx::err(vx::ErrorCode::InvalidArgument, "generation must be non-zero");
    }
    return EntityHandle::make(id, gen);
}

int main() {
    vx::log::default_logger().set_level(vx::log::Level::Debug);
    vx::log::CategoryLogger engine_log("engine");

    engine_log.info("VitaminX Core Demo starting (tag hash = {:#x})", "VitaminX"_h64);
    engine_log.info("Platform: {} / {} / {} ({}) | threads={} | cache_line={} B",
                    vx::platform::to_string(vx::platform::kCurrentOS),
                    vx::platform::to_string(vx::platform::kCurrentArch),
                    vx::platform::to_string(vx::platform::kCurrentCompiler),
                    vx::platform::to_string(vx::platform::kBuildConfig),
                    vx::platform::hardware_concurrency(),
                    vx::platform::kCacheLineSize);

    vx::mem::LinearAllocator frame_arena(vx::kib(64));
    vx::mem::PoolAllocator transform_pool(sizeof(Transform), 128, alignof(Transform));
    vx::mem::FreeListAllocator heap_arena(vx::kib(16));

    vx::time::FrameTimer timer(1.0 / 60.0);
    vx::time::Profiler profiler;

    std::vector<std::pair<EntityHandle, Transform*>> entities;
    for (vx::u32 i = 0; i < 4; ++i) {
        auto handle = spawn_entity(i, 1);
        if (!handle) {
            engine_log.error("Spawn failed: {}", handle.error().format());
            return 1;
        }
        Transform* tf = transform_pool.create<Transform>(
            static_cast<vx::f32>(i) * 2.0f, 0.0f, -5.0f);
        entities.emplace_back(*handle, tf);
    }

    for (int frame = 0; frame < 3; ++frame) {
        vx::mem::LinearAllocator::ScopedMark frame_mark(frame_arena);
        vx::time::ScopedProfile frame_prof("demo_frame", profiler);

        const vx::f64 dt = timer.advance(vx::time::Duration::from_milliseconds(16.6667));
        auto* scratch_vals = static_cast<vx::u32*>(frame_arena.allocate(sizeof(vx::u32) * 16, alignof(vx::u32)));
        vx::ensure(scratch_vals != nullptr, "Frame scratch allocation failed");
        scratch_vals[0] = static_cast<vx::u32>(frame);

        int fixed_ticks = 0;
        while (timer.consume_fixed_step()) {
            ++fixed_ticks;
        }

        engine_log.debug("Frame {} | dt={:.4f}s | fixed_ticks={} | scratch={} B",
                         frame, dt, fixed_ticks, frame_arena.used_bytes());
    }

    auto bad = spawn_entity(99, 0);
    if (!bad) {
        engine_log.warn("Expected error demo: {}", bad.error().format());
    }

    auto* dynamic_buf = static_cast<vx::byte*>(heap_arena.allocate(256, 32));
    vx::ensure(dynamic_buf != nullptr && vx::mem::is_aligned(dynamic_buf, 32),
               "Heap arena allocation must be 32-byte aligned");
    heap_arena.deallocate(dynamic_buf);

    for (auto& [handle, tf] : entities) {
        engine_log.info("Entity idx={} gen={} pos=({:.1f}, {:.1f}, {:.1f})",
                        handle.index(), handle.generation(), tf->x, tf->y, tf->z);
        transform_pool.destroy(tf);
    }

    for (const auto& entry : profiler.snapshot()) {
        engine_log.info("Profile [{}]: calls={} avg={:.4f} ms total={:.4f} ms",
                        entry.name, entry.call_count,
                        entry.average().milliseconds(), entry.total.milliseconds());
    }

    engine_log.info("Demo finished cleanly. System peak={} B, FreeList used={} B",
                    vx::mem::SystemAllocator::global().stats().peak_bytes,
                    heap_arena.used_bytes());
    return 0;
}
