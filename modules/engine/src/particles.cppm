// ============================================================================
// 模块分区：vx.engine:particles（3D 广告牌粒子系统）
// 功能：提供 CPU 粒子模拟组件（发射速率、生命周期、速度锥、重力、尺寸与颜色
//       渐变），以及面向相机广告牌四边形合批的双缓冲 ParticleRenderer，
//       支持叠加发光渲染到 HDR 缓冲以自动触发 Bloom 辉光。
// 核心接口：
//   ParticleVertex（36B）, Particle, ParticleEmitterComponent
//   update_particle_emitter(emitter, origin, dt)
//   ParticleRenderer（initialize/submit/flush/clear/shutdown/particle_count）
// 依赖：vx.core, vx.math, vx.rhi, :assets
// 用法：
//   import vx.engine;
//   vx::engine::ParticleEmitterComponent em{};
//   vx::engine::update_particle_emitter(em, {0, 1, 0}, 1.0f / 60.0f);
// ============================================================================
export module vx.engine:particles;

import std;
import vx.core;
import vx.math;
import vx.rhi;
import :assets;

export namespace vx::engine {

// 3D 粒子广告牌顶点布局：12 + 8 + 16 = 36 字节
struct ParticleVertex {
    math::Vec3 position{math::Vec3::zero()};
    math::Vec2 uv{math::Vec2::zero()};
    math::Color color{math::Color::white()};
};

static_assert(std::is_trivially_copyable_v<ParticleVertex> && sizeof(ParticleVertex) == 36);

// 单个存活粒子实例
struct Particle {
    math::Vec3 position{math::Vec3::zero()};
    math::Vec3 velocity{math::Vec3::zero()};
    f32 age{0.0f};
    f32 lifetime{1.0f};
    f32 start_size{0.25f};
    f32 end_size{0.05f};
    math::Color start_color{1.0f, 0.72f, 0.28f, 1.0f};
    math::Color end_color{1.0f, 0.20f, 0.05f, 0.0f};
};

// 3D 粒子发射器 ECS 组件
struct ParticleEmitterComponent {
    bool enabled{true};
    f32 emit_rate{32.0f};
    f32 lifetime_min{0.6f};
    f32 lifetime_max{1.4f};
    math::Vec3 base_velocity{0.0f, 2.4f, 0.0f};
    f32 spread{0.9f};
    math::Vec3 gravity{0.0f, -1.2f, 0.0f};
    f32 start_size{0.34f};
    f32 end_size{0.06f};
    math::Color start_color{2.6f, 1.35f, 0.35f, 0.95f}; // HDR 高亮颜色自动触发 Bloom
    math::Color end_color{1.2f, 0.18f, 0.04f, 0.0f};
    u32 max_particles{256};

    f32 emit_accum{0.0f};
    u32 rng_state{0xA341316Cu};
    std::vector<Particle> particles{};
};

// 推进单个粒子发射器的发射、运动与过期淘汰
void update_particle_emitter(
    ParticleEmitterComponent& emitter,
    const math::Vec3& world_origin,
    f32 dt);

// 3D 广告牌粒子批渲染器（双缓冲 + 叠加混合）
class ParticleRenderer : public NonMovable {
public:
    ParticleRenderer() = default;

    Status initialize(
        rhi::IDevice& device,
        AssetManager& assets,
        std::string_view vert_path,
        std::string_view frag_path,
        rhi::Format color_format,
        rhi::Format depth_format, bool create_hdr = false);

    void clear() noexcept;

    void append_emitter(
        const ParticleEmitterComponent& emitter,
        const math::Vec3& cam_right,
        const math::Vec3& cam_up);

    void flush(
        rhi::IDevice& device,
        rhi::ICommandList* cmd,
        const math::Mat4& view_proj, bool use_hdr = false);

    void shutdown(rhi::IDevice& device);

    bool has_pipeline() const noexcept { return pipeline_.is_valid(); }
    u32 particle_count() const noexcept { return particle_count_; }

private:
    static constexpr usize kFrameSlots = 2;

    std::vector<ParticleVertex> vertices_{};
    std::vector<u32> indices_{};
    u32 particle_count_{0};

    rhi::PipelineHandle pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle hdr_pipeline_{rhi::PipelineHandle::invalid()};
    std::array<rhi::BufferHandle, kFrameSlots> vertex_buffers_{
        rhi::BufferHandle::invalid(), rhi::BufferHandle::invalid()};
    std::array<rhi::BufferHandle, kFrameSlots> index_buffers_{
        rhi::BufferHandle::invalid(), rhi::BufferHandle::invalid()};
    std::array<usize, kFrameSlots> vb_capacity_bytes_{0, 0};
    std::array<usize, kFrameSlots> ib_capacity_bytes_{0, 0};
    usize frame_slot_{0};
};

} // namespace vx::engine
