module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.ecs;
import vx.rhi;

namespace vx::engine {

namespace {

struct DrawItem {
    const GpuMesh* mesh{nullptr};
    TextureAssetHandle albedo{TextureAssetHandle::invalid()};
    TextureAssetHandle normal{TextureAssetHandle::invalid()};
    TextureAssetHandle mr{TextureAssetHandle::invalid()};
    TextureAssetHandle emissive{TextureAssetHandle::invalid()};
    f32 normal_scale{1.0f};
    math::Mat4 model{math::Mat4::identity()};
    math::Color base_color{math::Color::white()};
    MaterialParams material{};
    f32 view_depth{0.0f};
};

struct SkinnedDrawItem {
    AnimatorComponent* anim{nullptr};
    math::Mat4 model{math::Mat4::identity()};
};

void safe_destroy_tex(rhi::IDevice& dev, rhi::TextureHandle& h) {
    if (h.is_valid()) {
        dev.destroy_texture(h);
        h = rhi::TextureHandle::invalid();
    }
}

void safe_destroy_bg(rhi::IDevice& dev, rhi::BindGroupHandle& h) {
    if (h.is_valid()) {
        dev.destroy_bind_group(h);
        h = rhi::BindGroupHandle::invalid();
    }
}

void safe_destroy_pipe(rhi::IDevice& dev, rhi::PipelineHandle& h) {
    if (h.is_valid()) {
        dev.destroy_pipeline(h);
        h = rhi::PipelineHandle::invalid();
    }
}

} // namespace

Status SceneRenderer::initialize(
    rhi::IDevice& device,
    AssetManager& assets,
    const SceneRendererConfig& config) {
    shutdown(device);
    config_ = config;

    if (!config_.debug_vertex_shader_path.empty() && !config_.debug_fragment_shader_path.empty()) {
        if (auto st = debug_draw_.initialize(
                device, assets, config_.debug_vertex_shader_path, config_.debug_fragment_shader_path);
            !st) {
            shutdown(device);
            return st;
        }
    }
    if (!config_.sprite_vertex_shader_path.empty() && !config_.sprite_fragment_shader_path.empty()) {
        if (auto st = renderer2d_.initialize(
                device, assets, config_.sprite_vertex_shader_path, config_.sprite_fragment_shader_path);
            !st) {
            shutdown(device);
            return st;
        }
    }
    if (!config_.ui_vertex_shader_path.empty() && !config_.ui_fragment_shader_path.empty()) {
        if (auto st = ui_renderer_.initialize(
                device, assets, config_.ui_vertex_shader_path, config_.ui_fragment_shader_path);
            !st) {
            shutdown(device);
            return st;
        }
    }

    if (config_.vertex_shader_path.empty() || config_.fragment_shader_path.empty()) {
        return ok();
    }

    // 1. 创建 384B 场景 UBO
    auto ubo_res = device.create_buffer({
        .size = sizeof(SceneUniformData),
        .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Uniform},
        .memory = rhi::MemoryUsage::CpuToGpu,
        .debug_name = "engine_scene_ubo",
    });
    if (!ubo_res) {
        shutdown(device);
        return std::unexpected(ubo_res.error());
    }
    scene_ubo_ = *ubo_res;

