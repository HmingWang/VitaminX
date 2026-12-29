module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.rhi;

namespace vx::engine {

void Renderer2D::begin(const math::Mat4& view_proj) noexcept {
    view_proj_ = view_proj;
    clear();
}

void Renderer2D::draw_sprite(const SpriteDrawDesc& desc) {
    sprites_.push_back(desc);
}

void Renderer2D::draw_quad(math::Vec2 position, math::Vec2 size, math::Color color, i32 layer) {
    draw_sprite({
        .position = position,
        .size = size,
        .tint = color,
        .texture = TextureAssetHandle::invalid(),
        .layer = layer,
    });
}

void Renderer2D::clear() noexcept {
    sprites_.clear();
    vertices_.clear();
    indices_.clear();
    batches_.clear();
    stats_ = {};
}

void Renderer2D::end() {
    vertices_.clear();
    indices_.clear();
    batches_.clear();
    stats_ = {};

    if (sprites_.empty()) {
        return;
    }

    // 稳定按 (layer, texture) 排序，最大化相邻同纹理精灵合并批次
    std::stable_sort(sprites_.begin(), sprites_.end(), [](const SpriteDrawDesc& a, const SpriteDrawDesc& b) {
        if (a.layer != b.layer) {
            return a.layer < b.layer;
        }
        return a.texture.raw() < b.texture.raw();
    });

    vertices_.reserve(sprites_.size() * 4u);
    indices_.reserve(sprites_.size() * 6u);

    for (const auto& sp : sprites_) {
        if (batches_.empty() || batches_.back().texture != sp.texture) {
            batches_.push_back(Batch{
                .texture = sp.texture,
                .index_offset = static_cast<u32>(indices_.size()),
                .index_count = 0,
            });
        }

        const f32 x0 = -sp.pivot.x * sp.size.x;
        const f32 y0 = -sp.pivot.y * sp.size.y;
        const f32 x1 = x0 + sp.size.x;
        const f32 y1 = y0 + sp.size.y;

        const f32 c = std::cos(sp.rotation_rad);
        const f32 s = std::sin(sp.rotation_rad);
        const auto xform = [&](f32 lx, f32 ly) -> math::Vec2 {
            return {
                sp.position.x + lx * c - ly * s,
                sp.position.y + lx * s + ly * c,
            };
        };

        const auto base = static_cast<u32>(vertices_.size());
        vertices_.push_back({xform(x0, y0), {sp.uv_min.x, sp.uv_min.y}, sp.tint});
        vertices_.push_back({xform(x1, y0), {sp.uv_max.x, sp.uv_min.y}, sp.tint});
        vertices_.push_back({xform(x1, y1), {sp.uv_max.x, sp.uv_max.y}, sp.tint});
        vertices_.push_back({xform(x0, y1), {sp.uv_min.x, sp.uv_max.y}, sp.tint});

        indices_.push_back(base + 0u);
        indices_.push_back(base + 1u);
        indices_.push_back(base + 2u);
        indices_.push_back(base + 0u);
        indices_.push_back(base + 2u);
        indices_.push_back(base + 3u);

        batches_.back().index_count += 6u;
    }

    stats_.sprite_count = static_cast<u32>(sprites_.size());
    stats_.batch_count = static_cast<u32>(batches_.size());
    stats_.vertex_count = static_cast<u32>(vertices_.size());
    stats_.index_count = static_cast<u32>(indices_.size());
}

Status Renderer2D::initialize(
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
        .vertex_bindings = {{0, static_cast<u32>(sizeof(SpriteVertex)), false}},
        .vertex_attributes = {
            {0, 0, rhi::Format::R32G32_Float, 0},
            {1, 0, rhi::Format::R32G32_Float, static_cast<u32>(sizeof(math::Vec2))},
            {2, 0, rhi::Format::R32G32B32A32_Float, static_cast<u32>(sizeof(math::Vec2) * 2)},
        },
        .topology = rhi::PrimitiveTopology::TriangleList,
        .cull_mode = rhi::CullMode::None,
        .front_face = rhi::FrontFace::CounterClockwise,
        .color_format = device.swapchain_format(),
        .depth_format = device.swapchain_depth_format(),
        .depth_test_enable = false,
        .depth_write_enable = false,
        .enable_blend = true,
        .push_constant_size = static_cast<u32>(sizeof(math::Mat4)),
        .bind_group_layout = {
            rhi::BindingType::CombinedImageSampler,
        },
        .debug_name = "engine_renderer2d_pipeline",
    });
    if (!pipe) {
        return std::unexpected(pipe.error());
    }
    pipeline_ = *pipe;
    return ok();
}

