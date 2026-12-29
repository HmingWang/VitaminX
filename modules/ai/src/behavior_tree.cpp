module vx.ai;

import std;
import vx.core;

namespace vx::ai {

BtStatus BtSequence::tick(BtContext& ctx) {
    while (active_index_ < children_.size()) {
        const auto& child = children_[active_index_];
        const BtStatus st = child ? child->tick(ctx) : BtStatus::Success;
        if (st == BtStatus::Running) {
            return BtStatus::Running;
        }
        if (st == BtStatus::Failure) {
            reset();
            return BtStatus::Failure;
        }
        ++active_index_;
    }
    reset();
    return BtStatus::Success;
}

void BtSequence::reset() {
    active_index_ = 0;
    for (auto& c : children_) {
        if (c) c->reset();
    }
}

BtStatus BtSelector::tick(BtContext& ctx) {
    while (active_index_ < children_.size()) {
        const auto& child = children_[active_index_];
        const BtStatus st = child ? child->tick(ctx) : BtStatus::Failure;
        if (st == BtStatus::Running) {
            return BtStatus::Running;
        }
        if (st == BtStatus::Success) {
            reset();
            return BtStatus::Success;
        }
        ++active_index_;
    }
    reset();
    return BtStatus::Failure;
}

void BtSelector::reset() {
    active_index_ = 0;
    for (auto& c : children_) {
        if (c) c->reset();
    }
}

BtStatus BtParallel::tick(BtContext& ctx) {
    if (children_.empty()) return BtStatus::Success;
    u32 ok_count = 0;
    u32 fail_count = 0;
    for (const auto& c : children_) {
        const BtStatus st = c ? c->tick(ctx) : BtStatus::Success;
        if (st == BtStatus::Success) ++ok_count;
        else if (st == BtStatus::Failure) ++fail_count;
    }

    if (policy_ == BtParallelPolicy::RequireAll) {
        if (fail_count > 0) {
            reset();
            return BtStatus::Failure;
        }
        if (ok_count == children_.size()) {
            reset();
            return BtStatus::Success;
        }
        return BtStatus::Running;
    }

    if (ok_count > 0) {
        reset();
        return BtStatus::Success;
    }
    if (fail_count == children_.size()) {
        reset();
        return BtStatus::Failure;
    }
    return BtStatus::Running;
}

void BtParallel::reset() {
    for (auto& c : children_) {
        if (c) c->reset();
    }
}

BtStatus BtInverter::tick(BtContext& ctx) {
    if (!child_) return BtStatus::Failure;
    const BtStatus st = child_->tick(ctx);
    if (st == BtStatus::Success) return BtStatus::Failure;
    if (st == BtStatus::Failure) return BtStatus::Success;
    return BtStatus::Running;
}

void BtInverter::reset() {
    if (child_) child_->reset();
}

BtStatus BtRepeater::tick(BtContext& ctx) {
    if (!child_) return BtStatus::Success;
    const BtStatus st = child_->tick(ctx);
    if (st == BtStatus::Running) {
        return BtStatus::Running;
    }
    if (st == BtStatus::Failure) {
        reset();
        return BtStatus::Failure;
    }
    ++completed_;
    child_->reset();
    if (max_repeats_ > 0 && completed_ >= max_repeats_) {
        completed_ = 0;
        return BtStatus::Success;
    }
    return BtStatus::Running;
}

void BtRepeater::reset() {
    completed_ = 0;
    if (child_) child_->reset();
}

BtStatus BtCondition::tick(BtContext& ctx) {
    return (pred_ && pred_(ctx)) ? BtStatus::Success : BtStatus::Failure;
}

BtStatus BtAction::tick(BtContext& ctx) {
    return fn_ ? fn_(ctx) : BtStatus::Failure;
}

BtStatus BtWait::tick(BtContext& ctx) {
    elapsed_ += std::max(ctx.dt, 0.0f);
    if (elapsed_ >= duration_) {
        elapsed_ = 0.0f;
        return BtStatus::Success;
    }
    return BtStatus::Running;
}

void BtWait::reset() {
    elapsed_ = 0.0f;
}

BtStatus BehaviorTree::tick(f32 dt) {
    if (!root_) return BtStatus::Failure;
    BtContext ctx{.blackboard = blackboard_, .dt = dt};
    return root_->tick(ctx);
}

void BehaviorTree::reset() {
    if (root_) root_->reset();
}

} // namespace vx::ai
