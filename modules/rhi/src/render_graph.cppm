// ============================================================================
// 模块分区：vx.rhi:render_graph（声明式帧渲染图）
// 功能：通过声明各 Pass 对虚拟资源的读写关系，自动构建 DAG 依赖、裁剪与输出无关
//       的冗余 Pass、执行 Kahn 拓扑排序并检测环路，简化复杂多 Pass 渲染编排。
// 核心接口：
//   RgResourceTag, RgResourceHandle, RenderPassContext{cmd}
//   RenderGraph（create_resource/mark_output/add_pass/compile/execute/reset）
// 用法：
//   import vx.rhi;
//   vx::rhi::RenderGraph rg;
//   auto color = rg.create_resource("backbuffer");
//   rg.add_pass("clear", {}, {color}, [](const vx::rhi::RenderPassContext&) {});
//   rg.mark_output(color);
//   auto order = rg.compile();
// ============================================================================
export module vx.rhi:render_graph;

import std;
import vx.core;
import :command;

export namespace vx::rhi {

// 渲染图虚拟资源句柄
struct RgResourceTag {};
using RgResourceHandle = Handle<RgResourceTag>;

// 渲染图节点执行上下文
struct RenderPassContext {
    ICommandList* cmd{nullptr};
};

// 声明式帧渲染图：根据资源读写依赖自动执行拓扑排序、无用 Pass 裁剪与环路检测
class RenderGraph {
public:
    using ExecuteFn = std::function<void(const RenderPassContext&)>;

    RenderGraph() = default;

    // 声明虚拟资源（如 G-Buffer、阴影图、后备缓冲）
    RgResourceHandle create_resource(std::string name);

    // 标记需要最终输出的目标资源（裁剪时仅保留对其有贡献的 Pass）
    void mark_output(RgResourceHandle resource);

    // 添加渲染 Pass
    void add_pass(
        std::string name,
        std::vector<RgResourceHandle> reads,
        std::vector<RgResourceHandle> writes,
        ExecuteFn execute);

    // 编译渲染图：执行依赖构建、无用 Pass 裁剪与 Kahn 拓扑排序
    // 返回实际将执行的 Pass 名称有序列表（环路时返回 InvalidArgument）
    Result<std::vector<std::string>> compile();

    // 按编译后的顺序执行全部有效 Pass
    Status execute(ICommandList* cmd);

    // 清空当前帧全部资源与 Pass
    void reset() noexcept;

private:
    struct ResourceNode {
        std::string name{};
        u32 last_writer{kNoPass};
    };

    struct PassNode {
        std::string name{};
        std::vector<RgResourceHandle> reads{};
        std::vector<RgResourceHandle> writes{};
        ExecuteFn execute{};
        bool alive{false};
    };

    static constexpr u32 kNoPass = std::numeric_limits<u32>::max();

    std::vector<ResourceNode> resources_{};
    std::vector<PassNode> passes_{};
    std::vector<RgResourceHandle> outputs_{};
    std::vector<u32> execution_order_{};
    bool compiled_{false};
};

} // namespace vx::rhi