    // 2. 创建骨骼调色板 UBO (4096B)
    auto skin_ubo_res = device.create_buffer({
        .size = sizeof(SkinUniformData),
        .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Uniform},
        .memory = rhi::MemoryUsage::CpuToGpu,
        .debug_name = "engine_skin_ubo",
    });
    if (skin_ubo_res) {
        skin_ubo_ = *skin_ubo_res;
    }

    // 3. 创建离屏方向光 D32_Float 阴影贴图与采样器
    const u32 shadow_size = std::max<u32>(config_.shadow_map_size, 64u);
    auto shadow_tex_res = device.create_texture({
        .width = shadow_size,
        .height = shadow_size,
        .mip_levels = 1,
        .format = rhi::Format::D32_Float,
        .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::DepthStencilAttachment} |
                 rhi::TextureUsage::Sampled,
        .debug_name = "engine_shadow_map",
    });
    if (!shadow_tex_res) {
        shutdown(device);
        return std::unexpected(shadow_tex_res.error());
    }
    shadow_texture_ = *shadow_tex_res;

    auto shadow_smp_res = device.create_sampler({
        .min_filter = rhi::FilterMode::Linear,
        .mag_filter = rhi::FilterMode::Linear,
        .address_u = rhi::AddressMode::ClampToBorder,
        .address_v = rhi::AddressMode::ClampToBorder,
        .address_w = rhi::AddressMode::ClampToBorder,
        .debug_name = "engine_shadow_sampler",
    });
    if (!shadow_smp_res) {
        shutdown(device);
        return std::unexpected(shadow_smp_res.error());
    }
    shadow_sampler_ = *shadow_smp_res;

    auto post_smp_res = device.create_sampler({
        .min_filter = rhi::FilterMode::Linear,
        .mag_filter = rhi::FilterMode::Linear,
        .address_u = rhi::AddressMode::ClampToEdge,
        .address_v = rhi::AddressMode::ClampToEdge,
        .address_w = rhi::AddressMode::ClampToEdge,
        .debug_name = "engine_post_sampler",
    });
    if (post_smp_res) {
        post_sampler_ = *post_smp_res;
    }

    // 4. 创建纯深度阴影管线
    if (config_.enable_shadows && !config_.shadow_vertex_shader_path.empty()) {
        auto svs = assets.load_shader(config_.shadow_vertex_shader_path, rhi::ShaderStage::Vertex);
        if (!svs) {
            shutdown(device);
            return std::unexpected(svs.error());
        }
        auto spipe = device.create_graphics_pipeline({
            .vertex_shader = *svs,
            .fragment_shader = rhi::ShaderHandle::invalid(),
            .vertex_bindings = {{0, static_cast<u32>(sizeof(Vertex3D)), false}},
            .vertex_attributes = {{0, 0, rhi::Format::R32G32B32_Float, 0}},
            .topology = rhi::PrimitiveTopology::TriangleList,
            .cull_mode = rhi::CullMode::Back,
            .front_face = rhi::FrontFace::CounterClockwise,
            .color_format = rhi::Format::Undefined,
            .depth_format = rhi::Format::D32_Float,
            .depth_test_enable = true,
            .depth_write_enable = true,
            .depth_compare_op = rhi::CompareOp::Less,
            .depth_bias_enable = true,
            .depth_bias_constant = 1.25f,
            .depth_bias_slope = 1.75f,
            .enable_blend = false,
            .push_constant_size = static_cast<u32>(sizeof(ShadowPushConstants)),
            .debug_name = "engine_shadow_pipeline",
        });
        if (!spipe) {
            shutdown(device);
            return std::unexpected(spipe.error());
        }
        shadow_pipeline_ = *spipe;
    }

    // 5. 加载 PBR 着色器并构建前向管线（Set 0: 0=UBO, 1=albedo, 2=shadow, 3=normal, 4=mr, 5=emissive）
    auto vs = assets.load_shader(config_.vertex_shader_path, rhi::ShaderStage::Vertex);
    if (!vs) {
        shutdown(device);
        return std::unexpected(vs.error());
    }
    auto fs = assets.load_shader(config_.fragment_shader_path, rhi::ShaderStage::Fragment);
    if (!fs) {
        shutdown(device);
        return std::unexpected(fs.error());
    }

    auto make_pbr_desc = [&](rhi::Format color_fmt, std::string_view name) {
        return rhi::GraphicsPipelineDesc{
            .vertex_shader = *vs,
            .fragment_shader = *fs,
            .vertex_bindings = {{0, static_cast<u32>(sizeof(Vertex3D)), false}},
            .vertex_attributes = {
                {0, 0, rhi::Format::R32G32B32_Float, 0},
                {1, 0, rhi::Format::R32G32B32_Float, static_cast<u32>(sizeof(math::Vec3))},
                {2, 0, rhi::Format::R32G32B32A32_Float, static_cast<u32>(sizeof(math::Vec3) * 2)},
                {3, 0, rhi::Format::R32G32_Float, static_cast<u32>(sizeof(math::Vec3) * 2 + sizeof(math::Color))},
            },
            .topology = rhi::PrimitiveTopology::TriangleList,
            .cull_mode = config_.enable_backface_culling ? rhi::CullMode::Back : rhi::CullMode::None,
            .front_face = rhi::FrontFace::CounterClockwise,
            .color_format = color_fmt,
            .depth_format = device.swapchain_depth_format(),
            .depth_test_enable = true,
            .depth_write_enable = true,
            .depth_compare_op = rhi::CompareOp::Less,
            .enable_blend = false,
            .push_constant_size = static_cast<u32>(sizeof(DrawPushConstants)),
            .bind_group_layout = {
                rhi::BindingType::UniformBuffer,
                rhi::BindingType::CombinedImageSampler,
                rhi::BindingType::CombinedImageSampler,
                rhi::BindingType::CombinedImageSampler,
                rhi::BindingType::CombinedImageSampler,
                rhi::BindingType::CombinedImageSampler,
            },
            .debug_name = std::string{name},
        };
    };

    auto pipe_res = device.create_graphics_pipeline(make_pbr_desc(device.swapchain_format(), "engine_pbr_pipeline"));
    if (!pipe_res) {
        shutdown(device);
        return std::unexpected(pipe_res.error());
    }
    pipeline_ = *pipe_res;

    // 6. 按需初始化 HDR / Bloom / ACES / Skybox 管线
    const bool want_post = !config_.fullscreen_vertex_shader_path.empty() &&
                           !config_.post_bright_fragment_shader_path.empty() &&
                           !config_.post_blur_fragment_shader_path.empty() &&
                           !config_.post_tonemap_fragment_shader_path.empty();
    if (want_post) {
        auto hdr_p = device.create_graphics_pipeline(
            make_pbr_desc(rhi::Format::R16G16B16A16_Float, "engine_hdr_pbr_pipeline"));
        auto fvs = assets.load_shader(config_.fullscreen_vertex_shader_path, rhi::ShaderStage::Vertex);
        auto b_fs = assets.load_shader(config_.post_bright_fragment_shader_path, rhi::ShaderStage::Fragment);
        auto bl_fs = assets.load_shader(config_.post_blur_fragment_shader_path, rhi::ShaderStage::Fragment);
        auto tm_fs = assets.load_shader(config_.post_tonemap_fragment_shader_path, rhi::ShaderStage::Fragment);
        if (hdr_p && fvs && b_fs && bl_fs && tm_fs) {
            hdr_mesh_pipeline_ = *hdr_p;
            auto bp = device.create_graphics_pipeline({
                .vertex_shader = *fvs,
                .fragment_shader = *b_fs,
                .topology = rhi::PrimitiveTopology::TriangleList,
                .cull_mode = rhi::CullMode::None,
                .color_format = rhi::Format::R16G16B16A16_Float,
                .depth_format = rhi::Format::Undefined,
                .push_constant_size = static_cast<u32>(sizeof(math::Vec4)),
                .bind_group_layout = {rhi::BindingType::CombinedImageSampler},
                .debug_name = "engine_bloom_bright_pipeline",
            });
            auto blp = device.create_graphics_pipeline({
                .vertex_shader = *fvs,
                .fragment_shader = *bl_fs,
                .topology = rhi::PrimitiveTopology::TriangleList,
                .cull_mode = rhi::CullMode::None,
                .color_format = rhi::Format::R16G16B16A16_Float,
                .depth_format = rhi::Format::Undefined,
                .push_constant_size = static_cast<u32>(sizeof(math::Vec4)),
                .bind_group_layout = {rhi::BindingType::CombinedImageSampler},
                .debug_name = "engine_bloom_blur_pipeline",
            });
            auto tmp = device.create_graphics_pipeline({
                .vertex_shader = *fvs,
                .fragment_shader = *tm_fs,
                .topology = rhi::PrimitiveTopology::TriangleList,
                .cull_mode = rhi::CullMode::None,
                .color_format = device.swapchain_format(),
                .depth_format = device.swapchain_depth_format(),
                .depth_test_enable = false,
                .depth_write_enable = false,
                .push_constant_size = static_cast<u32>(sizeof(math::Vec4)),
                .bind_group_layout = {
                    rhi::BindingType::CombinedImageSampler,
                    rhi::BindingType::CombinedImageSampler,
                },
                .debug_name = "engine_tonemap_pipeline",
            });
            if (bp && blp && tmp) {
                bright_pipeline_ = *bp;
                blur_pipeline_ = *blp;
                tonemap_pipeline_ = *tmp;
            }
        }
    }

    // 7. 按需初始化程序化天空盒管线
    const rhi::Format scene_color_fmt =
        has_hdr_pipelines() ? rhi::Format::R16G16B16A16_Float : device.swapchain_format();
    if (!config_.skybox_vertex_shader_path.empty() && !config_.skybox_fragment_shader_path.empty()) {
        auto svs = assets.load_shader(config_.skybox_vertex_shader_path, rhi::ShaderStage::Vertex);
        auto sfs = assets.load_shader(config_.skybox_fragment_shader_path, rhi::ShaderStage::Fragment);
        if (svs && sfs) {
            auto sky = device.create_graphics_pipeline({
                .vertex_shader = *svs,
                .fragment_shader = *sfs,
                .topology = rhi::PrimitiveTopology::TriangleList,
                .cull_mode = rhi::CullMode::None,
                .color_format = scene_color_fmt,
                .depth_format = device.swapchain_depth_format(),
                .depth_test_enable = true,
                .depth_write_enable = false,
                .depth_compare_op = rhi::CompareOp::LessOrEqual,
                .push_constant_size = static_cast<u32>(sizeof(SkyboxPushConstants)),
                .debug_name = "engine_skybox_pipeline",
            });
            if (sky) {
                skybox_pipeline_ = *sky;
            }
        }
    }

    // 8. 按需初始化 64 骨骼蒙皮 PBR 管线（Set 0 binding 0..6）
    if (!config_.skinned_vertex_shader_path.empty() && skin_ubo_.is_valid()) {
        auto skvs = assets.load_shader(config_.skinned_vertex_shader_path, rhi::ShaderStage::Vertex);
        auto white_res = assets.white_texture();
        auto norm_res = assets.flat_normal_texture();
        auto smp_res = assets.default_sampler();
        if (skvs && white_res && norm_res && smp_res) {
            auto skp = device.create_graphics_pipeline({
                .vertex_shader = *skvs,
                .fragment_shader = *fs,
                .vertex_bindings = {{0, static_cast<u32>(sizeof(SkinnedVertex3D)), false}},
                .vertex_attributes = {
                    {0, 0, rhi::Format::R32G32B32_Float, 0},
                    {1, 0, rhi::Format::R32G32B32_Float, 12},
                    {2, 0, rhi::Format::R32G32B32A32_Float, 24},
                    {3, 0, rhi::Format::R32G32_Float, 40},
                    {4, 0, rhi::Format::R32G32B32A32_Float, 48},
                    {5, 0, rhi::Format::R32G32B32A32_Float, 64},
                },
                .topology = rhi::PrimitiveTopology::TriangleList,
                .cull_mode = rhi::CullMode::None,
                .front_face = rhi::FrontFace::CounterClockwise,
                .color_format = scene_color_fmt,
                .depth_format = device.swapchain_depth_format(),
                .depth_test_enable = true,
                .depth_write_enable = true,
                .depth_compare_op = rhi::CompareOp::Less,
                .push_constant_size = static_cast<u32>(sizeof(DrawPushConstants)),
                .bind_group_layout = {
                    rhi::BindingType::UniformBuffer,
                    rhi::BindingType::CombinedImageSampler,
                    rhi::BindingType::CombinedImageSampler,
                    rhi::BindingType::CombinedImageSampler,
                    rhi::BindingType::CombinedImageSampler,
                    rhi::BindingType::CombinedImageSampler,
                    rhi::BindingType::UniformBuffer,
                },
                .debug_name = "engine_skinned_pbr_pipeline",
            });
            const auto* wt = assets.get_texture(*white_res);
            const auto* nt = assets.get_texture(*norm_res);
            if (skp && wt && nt) {
                skinned_pipeline_ = *skp;
                auto sbg = device.create_bind_group({
                    .bindings = {
                        {0, rhi::BindingType::UniformBuffer, scene_ubo_, 0, sizeof(SceneUniformData)},
                        {1, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, wt->texture, *smp_res},
                        {2, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, shadow_texture_, shadow_sampler_},
                        {3, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, nt->texture, *smp_res},
                        {4, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, wt->texture, *smp_res},
                        {5, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, wt->texture, *smp_res},
                        {6, rhi::BindingType::UniformBuffer, skin_ubo_, 0, sizeof(SkinUniformData)},
                    },
                    .debug_name = "engine_skinned_bg",
                });
                if (sbg) {
                    skin_bg_ = *sbg;
                }
            }
        }
    }

    // 9. 按需初始化 3D 广告牌粒子渲染器
    if (!config_.particle_vertex_shader_path.empty() && !config_.particle_fragment_shader_path.empty()) {
        (void)particle_renderer_.initialize(
            device,
            assets,
            config_.particle_vertex_shader_path,
            config_.particle_fragment_shader_path,
            scene_color_fmt,
            device.swapchain_depth_format());
    }

    return ok();
}

