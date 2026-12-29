// ============================================================================
// 模块分区：vx.ai:behavior_tree（通用行为树与强类型黑板）
// 功能：提供与游戏实体完全解耦的行为树框架，含强类型 Blackboard 黑板、
//       组合节点（Sequence/Selector/Parallel）、装饰节点（Inverter/Repeater）、
//       叶子节点（Condition/Action/Wait）以及 BehaviorTree 运行器。
// 核心接口：
//   BtStatus（Success/Failure/Running）, BlackboardValue, Blackboard, BtContext
//   IBtNode, BtSequence, BtSelector, BtParallel, BtInverter, BtRepeater
//   BtCondition, BtAction, BtWait, BehaviorTree
//   工厂函数：bt_sequence/bt_selector/bt_parallel/bt_inverter/bt_repeater/...
// 依赖：vx.core, vx.math
// 用法：
//   import vx.ai;
//   vx::ai::BehaviorTree tree{vx::ai::bt_selector({ ... })};
//   auto status = tree.tick(1.0f / 60.0f);
// ============================================================================
export module vx.ai:behavior_tree;

import std;
import vx.core;
import vx.math;

export namespace vx::ai {

// 行为树节点执行状态
enum class BtStatus : u8 {
    Success = 0,
    Failure,
    Running,
};

// 并行节点完成策略
enum class BtParallelPolicy : u8 {
    RequireAll = 0,
    RequireOne,
};

using BlackboardValue = std::variant<bool, i64, f64, std::string, math::Vec3, u64>;

// 行为树共享黑板（按键存储强类型运行时状态）
class Blackboard {
public:
    template <typename T>
    void set(std::string key, T value) {
        data_.insert_or_assign(std::move(key), BlackboardValue{std::move(value)});
    }

    template <typename T>
    std::optional<T> get(std::string_view key) const {
        if (auto it = data_.find(std::string{key}); it != data_.end()) {
            if (const auto* ptr = std::get_if<T>(&it->second)) {
                return *ptr;
            }
        }
        return std::nullopt;
    }

    bool has(std::string_view key) const {
        return data_.contains(std::string{key});
    }

    void erase(std::string_view key) {
        data_.erase(std::string{key});
    }

