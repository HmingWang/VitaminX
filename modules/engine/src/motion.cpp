module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.rhi;

namespace vx::engine {

Status SceneRenderer::initialize_motion(rhi::IDevice& device, AssetManager& assets) {
    const auto& cfg = config_;
    if (!has_hdr_pipelines() || !has_ssao_fxaa_pipelines() || cfg.motion_vertex_shader_path.empty()) return ok();
    auto vs = assets.load_shader(cfg.motion_vertex_shader_path, rhi::ShaderStage::Vertex);
    if (!vs) return std::unexpected(vs.error());
    auto fs = assets.load_shader(cfg.motion_fragment_shader_path, rhi::ShaderStage::Fragment);
    if (!fs) return std::unexpected(fs.error());
    rhi::GraphicsPipelineDesc desc{
        .vertex_shader = *vs,
        .fragment_shader = *fs,
        .vertex_bindings = {{0, sizeof(Vertex3D), false}},
        .vertex_attributes = {{0, 0, rhi::Format::R32G32B32_Float, 0}},
        .cull_mode = cfg.enable_backface_culling ? rhi::CullMode::Back : rhi::CullMode::None,
        .color_format = rhi::Format::R16G16B16A16_Float,
        .depth_format = device.swapchain_depth_format(),
        .depth_test_enable = true,
        .depth_write_enable = false,
        .depth_compare_op = rhi::CompareOp::Equal,
        .push_constant_size = 2 * sizeof(math::Mat4),
        .bind_group_layout = {rhi::BindingType::UniformBuffer},
        .debug_name = "engine_motion",
    };
    // 仅已通过主通道深度测试的表面会写入运动矢量，包括双面材质的背面。
    auto rigid_desc = desc;
    rigid_desc.cull_mode = rhi::CullMode::None;
    auto rigid = device.create_graphics_pipeline(rigid_desc);
    if (!rigid) return std::unexpected(rigid.error());
    motion_pipeline_ = *rigid;
    auto group = device.create_bind_group({
        .bindings = {{0, rhi::BindingType::UniformBuffer, scene_ubo_, 0, sizeof(SceneUniformData)}},
        .debug_name = "motion_scene",
    });
    if (!group) return std::unexpected(group.error());
    motion_group_ = *group;
    if (!hdr_skinned_pipeline_.is_valid()) return ok();

    auto skin_vs = assets.load_shader(cfg.skinned_motion_vertex_shader_path, rhi::ShaderStage::Vertex);
    if (!skin_vs) return std::unexpected(skin_vs.error());
    desc.vertex_shader = *skin_vs;
    desc.cull_mode = rhi::CullMode::None;
    desc.vertex_bindings = {{0, sizeof(SkinnedVertex3D), false}};
    for (u32 i = 0; i < 4; ++i)
        desc.vertex_attributes.push_back({4 + i, 0, rhi::Format::R32G32B32A32_Float, 48 + 16 * i});
    desc.bind_group_layout.resize(3, rhi::BindingType::UniformBuffer);
    desc.debug_name = "engine_skinned_motion";
    auto skin = device.create_graphics_pipeline(desc);
    if (!skin) return std::unexpected(skin.error());
    skinned_motion_pipeline_ = *skin;
    return ok();
}

Status SceneRenderer::track_motion(rhi::IDevice& device, u64 entity, u32 part, MotionDraw draw,
                                   rhi::BufferHandle current, const SkinUniformData* skin) {
    auto& pose = motion_history_[{entity, part}];
    const bool valid = history_valid_ && pose.frame + 1 == temporal_frame_ && pose.mesh == draw.vertices;
    pose.frame = temporal_frame_;
    // 未移动的刚体只需相机重投影。新网格使用零矩阵通知片元着色器丢弃历史。
    if (valid && !skin && pose.model == draw.model) return ok();
    draw.previous_mvp = valid ? previous_vp_ * pose.model : math::Mat4::zero();
    pose.model = draw.model;
    pose.mesh = draw.vertices;
    if (skin) {
        if (!pose.skin) pose.skin = std::make_unique<SkinUniformData>();
        if (history_valid_) {
            auto& slot = motion_skins_[current.raw()];
            if (!slot.previous.is_valid()) {
                auto buf = device.create_buffer({
                    .size = sizeof(SkinUniformData),
                    .usage = rhi::BufferUsage::Uniform,
                    .memory = rhi::MemoryUsage::CpuToGpu,
                    .debug_name = "motion_previous_skin",
                    .per_frame_uniform = true,
                });
                if (!buf) return std::unexpected(buf.error());
                slot.previous = *buf;
            }
            if (!slot.group.is_valid()) {
                auto bg = device.create_bind_group({
                    .bindings = {
                        {0, rhi::BindingType::UniformBuffer, scene_ubo_, 0, sizeof(SceneUniformData)},
                        {1, rhi::BindingType::UniformBuffer, current, 0, sizeof(SkinUniformData)},
                        {2, rhi::BindingType::UniformBuffer, slot.previous, 0, sizeof(SkinUniformData)},
                    },
                    .debug_name = "motion_skin_pair",
                });
                if (!bg) return std::unexpected(bg.error());
                slot.group = *bg;
            }
            const auto* previous = valid ? pose.skin.get() : skin;
            if (auto status = device.write_buffer(slot.previous, std::as_bytes(std::span{previous, 1})); !status)
                return status;
            draw.group = slot.group;
        }
        *pose.skin = *skin;
    }
    if (history_valid_) motion_draws_.push_back(draw);
    return ok();
}

void SceneRenderer::draw_motion(rhi::ICommandList& cmd) const {
    const auto [w, h] = hdr_size_;
    cmd.transition_texture(motion_texture_, rhi::TextureLayout::ColorAttachment);
    cmd.transition_texture(hdr_depth_, rhi::TextureLayout::DepthStencilAttachment);
    cmd.begin_rendering({
        .render_area = {0, 0, w, h},
        .color_attachments = {{.texture = motion_texture_, .clear_color = {0, 0, 0, 0}}},
        .depth_attachment = rhi::DepthAttachment{
            .texture = hdr_depth_, .load_op = rhi::LoadOp::Load, .store_op = rhi::StoreOp::Store},
    });
    cmd.set_viewport({0, 0, static_cast<f32>(w), static_cast<f32>(h), 0, 1});
    cmd.set_scissor({0, 0, w, h});
    rhi::PipelineHandle active{};
    for (const auto& draw : motion_draws_) {
        const bool skinned = draw.group.is_valid();
        const auto pipeline = skinned ? skinned_motion_pipeline_ : motion_pipeline_;
        if (active != pipeline) {
            active = pipeline;
            cmd.bind_pipeline(active);
            if (!skinned) cmd.bind_group(active, 0, motion_group_);
        }
        if (skinned) cmd.bind_group(active, 0, draw.group);
        cmd.bind_vertex_buffer(0, draw.vertices);
        cmd.bind_index_buffer(draw.indices, 0, false);
        const std::array matrices{draw.model, draw.previous_mvp};
        cmd.push_constants(active, std::as_bytes(std::span{matrices}));
        cmd.draw_indexed(draw.count, 1, draw.offset);
    }
    cmd.end_rendering();
    cmd.transition_texture(motion_texture_, rhi::TextureLayout::ShaderReadOnly);
    cmd.transition_texture(hdr_depth_, rhi::TextureLayout::ShaderReadOnly);
}

} // namespace vx::engine