Result<rhi::BindGroupHandle> Renderer2D::get_or_create_bind_group(
    rhi::IDevice& device,
    AssetManager& assets,
    TextureAssetHandle tex_handle) {
    TextureAssetHandle resolved = tex_handle;
    if (!resolved.is_valid() || !assets.get_texture(resolved)) {
        auto white = assets.white_texture();
        if (!white) {
            return std::unexpected(white.error());
        }
        resolved = *white;
    }

    if (const auto it = bind_group_cache_.find(resolved.raw()); it != bind_group_cache_.end()) {
        return it->second;
    }

    const GpuTexture* gpu_tex = assets.get_texture(resolved);
    if (!gpu_tex) {
        return err(ErrorCode::NotFound, "Renderer2D 无法解析纹理资产");
    }
    auto smp = assets.default_sampler();
    if (!smp) {
        return std::unexpected(smp.error());
    }

    auto bg = device.create_bind_group({
        .bindings = {
            {
                .binding = 0,
                .type = rhi::BindingType::CombinedImageSampler,
                .texture = gpu_tex->texture,
                .sampler = *smp,
            },
        },
        .debug_name = "engine_sprite2d_bg",
    });
    if (!bg) {
        return std::unexpected(bg.error());
    }
    bind_group_cache_.emplace(resolved.raw(), *bg);
    return *bg;
}

void Renderer2D::flush(rhi::IDevice& device, AssetManager& assets, rhi::ICommandList* cmd) {
    if (!cmd || !pipeline_.is_valid() || batches_.empty() || vertices_.empty() || indices_.empty()) {
        return;
    }

    const auto vb_bytes = std::as_bytes(std::span{vertices_});
    if (!vertex_buffer_.is_valid() || vb_bytes.size() > vb_capacity_bytes_) {
        if (vertex_buffer_.is_valid()) {
            device.destroy_buffer(vertex_buffer_);
            vertex_buffer_ = rhi::BufferHandle::invalid();
        }
        const usize new_cap = std::max<usize>(vb_bytes.size(), kib(16));
        auto vb = device.create_buffer({
            .size = new_cap,
            .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Vertex},
            .memory = rhi::MemoryUsage::CpuToGpu,
            .debug_name = "engine_sprite2d_vb",
        });
        if (!vb) {
            return;
        }
        vertex_buffer_ = *vb;
        vb_capacity_bytes_ = new_cap;
    }

    const auto ib_bytes = std::as_bytes(std::span{indices_});
    if (!index_buffer_.is_valid() || ib_bytes.size() > ib_capacity_bytes_) {
        if (index_buffer_.is_valid()) {
            device.destroy_buffer(index_buffer_);
            index_buffer_ = rhi::BufferHandle::invalid();
        }
        const usize new_cap = std::max<usize>(ib_bytes.size(), kib(8));
        auto ib = device.create_buffer({
            .size = new_cap,
            .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Index},
            .memory = rhi::MemoryUsage::CpuToGpu,
            .debug_name = "engine_sprite2d_ib",
        });
        if (!ib) {
            return;
        }
        index_buffer_ = *ib;
        ib_capacity_bytes_ = new_cap;
    }

    if (!device.write_buffer(vertex_buffer_, vb_bytes, 0) ||
        !device.write_buffer(index_buffer_, ib_bytes, 0)) {
        return;
    }

    cmd->bind_pipeline(pipeline_);
    cmd->bind_vertex_buffer(0, vertex_buffer_, 0);
    cmd->bind_index_buffer(index_buffer_, 0, false);
    cmd->push_constants(pipeline_, std::as_bytes(std::span{&view_proj_, 1}), 0);

    for (const auto& batch : batches_) {
        auto bg = get_or_create_bind_group(device, assets, batch.texture);
        if (!bg) {
            continue;
        }
        cmd->bind_group(pipeline_, 0, *bg);
        cmd->draw_indexed(batch.index_count, 1, batch.index_offset, 0, 0);
    }
}

void Renderer2D::shutdown(rhi::IDevice& device) {
    for (const auto& [key, bg] : bind_group_cache_) {
        (void)key;
        if (bg.is_valid()) {
            device.destroy_bind_group(bg);
        }
    }
    bind_group_cache_.clear();

    if (index_buffer_.is_valid()) {
        device.destroy_buffer(index_buffer_);
        index_buffer_ = rhi::BufferHandle::invalid();
        ib_capacity_bytes_ = 0;
    }
    if (vertex_buffer_.is_valid()) {
        device.destroy_buffer(vertex_buffer_);
        vertex_buffer_ = rhi::BufferHandle::invalid();
        vb_capacity_bytes_ = 0;
    }
    if (pipeline_.is_valid()) {
        device.destroy_pipeline(pipeline_);
        pipeline_ = rhi::PipelineHandle::invalid();
    }
    clear();
}

} // namespace vx::engine