void SceneRenderer::destroy_hdr_targets(rhi::IDevice& device) {
    safe_destroy_bg(device, bg_bright_);
    safe_destroy_bg(device, bg_blur_h_);
    safe_destroy_bg(device, bg_blur_v_);
    safe_destroy_bg(device, bg_tonemap_);
    safe_destroy_tex(device, bloom_b_);
    safe_destroy_tex(device, bloom_a_);
    safe_destroy_tex(device, hdr_depth_);
    safe_destroy_tex(device, hdr_color_);
    hdr_size_ = {0, 0};
    bloom_size_ = {0, 0};
}

Status SceneRenderer::ensure_hdr_targets(
    rhi::IDevice& device,
    AssetManager&,
    u32 width,
    u32 height) {
    const u32 w = std::max<u32>(width, 64u);
    const u32 h = std::max<u32>(height, 64u);
    if (hdr_color_.is_valid() && hdr_size_.x == w && hdr_size_.y == h) {
        return ok();
    }
    device.wait_idle();
    destroy_hdr_targets(device);

    const u32 bw = std::max<u32>(w / 2u, 16u);
    const u32 bh = std::max<u32>(h / 2u, 16u);

    auto hc = device.create_texture({
        .width = w,
        .height = h,
        .format = rhi::Format::R16G16B16A16_Float,
        .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::ColorAttachment} | rhi::TextureUsage::Sampled,
        .debug_name = "hdr_scene_color",
    });
    if (!hc) return std::unexpected(hc.error());

    auto hd = device.create_texture({
        .width = w,
        .height = h,
        .format = device.swapchain_depth_format(),
        .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::DepthStencilAttachment},
        .debug_name = "hdr_scene_depth",
    });
    if (!hd) {
        device.destroy_texture(*hc);
        return std::unexpected(hd.error());
    }

    auto ba = device.create_texture({
        .width = bw,
        .height = bh,
        .format = rhi::Format::R16G16B16A16_Float,
        .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::ColorAttachment} | rhi::TextureUsage::Sampled,
        .debug_name = "bloom_ping",
    });
    if (!ba) {
        device.destroy_texture(*hd);
        device.destroy_texture(*hc);
        return std::unexpected(ba.error());
    }

    auto bb = device.create_texture({
        .width = bw,
        .height = bh,
        .format = rhi::Format::R16G16B16A16_Float,
        .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::ColorAttachment} | rhi::TextureUsage::Sampled,
        .debug_name = "bloom_pong",
    });
    if (!bb) {
        device.destroy_texture(*ba);
        device.destroy_texture(*hd);
        device.destroy_texture(*hc);
        return std::unexpected(bb.error());
    }

    hdr_color_ = *hc;
    hdr_depth_ = *hd;
    bloom_a_ = *ba;
    bloom_b_ = *bb;
    hdr_size_ = {w, h};
    bloom_size_ = {bw, bh};

    if (post_sampler_.is_valid()) {
        if (auto bg = device.create_bind_group({
                .bindings = {{0, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, hdr_color_, post_sampler_}},
                .debug_name = "bg_bloom_bright",
            })) bg_bright_ = *bg;
        if (auto bg = device.create_bind_group({
                .bindings = {{0, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, bloom_a_, post_sampler_}},
                .debug_name = "bg_bloom_blur_h",
            })) bg_blur_h_ = *bg;
        if (auto bg = device.create_bind_group({
                .bindings = {{0, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, bloom_b_, post_sampler_}},
                .debug_name = "bg_bloom_blur_v",
            })) bg_blur_v_ = *bg;
        if (auto bg = device.create_bind_group({
                .bindings = {
                    {0, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, hdr_color_, post_sampler_},
                    {1, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, bloom_a_, post_sampler_},
                },
                .debug_name = "bg_tonemap",
            })) bg_tonemap_ = *bg;
    }
    return ok();
}

