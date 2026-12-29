module vx.ecs;

import std;
import vx.core;
import vx.async;
import vx.reflect;
import :world;
import :commands;
import :schedule;

namespace vx::ecs {

namespace {

bool contains_type(const std::vector<reflect::TypeId>& list, reflect::TypeId id) noexcept {
    for (reflect::TypeId item : list) {
        if (item == id) {
            return true;
        }
    }
    return false;
}

} // namespace

bool AccessSet::conflicts_with(const AccessSet& other) const noexcept {
    if (exclusive || other.exclusive) {
        return true;
    }
    // 检查本方写集与对方读写集是否重叠
    for (reflect::TypeId w : writes) {
        if (contains_type(other.writes, w) || contains_type(other.reads, w)) {
            return true;
        }
    }
    // 检查对方写集与本方读集是否重叠
    for (reflect::TypeId w : other.writes) {
        if (contains_type(reads, w)) {
            return true;
        }
    }
    return false;
}

SystemBuilder Schedule::add_system(Stage stage, std::string name, SystemFn fn) {
    const auto idx = static_cast<usize>(stage);
    ensure(idx < kStageCount, "Schedule::add_system 阶段枚举越界");
    auto& list = stages_[idx];
    list.push_back(SystemEntry{std::move(name), std::move(fn), AccessSet{}});
    return SystemBuilder{list.back().access};
}

void Schedule::run_stage(Stage stage, World& world, f64 dt, async::JobSystem* jobs) {
    const auto idx = static_cast<usize>(stage);
    ensure(idx < kStageCount, "Schedule::run_stage 阶段枚举越界");
    auto& systems = stages_[idx];
    if (systems.empty()) {
        return;
    }

    // 按注册顺序执行贪心波次划分：同一波次内任意两个系统无读写冲突
    std::vector<std::vector<const SystemEntry*>> waves;
    for (const auto& sys : systems) {
        bool placed = false;
        if (waves.empty()) {
            waves.emplace_back().push_back(&sys);
            placed = true;
        } else {
            auto& current = waves.back();
            bool conflict = false;
            for (const auto* existing : current) {
                if (sys.access.conflicts_with(existing->access)) {
                    conflict = true;
                    break;
                }
            }
            if (!conflict) {
                current.push_back(&sys);
                placed = true;
            }
        }
        if (!placed) {
            waves.emplace_back().push_back(&sys);
        }
    }

    CommandBuffer commands;
    SystemContext ctx{world, commands, dt};

    for (const auto& wave : waves) {
        if (jobs && wave.size() > 1) {
            async::JobCounter counter;
            for (const auto* sys : wave) {
                jobs->submit([sys, &ctx] {
                    sys->fn(ctx);
                }, counter);
            }
            jobs->wait(counter);
        } else {
            for (const auto* sys : wave) {
                sys->fn(ctx);
            }
        }
    }

    // 阶段末尾统一提交延迟命令并分发帧内事件
    (void)commands.apply(world);
    (void)world.events().dispatch_queued();
}

void Schedule::run_frame(World& world, f64 dt, async::JobSystem* jobs) {
    run_stage(Stage::PreUpdate, world, dt, jobs);
    run_stage(Stage::Update, world, dt, jobs);
    run_stage(Stage::PostUpdate, world, dt, jobs);
    run_stage(Stage::Render, world, dt, jobs);
}

void Schedule::run_fixed(World& world, f64 fixed_dt, async::JobSystem* jobs) {
    run_stage(Stage::FixedUpdate, world, fixed_dt, jobs);
}

usize Schedule::system_count(Stage stage) const noexcept {
    const auto idx = static_cast<usize>(stage);
    return idx < kStageCount ? stages_[idx].size() : 0;
}

void Schedule::clear() noexcept {
    for (auto& list : stages_) {
        list.clear();
    }
}

} // namespace vx::ecs
