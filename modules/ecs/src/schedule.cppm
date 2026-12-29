// ============================================================================
// 模块分区：vx.ecs:schedule（多阶段并行系统调度器）
// 功能：按 PreUpdate/FixedUpdate/Update/PostUpdate/Render 划分引擎帧阶段，
//       依据读写声明自动将无冲突系统分组为并行波次执行，并自动提交命令缓冲与事件。
// 核心接口：
//   Stage, AccessSet（conflicts_with）, SystemContext{world, commands, dt}
//   SystemBuilder（reads<Ts...>/writes<Ts...>/exclusive）
//   Schedule（add_system/run_stage/run_frame/run_fixed/system_count/clear）
// 用法：
//   import vx.ecs;
//   vx::ecs::Schedule sched;
//   sched.add_system(vx::ecs::Stage::Update, "tick", [](vx::ecs::SystemContext& ctx) {
//       /* 读取 ctx.dt 并更新 ctx.world */
//   }).writes<int>();
//   sched.run_frame(world, 1.0 / 60.0);
// ============================================================================
export module vx.ecs:schedule;

import std;
import vx.core;
import vx.async;
import vx.reflect;
import :world;
import :commands;

export namespace vx::ecs {

// 引擎主循环的固定执行阶段
enum class Stage : u8 {
    PreUpdate = 0,
    FixedUpdate,
    Update,
    PostUpdate,
    Render,
    Count,
};

// 系统的组件/资源读写声明集合，用于调度器自动判定并行冲突
struct AccessSet {
    std::vector<reflect::TypeId> reads{};
    std::vector<reflect::TypeId> writes{};
    bool exclusive{false};

    // 判断两个访问声明是否冲突（存在独占、写-读或写-写重叠）
    bool conflicts_with(const AccessSet& other) const noexcept;
};

// 传递给每个系统的执行上下文
struct SystemContext {
    World& world;
    CommandBuffer& commands;
    f64 dt{0.0};
};

// 系统访问权限流式配置器
class SystemBuilder {
public:
    explicit SystemBuilder(AccessSet& access) noexcept : access_(access) {}

    // 声明只读访问的类型列表（组件或资源）
    template <typename... Ts>
    SystemBuilder& reads() {
        (access_.reads.push_back(reflect::type_id<Ts>()), ...);
        return *this;
    }

    // 声明读写访问的类型列表（组件或资源）
    template <typename... Ts>
    SystemBuilder& writes() {
        (access_.writes.push_back(reflect::type_id<Ts>()), ...);
        return *this;
    }

    // 声明系统需要独占访问 World（不可与其它系统并行）
    SystemBuilder& exclusive() noexcept {
        access_.exclusive = true;
        return *this;
    }

private:
    AccessSet& access_;
};

// 基于读写冲突波次划分的多阶段 ECS 系统调度器
class Schedule : public NonMovable {
public:
    using SystemFn = std::function<void(SystemContext&)>;

    Schedule() = default;

    // 向指定阶段注册系统，返回 SystemBuilder 用于声明读写依赖
    SystemBuilder add_system(Stage stage, std::string name, SystemFn fn);

    // 执行指定阶段；若提供 JobSystem，无冲突的同波次系统将并行派发
    // 阶段结束后会自动应用 CommandBuffer 并分发 World 事件队列
    void run_stage(Stage stage, World& world, f64 dt, async::JobSystem* jobs = nullptr);

    // 依次运行可变帧率阶段：PreUpdate -> Update -> PostUpdate -> Render
    void run_frame(World& world, f64 dt, async::JobSystem* jobs = nullptr);

    // 运行固定步长阶段：FixedUpdate
    void run_fixed(World& world, f64 fixed_dt, async::JobSystem* jobs = nullptr);

    // 返回指定阶段已注册的系统数量
    usize system_count(Stage stage) const noexcept;

    // 清空所有已注册系统
    void clear() noexcept;

private:
    struct SystemEntry {
        std::string name{};
        SystemFn fn{};
        AccessSet access{};
    };

    static constexpr usize kStageCount = static_cast<usize>(Stage::Count);
    std::array<std::vector<SystemEntry>, kStageCount> stages_{};
};

} // namespace vx::ecs
