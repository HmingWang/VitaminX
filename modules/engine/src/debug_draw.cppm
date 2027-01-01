// ============================================================================
// 模块分区：vx.engine:debug_draw（3D 线框调试绘制）
// 功能：提供轻量级即用型 3D 线框采集器与 GPU 批绘制管线，支持线段、射线、AABB、
//       局部坐标轴、地面参考网格、线框球体与视锥体可视化，辅助碰撞与渲染调试。
// 核心接口：
//   DebugVertex{position, color}（28 字节平凡可拷贝）
//   DebugDraw（line/ray/aabb/axes/grid/sphere/capsule/frustum/clear/vertex_count/line_count）
//   DebugDraw::initialize/flush/shutdown/has_pipeline
// 用法：
//   import vx.engine;
//   auto& dbg = renderer.debug_draw();
//   dbg.grid(5.0f, 10, {0.35f, 0.38f, 0.45f, 1.0f});
//   dbg.axes(vx::math::Transform::identity(), 1.5f);
// ============================================================================
export module vx.engine:debug_draw;

import std;
import vx.core;
import vx.math;
import vx.rhi;
import :assets;

export namespace vx::engine {

// 调试线框顶点布局（位置 12B + 颜色 16B = 28B）
struct DebugVertex {
    math::Vec3 position{math::Vec3::zero()};
    math::Color color{math::Color::white()};
};

static_assert(std::is_trivially_copyable_v<DebugVertex> && sizeof(DebugVertex) == 28);

// 3D 线框调试绘制器
class DebugDraw : public NonMovable {
public:
    DebugDraw() = default;

    // CPU 线框图元采集接口
    void clear() noexcept { vertices_.clear(); }
    void line(const math::Vec3& a, const math::Vec3& b, const math::Color& color);
    void ray(const math::Ray& r, f32 length, const math::Color& color);
    void aabb(const math::Aabb& box, const math::Color& color);
    void axes(const math::Transform& transform, f32 scale = 1.0f);
    void grid(f32 half_extent, u32 divisions, const math::Color& color, f32 y = 0.0f);
    void sphere(const math::Vec3& center, f32 radius, const math::Color& color, u32 segments = 16);
    void capsule(
        const math::Vec3& a,
        const math::Vec3& b,
        f32 radius,
        const math::Color& color,
        u32 segments = 16);
    void frustum(const math::Mat4& inv_view_proj, const math::Color& color);

    usize vertex_count() const noexcept { return vertices_.size(); }
    usize line_count() const noexcept { return vertices_.size() / 2u; }
    std::span<const DebugVertex> vertices() const noexcept { return vertices_; }

    // GPU 管线生命周期与提交（应在已开启的 RenderPass 内调用 flush）
    Status initialize(
        rhi::IDevice& device,
        AssetManager& assets,
        std::string_view vert_path,
        std::string_view frag_path);
    void flush(rhi::IDevice& device, rhi::ICommandList* cmd, const math::Mat4& view_proj);
    void shutdown(rhi::IDevice& device);

    bool has_pipeline() const noexcept { return pipeline_.is_valid(); }

private:
    std::vector<DebugVertex> vertices_{};
    rhi::PipelineHandle pipeline_{rhi::PipelineHandle::invalid()};
    struct VertexSlot {
        rhi::BufferHandle buffer{rhi::BufferHandle::invalid()};
        usize capacity{0};
    };
    std::array<VertexSlot, 2> slots_{};
    usize next_slot_{0};
};

} // namespace vx::engine
