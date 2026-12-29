module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.rhi;
import vx.ui;

namespace vx::engine {

namespace {

bool is_srgb_format(rhi::Format fmt) noexcept {
    return fmt == rhi::Format::R8G8B8A8_Srgb || fmt == rhi::Format::B8G8R8A8_Srgb;
}

rhi::Rect2D to_physical_scissor(
    const ui::Rect& clip,
    f32 scale_x,
    f32 scale_y,
    u32 fb_w,
    u32 fb_h) noexcept {
    if (clip.empty() || fb_w == 0 || fb_h == 0) {
        return {0, 0, 0, 0};
    }
    const i32 x0 = std::clamp(static_cast<i32>(std::floor(clip.x * scale_x)), 0, static_cast<i32>(fb_w));
    const i32 y0 = std::clamp(static_cast<i32>(std::floor(clip.y * scale_y)), 0, static_cast<i32>(fb_h));
    const i32 x1 = std::clamp(static_cast<i32>(std::ceil(clip.right() * scale_x)), 0, static_cast<i32>(fb_w));
    const i32 y1 = std::clamp(static_cast<i32>(std::ceil(clip.bottom() * scale_y)), 0, static_cast<i32>(fb_h));
    if (x1 <= x0 || y1 <= y0) {
        return {0, 0, 0, 0};
    }
    return {x0, y0, static_cast<u32>(x1 - x0), static_cast<u32>(y1 - y0)};
}

void release_entry(
    rhi::IDevice& device,
    rhi::TextureHandle& tex,
    rhi::BindGroupHandle& bg,
    bool owns_texture) {
    if (bg.is_valid()) {
        device.destroy_bind_group(bg);
        bg = rhi::BindGroupHandle::invalid();
    }
    if (owns_texture && tex.is_valid()) {
        device.destroy_texture(tex);
    }
    tex = rhi::TextureHandle::invalid();
}

void destroy_cached_texture(rhi::IDevice& device, rhi::TextureHandle& tex, rhi::BindGroupHandle& bg) {
    release_entry(device, tex, bg, true);
}

} // namespace

Status UiRenderer::initialize(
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

    const u32 off_uv = static_cast<u32>(sizeof(math::Vec2));
    const u32 off_col = off_uv + static_cast<u32>(sizeof(math::Vec2));

    auto pipe = device.create_graphics_pipeline({
        .vertex_shader = *vs,
        .fragment_shader = *fs,
        .vertex_bindings = {{0, static_cast<u32>(sizeof(ui::UiVertex)), false}},
        .vertex_attributes = {
            {0, 0, rhi::Format::R32G32_Float, 0},
            {1, 0, rhi::Format::R32G32_Float, off_uv},
            {2, 0, rhi::Format::R8G8B8A8_Unorm, off_col},
        },
        .topology = rhi::PrimitiveTopology::TriangleList,
        .cull_mode = rhi::CullMode::None,
        .front_face = rhi::FrontFace::CounterClockwise,
        .color_format = device.swapchain_format(),
        .depth_format = device.swapchain_depth_format(),
        .depth_test_enable = false,
        .depth_write_enable = false,
        .enable_blend = true,
        .push_constant_size = static_cast<u32>(sizeof(ImGuiPushConstants)),
        .bind_group_layout = {
            rhi::BindingType::CombinedImageSampler,
        },
        .debug_name = "engine_imgui_pipeline",
    });
    if (!pipe) {
        return std::unexpected(pipe.error());
    }
    pipeline_ = *pipe;
    return ok();
}

void UiRenderer::sync_textures(
    rhi::IDevice& device,
    AssetManager& assets,
    std::span<const ui::UiTextureOp> ops) {
    if (ops.empty()) {
        return;
    }

    device.wait_idle();

    auto create_and_upload = [&](const ui::UiTextureOp& op) -> bool {
        if (op.width == 0 || op.height == 0 || op.rgba8_pixels.empty()) {
            return false;
        }
        auto tex_res = device.create_texture({
            .width = op.width,
            .height = op.height,
            .mip_levels = 1,
            .format = rhi::Format::R8G8B8A8_Unorm,
            .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::Sampled} | rhi::TextureUsage::TransferDst,
            .debug_name = "imgui_dynamic_texture",
        });
        if (!tex_res) {
            log::warn("[UI] 创建 ImGui 动态纹理失败 (id={}): {}", op.texture_id, tex_res.error().format());
            return false;
        }
        if (auto st = device.write_texture(*tex_res, op.rgba8_pixels); !st) {
            device.destroy_texture(*tex_res);
            log::warn("[UI] 上传 ImGui 动态纹理失败 (id={}): {}", op.texture_id, st.error().format());
            return false;
        }

        const auto smp_res = assets.default_sampler();
        rhi::BindGroupHandle bg = rhi::BindGroupHandle::invalid();
        if (smp_res && smp_res->is_valid()) {
            auto bg_res = device.create_bind_group({
                .bindings = {
                    {0, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, *tex_res, *smp_res},
                },
                .debug_name = "imgui_texture_bg",
            });
            if (!bg_res) {
                device.destroy_texture(*tex_res);
                log::warn("[UI] 创建 ImGui 绑定组失败 (id={}): {}", op.texture_id, bg_res.error().format());
                return false;
            }
            bg = *bg_res;
        }

        textures_[op.texture_id] = CachedTexture{
            .width = op.width,
            .height = op.height,
            .texture = *tex_res,
            .bind_group = bg,
        };
        return true;
    };