    void clear() noexcept {
        data_.clear();
    }

private:
    std::unordered_map<std::string, BlackboardValue> data_{};
};

// 行为树帧上下文
struct BtContext {
    Blackboard& blackboard;
    f32 dt{0.0f};
};

// 行为树节点抽象基类
class IBtNode {
public:
    virtual ~IBtNode() = default;
    virtual BtStatus tick(BtContext& ctx) = 0;
    virtual void reset() {}
};

using BtNodePtr = std::unique_ptr<IBtNode>;

// 顺序节点：依次执行，遇 Failure/Running 中断，支持从 Running 子节点恢复
class BtSequence final : public IBtNode {
public:
    explicit BtSequence(std::vector<BtNodePtr> children) : children_(std::move(children)) {}
    BtStatus tick(BtContext& ctx) override;
    void reset() override;

private:
    std::vector<BtNodePtr> children_{};
    usize active_index_{0};
};

// 选择节点：依次尝试，遇 Success/Running 中断
class BtSelector final : public IBtNode {
public:
    explicit BtSelector(std::vector<BtNodePtr> children) : children_(std::move(children)) {}
    BtStatus tick(BtContext& ctx) override;
    void reset() override;

private:
    std::vector<BtNodePtr> children_{};
    usize active_index_{0};
};

// 并行节点：每帧同时 tick 全部子节点
class BtParallel final : public IBtNode {
public:
    BtParallel(BtParallelPolicy policy, std::vector<BtNodePtr> children)
        : policy_(policy), children_(std::move(children)) {}
    BtStatus tick(BtContext& ctx) override;
    void reset() override;

private:
    BtParallelPolicy policy_{BtParallelPolicy::RequireAll};
    std::vector<BtNodePtr> children_{};
};

// 取反装饰器
class BtInverter final : public IBtNode {
public:
    explicit BtInverter(BtNodePtr child) : child_(std::move(child)) {}
    BtStatus tick(BtContext& ctx) override;
    void reset() override;

private:
    BtNodePtr child_{};
};

// 重复装饰器（max_repeats == 0 表示无限重复）
class BtRepeater final : public IBtNode {
public:
    BtRepeater(u32 max_repeats, BtNodePtr child)
        : max_repeats_(max_repeats), child_(std::move(child)) {}
    BtStatus tick(BtContext& ctx) override;
    void reset() override;

private:
    u32 max_repeats_{1};
    u32 completed_{0};
    BtNodePtr child_{};
};

// 条件叶子节点
class BtCondition final : public IBtNode {
public:
    explicit BtCondition(std::function<bool(const BtContext&)> pred) : pred_(std::move(pred)) {}
    BtStatus tick(BtContext& ctx) override;

private:
    std::function<bool(const BtContext&)> pred_{};
};

// 动作叶子节点
class BtAction final : public IBtNode {
public:
    explicit BtAction(std::function<BtStatus(BtContext&)> fn) : fn_(std::move(fn)) {}
    BtStatus tick(BtContext& ctx) override;

private:
    std::function<BtStatus(BtContext&)> fn_{};
};

// 等待定时叶子节点
class BtWait final : public IBtNode {
public:
    explicit BtWait(f32 duration_sec) noexcept : duration_(std::max(duration_sec, 0.0f)) {}
    BtStatus tick(BtContext& ctx) override;
    void reset() override;

private:
    f32 duration_{0.0f};
    f32 elapsed_{0.0f};
};

// 便捷节点构建工厂
template <typename... Nodes>
BtNodePtr bt_sequence(Nodes&&... nodes) {
    std::vector<BtNodePtr> list;
    list.reserve(sizeof...(Nodes));
    (list.push_back(std::forward<Nodes>(nodes)), ...);
    return std::make_unique<BtSequence>(std::move(list));
}

template <typename... Nodes>
BtNodePtr bt_selector(Nodes&&... nodes) {
    std::vector<BtNodePtr> list;
    list.reserve(sizeof...(Nodes));
    (list.push_back(std::forward<Nodes>(nodes)), ...);
    return std::make_unique<BtSelector>(std::move(list));
}

template <typename... Nodes>
BtNodePtr bt_parallel(BtParallelPolicy policy, Nodes&&... nodes) {
    std::vector<BtNodePtr> list;
    list.reserve(sizeof...(Nodes));
    (list.push_back(std::forward<Nodes>(nodes)), ...);
    return std::make_unique<BtParallel>(policy, std::move(list));
}

inline BtNodePtr bt_inverter(BtNodePtr child) {
    return std::make_unique<BtInverter>(std::move(child));
}

inline BtNodePtr bt_repeater(u32 max_repeats, BtNodePtr child) {
    return std::make_unique<BtRepeater>(max_repeats, std::move(child));
}

inline BtNodePtr bt_condition(std::function<bool(const BtContext&)> pred) {
    return std::make_unique<BtCondition>(std::move(pred));
}

inline BtNodePtr bt_action(std::function<BtStatus(BtContext&)> fn) {
    return std::make_unique<BtAction>(std::move(fn));
}

inline BtNodePtr bt_wait(f32 duration_sec) {
    return std::make_unique<BtWait>(duration_sec);
}

// 行为树运行器
class BehaviorTree {
public:
    explicit BehaviorTree(BtNodePtr root = nullptr) : root_(std::move(root)) {}

    void set_root(BtNodePtr root) {
        root_ = std::move(root);
    }

    BtStatus tick(f32 dt);
    void reset();

    Blackboard& blackboard() noexcept { return blackboard_; }
    const Blackboard& blackboard() const noexcept { return blackboard_; }

private:
    BtNodePtr root_{};
    Blackboard blackboard_{};
};

} // namespace vx::ai