void SceneRenderer::shutdown(rhi::IDevice& device) {
    destroy_hdr_targets(device);
    disable_viewport_target(device);
    debug_draw_.shutdown(device);
    renderer2d_.shutdown(device);
    ui_renderer_.shutdown(device);
    particle_renderer_.shutdown(device);

    for (const auto& [key, entry] : bind_group_cache_) {
        (void)key;
        if (entry.group.is_valid()) {
            device.destroy_bind_group(entry.group);
        }
    }
    bind_group_cache_.clear();
    safe_destroy_bg(device, skin_bg_);

    safe_destroy_pipe(device, tonemap_pipeline_);
    safe_destroy_pipe(device, blur_pipeline_);
    safe_destroy_pipe(device, bright_pipeline_);
    safe_destroy_pipe(device, skybox_pipeline_);
    safe_destroy_pipe(device, skinned_pipeline_);
    safe_destroy_pipe(device, hdr_mesh_pipeline_);
    safe_destroy_pipe(device, pipeline_);
    safe_destroy_pipe(device, shadow_pipeline_);

    if (post_sampler_.is_valid()) {
        device.destroy_sampler(post_sampler_);
        post_sampler_ = rhi::SamplerHandle::invalid();
    }
    if (shadow_sampler_.is_valid()) {
        device.destroy_sampler(shadow_sampler_);
        shadow_sampler_ = rhi::SamplerHandle::invalid();
    }
    safe_destroy_tex(device, shadow_texture_);

    if (skin_ubo_.is_valid()) {
        device.destroy_buffer(skin_ubo_);
        skin_ubo_ = rhi::BufferHandle::invalid();
    }
    if (scene_ubo_.is_valid()) {
        device.destroy_buffer(scene_ubo_);
        scene_ubo_ = rhi::BufferHandle::invalid();
    }
}

Result<rhi::BindGroupHandle> SceneRenderer::get_or_create_bind_group(
    rhi::IDevice& device,
    AssetManager& assets,
    TextureAssetHandle albedo_handle,
    TextureAssetHandle normal_handle,
    TextureAssetHandle mr_handle,
    TextureAssetHandle emissive_handle) {
    auto white_res = assets.white_texture();
    if (!white_res) return std::unexpected(white_res.error());
    auto norm_res = assets.flat_normal_texture();
    if (!norm_res) return std::unexpected(norm_res.error());

    auto resolve = [&](TextureAssetHandle h, TextureAssetHandle fallback) {
        return (h.is_valid() && assets.get_texture(h)) ? h : fallback;
    };

    const TextureAssetHandle a_h = resolve(albedo_handle, *white_res);
    const TextureAssetHandle n_h = resolve(normal_handle, *norm_res);
    const TextureAssetHandle m_h = resolve(mr_handle, *white_res);
    const TextureAssetHandle e_h = resolve(emissive_handle, *white_res);

    const GpuTexture* a_t = assets.get_texture(a_h);
    const GpuTexture* n_t = assets.get_texture(n_h);
    const GpuTexture* m_t = assets.get_texture(m_h);
    const GpuTexture* e_t = assets.get_texture(e_h);
    if (!a_t || !n_t || !m_t || !e_t) {
        return err(ErrorCode::NotFound, "无法解析 PBR 纹理资产用于 BindGroup");
    }

    const MaterialKey key{a_h.raw(), n_h.raw(), m_h.raw(), e_h.raw()};
    if (auto it = bind_group_cache_.find(key); it != bind_group_cache_.end()) {
        if (it->second.albedo_tex == a_t->texture &&
            it->second.normal_tex == n_t->texture &&
            it->second.mr_tex == m_t->texture &&
            it->second.emissive_tex == e_t->texture &&
            it->second.group.is_valid()) {
            return it->second.group;
        }
        safe_destroy_bg(device, it->second.group);
        bind_group_cache_.erase(it);
    }

    auto sampler_res = assets.default_sampler();
    if (!sampler_res) return std::unexpected(sampler_res.error());

    auto bg_res = device.create_bind_group({
        .bindings = {
            {0, rhi::BindingType::UniformBuffer, scene_ubo_, 0, sizeof(SceneUniformData)},
            {1, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, a_t->texture, *sampler_res},
            {2, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, shadow_texture_, shadow_sampler_},
            {3, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, n_t->texture, *sampler_res},
            {4, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, m_t->texture, *sampler_res},
            {5, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, e_t->texture, *sampler_res},
        },
        .debug_name = "engine_pbr_material_bg",
    });
    if (!bg_res) return std::unexpected(bg_res.error());
    bind_group_cache_.emplace(key, CachedBindGroup{a_t->texture, n_t->texture, m_t->texture, e_t->texture, *bg_res});
    return *bg_res;
}

Status SceneRenderer::ensure_viewport_target(
    rhi::IDevice& device,
    AssetManager& assets,
    u32 width,
    u32 height) {
    const u32 w = std::max<u32>(width, 64u);
    const u32 h = std::max<u32>(height, 64u);
    if (has_viewport_target() && offscreen_size_.x == w && offscreen_size_.y == h) {
        return ok();
    }

    device.wait_idle();
    disable_viewport_target(device);

    auto color_res = device.create_texture({
        .width = w,
        .height = h,
        .mip_levels = 1,
        .format = device.swapchain_format(),
        .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::ColorAttachment} | rhi::TextureUsage::Sampled,
        .debug_name = "editor_viewport_color",
    });
    if (!color_res) return std::unexpected(color_res.error());

    auto depth_res = device.create_texture({
        .width = w,
        .height = h,
        .mip_levels = 1,
        .format = device.swapchain_depth_format(),
        .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::DepthStencilAttachment},
        .debug_name = "editor_viewport_depth",
    });
    if (!depth_res) {
        device.destroy_texture(*color_res);
        return std::unexpected(depth_res.error());
    }

    if (auto st = ui_renderer_.register_external_texture(device, assets, kViewportTextureId, *color_res); !st) {
        device.destroy_texture(*depth_res);
        device.destroy_texture(*color_res);
        return st;
    }

    offscreen_color_ = *color_res;
    offscreen_depth_ = *depth_res;
    offscreen_size_ = {w, h};
    return ok();
}

void SceneRenderer::disable_viewport_target(rhi::IDevice& device) {
    ui_renderer_.unregister_external_texture(device, kViewportTextureId);
    safe_destroy_tex(device, offscreen_depth_);
    safe_destroy_tex(device, offscreen_color_);
    offscreen_size_ = {0, 0};
}

