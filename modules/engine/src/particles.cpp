module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.rhi;

namespace vx::engine {

namespace {

f32 next_rand01(u32& state) noexcept {
    state = state * 1664525u + 1013904223u;
    return static_cast<f32>((state >> 8) & 0x00FFFFFFu) / static_cast<f32>(0x01000000u);
}

f32 next_rand_signed(u32& state) noexcept {
    return next_rand01(state) * 2.0f - 1.0f;
}

} // namespace

void update_particle_emitter(
    ParticleEmitterComponent& emitter,
    const math::Vec3& world_origin,
    f32 dt) {
    if (dt <= 0.0f) {
        return;
    }

    // 1. 更新现有粒子运动并删除过期粒子
    for (usize i = 0; i < emitter.particles.size();) {
        auto& p = emitter.particles[i];
        p.age += dt;
        if (p.age >= p.lifetime) {
            emitter.particles[i] = emitter.particles.back();
            emitter.particles.pop_back();
            continue;
        }
        p.velocity += emitter.gravity * dt;
        p.position += p.velocity * dt;
        ++i;
    }

    // 2. 按 emit_rate 发射新粒子
    if (!emitter.enabled || emitter.emit_rate <= 0.0f) {
        return;
    }
    const usize cap = static_cast<usize>(std::max<u32>(emitter.max_particles, 1u));
    emitter.emit_accum += emitter.emit_rate * dt;
    while (emitter.emit_accum >= 1.0f) {
        emitter.emit_accum -= 1.0f;
        if (emitter.particles.size() >= cap) {
            break;
        }
        const f32 lo = std::max(0.05f, emitter.lifetime_min);
        const f32 hi = std::max(lo, emitter.lifetime_max);
        const f32 life = math::lerp(lo, hi, next_rand01(emitter.rng_state));
        const math::Vec3 jitter{
            next_rand_signed(emitter.rng_state) * emitter.spread,
            next_rand_signed(emitter.rng_state) * emitter.spread * 0.45f,
            next_rand_signed(emitter.rng_state) * emitter.spread,
        };
        emitter.particles.push_back(Particle{
            .position = world_origin + math::Vec3{
                next_rand_signed(emitter.rng_state) * 0.14f,
                next_rand01(emitter.rng_state) * 0.08f,
                next_rand_signed(emitter.rng_state) * 0.14f,
            },
            .velocity = emitter.base_velocity + jitter,
            .age = 0.0f,
            .lifetime = life,
            .start_size = emitter.start_size,
            .end_size = emitter.end_size,
            .start_color = emitter.start_color,
            .end_color = emitter.end_color,
        });
    }
}

Status ParticleRenderer::initialize(
    rhi::IDevice& device,
    AssetManager& assets,
    std::string_view vert_path,
    std::string_view frag_path,
    rhi::Format color_format,
    rhi::Format depth_format, bool create_hdr) {
    shutdown(device);
    if (vert_path.empty() || frag_path.empty()) {
        return ok();
    }

    auto vs = assets.load_shader(vert_path, rhi::ShaderStage::Vertex);
    if (!vs) return std::unexpected(vs.error());
    auto fs = assets.load_shader(frag_path, rhi::ShaderStage::Fragment);
    if (!fs) return std::unexpected(fs.error());

    rhi::GraphicsPipelineDesc desc{
        .vertex_shader = *vs,
        .fragment_shader = *fs,
        .vertex_bindings = {{0, static_cast<u32>(sizeof(ParticleVertex)), false}},
        .vertex_attributes = {
            {0, 0, rhi::Format::R32G32B32_Float, 0},
            {1, 0, rhi::Format::R32G32_Float, static_cast<u32>(sizeof(math::Vec3))},
            {2, 0, rhi::Format::R32G32B32A32_Float, static_cast<u32>(sizeof(math::Vec3) + sizeof(math::Vec2))},
        },
        .topology = rhi::PrimitiveTopology::TriangleList,
        .cull_mode = rhi::CullMode::None,
        .front_face = rhi::FrontFace::CounterClockwise,
        .color_format = color_format,
        .depth_format = depth_format,
        .depth_test_enable = true,
        .depth_write_enable = false,
        .depth_compare_op = rhi::CompareOp::Less,
        .enable_blend = true,
        .blend_mode = rhi::BlendMode::Additive,
        .push_constant_size = static_cast<u32>(sizeof(math::Mat4)),
        .debug_name = "engine_particle_pipeline",
    };
    auto pipe = device.create_graphics_pipeline(desc);
    if (!pipe) {
        return std::unexpected(pipe.error());
    }
    pipeline_ = *pipe;
    if (create_hdr) {
        desc.color_format = rhi::Format::R16G16B16A16_Float;
        auto hdr = device.create_graphics_pipeline(desc);
        if (!hdr) return std::unexpected(hdr.error());
        hdr_pipeline_ = *hdr;
    }
    return ok();
}

void ParticleRenderer::clear() noexcept {
    vertices_.clear();
    indices_.clear();
    particle_count_ = 0;
}

void ParticleRenderer::append_emitter(
    const ParticleEmitterComponent& emitter,
    const math::Vec3& cam_right,
    const math::Vec3& cam_up) {
    for (const auto& p : emitter.particles) {
        const f32 t = math::saturate(p.age / std::max(1e-4f, p.lifetime));
        const f32 half = std::max(0.01f, math::lerp(p.start_size, p.end_size, t) * 0.5f);
        const math::Color col{
            math::lerp(p.start_color.r, p.end_color.r, t),
            math::lerp(p.start_color.g, p.end_color.g, t),
            math::lerp(p.start_color.b, p.end_color.b, t),
            math::lerp(p.start_color.a, p.end_color.a, t),
        };
        const math::Vec3 r = cam_right * half;
        const math::Vec3 u = cam_up * half;

        const auto base = static_cast<u32>(vertices_.size());
        vertices_.push_back({p.position - r - u, {0.0f, 1.0f}, col});
        vertices_.push_back({p.position + r - u, {1.0f, 1.0f}, col});
        vertices_.push_back({p.position + r + u, {1.0f, 0.0f}, col});
        vertices_.push_back({p.position - r + u, {0.0f, 0.0f}, col});
        indices_.push_back(base + 0u);
        indices_.push_back(base + 1u);
        indices_.push_back(base + 2u);
        indices_.push_back(base + 0u);
        indices_.push_back(base + 2u);
        indices_.push_back(base + 3u);
        ++particle_count_;
    }
}

void ParticleRenderer::flush(
    rhi::IDevice& device,
    rhi::ICommandList* cmd,
    const math::Mat4& view_proj, bool use_hdr) {
    const auto active = use_hdr ? hdr_pipeline_ : pipeline_;
    if (!cmd || !active.is_valid() || vertices_.empty() || indices_.empty()) {
        return;
    }
    const usize vb_bytes = vertices_.size() * sizeof(ParticleVertex);
    const usize ib_bytes = indices_.size() * sizeof(u32);
    const usize slot = frame_slot_;
    frame_slot_ = (frame_slot_ + 1) % kFrameSlots;

    if (!vertex_buffers_[slot].is_valid() || vb_capacity_bytes_[slot] < vb_bytes) {
        if (vertex_buffers_[slot].is_valid()) device.destroy_buffer(vertex_buffers_[slot]);
        const usize cap = std::max<usize>(vb_bytes, 32 * 1024);
        auto res = device.create_buffer({
            .size = cap,
            .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Vertex},
            .memory = rhi::MemoryUsage::CpuToGpu,
            .debug_name = "particle_vb",
        });
        if (!res) return;
        vertex_buffers_[slot] = *res;
        vb_capacity_bytes_[slot] = cap;
    }
    if (!index_buffers_[slot].is_valid() || ib_capacity_bytes_[slot] < ib_bytes) {
        if (index_buffers_[slot].is_valid()) device.destroy_buffer(index_buffers_[slot]);
        const usize cap = std::max<usize>(ib_bytes, 16 * 1024);
        auto res = device.create_buffer({
            .size = cap,
            .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Index},
            .memory = rhi::MemoryUsage::CpuToGpu,
            .debug_name = "particle_ib",
        });
        if (!res) return;
        index_buffers_[slot] = *res;
        ib_capacity_bytes_[slot] = cap;
    }

    if (!device.write_buffer(vertex_buffers_[slot], std::as_bytes(std::span{vertices_}))) return;
    if (!device.write_buffer(index_buffers_[slot], std::as_bytes(std::span{indices_}))) return;

    cmd->bind_pipeline(active);
    cmd->push_constants(active, std::as_bytes(std::span{&view_proj, 1}), 0);
    cmd->bind_vertex_buffer(0, vertex_buffers_[slot], 0);
    cmd->bind_index_buffer(index_buffers_[slot], 0, false);
    cmd->draw_indexed(static_cast<u32>(indices_.size()));
}

void ParticleRenderer::shutdown(rhi::IDevice& device) {
    for (usize i = 0; i < kFrameSlots; ++i) {
        if (vertex_buffers_[i].is_valid()) {
            device.destroy_buffer(vertex_buffers_[i]);
            vertex_buffers_[i] = rhi::BufferHandle::invalid();
            vb_capacity_bytes_[i] = 0;
        }
        if (index_buffers_[i].is_valid()) {
            device.destroy_buffer(index_buffers_[i]);
            index_buffers_[i] = rhi::BufferHandle::invalid();
            ib_capacity_bytes_[i] = 0;
        }
    }
    if (hdr_pipeline_.is_valid()) {
        device.destroy_pipeline(hdr_pipeline_);
        hdr_pipeline_ = rhi::PipelineHandle::invalid();
    }
    if (pipeline_.is_valid()) {
        device.destroy_pipeline(pipeline_);
        pipeline_ = rhi::PipelineHandle::invalid();
    }
    clear();
}

} // namespace vx::engine
