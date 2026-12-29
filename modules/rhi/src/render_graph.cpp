module vx.rhi;

import std;
import vx.core;
import :command;
import :render_graph;

namespace vx::rhi {

RgResourceHandle RenderGraph::create_resource(std::string name) {
    const auto idx = static_cast<u32>(resources_.size());
    resources_.push_back(ResourceNode{std::move(name), kNoPass});
    compiled_ = false;
    return RgResourceHandle::make(idx, 1u);
}

void RenderGraph::mark_output(RgResourceHandle resource) {
    if (resource.is_valid() && resource.index() < resources_.size()) {
        outputs_.push_back(resource);
        compiled_ = false;
    }
}

void RenderGraph::add_pass(
    std::string name,
    std::vector<RgResourceHandle> reads,
    std::vector<RgResourceHandle> writes,
    ExecuteFn execute) {
    passes_.push_back(PassNode{
        std::move(name),
        std::move(reads),
        std::move(writes),
        std::move(execute),
        false,
    });
    compiled_ = false;
}

Result<std::vector<std::string>> RenderGraph::compile() {
    execution_order_.clear();
    const usize n = passes_.size();
    if (n == 0) {
        compiled_ = true;
        return std::vector<std::string>{};
    }

    // 重置写入追踪
    for (auto& res : resources_) {
        res.last_writer = kNoPass;
    }
    for (auto& p : passes_) {
        p.alive = false;
    }

    // 构建有向依赖图：edges[src] 保存依赖 src 的下游 Pass
    std::vector<std::vector<u32>> edges(n);
    std::vector<std::vector<u32>> reverse_edges(n);

    for (u32 pass_idx = 0; pass_idx < static_cast<u32>(n); ++pass_idx) {
        auto& pass = passes_[pass_idx];

        // 读依赖前一个写入者
        for (RgResourceHandle r : pass.reads) {
            if (!r.is_valid() || r.index() >= resources_.size()) {
                return err(ErrorCode::InvalidArgument, "RenderGraph Pass 引用了无效的读资源");
            }
            const u32 writer = resources_[r.index()].last_writer;
            if (writer != kNoPass && writer != pass_idx) {
                edges[writer].push_back(pass_idx);
                reverse_edges[pass_idx].push_back(writer);
            }
        }

        // 写依赖更新 last_writer；若同资源被覆盖写入，保留顺序依赖
        for (RgResourceHandle w : pass.writes) {
            if (!w.is_valid() || w.index() >= resources_.size()) {
                return err(ErrorCode::InvalidArgument, "RenderGraph Pass 引用了无效的写资源");
            }
            const u32 prev_writer = resources_[w.index()].last_writer;
            if (prev_writer != kNoPass && prev_writer != pass_idx) {
                edges[prev_writer].push_back(pass_idx);
                reverse_edges[pass_idx].push_back(prev_writer);
            }
            resources_[w.index()].last_writer = pass_idx;
        }
    }

    // 若指定了输出资源，则从输出反向 DFS 标记存活 Pass，裁剪无用 Pass
    if (outputs_.empty()) {
        for (auto& p : passes_) {
            p.alive = true;
        }
    } else {
        std::vector<u32> stack;
        for (RgResourceHandle out : outputs_) {
            const u32 writer = resources_[out.index()].last_writer;
            if (writer != kNoPass && !passes_[writer].alive) {
                passes_[writer].alive = true;
                stack.push_back(writer);
            }
        }
        while (!stack.empty()) {
            const u32 curr = stack.back();
            stack.pop_back();
            for (u32 dep : reverse_edges[curr]) {
                if (!passes_[dep].alive) {
                    passes_[dep].alive = true;
                    stack.push_back(dep);
                }
            }
        }
    }

    // 计算存活子图的入度并执行 Kahn 拓扑排序（同时检测环路）
    std::vector<u32> indegree(n, 0);
    usize alive_count = 0;
    for (u32 i = 0; i < static_cast<u32>(n); ++i) {
        if (!passes_[i].alive) {
            continue;
        }
        ++alive_count;
        for (u32 next : edges[i]) {
            if (passes_[next].alive) {
                ++indegree[next];
            }
        }
    }

    std::queue<u32> ready;
    for (u32 i = 0; i < static_cast<u32>(n); ++i) {
        if (passes_[i].alive && indegree[i] == 0) {
            ready.push(i);
        }
    }

    while (!ready.empty()) {
        const u32 curr = ready.front();
        ready.pop();
        execution_order_.push_back(curr);
        for (u32 next : edges[curr]) {
            if (!passes_[next].alive) {
                continue;
            }
            if (--indegree[next] == 0) {
                ready.push(next);
            }
        }
    }

    if (execution_order_.size() != alive_count) {
        execution_order_.clear();
        return err(ErrorCode::InvalidArgument, "RenderGraph 检测到循环依赖");
    }

    std::vector<std::string> names;
    names.reserve(execution_order_.size());
    for (u32 idx : execution_order_) {
        names.push_back(passes_[idx].name);
    }
    compiled_ = true;
    return names;
}

Status RenderGraph::execute(ICommandList* cmd) {
    if (!compiled_) {
        if (auto res = compile(); !res) {
            return std::unexpected(res.error());
        }
    }
    const RenderPassContext ctx{cmd};
    for (u32 idx : execution_order_) {
        if (passes_[idx].execute) {
            passes_[idx].execute(ctx);
        }
    }
    return ok();
}

void RenderGraph::reset() noexcept {
    resources_.clear();
    passes_.clear();
    outputs_.clear();
    execution_order_.clear();
    compiled_ = false;
}

} // namespace vx::rhi