    for (const auto& op : ops) {
        switch (op.kind) {
        case ui::UiTextureOpKind::Create: {
            if (auto it = textures_.find(op.texture_id); it != textures_.end()) {
                destroy_cached_texture(device, it->second.texture, it->second.bind_group);
                textures_.erase(it);
            }
            (void)create_and_upload(op);
            break;
        }
        case ui::UiTextureOpKind::Update: {
            auto it = textures_.find(op.texture_id);
            if (it == textures_.end()) {
                (void)create_and_upload(op);
                break;
            }
            if (it->second.width != op.width || it->second.height != op.height) {
                // ImGui 动态字体图集发生扩容：销毁旧纹理并按新尺寸重建
                destroy_cached_texture(device, it->second.texture, it->second.bind_group);
                textures_.erase(it);
                (void)create_and_upload(op);
            } else if (!op.rgba8_pixels.empty()) {
                (void)device.write_texture(it->second.texture, op.rgba8_pixels);
            }
            break;
        }
        case ui::UiTextureOpKind::Destroy: {
            if (auto it = textures_.find(op.texture_id); it != textures_.end()) {
                release_entry(device, it->second.texture, it->second.bind_group, it->second.owns_texture);
                textures_.erase(it);
            }
            break;
        }
        }
    }

    stats_.texture_count = static_cast<u32>(textures_.size());
}

Status UiRenderer::register_external_texture(
    rhi::IDevice& device,
    AssetManager& assets,
    u64 ext_id,
    rhi::TextureHandle rhi_tex) {
    if (!rhi_tex.is_valid()) {
        unregister_external_texture(device, ext_id);
        return ok();
    }
    const auto smp_res = assets.default_sampler();
    if (!smp_res || !smp_res->is_valid()) {
        return err(ErrorCode::InternalError, "无法获取默认采样器以注册外部 UI 纹理");
    }
    unregister_external_texture(device, ext_id);

    auto bg_res = device.create_bind_group({
        .bindings = {
            {0, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, rhi_tex, *smp_res},
        },
        .debug_name = "imgui_external_texture_bg",
    });
    if (!bg_res) {
        return std::unexpected(bg_res.error());
    }
    textures_[ext_id] = CachedTexture{
        .width = 0,
        .height = 0,
        .texture = rhi_tex,
        .bind_group = *bg_res,
        .owns_texture = false,
    };
    stats_.texture_count = static_cast<u32>(textures_.size());
    return ok();
}

void UiRenderer::unregister_external_texture(rhi::IDevice& device, u64 ext_id) {
    if (auto it = textures_.find(ext_id); it != textures_.end()) {
        release_entry(device, it->second.texture, it->second.bind_group, it->second.owns_texture);
        textures_.erase(it);
        stats_.texture_count = static_cast<u32>(textures_.size());
    }
}

void UiRenderer::clear() noexcept {
    vertices_.clear();
    indices_.clear();
    commands_.clear();
    stats_.draw_cmd_count = 0;
    stats_.vertex_count = 0;
    stats_.index_count = 0;
    stats_.texture_count = static_cast<u32>(textures_.size());
}

