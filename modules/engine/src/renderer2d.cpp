module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.rhi;

namespace vx::engine {

void Renderer2D::begin(const math::Mat4& view_proj) noexcept {
    view_proj_ = view_proj;
    clear();
    begun_ = true;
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
    begun_ = false;
}

void Renderer2D::end() {
    vertices_.clear();
    indices_.clear();
    batches_.clear();
    stats_ = {};

    if (sprites_.empty()) {
        return;
    }

    // 稳定按 (layer, texture, nearest_filter) 排序，最大化相邻同纹理同采样器精灵合并批次
    std::stable_sort(sprites_.begin(), sprites_.end(), [](const SpriteDrawDesc& a, const SpriteDrawDesc& b) {
        if (a.layer != b.layer) {
            return a.layer < b.layer;
        }
        if (a.texture.raw() != b.texture.raw()) {
            return a.texture.raw() < b.texture.raw();
        }
        return a.nearest_filter < b.nearest_filter;
    });

    vertices_.reserve(sprites_.size() * 4u);
    indices_.reserve(sprites_.size() * 6u);

    for (const auto& sp : sprites_) {
        if (batches_.empty() ||
            batches_.back().texture != sp.texture ||
            batches_.back().nearest_filter != sp.nearest_filter) {
            batches_.push_back(Batch{
                .texture = sp.texture,
                .nearest_filter = sp.nearest_filter,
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
    TextureAssetHandle tex_handle,
    bool nearest_filter) {
    TextureAssetHandle resolved = tex_handle;
    if (!resolved.is_valid() || !assets.get_texture(resolved)) {
        auto white = assets.white_texture();
        if (!white) {
            return std::unexpected(white.error());
        }
        resolved = *white;
    }

    const GpuTexture* gpu_tex = assets.get_texture(resolved);
    if (!gpu_tex) {
        return err(ErrorCode::NotFound, "Renderer2D 无法解析纹理资产");
    }

    const BindGroupKey key{resolved.raw(), nearest_filter};
    if (auto it = bind_group_cache_.find(key); it != bind_group_cache_.end()) {
        if (it->second.rhi_texture == gpu_tex->texture && it->second.group.is_valid()) {
            return it->second.group;
        }
        // 热重载更换了底层纹理句柄时销毁旧 BindGroup 并重建
        if (it->second.group.is_valid()) {
            device.destroy_bind_group(it->second.group);
        }
        bind_group_cache_.erase(it);
    }

    auto smp = nearest_filter ? assets.nearest_sampler() : assets.default_sampler();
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
        .debug_name = nearest_filter ? "engine_sprite2d_nearest_bg" : "engine_sprite2d_bg",
    });
    if (!bg) {
        return std::unexpected(bg.error());
    }
    bind_group_cache_.emplace(key, CachedBindGroup{gpu_tex->texture, *bg});
    return *bg;
}

void Renderer2D::flush(rhi::IDevice& device, AssetManager& assets, rhi::ICommandList* cmd) {
    if (!cmd || !pipeline_.is_valid() || batches_.empty() || vertices_.empty() || indices_.empty()) {
        return;
    }

    const usize slot = frame_slot_;
    frame_slot_ = (frame_slot_ + 1) % kFrameSlots;
    auto& vb_handle = vertex_buffers_[slot];
    auto& ib_handle = index_buffers_[slot];
    auto& vb_cap = vb_capacity_bytes_[slot];
    auto& ib_cap = ib_capacity_bytes_[slot];

    const auto vb_bytes = std::as_bytes(std::span{vertices_});
    if (!vb_handle.is_valid() || vb_bytes.size() > vb_cap) {
        if (vb_handle.is_valid()) {
            device.wait_idle();
            device.destroy_buffer(vb_handle);
            vb_handle = rhi::BufferHandle::invalid();
        }
        const usize new_cap = std::max<usize>(vb_bytes.size(), kib(32));
        auto vb = device.create_buffer({
            .size = new_cap,
            .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Vertex},
            .memory = rhi::MemoryUsage::CpuToGpu,
            .debug_name = "engine_sprite2d_vb",
        });
        if (!vb) {
            return;
        }
        vb_handle = *vb;
        vb_cap = new_cap;
    }

    const auto ib_bytes = std::as_bytes(std::span{indices_});
    if (!ib_handle.is_valid() || ib_bytes.size() > ib_cap) {
        if (ib_handle.is_valid()) {
            device.wait_idle();
            device.destroy_buffer(ib_handle);
            ib_handle = rhi::BufferHandle::invalid();
        }
        const usize new_cap = std::max<usize>(ib_bytes.size(), kib(16));
        auto ib = device.create_buffer({
            .size = new_cap,
            .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Index},
            .memory = rhi::MemoryUsage::CpuToGpu,
            .debug_name = "engine_sprite2d_ib",
        });
        if (!ib) {
            return;
        }
        ib_handle = *ib;
        ib_cap = new_cap;
    }

    if (!device.write_buffer(vb_handle, vb_bytes, 0) ||
        !device.write_buffer(ib_handle, ib_bytes, 0)) {
        return;
    }

    cmd->bind_pipeline(pipeline_);
    cmd->bind_vertex_buffer(0, vb_handle, 0);
    cmd->bind_index_buffer(ib_handle, 0, false);
    cmd->push_constants(pipeline_, std::as_bytes(std::span{&view_proj_, 1}), 0);

    for (const auto& batch : batches_) {
        auto bg = get_or_create_bind_group(device, assets, batch.texture, batch.nearest_filter);
        if (!bg) {
            continue;
        }
        cmd->bind_group(pipeline_, 0, *bg);
        cmd->draw_indexed(batch.index_count, 1, batch.index_offset, 0, 0);
    }
}

void Renderer2D::shutdown(rhi::IDevice& device) {
    for (const auto& [key, entry] : bind_group_cache_) {
        (void)key;
        if (entry.group.is_valid()) {
            device.destroy_bind_group(entry.group);
        }
    }
    bind_group_cache_.clear();

    for (usize i = 0; i < kFrameSlots; ++i) {
        if (index_buffers_[i].is_valid()) {
            device.destroy_buffer(index_buffers_[i]);
            index_buffers_[i] = rhi::BufferHandle::invalid();
            ib_capacity_bytes_[i] = 0;
        }
        if (vertex_buffers_[i].is_valid()) {
            device.destroy_buffer(vertex_buffers_[i]);
            vertex_buffers_[i] = rhi::BufferHandle::invalid();
            vb_capacity_bytes_[i] = 0;
        }
    }
    frame_slot_ = 0;
    if (pipeline_.is_valid()) {
        device.destroy_pipeline(pipeline_);
        pipeline_ = rhi::PipelineHandle::invalid();
    }
    clear();
}

} // namespace vx::engine