Result<RenderStats> SceneRenderer::render_scene(
    rhi::IDevice& device,
    AssetManager& assets,
    Scene& scene,
    rhi::ICommandList* cmd,
    math::Vec2u viewport_size) {
    RenderStats stats{};

    const bool use_offscreen = has_viewport_target();
    const math::Vec2u scene_size = use_offscreen ? offscreen_size_ : viewport_size;
    const f32 aspect = scene_size.y > 0
                           ? static_cast<f32>(scene_size.x) / static_cast<f32>(scene_size.y)
                           : 16.0f / 9.0f;

    const bool use_hdr = config_.post_process.enable_hdr && has_hdr_pipelines();
    if (use_hdr && scene_size.x > 0 && scene_size.y > 0) {
        if (auto st = ensure_hdr_targets(device, assets, scene_size.x, scene_size.y); !st) {
            return std::unexpected(st.error());
        }
    }

    // 1. 解析相机矩阵与方向光阴影矩阵
    math::Vec3 camera_pos{0.0f, 1.8f, 5.5f};
    math::Mat4 view = math::Mat4::look_at_rh(camera_pos, math::Vec3::zero(), math::Vec3::up());
    math::Mat4 proj_cull = math::Mat4::identity();
    math::Mat4 proj_draw = math::Mat4::identity();
    bool flip_y_for_vulkan = true;

    if (camera_override_.active) {
        camera_pos = camera_override_.position;
        view = camera_override_.view;
        proj_cull = camera_override_.proj_cull;
        proj_draw = camera_override_.proj_draw;
    } else {
        CameraComponent active_cam{};
        if (const auto cam_entity = scene.find_primary_camera()) {
            if (const auto* cam = scene.world().try_get<CameraComponent>(*cam_entity)) {
                active_cam = *cam;
            }
            if (const auto* tf = scene.world().try_get<TransformComponent>(*cam_entity)) {
                camera_pos = tf->world_matrix.cols[3].xyz();
                view = CameraComponent::view_matrix(tf->world_matrix);
            }
        }
        flip_y_for_vulkan = active_cam.flip_y_for_vulkan;
        proj_cull = active_cam.projection_matrix(aspect, false);
        proj_draw = active_cam.projection_matrix(aspect, true);
    }

    const math::Mat4 vp_draw = proj_draw * view;
    const math::Frustum frustum = math::Frustum::from_view_projection_zo(proj_cull * view);
    const math::Vec3 cam_right{view.cols[0].x, view.cols[1].x, view.cols[2].x};
    const math::Vec3 cam_up{view.cols[0].y, view.cols[1].y, view.cols[2].y};

    const math::Vec3 light_world = math::normalize_safe(config_.light_direction, math::Vec3::up());
    const f32 ortho_ext = std::max(config_.shadow_ortho_extent, 2.0f);
    const math::Mat4 light_view = math::Mat4::look_at_rh(
        light_world * 12.0f, math::Vec3::zero(), math::Vec3::up());
    math::Mat4 light_proj = math::Mat4::ortho_rh_zo(
        -ortho_ext, ortho_ext, -ortho_ext, ortho_ext, 0.5f, 32.0f);
    if (flip_y_for_vulkan) {
        light_proj[1].y = -light_proj[1].y;
    }
    const math::Mat4 light_vp = light_proj * light_view;

    // 2. 收集点光源并上传场景 UBO
    std::array<GpuPointLight, kMaxPointLights> gpu_lights{};
    u32 light_count = 0;
    scene.world().view<TransformComponent, PointLightComponent>().each(
        [&](TransformComponent& tf, PointLightComponent& pl) {
            if (!pl.enabled || light_count >= kMaxPointLights) {
                return;
            }
            const math::Vec3 pos = tf.world_matrix.cols[3].xyz();
            gpu_lights[light_count++] = GpuPointLight{
                .position_range = {pos.x, pos.y, pos.z, pl.range},
                .color_intensity = {pl.color.r, pl.color.g, pl.color.b, pl.intensity},
            };
        });
    stats.point_light_count = light_count;

    const bool shadows_active =
        config_.enable_shadows && shadow_texture_.is_valid() && shadow_pipeline_.is_valid();
    const u32 shadow_size = std::max<u32>(config_.shadow_map_size, 64u);

    const auto& pp = config_.post_process;
    if (scene_ubo_.is_valid()) {
        const SceneUniformData ubo{
            .view_proj = vp_draw,
            .light_view_proj = light_vp,
            .dir_light_dir_intensity = {light_world.x, light_world.y, light_world.z, config_.dir_light_intensity},
            .dir_light_color_ambient = {
                config_.dir_light_color.r,
                config_.dir_light_color.g,
                config_.dir_light_color.b,
                config_.ambient_strength,
            },
            .camera_pos_light_count = {camera_pos.x, camera_pos.y, camera_pos.z, static_cast<f32>(light_count)},
            .shadow_params = {
                config_.shadow_bias,
                1.0f / static_cast<f32>(shadow_size),
                shadows_active ? 1.0f : 0.0f,
                0.0f,
            },
            .env_params = {use_hdr ? 1.0f : 0.0f, pp.env_intensity, pp.exposure, 0.0f},
            .sky_zenith = pp.sky_zenith.to_vec4(),
            .sky_horizon = pp.sky_horizon.to_vec4(),
            .sky_ground = pp.sky_ground.to_vec4(),
            .point_lights = gpu_lights,
        };
        if (auto st = device.write_buffer(scene_ubo_, std::as_bytes(std::span{&ubo, 1}), 0); !st) {
            return std::unexpected(st.error());
        }
    }

    // 3. 收集网格、骨骼蒙皮物体与 3D 粒子
    std::vector<DrawItem> shadow_list;
    std::vector<DrawItem> draw_list;
    scene.world().view<TransformComponent, MeshRendererComponent>().each(
        [&](ecs::Entity e, TransformComponent& tf, MeshRendererComponent& mr) {
            if (!mr.visible || !mr.mesh.is_valid()) {
                return;
            }
            const GpuMesh* gpu_mesh = assets.get_mesh(mr.mesh);
            if (!gpu_mesh || gpu_mesh->index_count == 0) {
                return;
            }
            ++stats.total_renderables;

            const math::Color combined_color{
                mr.tint.r * mr.material.base_color.r,
                mr.tint.g * mr.material.base_color.g,
                mr.tint.b * mr.material.base_color.b,
                mr.tint.a * mr.material.base_color.a,
            };

            DrawItem item{
                .mesh = gpu_mesh,
                .albedo = mr.texture,
                .normal = mr.normal_texture,
                .mr = mr.mr_texture,
                .emissive = mr.emissive_texture,
                .normal_scale = mr.normal_scale,
                .model = tf.world_matrix,
                .base_color = combined_color,
                .material = mr.material,
                .view_depth = view.transform_point(tf.world_matrix.cols[3].xyz()).z,
            };
            shadow_list.push_back(item);

            if (config_.enable_frustum_culling) {
                math::Aabb local_bounds = gpu_mesh->bounds;
                if (const auto* bc = scene.world().try_get<BoundsComponent>(e); bc && bc->local_bounds.is_valid()) {
                    local_bounds = bc->local_bounds;
                }
                const math::Aabb world_bounds = local_bounds.transformed(tf.world_matrix);
                if (world_bounds.is_valid() && !frustum.intersects_aabb(world_bounds)) {
                    ++stats.culled_count;
                    return;
                }
            }
            draw_list.push_back(item);
        });

    std::sort(draw_list.begin(), draw_list.end(), [](const DrawItem& a, const DrawItem& b) {
        return a.view_depth < b.view_depth;
    });

    std::vector<SkinnedDrawItem> skinned_list;
    scene.world().view<TransformComponent, AnimatorComponent>().each(
        [&](TransformComponent& tf, AnimatorComponent& anim) {
            if (anim.asset && anim.gpu_mesh.index_count == 0) {
                if (auto res = create_gpu_skinned_mesh(device, *anim.asset)) {
                    anim.gpu_mesh = *res;
                }
            }
            if (anim.gpu_mesh.index_count > 0 && anim.gpu_mesh.vertex_buffer.is_valid()) {
                skinned_list.push_back({&anim, tf.world_matrix});
            }
        });

    particle_renderer_.clear();
    scene.world().view<ParticleEmitterComponent>().each(
        [&](const ParticleEmitterComponent& em) {
            particle_renderer_.append_emitter(em, cam_right, cam_up);
        });

    stats.visible_draw_calls = static_cast<u32>(draw_list.size());
    stats.skinned_draw_calls = static_cast<u32>(skinned_list.size());
    stats.particle_count = particle_renderer_.particle_count();
    stats.shadow_draw_calls = shadows_active ? static_cast<u32>(shadow_list.size()) : 0u;
    for (const auto& item : draw_list) {
        stats.triangle_count += item.mesh->index_count / 3u;
    }
    for (const auto& sk : skinned_list) {
        stats.triangle_count += sk.anim->gpu_mesh.index_count / 3u;
    }
    stats.debug_line_count = static_cast<u32>(debug_draw_.line_count());
    stats.sprite_count = renderer2d_.stats().sprite_count;
    stats.sprite_batch_count = renderer2d_.stats().batch_count;
    stats.ui_draw_cmd_count = ui_renderer_.stats().draw_cmd_count;
    stats.ui_vertex_count = ui_renderer_.stats().vertex_count;

    const bool is_vulkan_headless =
        (device.info().backend == rhi::BackendType::Vulkan && device.info().headless);

    // 4. 构建多 Pass RenderGraph
    Status draw_status = ok();
    rhi::RenderGraph graph;
    const auto rg_shadow = graph.create_resource("shadow_map");
    const auto rg_color = graph.create_resource("scene_color");
    const auto rg_backbuffer = graph.create_resource("backbuffer");

    graph.add_pass("shadow_map", {}, {rg_shadow}, [&](const rhi::RenderPassContext& ctx) {
        if (!ctx.cmd || !shadows_active) return;
        ctx.cmd->transition_texture(shadow_texture_, rhi::TextureLayout::DepthStencilAttachment);
        rhi::RenderingDesc spass{};
        spass.render_area = {0, 0, shadow_size, shadow_size};
        spass.depth_attachment = rhi::DepthAttachment{
            .texture = shadow_texture_,
            .load_op = rhi::LoadOp::Clear,
            .store_op = rhi::StoreOp::Store,
            .clear_depth = 1.0f,
            .clear_stencil = 0,
        };
        ctx.cmd->begin_rendering(spass);
        ctx.cmd->set_viewport({0.0f, 0.0f, static_cast<f32>(shadow_size), static_cast<f32>(shadow_size), 0.0f, 1.0f});
        ctx.cmd->set_scissor({0, 0, shadow_size, shadow_size});
        ctx.cmd->bind_pipeline(shadow_pipeline_);
        for (const auto& item : shadow_list) {
            const ShadowPushConstants spc{.light_mvp = light_vp * item.model};
            ctx.cmd->bind_vertex_buffer(0, item.mesh->vertex_buffer, 0);
            ctx.cmd->bind_index_buffer(item.mesh->index_buffer, 0, false);
            ctx.cmd->push_constants(shadow_pipeline_, std::as_bytes(std::span{&spc, 1}), 0);
            ctx.cmd->draw_indexed(item.mesh->index_count);
        }
        ctx.cmd->end_rendering();
        ctx.cmd->transition_texture(shadow_texture_, rhi::TextureLayout::ShaderReadOnly);
    });

    auto draw_scene_geometry = [&](rhi::ICommandList* c, rhi::PipelineHandle mesh_pipe) {
        std::vector<rhi::BindGroupHandle> groups;
        groups.reserve(draw_list.size());
        for (const auto& item : draw_list) {
            auto bg = get_or_create_bind_group(device, assets, item.albedo, item.normal, item.mr, item.emissive);
            if (!bg) {
                draw_status = std::unexpected(bg.error());
                return;
            }
            groups.push_back(*bg);
        }

        // 先绘制程序化物理天空盒
        if (pp.enable_skybox && skybox_pipeline_.is_valid()) {
            const auto inv_vp = vp_draw.inverse();
            if (inv_vp) {
                const SkyboxPushConstants spc{
                    .inv_view_proj = *inv_vp,
                    .sun_dir_intensity = {light_world.x, light_world.y, light_world.z, config_.dir_light_intensity},
                    .sky_zenith = pp.sky_zenith.to_vec4(),
                    .sky_horizon = pp.sky_horizon.to_vec4(),
                    .sky_ground = pp.sky_ground.to_vec4(),
                };
                c->bind_pipeline(skybox_pipeline_);
                c->push_constants(skybox_pipeline_, std::as_bytes(std::span{&spc, 1}), 0);
                c->draw(3);
            }
        }

        // 绘制静态/动态 PBR 网格
        c->bind_pipeline(mesh_pipe);
        for (usize i = 0; i < draw_list.size(); ++i) {
            const auto& item = draw_list[i];
            const DrawPushConstants pc{
                .model = item.model,
                .base_color = item.base_color.to_vec4(),
                .pbr_params = {
                    math::saturate(item.material.metallic),
                    math::clamp(item.material.roughness, 0.04f, 1.0f),
                    math::saturate(item.material.ao),
                    std::max(item.material.emissive_strength, 0.0f),
                },
                .extra_params = {item.normal_scale, 0.0f, 0.0f, 0.0f},
            };
            c->bind_group(mesh_pipe, 0, groups[i]);
            c->bind_vertex_buffer(0, item.mesh->vertex_buffer, 0);
            c->bind_index_buffer(item.mesh->index_buffer, 0, false);
            c->push_constants(mesh_pipe, std::as_bytes(std::span{&pc, 1}), 0);
            c->draw_indexed(item.mesh->index_count);
        }

        // 绘制骨骼蒙皮网格
        if (!skinned_list.empty() && skinned_pipeline_.is_valid() && skin_bg_.is_valid() && skin_ubo_.is_valid()) {
            c->bind_pipeline(skinned_pipeline_);
            c->bind_group(skinned_pipeline_, 0, skin_bg_);
            for (const auto& sk : skinned_list) {
                SkinUniformData su{};
                su.joints = sk.anim->bone_palette;
                (void)device.write_buffer(skin_ubo_, std::as_bytes(std::span{&su, 1}), 0);
                const DrawPushConstants pc{
                    .model = sk.model,
                    .base_color = sk.anim->tint.to_vec4(),
                    .pbr_params = {
                        math::saturate(sk.anim->metallic),
                        math::clamp(sk.anim->roughness, 0.04f, 1.0f),
                        1.0f,
                        std::max(sk.anim->emissive_strength, 0.0f),
                    },
                    .extra_params = {1.0f, 0.0f, 0.0f, 0.0f},
                };
                c->bind_vertex_buffer(0, sk.anim->gpu_mesh.vertex_buffer, 0);
                c->bind_index_buffer(sk.anim->gpu_mesh.index_buffer, 0, false);
                c->push_constants(skinned_pipeline_, std::as_bytes(std::span{&pc, 1}), 0);
                c->draw_indexed(sk.anim->gpu_mesh.index_count);
            }
        }

        // 绘制 3D 广告牌粒子（HDR 模式下直接叠加发光触发 Bloom）
        if (particle_renderer_.has_pipeline() && particle_renderer_.particle_count() > 0) {
            particle_renderer_.flush(device, c, vp_draw);
        }
    };

    if (use_hdr) {
        const auto rg_hdr = graph.create_resource("scene_hdr");
        const auto rg_bloom_a = graph.create_resource("bloom_extract");
        const auto rg_bloom_b = graph.create_resource("bloom_blur_h");
        const auto rg_bloom_out = graph.create_resource("bloom_blur_v");

        graph.add_pass("scene_hdr", {rg_shadow}, {rg_hdr}, [&](const rhi::RenderPassContext& ctx) {
            if (!ctx.cmd || (!use_offscreen && is_vulkan_headless) || scene_size.x == 0 || scene_size.y == 0) return;
            ctx.cmd->transition_texture(hdr_color_, rhi::TextureLayout::ColorAttachment);
            ctx.cmd->transition_texture(hdr_depth_, rhi::TextureLayout::DepthStencilAttachment);
            rhi::RenderingDesc pass{};
            pass.render_area = {0, 0, scene_size.x, scene_size.y};
            pass.color_attachments.push_back({
                .texture = hdr_color_,
                .load_op = rhi::LoadOp::Clear,
                .store_op = rhi::StoreOp::Store,
                .clear_color = config_.clear_color,
            });
            pass.depth_attachment = rhi::DepthAttachment{
                .texture = hdr_depth_,
                .load_op = rhi::LoadOp::Clear,
                .store_op = rhi::StoreOp::Store,
                .clear_depth = 1.0f,
                .clear_stencil = 0,
            };
            ctx.cmd->begin_rendering(pass);
            ctx.cmd->set_viewport({0.0f, 0.0f, static_cast<f32>(scene_size.x), static_cast<f32>(scene_size.y), 0.0f, 1.0f});
            ctx.cmd->set_scissor({0, 0, scene_size.x, scene_size.y});
            draw_scene_geometry(ctx.cmd, hdr_mesh_pipeline_);
            ctx.cmd->end_rendering();
            ctx.cmd->transition_texture(hdr_color_, rhi::TextureLayout::ShaderReadOnly);
        });

        graph.add_pass("bloom_extract", {rg_hdr}, {rg_bloom_a}, [&](const rhi::RenderPassContext& ctx) {
            if (!ctx.cmd || !pp.enable_bloom || !bg_bright_.is_valid() || (!use_offscreen && is_vulkan_headless)) return;
            ctx.cmd->transition_texture(bloom_a_, rhi::TextureLayout::ColorAttachment);
            rhi::RenderingDesc pass{};
            pass.render_area = {0, 0, bloom_size_.x, bloom_size_.y};
            pass.color_attachments.push_back({
                .texture = bloom_a_,
                .load_op = rhi::LoadOp::Clear,
                .store_op = rhi::StoreOp::Store,
                .clear_color = {0, 0, 0, 1},
            });
            ctx.cmd->begin_rendering(pass);
            ctx.cmd->set_viewport({0.0f, 0.0f, static_cast<f32>(bloom_size_.x), static_cast<f32>(bloom_size_.y), 0.0f, 1.0f});
            ctx.cmd->set_scissor({0, 0, bloom_size_.x, bloom_size_.y});
            const math::Vec4 params{pp.bloom_threshold, pp.bloom_knee, 0.0f, 0.0f};
            ctx.cmd->bind_pipeline(bright_pipeline_);
            ctx.cmd->bind_group(bright_pipeline_, 0, bg_bright_);
            ctx.cmd->push_constants(bright_pipeline_, std::as_bytes(std::span{&params, 1}), 0);
            ctx.cmd->draw(3);
            ctx.cmd->end_rendering();
            ctx.cmd->transition_texture(bloom_a_, rhi::TextureLayout::ShaderReadOnly);
        });

        graph.add_pass("bloom_blur_h", {rg_bloom_a}, {rg_bloom_b}, [&](const rhi::RenderPassContext& ctx) {
            if (!ctx.cmd || !pp.enable_bloom || !bg_blur_h_.is_valid() || (!use_offscreen && is_vulkan_headless)) return;
            ctx.cmd->transition_texture(bloom_b_, rhi::TextureLayout::ColorAttachment);
            rhi::RenderingDesc pass{};
            pass.render_area = {0, 0, bloom_size_.x, bloom_size_.y};
            pass.color_attachments.push_back({
                .texture = bloom_b_,
                .load_op = rhi::LoadOp::DontCare,
                .store_op = rhi::StoreOp::Store,
            });
            ctx.cmd->begin_rendering(pass);
            ctx.cmd->set_viewport({0.0f, 0.0f, static_cast<f32>(bloom_size_.x), static_cast<f32>(bloom_size_.y), 0.0f, 1.0f});
            ctx.cmd->set_scissor({0, 0, bloom_size_.x, bloom_size_.y});
            const math::Vec4 step{1.0f / static_cast<f32>(bloom_size_.x), 0.0f, 0.0f, 0.0f};
            ctx.cmd->bind_pipeline(blur_pipeline_);
            ctx.cmd->bind_group(blur_pipeline_, 0, bg_blur_h_);
            ctx.cmd->push_constants(blur_pipeline_, std::as_bytes(std::span{&step, 1}), 0);
            ctx.cmd->draw(3);
            ctx.cmd->end_rendering();
            ctx.cmd->transition_texture(bloom_b_, rhi::TextureLayout::ShaderReadOnly);
        });

        graph.add_pass("bloom_blur_v", {rg_bloom_b}, {rg_bloom_out}, [&](const rhi::RenderPassContext& ctx) {
            if (!ctx.cmd || !pp.enable_bloom || !bg_blur_v_.is_valid() || (!use_offscreen && is_vulkan_headless)) return;
            ctx.cmd->transition_texture(bloom_a_, rhi::TextureLayout::ColorAttachment);
            rhi::RenderingDesc pass{};
            pass.render_area = {0, 0, bloom_size_.x, bloom_size_.y};
            pass.color_attachments.push_back({
                .texture = bloom_a_,
                .load_op = rhi::LoadOp::DontCare,
                .store_op = rhi::StoreOp::Store,
            });
            ctx.cmd->begin_rendering(pass);
            ctx.cmd->set_viewport({0.0f, 0.0f, static_cast<f32>(bloom_size_.x), static_cast<f32>(bloom_size_.y), 0.0f, 1.0f});
            ctx.cmd->set_scissor({0, 0, bloom_size_.x, bloom_size_.y});
            const math::Vec4 step{0.0f, 1.0f / static_cast<f32>(bloom_size_.y), 0.0f, 0.0f};
            ctx.cmd->bind_pipeline(blur_pipeline_);
            ctx.cmd->bind_group(blur_pipeline_, 0, bg_blur_v_);
            ctx.cmd->push_constants(blur_pipeline_, std::as_bytes(std::span{&step, 1}), 0);
            ctx.cmd->draw(3);
            ctx.cmd->end_rendering();
            ctx.cmd->transition_texture(bloom_a_, rhi::TextureLayout::ShaderReadOnly);
        });

        graph.add_pass("tonemap", {rg_hdr, rg_bloom_out}, {rg_color}, [&](const rhi::RenderPassContext& ctx) {
            if (!ctx.cmd || !bg_tonemap_.is_valid() || (!use_offscreen && is_vulkan_headless)) return;
            if (use_offscreen) {
                ctx.cmd->transition_texture(offscreen_color_, rhi::TextureLayout::ColorAttachment);
            }
            rhi::RenderingDesc pass{};
            pass.render_area = {0, 0, scene_size.x, scene_size.y};
            pass.color_attachments.push_back({
                .texture = use_offscreen ? offscreen_color_ : rhi::TextureHandle::invalid(),
                .load_op = rhi::LoadOp::Clear,
                .store_op = rhi::StoreOp::Store,
                .clear_color = {0.0f, 0.0f, 0.0f, 1.0f},
            });
            pass.depth_attachment = rhi::DepthAttachment{
                .texture = use_offscreen ? hdr_depth_ : rhi::TextureHandle::invalid(),
                .load_op = rhi::LoadOp::Load,
                .store_op = rhi::StoreOp::DontCare,
            };
            ctx.cmd->begin_rendering(pass);
            ctx.cmd->set_viewport({0.0f, 0.0f, static_cast<f32>(scene_size.x), static_cast<f32>(scene_size.y), 0.0f, 1.0f});
            ctx.cmd->set_scissor({0, 0, scene_size.x, scene_size.y});
            const math::Vec4 params{pp.exposure, pp.bloom_intensity, pp.enable_bloom ? 1.0f : 0.0f, 0.0f};
            ctx.cmd->bind_pipeline(tonemap_pipeline_);
            ctx.cmd->bind_group(tonemap_pipeline_, 0, bg_tonemap_);
            ctx.cmd->push_constants(tonemap_pipeline_, std::as_bytes(std::span{&params, 1}), 0);
            ctx.cmd->draw(3);
            if (use_offscreen && debug_draw_.has_pipeline() && debug_draw_.line_count() > 0) {
                debug_draw_.flush(device, ctx.cmd, vp_draw);
            }
            ctx.cmd->end_rendering();
            if (use_offscreen) {
                ctx.cmd->transition_texture(offscreen_color_, rhi::TextureLayout::ShaderReadOnly);
            }
        });
    } else {
        graph.add_pass("scene_main", {rg_shadow}, {rg_color}, [&](const rhi::RenderPassContext& ctx) {
            if (!ctx.cmd || !pipeline_.is_valid() || (!use_offscreen && is_vulkan_headless) || scene_size.x == 0 || scene_size.y == 0) {
                return;
            }
            if (use_offscreen) {
                ctx.cmd->transition_texture(offscreen_color_, rhi::TextureLayout::ColorAttachment);
                ctx.cmd->transition_texture(offscreen_depth_, rhi::TextureLayout::DepthStencilAttachment);
            }
            rhi::RenderingDesc pass{};
            pass.render_area = {0, 0, scene_size.x, scene_size.y};
            pass.color_attachments.push_back({
                .texture = use_offscreen ? offscreen_color_ : rhi::TextureHandle::invalid(),
                .load_op = rhi::LoadOp::Clear,
                .store_op = rhi::StoreOp::Store,
                .clear_color = config_.clear_color,
            });
            pass.depth_attachment = rhi::DepthAttachment{
                .texture = use_offscreen ? offscreen_depth_ : rhi::TextureHandle::invalid(),
                .load_op = rhi::LoadOp::Clear,
                .store_op = rhi::StoreOp::Store,
                .clear_depth = 1.0f,
                .clear_stencil = 0,
            };
            ctx.cmd->begin_rendering(pass);
            ctx.cmd->set_viewport({0.0f, 0.0f, static_cast<f32>(scene_size.x), static_cast<f32>(scene_size.y), 0.0f, 1.0f});
            ctx.cmd->set_scissor({0, 0, scene_size.x, scene_size.y});
            draw_scene_geometry(ctx.cmd, pipeline_);
            if (use_offscreen && debug_draw_.has_pipeline() && debug_draw_.line_count() > 0) {
                debug_draw_.flush(device, ctx.cmd, vp_draw);
            }
            ctx.cmd->end_rendering();
            if (use_offscreen) {
                ctx.cmd->transition_texture(offscreen_color_, rhi::TextureLayout::ShaderReadOnly);
            }
        });
    }

    graph.add_pass("overlay", {rg_color}, {rg_backbuffer}, [&](const rhi::RenderPassContext& ctx) {
        const bool has_debug = !use_offscreen && debug_draw_.has_pipeline() && debug_draw_.line_count() > 0;
        const bool has_sprites = renderer2d_.has_pipeline() && renderer2d_.stats().sprite_count > 0;
        const bool has_ui = ui_renderer_.has_pipeline() && ui_renderer_.stats().draw_cmd_count > 0;
        if (!ctx.cmd || is_vulkan_headless || viewport_size.x == 0 || viewport_size.y == 0) {
            return;
        }
        if (!use_offscreen && !has_debug && !has_sprites && !has_ui) {
            return;
        }
        rhi::RenderingDesc pass{};
        pass.render_area = {0, 0, viewport_size.x, viewport_size.y};
        pass.color_attachments.push_back({
            .load_op = use_offscreen ? rhi::LoadOp::Clear : rhi::LoadOp::Load,
            .store_op = rhi::StoreOp::Store,
            .clear_color = {0.05f, 0.06f, 0.09f, 1.0f},
        });
        pass.depth_attachment = rhi::DepthAttachment{
            .load_op = use_offscreen ? rhi::LoadOp::Clear : rhi::LoadOp::Load,
            .store_op = rhi::StoreOp::DontCare,
        };
        ctx.cmd->begin_rendering(pass);
        ctx.cmd->set_viewport({0.0f, 0.0f, static_cast<f32>(viewport_size.x), static_cast<f32>(viewport_size.y), 0.0f, 1.0f});
        ctx.cmd->set_scissor({0, 0, viewport_size.x, viewport_size.y});
        if (has_debug) debug_draw_.flush(device, ctx.cmd, vp_draw);
        if (has_sprites) renderer2d_.flush(device, assets, ctx.cmd);
        if (has_ui) ui_renderer_.flush(device, ctx.cmd, viewport_size);
        ctx.cmd->end_rendering();
    });
    graph.mark_output(rg_backbuffer);

    auto compiled = graph.compile();
    if (!compiled) {
        return std::unexpected(compiled.error());
    }
    stats.executed_passes = std::move(*compiled);

    const auto exec_res = graph.execute(cmd);
    debug_draw_.clear();
    renderer2d_.clear();
    ui_renderer_.clear();
    particle_renderer_.clear();

    if (!exec_res) {
        return std::unexpected(exec_res.error());
    }
    if (!draw_status) {
        return std::unexpected(draw_status.error());
    }
    return stats;
}

} // namespace vx::engine