void UiRenderer::submit(const ui::UiDrawList& draw_list, math::Vec2u framebuffer_size) {
    clear();
    if (draw_list.empty() || draw_list.display_size.x <= 0.0f || draw_list.display_size.y <= 0.0f) {
        return;
    }

    const f32 l = draw_list.display_pos.x;
    const f32 t = draw_list.display_pos.y;
    const f32 r = l + draw_list.display_size.x;
    const f32 b = t + draw_list.display_size.y;
    view_proj_ = math::Mat4::ortho_rh_zo(l, r, t, b, -1.0f, 1.0f);

    const f32 sx = draw_list.framebuffer_scale.x;
    const f32 sy = draw_list.framebuffer_scale.y;

    vertices_ = draw_list.vertices;
    indices_ = draw_list.indices;
    commands_.reserve(draw_list.commands.size());

    for (const auto& dc : draw_list.commands) {
        const rhi::Rect2D scissor = to_physical_scissor(
            dc.clip_rect, sx, sy, framebuffer_size.x, framebuffer_size.y);
        if (scissor.width == 0 || scissor.height == 0 || dc.elem_count == 0) {
            continue;
        }
        commands_.push_back(SubmittedCmd{
            .scissor = scissor,
            .texture_id = dc.texture_id,
            .elem_count = dc.elem_count,
            .idx_offset = dc.idx_offset,
            .vtx_offset = dc.vtx_offset,
        });
    }

    stats_.draw_cmd_count = static_cast<u32>(commands_.size());
    stats_.vertex_count = static_cast<u32>(vertices_.size());
    stats_.index_count = static_cast<u32>(indices_.size());
    stats_.texture_count = static_cast<u32>(textures_.size());
}

void UiRenderer::flush(
    rhi::IDevice& device,
    rhi::ICommandList* cmd,
    math::Vec2u framebuffer_size) {
    if (!cmd || !pipeline_.is_valid() || commands_.empty() || vertices_.empty() || indices_.empty()) {
        return;
    }

    const usize vb_bytes = vertices_.size() * sizeof(ui::UiVertex);
    const usize ib_bytes = indices_.size() * sizeof(u32);
    const usize slot = frame_slot_;
    frame_slot_ = (frame_slot_ + 1) % kFrameSlots;

    if (!vertex_buffers_[slot].is_valid() || vb_capacity_bytes_[slot] < vb_bytes) {
        if (vertex_buffers_[slot].is_valid()) {
            device.destroy_buffer(vertex_buffers_[slot]);
        }
        const usize new_cap = std::max<usize>(vb_bytes, 64 * 1024);
        auto res = device.create_buffer({
            .size = new_cap,
            .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Vertex},
            .memory = rhi::MemoryUsage::CpuToGpu,
            .debug_name = "engine_imgui_vb",
        });
        if (!res) {
            return;
        }
        vertex_buffers_[slot] = *res;
        vb_capacity_bytes_[slot] = new_cap;
    }

    if (!index_buffers_[slot].is_valid() || ib_capacity_bytes_[slot] < ib_bytes) {
        if (index_buffers_[slot].is_valid()) {
            device.destroy_buffer(index_buffers_[slot]);
        }
        const usize new_cap = std::max<usize>(ib_bytes, 32 * 1024);
        auto res = device.create_buffer({
            .size = new_cap,
            .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Index},
            .memory = rhi::MemoryUsage::CpuToGpu,
            .debug_name = "engine_imgui_ib",
        });
        if (!res) {
            return;
        }
        index_buffers_[slot] = *res;
        ib_capacity_bytes_[slot] = new_cap;
    }

    if (!device.write_buffer(vertex_buffers_[slot], std::as_bytes(std::span{vertices_}))) {
        return;
    }
    if (!device.write_buffer(index_buffers_[slot], std::as_bytes(std::span{indices_}))) {
        return;
    }

    const ImGuiPushConstants pc{
        .view_proj = view_proj_,
        .params = {is_srgb_format(device.swapchain_format()) ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f},
    };

    cmd->bind_pipeline(pipeline_);
    cmd->push_constants(pipeline_, std::as_bytes(std::span{&pc, 1}), 0);
    cmd->bind_vertex_buffer(0, vertex_buffers_[slot], 0);
    cmd->bind_index_buffer(index_buffers_[slot], 0, false);

    u64 bound_tex = 0;
    for (const auto& dc : commands_) {
        auto it = textures_.find(dc.texture_id);
        if (it == textures_.end() || !it->second.bind_group.is_valid()) {
            continue;
        }
        if (bound_tex != dc.texture_id) {
            cmd->bind_group(pipeline_, 0, it->second.bind_group);
            bound_tex = dc.texture_id;
        }
        cmd->set_scissor(dc.scissor);
        cmd->draw_indexed(dc.elem_count, 1, dc.idx_offset, dc.vtx_offset, 0);
    }

    // 恢复全屏裁剪区域，避免影响后续绘制
    cmd->set_scissor({0, 0, framebuffer_size.x, framebuffer_size.y});
}

void UiRenderer::shutdown(rhi::IDevice& device) {
    for (auto& [id, cached] : textures_) {
        (void)id;
        release_entry(device, cached.texture, cached.bind_group, cached.owns_texture);
    }
    textures_.clear();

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
    if (pipeline_.is_valid()) {
        device.destroy_pipeline(pipeline_);
        pipeline_ = rhi::PipelineHandle::invalid();
    }
    clear();
}

} // namespace vx::engine
