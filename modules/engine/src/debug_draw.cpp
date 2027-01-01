module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.rhi;

namespace vx::engine {

void DebugDraw::line(const math::Vec3& a, const math::Vec3& b, const math::Color& color) {
    vertices_.push_back({a, color});
    vertices_.push_back({b, color});
}

void DebugDraw::ray(const math::Ray& r, f32 length, const math::Color& color) {
    line(r.origin, r.at(length), color);
}

void DebugDraw::aabb(const math::Aabb& box, const math::Color& color) {
    if (!box.is_valid()) {
        return;
    }
    const math::Vec3& mn = box.min;
    const math::Vec3& mx = box.max;
    const std::array<math::Vec3, 8> c{{
        {mn.x, mn.y, mn.z},
        {mx.x, mn.y, mn.z},
        {mx.x, mx.y, mn.z},
        {mn.x, mx.y, mn.z},
        {mn.x, mn.y, mx.z},
        {mx.x, mn.y, mx.z},
        {mx.x, mx.y, mx.z},
        {mn.x, mx.y, mx.z},
    }};
    // 12 条包围盒棱边
    line(c[0], c[1], color); line(c[1], c[2], color); line(c[2], c[3], color); line(c[3], c[0], color);
    line(c[4], c[5], color); line(c[5], c[6], color); line(c[6], c[7], color); line(c[7], c[4], color);
    line(c[0], c[4], color); line(c[1], c[5], color); line(c[2], c[6], color); line(c[3], c[7], color);
}

void DebugDraw::axes(const math::Transform& transform, f32 scale) {
    const math::Vec3 origin = transform.position;
    line(origin, origin + transform.right() * scale, math::Color::red());
    line(origin, origin + transform.up() * scale, math::Color::green());
    line(origin, origin + transform.forward() * scale, math::Color::blue());
}

void DebugDraw::grid(f32 half_extent, u32 divisions, const math::Color& color, f32 y) {
    const u32 divs = std::max<u32>(divisions, 1u);
    const f32 step = (half_extent * 2.0f) / static_cast<f32>(divs);
    for (u32 i = 0; i <= divs; ++i) {
        const f32 t = -half_extent + step * static_cast<f32>(i);
        line({t, y, -half_extent}, {t, y, half_extent}, color);
        line({-half_extent, y, t}, {half_extent, y, t}, color);
    }
}

void DebugDraw::sphere(const math::Vec3& center, f32 radius, const math::Color& color, u32 segments) {
    const u32 seg = std::max<u32>(segments, 6u);
    const f32 step = math::kTwoPi / static_cast<f32>(seg);
    for (u32 i = 0; i < seg; ++i) {
        const f32 a0 = step * static_cast<f32>(i);
        const f32 a1 = step * static_cast<f32>(i + 1u);
        const f32 c0 = std::cos(a0) * radius, s0 = std::sin(a0) * radius;
        const f32 c1 = std::cos(a1) * radius, s1 = std::sin(a1) * radius;
        // XY / XZ / YZ 三个正交圆环
        line(center + math::Vec3{c0, s0, 0.0f}, center + math::Vec3{c1, s1, 0.0f}, color);
        line(center + math::Vec3{c0, 0.0f, s0}, center + math::Vec3{c1, 0.0f, s1}, color);
        line(center + math::Vec3{0.0f, c0, s0}, center + math::Vec3{0.0f, c1, s1}, color);
    }
}

void DebugDraw::capsule(
    const math::Vec3& a,
    const math::Vec3& b,
    f32 radius,
    const math::Color& color,
    u32 segments) {
    if (radius <= 1e-6f) {
        return;
    }
    const math::Vec3 diff = b - a;
    if (math::length_sq(diff) < 1e-8f) {
        sphere(a, radius, color, segments);
        return;
    }
    const math::Vec3 axis = math::normalize_safe(diff, math::Vec3::up());
    const math::Vec3 helper = (std::abs(axis.y) < 0.9f) ? math::Vec3::up() : math::Vec3::right();
    const math::Vec3 u = math::normalize_safe(math::cross(helper, axis), math::Vec3::right());
    const math::Vec3 v = math::cross(axis, u);

    const u32 seg = std::max<u32>(segments, 8u);
    const f32 step = math::kTwoPi / static_cast<f32>(seg);
    for (u32 i = 0; i < seg; ++i) {
        const f32 a0 = step * static_cast<f32>(i);
        const f32 a1 = step * static_cast<f32>(i + 1u);
        const math::Vec3 o0 = (u * std::cos(a0) + v * std::sin(a0)) * radius;
        const math::Vec3 o1 = (u * std::cos(a1) + v * std::sin(a1)) * radius;
        line(a + o0, a + o1, color);
        line(b + o0, b + o1, color);
    }

    // 4 条纵向连接棱线
    line(a + u * radius, b + u * radius, color);
    line(a - u * radius, b - u * radius, color);
    line(a + v * radius, b + v * radius, color);
    line(a - v * radius, b - v * radius, color);

    // 两端半球弧（分别在 (u, axis) 与 (v, axis) 平面）
    const u32 half = std::max<u32>(seg / 2u, 4u);
    const f32 half_step = math::kPi / static_cast<f32>(half);
    for (u32 i = 0; i < half; ++i) {
        const f32 t0 = half_step * static_cast<f32>(i);
        const f32 t1 = half_step * static_cast<f32>(i + 1u);
        const f32 c0 = std::cos(t0) * radius, s0 = std::sin(t0) * radius;
        const f32 c1 = std::cos(t1) * radius, s1 = std::sin(t1) * radius;
        // a 端朝 -axis 方向弯曲
        line(a + u * c0 - axis * s0, a + u * c1 - axis * s1, color);
        line(a + v * c0 - axis * s0, a + v * c1 - axis * s1, color);
        // b 端朝 +axis 方向弯曲
        line(b + u * c0 + axis * s0, b + u * c1 + axis * s1, color);
        line(b + v * c0 + axis * s0, b + v * c1 + axis * s1, color);
    }
}

void DebugDraw::frustum(const math::Mat4& inv_view_proj, const math::Color& color) {
    const auto unproject = [&](f32 x, f32 y, f32 z) -> math::Vec3 {
        const math::Vec4 p = inv_view_proj * math::Vec4{x, y, z, 1.0f};
        return math::approx_eq(p.w, 0.0f) ? p.xyz() : (p.xyz() / p.w);
    };
    const std::array<math::Vec3, 8> c{{
        unproject(-1.0f, -1.0f, 0.0f), unproject( 1.0f, -1.0f, 0.0f),
        unproject( 1.0f,  1.0f, 0.0f), unproject(-1.0f,  1.0f, 0.0f),
        unproject(-1.0f, -1.0f, 1.0f), unproject( 1.0f, -1.0f, 1.0f),
        unproject( 1.0f,  1.0f, 1.0f), unproject(-1.0f,  1.0f, 1.0f),
    }};
    line(c[0], c[1], color); line(c[1], c[2], color); line(c[2], c[3], color); line(c[3], c[0], color);
    line(c[4], c[5], color); line(c[5], c[6], color); line(c[6], c[7], color); line(c[7], c[4], color);
    line(c[0], c[4], color); line(c[1], c[5], color); line(c[2], c[6], color); line(c[3], c[7], color);
}

Status DebugDraw::initialize(
    rhi::IDevice& device,
    AssetManager& assets,
    std::string_view vert_path,
    std::string_view frag_path) {
    shutdown(device);
    if (vert_path.empty() || frag_path.empty()) {
        return ok();
    }

    auto vs = assets.load_shader(vert_path, rhi::ShaderStage::Vertex);
    if (!vs) {
        return std::unexpected(vs.error());
    }
    auto fs = assets.load_shader(frag_path, rhi::ShaderStage::Fragment);
    if (!fs) {
        return std::unexpected(fs.error());
    }

    auto pipe = device.create_graphics_pipeline({
        .vertex_shader = *vs,
        .fragment_shader = *fs,
        .vertex_bindings = {{0, static_cast<u32>(sizeof(DebugVertex)), false}},
        .vertex_attributes = {
            {0, 0, rhi::Format::R32G32B32_Float, 0},
            {1, 0, rhi::Format::R32G32B32A32_Float, static_cast<u32>(sizeof(math::Vec3))},
        },
        .topology = rhi::PrimitiveTopology::LineList,
        .cull_mode = rhi::CullMode::None,
        .front_face = rhi::FrontFace::CounterClockwise,
        .color_format = device.swapchain_format(),
        .depth_format = device.swapchain_depth_format(),
        .depth_test_enable = true,
        .depth_write_enable = false,
        .depth_compare_op = rhi::CompareOp::LessOrEqual,
        .enable_blend = true,
        .push_constant_size = static_cast<u32>(sizeof(math::Mat4)),
        .debug_name = "engine_debug_draw_pipeline",
    });
    if (!pipe) {
        return std::unexpected(pipe.error());
    }
    pipeline_ = *pipe;
    return ok();
}

void DebugDraw::flush(rhi::IDevice& device, rhi::ICommandList* cmd, const math::Mat4& view_proj) {
    if (!cmd || !pipeline_.is_valid() || vertices_.empty()) {
        return;
    }

    // 与精灵、粒子一致，为两帧并行绘制轮换顶点缓冲区。
    auto& slot = slots_[next_slot_];
    next_slot_ = (next_slot_ + 1) % slots_.size();
    const auto bytes = std::as_bytes(std::span{vertices_});
    if (!slot.buffer.is_valid() || bytes.size() > slot.capacity) {
        if (slot.buffer.is_valid()) {
            device.destroy_buffer(slot.buffer);
            slot.buffer = rhi::BufferHandle::invalid();
        }
        const usize new_cap = std::max<usize>(bytes.size(), kib(16));
        auto vb = device.create_buffer({
            .size = new_cap,
            .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Vertex},
            .memory = rhi::MemoryUsage::CpuToGpu,
            .debug_name = "engine_debug_draw_vb",
        });
        if (!vb) {
            return;
        }
        slot.buffer = *vb;
        slot.capacity = new_cap;
    }

    if (!device.write_buffer(slot.buffer, bytes, 0)) {
        return;
    }

    cmd->bind_pipeline(pipeline_);
    cmd->bind_vertex_buffer(0, slot.buffer, 0);
    cmd->push_constants(pipeline_, std::as_bytes(std::span{&view_proj, 1}), 0);
    cmd->draw(static_cast<u32>(vertices_.size()));
}

void DebugDraw::shutdown(rhi::IDevice& device) {
    for (auto& slot : slots_) {
        if (slot.buffer.is_valid()) device.destroy_buffer(slot.buffer);
        slot = {};
    }
    next_slot_ = 0;
    if (pipeline_.is_valid()) {
        device.destroy_pipeline(pipeline_);
        pipeline_ = rhi::PipelineHandle::invalid();
    }
    vertices_.clear();
}

} // namespace vx::engine
