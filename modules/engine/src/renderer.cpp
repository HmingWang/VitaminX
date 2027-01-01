module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.ecs;
import vx.rhi;

namespace vx::engine {

namespace {

struct ResolveParams {
    math::Vec4 light;
    math::Vec4 effects;
    math::Vec4 lens;
    math::Vec4 water;
    math::Mat4 previous;
};
static_assert(sizeof(ResolveParams) == 128);

struct DrawItem {
    u64 entity{};
    const GpuMesh* mesh{nullptr};
    u32 lod_indices{};
    u32 instance_count{1};
    TextureAssetHandle albedo{TextureAssetHandle::invalid()};
    TextureAssetHandle normal{TextureAssetHandle::invalid()};
    TextureAssetHandle mr{TextureAssetHandle::invalid()};
    TextureAssetHandle emissive{TextureAssetHandle::invalid()};
    f32 normal_scale{1.0f};
    math::Mat4 model{math::Mat4::identity()};
    math::Color base_color{math::Color::white()};
    MaterialParams material{};
    f32 view_depth{0.0f};
    bool layered{false};
};

constexpr f32 shading_model_to_extra_w(SurfaceShadingModel sm) noexcept {
    switch (sm) {
        case SurfaceShadingModel::Skin: return -4.0f;
        case SurfaceShadingModel::Hair: return -5.0f;
        case SurfaceShadingModel::Eye:   return -6.0f;
        case SurfaceShadingModel::Cloth: return -7.0f;
        case SurfaceShadingModel::Standard:
        default: return 0.0f;
    }
}

struct SkinnedDrawItem {
    u64 entity{};
    AnimatorComponent* anim{nullptr};
    math::Mat4 model{math::Mat4::identity()};
};

struct WaterDrawItem {
    DrawItem draw{};
    WaterVolumeComponent volume{};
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

Result<rhi::TextureHandle> create_rgba16f_texture(
    rhi::IDevice& device,
    const HdrImageData& img,
    std::string_view debug_name) {
    if (!img.is_valid()) {
        return err(ErrorCode::InvalidArgument, "HDR 纹理数据无效");
    }
    const auto half_data = pack_hdr_to_rgba16f(img);
    auto tex_res = device.create_texture({
        .width = img.width,
        .height = img.height,
        .mip_levels = 1,
        .format = rhi::Format::R16G16B16A16_Float,
        .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::Sampled} | rhi::TextureUsage::TransferDst,
        .debug_name = std::string{debug_name},
    });
    if (!tex_res) return std::unexpected(tex_res.error());
    if (auto st = device.write_texture(*tex_res, std::as_bytes(std::span{half_data})); !st) {
        device.destroy_texture(*tex_res);
        return std::unexpected(st.error());
    }
    return *tex_res;
}

} // namespace

void apply_default_shader_paths(SceneRendererConfig& config, std::string_view prefix) {
    std::string base{prefix};
    while (!base.empty() && base.back() == '/') {
        base.pop_back();
    }
    auto join = [&](std::string_view filename) {
        std::string p;
        p.reserve(base.size() + 1 + filename.size());
        p.append(base);
        p.push_back('/');
        p.append(filename);
        return p;
    };
    config.vertex_shader_path = join("mesh3d.vert.spv");
    config.fragment_shader_path = join("mesh3d.frag.spv");
    config.skinned_vertex_shader_path = join("skinned_mesh3d.vert.spv");
    config.motion_vertex_shader_path = join("motion.vert.spv");
    config.skinned_motion_vertex_shader_path = join("skinned_motion.vert.spv");
    config.motion_fragment_shader_path = join("motion.frag.spv");
    config.shadow_vertex_shader_path = join("shadow_depth.vert.spv");
    config.debug_vertex_shader_path = join("debug_line.vert.spv");
    config.debug_fragment_shader_path = join("debug_line.frag.spv");
    config.sprite_vertex_shader_path = join("sprite2d.vert.spv");
    config.sprite_fragment_shader_path = join("sprite2d.frag.spv");
    config.ui_vertex_shader_path = join("imgui.vert.spv");
    config.ui_fragment_shader_path = join("imgui.frag.spv");
    config.skybox_vertex_shader_path = join("skybox.vert.spv");
    config.skybox_fragment_shader_path = join("skybox.frag.spv");
    config.fullscreen_vertex_shader_path = join("fullscreen.vert.spv");
    config.post_bright_fragment_shader_path = join("post_bright.frag.spv");
    config.post_blur_fragment_shader_path = join("post_blur.frag.spv");
    config.post_ssao_fragment_shader_path = join("post_ssao.frag.spv");
    config.post_ssao_blur_fragment_shader_path = join("post_ssao_blur.frag.spv");
    config.post_tonemap_fragment_shader_path = join("post_tonemap.frag.spv");
    config.post_fxaa_fragment_shader_path = join("post_fxaa.frag.spv");
    config.particle_vertex_shader_path = join("particle.vert.spv");
    config.particle_fragment_shader_path = join("particle.frag.spv");
    config.water_vertex_shader_path = join("water.vert.spv");
    config.water_fragment_shader_path = join("water.frag.spv");
}

Status SceneRenderer::initialize(
    rhi::IDevice& device,
    AssetManager& assets,
    const SceneRendererConfig& config) {
    shutdown(device);
    config_ = config;
    cached_assets_ = &assets;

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

    // 1. 创建 592B 场景 UBO & 160B SSAO UBO & 4096B 骨骼 UBO
    auto ubo_res = device.create_buffer({
        .size = sizeof(SceneUniformData),
        .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Uniform},
        .memory = rhi::MemoryUsage::CpuToGpu,
        .debug_name = "engine_scene_ubo",
        .per_frame_uniform = true,
    });
    if (!ubo_res) {
        shutdown(device);
        return std::unexpected(ubo_res.error());
    }
    scene_ubo_ = *ubo_res;

    if (auto ssao_ubo_res = device.create_buffer({
            .size = sizeof(SsaoUniformData),
            .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Uniform},
            .memory = rhi::MemoryUsage::CpuToGpu,
            .debug_name = "engine_ssao_ubo",
            .per_frame_uniform = true,
        })) {
        ssao_ubo_ = *ssao_ubo_res;
    }

    if (auto skin_ubo_res = ensure_skin_ubo_slot(device, 0); !skin_ubo_res.is_valid()) {
        log::warn("[Renderer] 创建骨骼 UBO 槽位 0 失败");
    }

    // 2. 创建 3 级联 CSM 阴影图集 (shadow_size * 3) x shadow_size
    const u32 shadow_size = std::max<u32>(config_.shadow_map_size, 64u);
    auto shadow_tex_res = device.create_texture({
        .width = shadow_size * static_cast<u32>(kMaxShadowCascades),
        .height = shadow_size,
        .mip_levels = 1,
        .format = rhi::Format::D32_Float,
        .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::DepthStencilAttachment} |
                 rhi::TextureUsage::Sampled,
        .debug_name = "engine_csm_shadow_atlas",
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
    if (post_smp_res) post_sampler_ = *post_smp_res;

    if (auto ismp = device.create_sampler({
            .min_filter = rhi::FilterMode::Linear,
            .mag_filter = rhi::FilterMode::Linear,
            .address_u = rhi::AddressMode::Repeat,
            .address_v = rhi::AddressMode::ClampToEdge,
            .address_w = rhi::AddressMode::ClampToEdge,
            .debug_name = "engine_ibl_sampler",
        })) ibl_sampler_ = *ismp;

    if (auto bsmp = device.create_sampler({
            .min_filter = rhi::FilterMode::Linear,
            .mag_filter = rhi::FilterMode::Linear,
            .address_u = rhi::AddressMode::ClampToEdge,
            .address_v = rhi::AddressMode::ClampToEdge,
            .address_w = rhi::AddressMode::ClampToEdge,
            .debug_name = "engine_ibl_brdf_sampler",
        })) ibl_brdf_sampler_ = *bsmp;

    // 3. 烘焙默认程序化物理天空 Split-Sum IBL 纹理集
    if (auto st = rebuild_procedural_ibl(device); !st) {
        log::warn("[Renderer] 默认 IBL 烘焙失败，将回退解析天空半球: {}", st.error().format());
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

    // 5. 加载 PBR 着色器并构建前向管线（Set 0: 0=UBO, 1=albedo, 2=shadow, 3=normal, 4=mr, 5=emissive, 6=irr, 7=prefilter, 8=brdf）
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
                {4, 0, rhi::Format::R32G32B32A32_Float, static_cast<u32>(sizeof(math::Vec3) * 2 + sizeof(math::Color) + sizeof(math::Vec2))},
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
    auto make_double_sided = [&](rhi::Format format) {
        auto desc = make_pbr_desc(format, "engine_double_sided_pbr");
        desc.cull_mode = rhi::CullMode::None;
        return device.create_graphics_pipeline(desc);
    };
    if (auto ds = make_double_sided(device.swapchain_format())) double_sided_pipeline_ = *ds;

    // 每个实例读取一个根部，叶片按顶点编号展开。
    auto make_grass_pipeline = [&](rhi::Format format) {
        auto desc = make_pbr_desc(format, "engine_grass_instances");
        desc.vertex_bindings[0].per_instance = true;
        desc.cull_mode = rhi::CullMode::None;
        return device.create_graphics_pipeline(desc);
    };
    if (auto gp = make_grass_pipeline(device.swapchain_format())) grass_pipeline_ = *gp;

    // 双面 Alpha 混合半透明 PBR 管线（不写深度，供水面俯视与水下仰望共用）
    auto make_transparent_desc = [&](rhi::Format color_fmt, std::string_view name) {
        auto desc = make_pbr_desc(color_fmt, name);
        desc.cull_mode = rhi::CullMode::None;
        desc.depth_write_enable = false;
        desc.enable_blend = true;
        // 后处理用场景透明度识别水面，发片等透明材质只混合颜色。
        desc.blend_mode = rhi::BlendMode::AlphaKeepDestination;
        return desc;
    };
    if (auto tp_res = device.create_graphics_pipeline(
            make_transparent_desc(device.swapchain_format(), "engine_transparent_pbr_pipeline"))) {
        transparent_pipeline_ = *tp_res;
    }

    // 动态水体着色器管线（共享 Set 0 布局，使用 128B WaterPushConstants，双面 Alpha 混合不写深度）
    if (!config_.water_vertex_shader_path.empty() && !config_.water_fragment_shader_path.empty()) {
        auto wvs = assets.load_shader(config_.water_vertex_shader_path, rhi::ShaderStage::Vertex);
        auto wfs = assets.load_shader(config_.water_fragment_shader_path, rhi::ShaderStage::Fragment);
        if (wvs && wfs) {
            auto make_water_desc = [&](rhi::Format color_fmt, std::string_view name) {
                auto desc = make_transparent_desc(color_fmt, name);
                desc.blend_mode = rhi::BlendMode::Alpha;
                desc.vertex_shader = *wvs;
                desc.fragment_shader = *wfs;
                desc.push_constant_size = static_cast<u32>(sizeof(WaterPushConstants));
                return desc;
            };
            if (auto wp = device.create_graphics_pipeline(
                    make_water_desc(device.swapchain_format(), "engine_water_pipeline"))) {
                water_pipeline_ = *wp;
            }
            if (auto hwp = device.create_graphics_pipeline(
                    make_water_desc(rhi::Format::R16G16B16A16_Float, "engine_hdr_water_pipeline"))) {
                hdr_water_pipeline_ = *hwp;
            }
        }
    }

    // 6. 初始化 HDR / Bloom / SSAO / Tonemap / FXAA 管线
    const bool want_post = !config_.fullscreen_vertex_shader_path.empty() &&
                           !config_.post_bright_fragment_shader_path.empty() &&
                           !config_.post_blur_fragment_shader_path.empty() &&
                           !config_.post_tonemap_fragment_shader_path.empty();
    if (want_post) {
        auto hdr_p = device.create_graphics_pipeline(
            make_pbr_desc(rhi::Format::R16G16B16A16_Float, "engine_hdr_pbr_pipeline"));
        if (auto hdr_tp = device.create_graphics_pipeline(
                make_transparent_desc(rhi::Format::R16G16B16A16_Float, "engine_hdr_transparent_pbr_pipeline"))) {
            hdr_transparent_pipeline_ = *hdr_tp;
        }
        auto fvs = assets.load_shader(config_.fullscreen_vertex_shader_path, rhi::ShaderStage::Vertex);
        auto b_fs = assets.load_shader(config_.post_bright_fragment_shader_path, rhi::ShaderStage::Fragment);
        auto bl_fs = assets.load_shader(config_.post_blur_fragment_shader_path, rhi::ShaderStage::Fragment);
        auto tm_fs = assets.load_shader(config_.post_tonemap_fragment_shader_path, rhi::ShaderStage::Fragment);
        if (hdr_p && fvs && b_fs && bl_fs && tm_fs) {
            hdr_mesh_pipeline_ = *hdr_p;
            if (auto ds = make_double_sided(rhi::Format::R16G16B16A16_Float)) hdr_double_sided_pipeline_ = *ds;
            if (auto gp = make_grass_pipeline(rhi::Format::R16G16B16A16_Float)) hdr_grass_pipeline_ = *gp;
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
            if (bp && blp) {
                bright_pipeline_ = *bp;
                blur_pipeline_ = *blp;
            }

            // 按需创建 SSAO + 双边滤波 + FXAA 管线
            bool ssao_fxaa_ok = false;
            if (!config_.post_ssao_fragment_shader_path.empty() &&
                !config_.post_ssao_blur_fragment_shader_path.empty() &&
                !config_.post_fxaa_fragment_shader_path.empty()) {
                auto ssao_fs = assets.load_shader(config_.post_ssao_fragment_shader_path, rhi::ShaderStage::Fragment);
                auto ssao_bl_fs = assets.load_shader(config_.post_ssao_blur_fragment_shader_path, rhi::ShaderStage::Fragment);
                auto fxaa_fs = assets.load_shader(config_.post_fxaa_fragment_shader_path, rhi::ShaderStage::Fragment);
                if (ssao_fs && ssao_bl_fs && fxaa_fs) {
                    auto sp = device.create_graphics_pipeline({
                        .vertex_shader = *fvs,
                        .fragment_shader = *ssao_fs,
                        .topology = rhi::PrimitiveTopology::TriangleList,
                        .cull_mode = rhi::CullMode::None,
                        .color_format = rhi::Format::R8G8B8A8_Unorm,
                        .depth_format = rhi::Format::Undefined,
                        .bind_group_layout = {
                            rhi::BindingType::CombinedImageSampler,
                            rhi::BindingType::UniformBuffer,
                        },
                        .debug_name = "engine_ssao_pipeline",
                    });
                    auto sbp = device.create_graphics_pipeline({
                        .vertex_shader = *fvs,
                        .fragment_shader = *ssao_bl_fs,
                        .topology = rhi::PrimitiveTopology::TriangleList,
                        .cull_mode = rhi::CullMode::None,
                        .color_format = rhi::Format::R8G8B8A8_Unorm,
                        .depth_format = rhi::Format::Undefined,
                        .push_constant_size = static_cast<u32>(sizeof(math::Vec4)),
                        .bind_group_layout = {
                            rhi::BindingType::CombinedImageSampler,
                            rhi::BindingType::CombinedImageSampler,
                        },
                        .debug_name = "engine_ssao_blur_pipeline",
                    });
                    auto fp = device.create_graphics_pipeline({
                        .vertex_shader = *fvs,
                        .fragment_shader = *fxaa_fs,
                        .topology = rhi::PrimitiveTopology::TriangleList,
                        .cull_mode = rhi::CullMode::None,
                        .color_format = device.swapchain_format(),
                        .depth_format = device.swapchain_depth_format(),
                        .depth_test_enable = false,
                        .depth_write_enable = false,
                        .push_constant_size = static_cast<u32>(sizeof(math::Vec4) * 2),
                        .bind_group_layout = {rhi::BindingType::CombinedImageSampler},
                        .debug_name = "engine_fxaa_pipeline",
                    });
                    if (sp && sbp && fp) {
                        ssao_pipeline_ = *sp;
                        ssao_blur_pipeline_ = *sbp;
                        fxaa_pipeline_ = *fp;
                        ssao_fxaa_ok = true;
                    }
                }
            }

            // Tonemap 管线（结合 HDR + Bloom + SSAO + Depth，输出至 LDR 缓冲供 FXAA 采样）
            auto tmp = device.create_graphics_pipeline({
                .vertex_shader = *fvs,
                .fragment_shader = *tm_fs,
                .topology = rhi::PrimitiveTopology::TriangleList,
                .cull_mode = rhi::CullMode::None,
                .color_format = ssao_fxaa_ok ? rhi::Format::R16G16B16A16_Float : device.swapchain_format(),
                .depth_format = ssao_fxaa_ok ? rhi::Format::Undefined : device.swapchain_depth_format(),
                .depth_test_enable = false,
                .depth_write_enable = false,
                .push_constant_size = static_cast<u32>(sizeof(ResolveParams)),
                .bind_group_layout = {
                    rhi::BindingType::CombinedImageSampler, rhi::BindingType::CombinedImageSampler,
                    rhi::BindingType::CombinedImageSampler, rhi::BindingType::CombinedImageSampler,
                    rhi::BindingType::CombinedImageSampler, rhi::BindingType::UniformBuffer,
                    rhi::BindingType::CombinedImageSampler, rhi::BindingType::CombinedImageSampler,
                },
                .debug_name = "engine_tonemap_pipeline",
            });
            if (tmp) {
                tonemap_pipeline_ = *tmp;
            }
        }
    }

    // 7. 初始化天空盒管线（Set 0 binding 0 = u_env_map）
    // HDR 可在运行时切换，动态渲染的管线格式必须与本帧附件一致。
    const auto create_scene_pipelines = [&](rhi::GraphicsPipelineDesc desc,
                                            rhi::PipelineHandle& ldr, rhi::PipelineHandle& hdr) {
        desc.color_format = device.swapchain_format();
        if (auto pipe = device.create_graphics_pipeline(desc)) ldr = *pipe;
        if (has_hdr_pipelines()) {
            desc.color_format = rhi::Format::R16G16B16A16_Float;
            if (auto pipe = device.create_graphics_pipeline(desc)) hdr = *pipe;
        }
    };
    if (!config_.skybox_vertex_shader_path.empty() && !config_.skybox_fragment_shader_path.empty()) {
        auto svs = assets.load_shader(config_.skybox_vertex_shader_path, rhi::ShaderStage::Vertex);
        auto sfs = assets.load_shader(config_.skybox_fragment_shader_path, rhi::ShaderStage::Fragment);
        if (svs && sfs) {
            create_scene_pipelines({
                .vertex_shader = *svs,
                .fragment_shader = *sfs,
                .topology = rhi::PrimitiveTopology::TriangleList,
                .cull_mode = rhi::CullMode::None,
                .depth_format = device.swapchain_depth_format(),
                .depth_test_enable = true,
                .depth_write_enable = false,
                .depth_compare_op = rhi::CompareOp::LessOrEqual,
                .push_constant_size = static_cast<u32>(sizeof(SkyboxPushConstants)),
                .bind_group_layout = {rhi::BindingType::CombinedImageSampler},
                .debug_name = "engine_skybox_pipeline",
            }, skybox_pipeline_, hdr_skybox_pipeline_);
        }
    }

    // 8. 初始化 256 骨骼蒙皮 PBR 管线（Set 0 binding 0..8 与 mesh3d.frag 一致，9=SkinUBO）
    if (!config_.skinned_vertex_shader_path.empty() && !skin_ubos_.empty() && skin_ubos_[0].is_valid()) {
        auto skvs = assets.load_shader(config_.skinned_vertex_shader_path, rhi::ShaderStage::Vertex);
        if (skvs) {
            rhi::GraphicsPipelineDesc sk_desc{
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
                    {6, 0, rhi::Format::R32G32B32A32_Float, 80},
                    {7, 0, rhi::Format::R32G32B32A32_Float, 96},
                    {8, 0, rhi::Format::R32G32B32A32_Float, 112},
                },
                .topology = rhi::PrimitiveTopology::TriangleList,
                .cull_mode = rhi::CullMode::None,
                .front_face = rhi::FrontFace::CounterClockwise,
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
                    rhi::BindingType::CombinedImageSampler,
                    rhi::BindingType::CombinedImageSampler,
                    rhi::BindingType::CombinedImageSampler,
                    rhi::BindingType::UniformBuffer,
                },
                .debug_name = "engine_skinned_pbr_pipeline",
            };
            create_scene_pipelines(sk_desc, skinned_pipeline_, hdr_skinned_pipeline_);

            sk_desc.depth_write_enable = false;
            sk_desc.enable_blend = true;
            sk_desc.blend_mode = rhi::BlendMode::AlphaKeepDestination;
            sk_desc.debug_name = "engine_skinned_transparent_pbr_pipeline";
            create_scene_pipelines(sk_desc, skinned_transparent_pipeline_, hdr_skinned_transparent_pipeline_);
        }
    }

    rebuild_skybox_and_skinned_bgs(device, assets);

    if (auto status = initialize_motion(device, assets); !status) {
        shutdown(device);
        return status;
    }

    // 9. 初始化 3D 广告牌粒子渲染器
    if (!config_.particle_vertex_shader_path.empty() && !config_.particle_fragment_shader_path.empty()) {
        (void)particle_renderer_.initialize(
            device,
            assets,
            config_.particle_vertex_shader_path,
            config_.particle_fragment_shader_path,
            device.swapchain_format(),
            device.swapchain_depth_format(), has_hdr_pipelines());
    }

    return ok();
}

void SceneRenderer::destroy_ibl_textures(rhi::IDevice& device) {
    safe_destroy_bg(device, bg_skybox_);
    for (const auto& [key, entry] : skinned_bg_cache_) {
        (void)key;
        if (entry.group.is_valid()) {
            device.destroy_bind_group(entry.group);
        }
    }
    skinned_bg_cache_.clear();
    for (const auto& [key, entry] : bind_group_cache_) {
        (void)key;
        if (entry.group.is_valid()) {
            device.destroy_bind_group(entry.group);
        }
    }
    bind_group_cache_.clear();
    safe_destroy_tex(device, ibl_brdf_lut_tex_);
    safe_destroy_tex(device, ibl_prefilter_tex_);
    safe_destroy_tex(device, ibl_irradiance_tex_);
    safe_destroy_tex(device, ibl_env_tex_);
}

Status SceneRenderer::upload_ibl_data(rhi::IDevice& device, const IblBakedData& baked) {
    device.wait_idle();
    destroy_ibl_textures(device);

    auto env_t = create_rgba16f_texture(device, baked.env_map, "ibl_env_hdr");
    if (!env_t) return std::unexpected(env_t.error());
    auto irr_t = create_rgba16f_texture(device, baked.irradiance_map, "ibl_irradiance");
    if (!irr_t) {
        device.destroy_texture(*env_t);
        return std::unexpected(irr_t.error());
    }
    auto pref_t = create_rgba16f_texture(device, baked.prefiltered_map, "ibl_prefilter");
    if (!pref_t) {
        device.destroy_texture(*irr_t);
        device.destroy_texture(*env_t);
        return std::unexpected(pref_t.error());
    }
    auto lut_t = create_rgba16f_texture(device, baked.brdf_lut, "ibl_brdf_lut");
    if (!lut_t) {
        device.destroy_texture(*pref_t);
        device.destroy_texture(*irr_t);
        device.destroy_texture(*env_t);
        return std::unexpected(lut_t.error());
    }

    ibl_env_tex_ = *env_t;
    ibl_irradiance_tex_ = *irr_t;
    ibl_prefilter_tex_ = *pref_t;
    ibl_brdf_lut_tex_ = *lut_t;

    if (cached_assets_ != nullptr) {
        rebuild_skybox_and_skinned_bgs(device, *cached_assets_);
    }
    return ok();
}

void SceneRenderer::rebuild_skybox_and_skinned_bgs(rhi::IDevice& device, AssetManager& assets) {
    (void)assets;
    safe_destroy_bg(device, bg_skybox_);
    for (const auto& [key, entry] : skinned_bg_cache_) {
        (void)key;
        if (entry.group.is_valid()) {
            device.destroy_bind_group(entry.group);
        }
    }
    skinned_bg_cache_.clear();

    if (ibl_env_tex_.is_valid() && ibl_sampler_.is_valid()) {
        if (auto sbg = device.create_bind_group({
                .bindings = {{0, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, ibl_env_tex_, ibl_sampler_}},
                .debug_name = "engine_skybox_bg",
            })) {
            bg_skybox_ = *sbg;
        }
    }
}

rhi::BufferHandle SceneRenderer::ensure_skin_ubo_slot(rhi::IDevice& device, usize slot_idx) {
    while (skin_ubos_.size() <= slot_idx) {
        auto res = device.create_buffer({
            .size = sizeof(SkinUniformData),
            .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Uniform},
            .memory = rhi::MemoryUsage::CpuToGpu,
            .debug_name = std::format("engine_skin_ubo_{}", skin_ubos_.size()),
            .per_frame_uniform = true,
        });
        if (!res) {
            return rhi::BufferHandle::invalid();
        }
        skin_ubos_.push_back(*res);
    }
    return skin_ubos_[slot_idx];
}

Result<rhi::BindGroupHandle> SceneRenderer::get_or_create_skinned_bind_group(
    rhi::IDevice& device,
    AssetManager& assets,
    rhi::BufferHandle skin_ubo,
    TextureAssetHandle albedo_handle,
    TextureAssetHandle normal_handle,
    TextureAssetHandle mr_handle,
    TextureAssetHandle emissive_handle) {
    auto white_res = assets.white_texture();
    if (!white_res) return std::unexpected(white_res.error());
    auto norm_res = assets.flat_normal_texture();
    if (!norm_res) return std::unexpected(norm_res.error());
    auto smp_res = assets.default_sampler();
    if (!smp_res) return std::unexpected(smp_res.error());

    const auto* wt = assets.get_texture(*white_res);
    const auto* nt = assets.get_texture(*norm_res);
    if (!wt || !nt) return err(ErrorCode::InternalError, "默认兜底纹理无效");

    auto resolve = [&](TextureAssetHandle h, TextureAssetHandle fallback) {
        return (h.is_valid() && assets.get_texture(h)) ? h : fallback;
    };
    const TextureAssetHandle eff_albedo = resolve(albedo_handle, *white_res);
    const TextureAssetHandle eff_normal = resolve(normal_handle, *norm_res);
    const TextureAssetHandle eff_mr = resolve(mr_handle, *white_res);
    const TextureAssetHandle eff_emissive = resolve(emissive_handle, *white_res);

    const auto* at = assets.get_texture(eff_albedo);
    const auto* nmt = assets.get_texture(eff_normal);
    const auto* mrt = assets.get_texture(eff_mr);
    const auto* emt = assets.get_texture(eff_emissive);
    if (!at || !nmt || !mrt || !emt) return err(ErrorCode::InternalError, "蒙皮材质纹理无效");

    const SkinnedBgKey key{skin_ubo.raw(), eff_albedo.raw(), eff_normal.raw(), eff_mr.raw(), eff_emissive.raw()};
    if (const auto it = skinned_bg_cache_.find(key); it != skinned_bg_cache_.end()) {
        if (it->second.albedo_tex == at->texture &&
            it->second.normal_tex == nmt->texture &&
            it->second.mr_tex == mrt->texture &&
            it->second.emissive_tex == emt->texture &&
            it->second.group.is_valid()) {
            return it->second.group;
        }
        if (it->second.group.is_valid()) {
            device.destroy_bind_group(it->second.group);
        }
        skinned_bg_cache_.erase(it);
    }

    const rhi::TextureHandle irr_tex = ibl_irradiance_tex_.is_valid() ? ibl_irradiance_tex_ : wt->texture;
    const rhi::TextureHandle pref_tex = ibl_prefilter_tex_.is_valid() ? ibl_prefilter_tex_ : wt->texture;
    const rhi::TextureHandle brdf_tex = ibl_brdf_lut_tex_.is_valid() ? ibl_brdf_lut_tex_ : wt->texture;
    const rhi::SamplerHandle irr_smp = ibl_sampler_.is_valid() ? ibl_sampler_ : *smp_res;
    const rhi::SamplerHandle brdf_smp = ibl_brdf_sampler_.is_valid() ? ibl_brdf_sampler_ : *smp_res;

    auto bg_res = device.create_bind_group({
        .bindings = {
            {0, rhi::BindingType::UniformBuffer, scene_ubo_, 0, sizeof(SceneUniformData)},
            {1, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, at->texture, *smp_res},
            {2, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, shadow_texture_, shadow_sampler_},
            {3, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, nmt->texture, *smp_res},
            {4, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, mrt->texture, *smp_res},
            {5, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, emt->texture, *smp_res},
            {6, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, irr_tex, irr_smp},
            {7, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, pref_tex, irr_smp},
            {8, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, brdf_tex, brdf_smp},
            {9, rhi::BindingType::UniformBuffer, skin_ubo, 0, sizeof(SkinUniformData)},
        },
        .debug_name = "engine_skinned_bg",
    });
    if (!bg_res) return std::unexpected(bg_res.error());
    skinned_bg_cache_.emplace(key, CachedSkinnedBindGroup{at->texture, nmt->texture, mrt->texture, emt->texture, *bg_res});
    return *bg_res;
}

Status SceneRenderer::rebuild_procedural_ibl(rhi::IDevice& device) {
    const auto& pp = config_.post_process;
    const HdrImageData sky = make_procedural_sky_hdr(
        128, 64,
        config_.light_direction,
        config_.dir_light_intensity,
        pp.sky_zenith,
        pp.sky_horizon,
        pp.sky_ground);
    const IblBakedData baked = bake_ibl_from_hdr(sky);
    active_hdr_path_.clear();
    return upload_ibl_data(device, baked);
}

Status SceneRenderer::load_environment_hdr(
    rhi::IDevice& device,
    const io::VirtualFileSystem& vfs,
    std::string_view virtual_path) {
    auto bytes_res = vfs.read_bytes(virtual_path);
    if (!bytes_res) return std::unexpected(bytes_res.error());
    auto hdr_res = decode_hdr(*bytes_res);
    if (!hdr_res) return std::unexpected(hdr_res.error());

    const IblBakedData baked = bake_ibl_from_hdr(*hdr_res);
    if (auto st = upload_ibl_data(device, baked); !st) {
        return st;
    }
    active_hdr_path_.assign(virtual_path);
    config_.post_process.use_hdr_skybox = true;
    log::info("[Renderer] 已加载 HDR 全景环境并烘焙 Split-Sum IBL: {} ({}x{})",
              virtual_path, hdr_res->width, hdr_res->height);
    return ok();
}

void SceneRenderer::destroy_hdr_targets(rhi::IDevice& device) {
    reset_temporal_history();
    safe_destroy_bg(device, history_tonemap_);
    safe_destroy_bg(device, history_fxaa_);
    safe_destroy_tex(device, history_color_);
    safe_destroy_tex(device, motion_texture_);
    safe_destroy_bg(device, bg_fxaa_);
    safe_destroy_bg(device, bg_tonemap_);
    safe_destroy_bg(device, bg_ssao_blur_);
    safe_destroy_bg(device, bg_ssao_);
    safe_destroy_bg(device, bg_blur_v_);
    safe_destroy_bg(device, bg_blur_h_);
    safe_destroy_bg(device, bg_bright_);
    safe_destroy_tex(device, ldr_color_);
    safe_destroy_tex(device, ssao_b_);
    safe_destroy_tex(device, ssao_a_);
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

    auto make_rt = [&](u32 tw, u32 th, rhi::Format fmt, Flags<rhi::TextureUsage> usage, const char* name) {
        return device.create_texture({
            .width = tw,
            .height = th,
            .format = fmt,
            .usage = usage,
            .debug_name = name,
        });
    };

    const auto col_usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::ColorAttachment} | rhi::TextureUsage::Sampled;
    const auto dep_usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::DepthStencilAttachment} | rhi::TextureUsage::Sampled;

    auto hc = make_rt(w, h, rhi::Format::R16G16B16A16_Float, col_usage, "hdr_scene_color");
    auto hd = make_rt(w, h, device.swapchain_depth_format(), dep_usage, "hdr_scene_depth");
    auto ba = make_rt(bw, bh, rhi::Format::R16G16B16A16_Float, col_usage, "bloom_ping");
    auto bb = make_rt(bw, bh, rhi::Format::R16G16B16A16_Float, col_usage, "bloom_pong");
    auto sa = make_rt(bw, bh, rhi::Format::R8G8B8A8_Unorm, col_usage, "ssao_raw");
    auto sb = make_rt(bw, bh, rhi::Format::R8G8B8A8_Unorm, col_usage, "ssao_blur");
    auto lc = make_rt(w, h, rhi::Format::R16G16B16A16_Float, col_usage, "ldr_tonemapped");
    auto hist = make_rt(w, h, rhi::Format::R16G16B16A16_Float, col_usage, "temporal_history");

    auto motion = make_rt(w, h, rhi::Format::R16G16B16A16_Float, col_usage, "object_motion");
    if (!hc || !hd || !ba || !bb || !sa || !sb || !lc || !hist || !motion) {
        if (motion) device.destroy_texture(*motion);
        if (hist) device.destroy_texture(*hist);
        if (hc) device.destroy_texture(*hc);
        if (hd) device.destroy_texture(*hd);
        if (ba) device.destroy_texture(*ba);
        if (bb) device.destroy_texture(*bb);
        if (sa) device.destroy_texture(*sa);
        if (sb) device.destroy_texture(*sb);
        if (lc) device.destroy_texture(*lc);
        return err(ErrorCode::InternalError, "创建 HDR/Bloom/SSAO/LDR 渲染目标失败");
    }

    hdr_color_ = *hc;
    hdr_depth_ = *hd;
    bloom_a_ = *ba;
    bloom_b_ = *bb;
    ssao_a_ = *sa;
    ssao_b_ = *sb;
    ldr_color_ = *lc;
    history_color_ = *hist;
    motion_texture_ = *motion;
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
        if (ssao_ubo_.is_valid()) {
            if (auto bg = device.create_bind_group({
                    .bindings = {
                        {0, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, hdr_depth_, post_sampler_},
                        {1, rhi::BindingType::UniformBuffer, ssao_ubo_, 0, sizeof(SsaoUniformData)},
                    },
                    .debug_name = "bg_ssao",
                })) bg_ssao_ = *bg;
        }
        if (auto bg = device.create_bind_group({
                .bindings = {
                    {0, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, ssao_a_, post_sampler_},
                    {1, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, hdr_depth_, post_sampler_},
                },
                .debug_name = "bg_ssao_blur",
            })) bg_ssao_blur_ = *bg;
        for (int i = 0; i < 2; ++i) {
        if (auto bg = device.create_bind_group({
                .bindings = {
                    {0, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, hdr_color_, post_sampler_},
                    {1, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, bloom_a_, post_sampler_},
                    {2, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, ssao_b_, post_sampler_},
                    {3, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, hdr_depth_, post_sampler_},
                    {4, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, history_color_, post_sampler_},
                    {5, rhi::BindingType::UniformBuffer, scene_ubo_, 0, sizeof(SceneUniformData)},
                    {6, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, shadow_texture_, shadow_sampler_},
                    {7, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, motion_texture_, post_sampler_},
                },
                .debug_name = "bg_tonemap",
            })) bg_tonemap_ = *bg;
        if (auto bg = device.create_bind_group({
                .bindings = {{0, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, ldr_color_, post_sampler_}},
                .debug_name = "bg_fxaa",
            })) bg_fxaa_ = *bg;
            if (!bg_fxaa_.is_valid() || !bg_tonemap_.is_valid()) {
                destroy_hdr_targets(device);
                return err(ErrorCode::InternalError, "创建时域历史绑定组失败");
            }
            std::swap(ldr_color_, history_color_);
            std::swap(bg_tonemap_, history_tonemap_);
            std::swap(bg_fxaa_, history_fxaa_);
        }
    }
    return ok();
}

void SceneRenderer::shutdown(rhi::IDevice& device) {
    destroy_hdr_targets(device);
    destroy_ibl_textures(device);
    disable_viewport_target(device);
    debug_draw_.shutdown(device);
    renderer2d_.shutdown(device);
    ui_renderer_.shutdown(device);
    particle_renderer_.shutdown(device);

    safe_destroy_pipe(device, motion_pipeline_);
    safe_destroy_pipe(device, skinned_motion_pipeline_);
    safe_destroy_bg(device, motion_group_);
    for (auto& [key, slot] : motion_skins_) {
        safe_destroy_bg(device, slot.group);
        if (slot.previous.is_valid()) device.destroy_buffer(slot.previous);
    }
    motion_skins_.clear();
    safe_destroy_pipe(device, fxaa_pipeline_);
    safe_destroy_pipe(device, tonemap_pipeline_);
    safe_destroy_pipe(device, ssao_blur_pipeline_);
    safe_destroy_pipe(device, ssao_pipeline_);
    safe_destroy_pipe(device, blur_pipeline_);
    safe_destroy_pipe(device, bright_pipeline_);
    safe_destroy_pipe(device, hdr_skybox_pipeline_);
    safe_destroy_pipe(device, skybox_pipeline_);
    safe_destroy_pipe(device, hdr_skinned_transparent_pipeline_);
    safe_destroy_pipe(device, skinned_transparent_pipeline_);
    safe_destroy_pipe(device, hdr_skinned_pipeline_);
    safe_destroy_pipe(device, skinned_pipeline_);
    safe_destroy_pipe(device, hdr_water_pipeline_);
    safe_destroy_pipe(device, water_pipeline_);
    safe_destroy_pipe(device, hdr_transparent_pipeline_);
    safe_destroy_pipe(device, hdr_mesh_pipeline_);
    safe_destroy_pipe(device, double_sided_pipeline_);
    safe_destroy_pipe(device, hdr_double_sided_pipeline_);
    safe_destroy_pipe(device, grass_pipeline_);
    safe_destroy_pipe(device, hdr_grass_pipeline_);
    safe_destroy_pipe(device, transparent_pipeline_);
    safe_destroy_pipe(device, pipeline_);
    safe_destroy_pipe(device, shadow_pipeline_);

    if (ibl_brdf_sampler_.is_valid()) {
        device.destroy_sampler(ibl_brdf_sampler_);
        ibl_brdf_sampler_ = rhi::SamplerHandle::invalid();
    }
    if (ibl_sampler_.is_valid()) {
        device.destroy_sampler(ibl_sampler_);
        ibl_sampler_ = rhi::SamplerHandle::invalid();
    }
    if (post_sampler_.is_valid()) {
        device.destroy_sampler(post_sampler_);
        post_sampler_ = rhi::SamplerHandle::invalid();
    }
    if (shadow_sampler_.is_valid()) {
        device.destroy_sampler(shadow_sampler_);
        shadow_sampler_ = rhi::SamplerHandle::invalid();
    }
    safe_destroy_tex(device, shadow_texture_);

    for (auto ubo : skin_ubos_) {
        if (ubo.is_valid()) {
            device.destroy_buffer(ubo);
        }
    }
    skin_ubos_.clear();
    if (ssao_ubo_.is_valid()) {
        device.destroy_buffer(ssao_ubo_);
        ssao_ubo_ = rhi::BufferHandle::invalid();
    }
    if (scene_ubo_.is_valid()) {
        device.destroy_buffer(scene_ubo_);
        scene_ubo_ = rhi::BufferHandle::invalid();
    }
    cached_assets_ = nullptr;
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

    const rhi::TextureHandle irr_t = has_ibl_textures() ? ibl_irradiance_tex_ : a_t->texture;
    const rhi::TextureHandle pref_t = has_ibl_textures() ? ibl_prefilter_tex_ : a_t->texture;
    const rhi::TextureHandle lut_t = has_ibl_textures() ? ibl_brdf_lut_tex_ : a_t->texture;
    const rhi::SamplerHandle ismp = (has_ibl_textures() && ibl_sampler_.is_valid()) ? ibl_sampler_ : *sampler_res;
    const rhi::SamplerHandle bsmp = (has_ibl_textures() && ibl_brdf_sampler_.is_valid()) ? ibl_brdf_sampler_ : *sampler_res;

    auto bg_res = device.create_bind_group({
        .bindings = {
            {0, rhi::BindingType::UniformBuffer, scene_ubo_, 0, sizeof(SceneUniformData)},
            {1, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, a_t->texture, *sampler_res},
            {2, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, shadow_texture_, shadow_sampler_},
            {3, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, n_t->texture, *sampler_res},
            {4, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, m_t->texture, *sampler_res},
            {5, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, e_t->texture, *sampler_res},
            {6, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, irr_t, ismp},
            {7, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, pref_t, ismp},
            {8, rhi::BindingType::CombinedImageSampler, rhi::BufferHandle::invalid(), 0, 0, lut_t, bsmp},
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
        .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::ColorAttachment} | rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferSrc,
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
    const bool use_ssao_fxaa = use_hdr && has_ssao_fxaa_pipelines();
    if (use_hdr && scene_size.x > 0 && scene_size.y > 0) {
        if (auto st = ensure_hdr_targets(device, assets, scene_size.x, scene_size.y); !st) {
            return std::unexpected(st.error());
        }
    }

    // 1. 解析相机矩阵与 3 级联 PSSM CSM 阴影矩阵
    math::Vec3 camera_pos{0.0f, 1.8f, 5.5f};
    math::Mat4 view = math::Mat4::look_at_rh(camera_pos, math::Vec3::zero(), math::Vec3::up());
    math::Mat4 proj_cull = math::Mat4::identity();
    math::Mat4 proj_draw = math::Mat4::identity();
    bool flip_y_for_vulkan = true;
    f32 cam_fov_deg = 55.0f;
    f32 cam_near = 0.1f;
    std::optional<u64> camera_id;

    if (camera_override_.active) {
        camera_pos = camera_override_.position;
        view = camera_override_.view;
        proj_cull = camera_override_.proj_cull;
        proj_draw = camera_override_.proj_draw;
        cam_fov_deg = camera_override_.fov_y_deg;
        cam_near = camera_override_.near_plane;
    } else {
        CameraComponent active_cam{};
        if (const auto cam_entity = scene.find_primary_camera()) {
            camera_id = cam_entity->raw();
            if (const auto* cam = scene.world().try_get<CameraComponent>(*cam_entity)) {
                active_cam = *cam;
            }
            if (const auto* tf = scene.world().try_get<TransformComponent>(*cam_entity)) {
                camera_pos = tf->world_matrix.cols[3].xyz();
                view = CameraComponent::view_matrix(tf->world_matrix);
            }
        }
        flip_y_for_vulkan = active_cam.flip_y_for_vulkan;
        cam_fov_deg = active_cam.fov_y_deg;
        cam_near = active_cam.near_plane;
        proj_cull = active_cam.projection_matrix(aspect, false);
        proj_draw = active_cam.projection_matrix(aspect, true);
    }

    if (temporal_camera_ != camera_id) {
        reset_temporal_history();
        temporal_camera_ = camera_id;
    }
    const auto& pp = config_.post_process;
    const bool is_vulkan_headless =
        (device.info().backend == rhi::BackendType::Vulkan && device.info().headless);
    const bool temporal = use_ssao_fxaa && pp.enable_taa && (use_offscreen || !is_vulkan_headless);
    if (!temporal) {
        reset_temporal_history();
    } else {
        const auto j = pp.temporal_jitter(temporal_frame_++);
        proj_draw.cols[2].x += 2.0f * j.x / static_cast<f32>(std::max(1u,scene_size.x));
        proj_draw.cols[2].y += 2.0f * j.y / static_cast<f32>(std::max(1u,scene_size.y));
    }
    const bool motion = temporal && motion_pipeline_.is_valid();
    motion_draws_.clear();
    const math::Mat4 vp_draw = proj_draw * view;
    const math::Frustum frustum = math::Frustum::from_view_projection_zo(proj_cull * view);
    const math::Vec3 cam_right{view.cols[0].x, view.cols[1].x, view.cols[2].x};
    const math::Vec3 cam_up{view.cols[0].y, view.cols[1].y, view.cols[2].y};

    math::Vec3 light_world = math::normalize_safe(config_.light_direction, math::Vec3::up());
    f32 sunlight = config_.dir_light_intensity;
    if (pp.sun_cycle_seconds > 0.0f) {
        const f32 angle = 1.1f + 2.0f * math::kPi * elapsed_time_sec_ / std::max(1.0f, pp.sun_cycle_seconds);
        light_world = math::normalize_safe({std::cos(angle), std::sin(angle), 0.35f}, math::Vec3::up());
        sunlight *= math::saturate(light_world.y * 5.0f);
    }
    const u32 shadow_size = std::max<u32>(config_.shadow_map_size, 64u);
    const u32 atlas_w = shadow_size * static_cast<u32>(kMaxShadowCascades);
    const auto cascades = compute_csm_cascades(
        view, math::to_radians(cam_fov_deg), aspect, cam_near,
        std::max(config_.shadow_max_distance, 12.0f), light_world, shadow_size, flip_y_for_vulkan);

    // 2. 收集点光源并上传场景 UBO & SSAO UBO
    std::array<GpuPointLight, kMaxPointLights> gpu_lights{};
    u32 light_count = 0;
    scene.world().view<TransformComponent, PointLightComponent>().each(
        [&](TransformComponent& tf, PointLightComponent& pl) {
            if (!pl.enabled || light_count >= kMaxPointLights) {
                return;
            }
            const math::Vec3 pos = tf.render_matrix().cols[3].xyz();
            gpu_lights[light_count++] = GpuPointLight{
                .position_range = {pos.x, pos.y, pos.z, pl.range},
                .color_intensity = {pl.color.r, pl.color.g, pl.color.b, pl.intensity},
            };
        });
    stats.point_light_count = light_count;

    const bool shadows_active =
        config_.enable_shadows && shadow_texture_.is_valid() && shadow_pipeline_.is_valid();
    const f32 grass_distance = std::clamp(pp.vegetation_distance,12.0f,120.0f);
    math::Vec4 actor{};
    scene.world().view<TransformComponent, CharacterControllerComponent>().each(
        [&](const TransformComponent& tf, const CharacterControllerComponent& cc) {
            if (cc.enabled && cc.accept_input && actor.w == 0.0f) {
                const auto p = tf.render_matrix().cols[3].xyz();
                actor = {p.x,p.y,p.z,1.0f};
            }
        });

    if (scene_ubo_.is_valid()) {
        const SceneUniformData ubo{
            .view_proj = vp_draw,
            .view = view,
            .light_view_proj = {cascades[0].light_view_proj, cascades[1].light_view_proj, cascades[2].light_view_proj},
            .cascade_splits = {
                cascades[0].split_depth,
                cascades[1].split_depth,
                cascades[2].split_depth,
                pp.visualize_csm_cascades ? 1.0f : 0.0f,
            },
            .dir_light_dir_intensity = {light_world.x, light_world.y, light_world.z, sunlight},
            .dir_light_color_ambient = {
                config_.dir_light_color.r,
                config_.dir_light_color.g,
                config_.dir_light_color.b,
                config_.ambient_strength,
            },
            .camera_pos_light_count = {camera_pos.x, camera_pos.y, camera_pos.z, static_cast<f32>(light_count)},
            .shadow_params = {
                config_.shadow_bias,
                1.0f / static_cast<f32>(atlas_w),
                shadows_active ? 1.0f : 0.0f,
                1.0f / static_cast<f32>(shadow_size),
            },
            .env_params = {
                use_hdr ? 1.0f : 0.0f,
                pp.env_intensity,
                pp.exposure,
                has_ibl_textures() ? 1.0f : 0.0f,
            },
            .sky_zenith = {pp.sky_zenith.r, pp.sky_zenith.g, pp.sky_zenith.b, elapsed_time_sec_},
            .sky_horizon = {pp.sky_horizon.r, pp.sky_horizon.g, pp.sky_horizon.b, pp.cloud_cover},
            .sky_ground = pp.sky_ground.to_vec4(),
            .point_lights = gpu_lights,
        };
        if (auto st = device.write_buffer(scene_ubo_, std::as_bytes(std::span{&ubo, 1}), 0); !st) {
            return std::unexpected(st.error());
        }
    }

    if (use_ssao_fxaa && ssao_ubo_.is_valid()) {
        const SsaoUniformData ssao_ubo{
            .proj = proj_draw,
            .inv_proj = proj_draw.inverse().value_or(math::Mat4::identity()),
            .params = {pp.ssao_radius, pp.ssao_bias, pp.ssao_intensity, pp.enable_ssao ? 1.0f : 0.0f},
            .screen_size = {
                static_cast<f32>(bloom_size_.x),
                static_cast<f32>(bloom_size_.y),
                1.0f / static_cast<f32>(std::max<u32>(bloom_size_.x, 1u)),
                1.0f / static_cast<f32>(std::max<u32>(bloom_size_.y, 1u)),
            },
        };
        (void)device.write_buffer(ssao_ubo_, std::as_bytes(std::span{&ssao_ubo, 1}), 0);
    }

    // 3. 收集网格（区分不透明、动态水体与普通半透明）、骨骼蒙皮物体与 3D 粒子
    const auto* distant_pine = assets.get_mesh(assets.find_mesh("world:pine_far"));
    std::vector<DrawItem> shadow_list;
    std::vector<DrawItem> draw_list;
    std::vector<WaterDrawItem> water_list;
    std::vector<DrawItem> transparent_list;
    scene.world().view<TransformComponent, MeshRendererComponent>().each(
        [&](ecs::Entity e, TransformComponent& tf, MeshRendererComponent& mr) {
            if (!mr.visible || !mr.mesh.is_valid()) return;
            const GpuMesh* gpu_mesh = assets.get_mesh(mr.mesh);
            if (!gpu_mesh || gpu_mesh->index_count == 0) return;
            if (distant_pine && gpu_mesh->name == "world:pine" &&
                math::length_sq(tf.world_matrix.cols[3].xyz() - camera_pos) > 55.0f * 55.0f)
                gpu_mesh = distant_pine;
            ++stats.total_renderables;

            const auto* wv = scene.world().try_get<WaterVolumeComponent>(e);
            const bool is_water = (wv != nullptr && wv->enabled);

            const math::Color combined_color{
                mr.tint.r * mr.material.base_color.r,
                mr.tint.g * mr.material.base_color.g,
                mr.tint.b * mr.material.base_color.b,
                mr.tint.a * mr.material.base_color.a,
            };
            const bool is_transparent = !is_water && (gpu_mesh->alpha_blend || combined_color.a < 0.99f);

            DrawItem item{
                .entity = e.raw(),
                .mesh = gpu_mesh,
                .albedo = mr.texture,
                .normal = mr.normal_texture,
                .mr = mr.mr_texture,
                .emissive = mr.emissive_texture,
                .normal_scale = mr.normal_scale,
                .model = tf.render_matrix(),
                .base_color = combined_color,
                .material = mr.material,
                .view_depth = view.transform_point(tf.render_matrix().cols[3].xyz()).z,
            };
            // 导入的子网格共享根节点原点，按各自的包围盒中心排序透明部件。
            if (is_transparent && gpu_mesh->bounds.is_valid()) {
                const auto center = (gpu_mesh->bounds.min + gpu_mesh->bounds.max) * 0.5f;
                item.view_depth = view.transform_point(item.model.transform_point(center)).z;
            }
            if (gpu_mesh->grass_instances) {
                const auto box = gpu_mesh->bounds.transformed(item.model);
                const auto delta = camera_pos - math::Vec3{
                    std::clamp(camera_pos.x, box.min.x, box.max.x),
                    std::clamp(camera_pos.y, box.min.y, box.max.y),
                    std::clamp(camera_pos.z, box.min.z, box.max.z)};
                const f32 dist = math::length(delta);
                const f32 density = math::saturate(pp.vegetation_density);
                item.instance_count = static_cast<u32>(static_cast<f32>(gpu_mesh->vertex_count) * density);
                // 各级只裁掉已经完全收拢的叶片。
                item.lod_indices = std::min(gpu_mesh->index_count,
                    dist > grass_distance * 0.77f ? 9u : (dist > grass_distance * 0.52f ? 15u : 36u));
                if (dist > grass_distance || item.instance_count == 0) {
                    ++stats.culled_count;
                    return;
                }
            } else if (!is_transparent && !is_water) {
                shadow_list.push_back(item);
            }

            if (config_.enable_frustum_culling || config_.max_draw_distance > 0.0f) {
                math::Aabb local_bounds = gpu_mesh->bounds;
                if (const auto* bc = scene.world().try_get<BoundsComponent>(e); bc && bc->local_bounds.is_valid()) {
                    local_bounds = bc->local_bounds;
                }
                const math::Aabb world_bounds = local_bounds.transformed(item.model);
                if (config_.max_draw_distance > 0.0f && !is_water &&
                    !mr.material.terrain_sea_level.has_value() && !gpu_mesh->grass_instances &&
                    world_bounds.is_valid()) {
                    const math::Vec3 half_ext = (world_bounds.max - world_bounds.min) * 0.5f;
                    const f32 max_half = std::max({half_ext.x, half_ext.y, half_ext.z});
                    if (max_half < 24.0f) {
                        const math::Vec3 closest{
                            std::clamp(camera_pos.x, world_bounds.min.x, world_bounds.max.x),
                            std::clamp(camera_pos.y, world_bounds.min.y, world_bounds.max.y),
                            std::clamp(camera_pos.z, world_bounds.min.z, world_bounds.max.z),
                        };
                        if (math::length(camera_pos - closest) > config_.max_draw_distance) {
                            ++stats.distance_culled_count;
                            ++stats.culled_count;
                            return;
                        }
                    }
                }
                if (config_.enable_frustum_culling && world_bounds.is_valid() &&
                    !frustum.intersects_aabb(world_bounds)) {
                    ++stats.culled_count;
                    return;
                }
            }
            if (is_water) {
                water_list.push_back(WaterDrawItem{item, *wv});
            } else if (is_transparent && !gpu_mesh->grass_instances) {
                // 先绘制发片的致密部分并写入深度和运动矢量，透明边缘留到混合阶段。
                item.layered = item.albedo.is_valid() && item.albedo == gpu_mesh->layered_albedo &&
                    combined_color.a >= 0.99f && !mr.material.terrain_sea_level;
                if (item.layered) draw_list.push_back(item);
                transparent_list.push_back(item);
            } else {
                draw_list.push_back(item);
            }
        });

    // 按（是否草地、8m 深度桶、网格指针、贴图句柄）排序：兼顾 Early-Z 与状态切换聚簇合批
    std::sort(draw_list.begin(), draw_list.end(), [](const DrawItem& a, const DrawItem& b) {
        if (a.mesh->grass_instances != b.mesh->grass_instances) return !a.mesh->grass_instances;
        const i32 bucket_a = static_cast<i32>(std::floor(a.view_depth / 8.0f));
        const i32 bucket_b = static_cast<i32>(std::floor(b.view_depth / 8.0f));
        if (bucket_a != bucket_b) return bucket_a < bucket_b;
        if (a.mesh != b.mesh) return a.mesh < b.mesh;
        if (a.albedo != b.albedo) return a.albedo.raw() < b.albedo.raw();
        return a.view_depth < b.view_depth;
    });
    std::sort(water_list.begin(), water_list.end(), [](const WaterDrawItem& a, const WaterDrawItem& b) {
        return a.draw.view_depth < b.draw.view_depth;
    });
    // 右手坐标系相机朝 -Z，越远 z 越负：升序即从远到近绘制透明表面
    std::sort(transparent_list.begin(), transparent_list.end(), [](const DrawItem& a, const DrawItem& b) {
        if (a.view_depth == b.view_depth) return a.entity < b.entity;
        return a.view_depth < b.view_depth;
    });

    std::vector<SkinnedDrawItem> skinned_list;
    scene.world().view<TransformComponent, AnimatorComponent>().each(
        [&](ecs::Entity e, TransformComponent& tf, AnimatorComponent& anim) {
            if (anim.asset && anim.gpu_mesh.index_count == 0) {
                if (auto res = create_gpu_skinned_mesh(device, *anim.asset, &assets, anim.asset_path)) {
                    anim.gpu_mesh = *res;
                }
            }
            if (anim.gpu_mesh.index_count > 0 && anim.gpu_mesh.vertex_buffer.is_valid()) {
                if (config_.enable_frustum_culling) {
                    math::Aabb local_bounds = math::Aabb::empty();
                    if (const auto* bc = scene.world().try_get<BoundsComponent>(e); bc && bc->local_bounds.is_valid()) {
                        local_bounds = bc->local_bounds;
                    } else if (anim.asset && anim.asset->geometry().bounds.is_valid()) {
                        local_bounds = anim.asset->geometry().bounds;
                    }
                    if (local_bounds.is_valid()) {
                        math::Aabb wb = local_bounds.transformed(tf.render_matrix());
                        constexpr f32 kAnimPad = 0.65f;
                        wb.min -= math::Vec3{kAnimPad, kAnimPad, kAnimPad};
                        wb.max += math::Vec3{kAnimPad, kAnimPad, kAnimPad};
                        if (!frustum.intersects_aabb(wb)) {
                            ++stats.skinned_culled_count;
                            ++stats.culled_count;
                            return;
                        }
                    }
                }
                if (anim.facial.gpu_dirty &&
                    !anim.facial.morphed_vertices.empty() &&
                    anim.facial.dirty_vertex_begin < anim.facial.dirty_vertex_end &&
                    anim.facial.dirty_vertex_end <= anim.facial.morphed_vertices.size()) {
                    const usize begin = anim.facial.dirty_vertex_begin;
                    const usize count = anim.facial.dirty_vertex_end - begin;
                    const std::span<const SkinnedVertex3D> slice{anim.facial.morphed_vertices.data() + begin, count};
                    (void)device.write_buffer(
                        anim.gpu_mesh.vertex_buffer,
                        std::as_bytes(slice),
                        begin * sizeof(SkinnedVertex3D));
                    anim.facial.dirty_vertex_begin = 0;
                    anim.facial.dirty_vertex_end = 0;
                    anim.facial.gpu_dirty = false;
                }
                skinned_list.push_back({e.raw(), &anim, tf.render_matrix()});
            }
        });

    particle_renderer_.clear();
    scene.world().view<ParticleEmitterComponent>().each(
        [&](const ParticleEmitterComponent& em) {
            particle_renderer_.append_emitter(em, cam_right, cam_up);
        });

    stats.visible_draw_calls = static_cast<u32>(draw_list.size() + water_list.size() + transparent_list.size());
    stats.skinned_draw_calls = static_cast<u32>(skinned_list.size());
    stats.particle_count = particle_renderer_.particle_count();
    stats.shadow_draw_calls = 0;
    for (const auto& item : draw_list) {
        const u32 indices = item.lod_indices ? item.lod_indices : item.mesh->index_count;
        stats.triangle_count += indices / 3u * item.instance_count;
    }
    for (const auto& item : water_list) stats.triangle_count += item.draw.mesh->index_count / 3u;
    for (const auto& item : transparent_list) stats.triangle_count += item.mesh->index_count / 3u;
    for (const auto& sk : skinned_list) stats.triangle_count += sk.anim->gpu_mesh.index_count / 3u;
    stats.debug_line_count = static_cast<u32>(debug_draw_.line_count());
    stats.sprite_count = renderer2d_.stats().sprite_count;
    stats.sprite_batch_count = renderer2d_.stats().batch_count;
    stats.ui_draw_cmd_count = ui_renderer_.stats().draw_cmd_count;
    stats.ui_vertex_count = ui_renderer_.stats().vertex_count;



    // 屏幕空间水面效果使用当前可见海面的基准高度。
    f32 sea = 0.0f;
    bool ocean = false;
    scene.world().view<TransformComponent, WaterVolumeComponent>().each(
        [&](const TransformComponent& tf, const WaterVolumeComponent& w) {
            if (w.enabled && w.is_ocean && w.contains_xz(tf.world_matrix.cols[3].xyz(),camera_pos.x,camera_pos.z)
                && camera_pos.y >= w.floor_y) {
                ocean = true;
                sea = w.surface_y;
            }
        });
    if (ocean && camera_pos.y < sea) {
        scene.world().view<TransformComponent, ZoneVolumeComponent>().each(
            [&](const TransformComponent& tf, const ZoneVolumeComponent& zone) {
                const auto delta = camera_pos - tf.world_matrix.cols[3].xyz();
                if (zone.enabled && (zone.is_indoor || zone.is_cave) &&
                    std::abs(delta.x) <= zone.half_extents.x && std::abs(delta.y) <= zone.half_extents.y &&
                    std::abs(delta.z) <= zone.half_extents.z) ocean = false;
            });
    }
    ResolveParams resolve{
        {pp.exposure, pp.bloom_intensity, pp.enable_bloom ? 1.0f : 0.0f, use_ssao_fxaa && pp.enable_ssao ? 1.0f : 0.0f},
        {pp.ssao_intensity, pp.fog_density, pp.enable_contact_shadows ? 1.0f : 0.0f, temporal && history_valid_ ? 1.0f : 0.0f},
        {pp.focus_distance, pp.aperture, pp.saturation, use_ssao_fxaa ? 1.0f : 0.0f},
        {elapsed_time_sec_, sea, ocean && pp.enable_water_optics ? 1.0f : 0.0f, cam_near},
        previous_vp_};
    // 4. 构建多 Pass RenderGraph
    Status draw_status = ok();
    rhi::RenderGraph graph;
    const auto rg_shadow = graph.create_resource("shadow_map");
    const auto rg_color = graph.create_resource("scene_color");
    const auto rg_backbuffer = graph.create_resource("backbuffer");

    // 3 级联 PSSM CSM 阴影图集 Pass
    graph.add_pass("shadow_map", {}, {rg_shadow}, [&](const rhi::RenderPassContext& ctx) {
        if (!ctx.cmd || !shadows_active) return;
        ctx.cmd->transition_texture(shadow_texture_, rhi::TextureLayout::DepthStencilAttachment);
        rhi::RenderingDesc spass{};
        spass.render_area = {0, 0, atlas_w, shadow_size};
        spass.depth_attachment = rhi::DepthAttachment{
            .texture = shadow_texture_,
            .load_op = rhi::LoadOp::Clear,
            .store_op = rhi::StoreOp::Store,
            .clear_depth = 1.0f,
            .clear_stencil = 0,
        };
        ctx.cmd->begin_rendering(spass);
        ctx.cmd->bind_pipeline(shadow_pipeline_);
        for (usize c = 0; c < kMaxShadowCascades; ++c) {
            const i32 ox = static_cast<i32>(c * shadow_size);
            ctx.cmd->set_viewport({
                static_cast<f32>(ox), 0.0f,
                static_cast<f32>(shadow_size), static_cast<f32>(shadow_size),
                0.0f, 1.0f,
            });
            ctx.cmd->set_scissor({ox, 0, shadow_size, shadow_size});
            const auto light_frustum = math::Frustum::from_view_projection_zo(cascades[c].light_view_proj);
            for (const auto& item : shadow_list) {
                if (config_.enable_frustum_culling && item.mesh->bounds.is_valid() &&
                    !light_frustum.intersects_aabb(item.mesh->bounds.transformed(item.model))) continue;
                ++stats.shadow_draw_calls;
                const ShadowPushConstants spc{.light_mvp = cascades[c].light_view_proj * item.model};
                ctx.cmd->bind_vertex_buffer(0, item.mesh->vertex_buffer, 0);
                ctx.cmd->bind_index_buffer(item.mesh->index_buffer, 0, false);
                ctx.cmd->push_constants(shadow_pipeline_, std::as_bytes(std::span{&spc, 1}), 0);
                ctx.cmd->draw_indexed(item.mesh->index_count);
            }
        }
        ctx.cmd->end_rendering();
        ctx.cmd->transition_texture(shadow_texture_, rhi::TextureLayout::ShaderReadOnly);
    });

    const auto active_skybox = use_hdr ? hdr_skybox_pipeline_ : skybox_pipeline_;
    const auto active_skin = use_hdr ? hdr_skinned_pipeline_ : skinned_pipeline_;
    auto draw_scene_geometry = [&](rhi::ICommandList* c,
                                   rhi::PipelineHandle mesh_pipe,
                                   rhi::PipelineHandle trans_pipe,
                                   rhi::PipelineHandle water_pipe) {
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
        std::vector<rhi::BindGroupHandle> water_groups;
        water_groups.reserve(water_list.size());
        for (const auto& witem : water_list) {
            const auto& item = witem.draw;
            auto bg = get_or_create_bind_group(device, assets, item.albedo, item.normal, item.mr, item.emissive);
            if (!bg) {
                draw_status = std::unexpected(bg.error());
                return;
            }
            water_groups.push_back(*bg);
        }
        std::vector<rhi::BindGroupHandle> trans_groups;
        trans_groups.reserve(transparent_list.size());
        for (const auto& item : transparent_list) {
            auto bg = get_or_create_bind_group(device, assets, item.albedo, item.normal, item.mr, item.emissive);
            if (!bg) {
                draw_status = std::unexpected(bg.error());
                return;
            }
            trans_groups.push_back(*bg);
        }

        // 绘制天空盒（支持等距柱状 HDR 全景图或程序化物理天空）
        if (pp.enable_skybox && active_skybox.is_valid() && bg_skybox_.is_valid()) {
            const auto sky_vp = SkyboxPushConstants::view_projection(view, proj_draw);
            if (const auto inv_sky_vp = sky_vp.inverse()) {
                const SkyboxPushConstants spc{
                    .inv_view_proj = *inv_sky_vp,
                    .sun_dir_intensity = {light_world.x, light_world.y, light_world.z, sunlight},
                    .sky_zenith = {pp.sky_zenith.r, pp.sky_zenith.g, pp.sky_zenith.b, elapsed_time_sec_},
                    .sky_horizon = {pp.sky_horizon.r, pp.sky_horizon.g, pp.sky_horizon.b, pp.cloud_cover},
                    .sky_ground = {
                        pp.sky_ground.r, pp.sky_ground.g, pp.sky_ground.b,
                        (pp.use_hdr_skybox && has_ibl_textures()) ? 1.0f : 0.0f,
                    },
                };
                c->bind_pipeline(active_skybox);
                c->bind_group(active_skybox, 0, bg_skybox_);
                c->push_constants(active_skybox, std::as_bytes(std::span{&spc, 1}), 0);
                c->draw(3);
            }
        }

        // 绘制静态/动态 PBR 网格
        const auto grass_pipe = mesh_pipe == hdr_mesh_pipeline_ ? hdr_grass_pipeline_ : grass_pipeline_;
        const auto two_sided = use_hdr ? hdr_double_sided_pipeline_ : double_sided_pipeline_;
        auto active_pipe = mesh_pipe;
        rhi::BindGroupHandle last_bg{};
        rhi::BufferHandle last_vb{};
        rhi::BufferHandle last_ib{};
        c->bind_pipeline(active_pipe);
        for (usize i = 0; i < draw_list.size(); ++i) {
            const auto& item = draw_list[i];
            const bool grass = item.mesh->grass_instances;
            const auto next_pipe = grass ? grass_pipe :
                (item.mesh->double_sided && two_sided.is_valid() ? two_sided : mesh_pipe);
            if (!next_pipe.is_valid()) continue;
            if (active_pipe != next_pipe) {
                active_pipe = next_pipe;
                c->bind_pipeline(active_pipe);
                last_bg = {};
                last_vb = {};
                last_ib = {};
            }
            DrawPushConstants pc{
                .model = item.model,
                .base_color = item.base_color.to_vec4(),
                .pbr_params = {
                    math::saturate(item.material.metallic),
                    math::clamp(item.material.roughness, 0.04f, 1.0f),
                    math::saturate(item.material.ao),
                    std::max(item.material.emissive_strength, 0.0f),
                },
                .extra_params = {item.normal_scale, item.material.terrain_sea_level ? 1.0f : 0.0f,
                                     item.material.terrain_sea_level.value_or(0.0f),
                                     shading_model_to_extra_w(item.material.shading_model)},
            };
            if (item.mesh->double_sided) pc.extra_params.y = item.layered ? -2.0f : -1.0f;
            if (!grass && item.mesh->alpha_mask && !item.material.terrain_sea_level) {
                pc.extra_params.z = std::clamp(item.mesh->alpha_cutoff, 0.001f, 0.999f);
            }
            if (grass) {
                pc.extra_params = {0.0f, 0.0f, elapsed_time_sec_, grass_distance};
                pc.base_color = actor;
            } else if (item.mesh->name == "world:pine" || item.mesh->name == "world:pine_far") {
                pc.extra_params.w = -1.0f;
            } else if (item.mesh->name == "landmark:underwater_ruins") {
                pc.extra_params.w = -3.0f;
                pc.extra_params.z = sea;
            } else if (item.mesh->name == "landmark:seamless_inn") {
                pc.extra_params.w = -2.0f;
            } else if (item.material.terrain_sea_level && item.albedo.is_valid() && item.normal.is_valid()) {
                pc.extra_params.y = 2.0f;
            }
            if (last_bg != groups[i]) {
                c->bind_group(active_pipe, 0, groups[i]);
                last_bg = groups[i];
            } else {
                ++stats.state_changes_avoided;
            }
            if (last_vb != item.mesh->vertex_buffer) {
                c->bind_vertex_buffer(0, item.mesh->vertex_buffer, 0);
                last_vb = item.mesh->vertex_buffer;
            } else {
                ++stats.state_changes_avoided;
            }
            if (last_ib != item.mesh->index_buffer) {
                c->bind_index_buffer(item.mesh->index_buffer, 0, false);
                last_ib = item.mesh->index_buffer;
            } else {
                ++stats.state_changes_avoided;
            }
            c->push_constants(active_pipe, std::as_bytes(std::span{&pc, 1}), 0);
            c->draw_indexed(grass ? item.lod_indices : item.mesh->index_count, item.instance_count);
            if (motion && !grass && pc.extra_params.w != -1.0f) {
                draw_status = track_motion(device, item.entity, 0, {
                    item.mesh->vertex_buffer, item.mesh->index_buffer, item.mesh->index_count, 0, item.model});
                if (!draw_status) return;
            }
        }

        // 绘制骨骼蒙皮网格（每实体独立 SkinUBO 槽位 + 子网格 PBR 贴图 + AlphaMask / 半透明分离）
        struct SkinnedTransDraw {
            rhi::BufferHandle vb{};
            rhi::BufferHandle ib{};
            rhi::BindGroupHandle bg{};
            DrawPushConstants pc{};
            u32 index_count{0};
            u32 index_offset{0};
        };
        std::vector<SkinnedTransDraw> skinned_trans_draws;
        if (!skinned_list.empty() && active_skin.is_valid()) {
            c->bind_pipeline(active_skin);
            usize next_slot = skinned_list.size();
            for (usize si = 0; si < skinned_list.size(); ++si) {
                const auto& sk = skinned_list[si];
                const rhi::BufferHandle ubo = ensure_skin_ubo_slot(device, si);
                if (!ubo.is_valid()) {
                    continue;
                }
                SkinUniformData su{};
                std::copy_n(sk.anim->bone_palette.begin(), su.joints.size(), su.joints.begin());
                draw_status = device.write_buffer(ubo, std::as_bytes(std::span{&su, 1}), 0);
                if (!draw_status) return;
                const auto& gpu = sk.anim->gpu_mesh;
                u32 part = 0;
                const auto record_skin = [&](u32 count, u32 first, rhi::BufferHandle buffer, const SkinUniformData& pose) {
                    if (motion) {
                        draw_status = track_motion(device, sk.entity, ++part,
                            {gpu.vertex_buffer, gpu.index_buffer, count, first, sk.model}, buffer, &pose);
                    }
                };

                c->bind_vertex_buffer(0, sk.anim->gpu_mesh.vertex_buffer, 0);
                c->bind_index_buffer(sk.anim->gpu_mesh.index_buffer, 0, false);

                if (!sk.anim->gpu_mesh.submeshes.empty()) {
                    SkinUniformData remapped{};
                    for (const auto& sub : sk.anim->gpu_mesh.submeshes) {
                        auto draw_ubo = ubo;
                        if (!sub.palette.empty()) {
                            draw_ubo = ensure_skin_ubo_slot(device, next_slot++);
                            if (!draw_ubo.is_valid()) continue;
                            remapped.joints.fill(math::Mat4::identity());
                            for (usize k = 0; k < sub.palette.size(); ++k) {
                                remapped.joints[k] = sk.anim->bone_palette[sub.palette[k]];
                            }
                            draw_status = device.write_buffer(draw_ubo, std::as_bytes(std::span{&remapped, 1}));
                            if (!draw_status) return;
                        }
                        auto bg_res = get_or_create_skinned_bind_group(
                            device, assets, draw_ubo,
                            sub.albedo_texture, sub.normal_texture,
                            sub.mr_texture, sub.emissive_texture);
                        if (!bg_res) {
                            draw_status = std::unexpected(bg_res.error());
                            return;
                        }
                        const f32 flash_w = math::saturate(sk.anim->hit_flash_intensity);
                        const math::Color tint{
                            math::lerp(sk.anim->tint.r * sub.base_color.r, sk.anim->hit_flash_color.r, flash_w * 0.72f),
                            math::lerp(sk.anim->tint.g * sub.base_color.g, sk.anim->hit_flash_color.g, flash_w * 0.72f),
                            math::lerp(sk.anim->tint.b * sub.base_color.b, sk.anim->hit_flash_color.b, flash_w * 0.72f),
                            sk.anim->tint.a * sub.base_color.a,
                        };
                        DrawPushConstants pc{
                            .model = sk.model,
                            .base_color = tint.to_vec4(),
                            .pbr_params = {
                                math::saturate(sub.metallic),
                                math::clamp(sub.roughness, 0.04f, 1.0f),
                                1.0f,
                                std::max(sub.emissive_strength, 0.0f) + flash_w * 1.45f,
                            },
                            .extra_params = {
                                sub.normal_scale,
                                sub.double_sided ? -1.0f : 0.0f,
                                0.0f,
                                shading_model_to_extra_w(sub.shading_model),
                            },
                        };
                        if (sub.alpha_mode == AlphaMode::Mask) {
                            pc.extra_params.z = std::clamp(sub.alpha_cutoff, 0.001f, 0.999f);
                        } else if (sub.alpha_mode == AlphaMode::Blend) {
                            if (sub.layered) {
                                pc.extra_params.y = -2.0f;
                                c->bind_group(active_skin, 0, *bg_res);
                                c->push_constants(active_skin, std::as_bytes(std::span{&pc, 1}), 0);
                                c->draw_indexed(sub.index_count, 1, sub.index_offset, 0, 0);
                                record_skin(sub.index_count, sub.index_offset, draw_ubo, sub.palette.empty() ? su : remapped);
                                if (!draw_status) return;
                            }
                            DrawPushConstants tpc = pc;
                            tpc.extra_params.y = sub.layered ? -3.0f : (sub.double_sided ? -1.0f : 0.0f);
                            tpc.extra_params.z = 0.0f;
                            skinned_trans_draws.push_back(SkinnedTransDraw{
                                .vb = gpu.vertex_buffer,
                                .ib = gpu.index_buffer,
                                .bg = *bg_res,
                                .pc = tpc,
                                .index_count = sub.index_count,
                                .index_offset = sub.index_offset,
                            });
                            continue;
                        }
                        c->bind_group(active_skin, 0, *bg_res);
                        c->push_constants(active_skin, std::as_bytes(std::span{&pc, 1}), 0);
                        c->draw_indexed(sub.index_count, 1, sub.index_offset, 0, 0);
                        record_skin(sub.index_count, sub.index_offset, draw_ubo, sub.palette.empty() ? su : remapped);
                        if (!draw_status) return;
                    }
                } else {
                    auto bg_res = get_or_create_skinned_bind_group(
                        device, assets, ubo, TextureAssetHandle::invalid(), TextureAssetHandle::invalid());
                    if (!bg_res) {
                        draw_status = std::unexpected(bg_res.error());
                        return;
                    }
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
                    c->bind_group(active_skin, 0, *bg_res);
                    c->push_constants(active_skin, std::as_bytes(std::span{&pc, 1}), 0);
                    c->draw_indexed(sk.anim->gpu_mesh.index_count);
                    record_skin(gpu.index_count, 0, ubo, su);
                    if (!draw_status) return;
                }
            }
        }

        // 绘制动态水体网格（Gerstner 波浪 / 深浅吸收 / 菲涅尔反射 / 岸边泡沫 / 水下斯涅尔窗口）
        if (!water_list.empty()) {
            const bool use_water_shader = water_pipe.is_valid();
            const rhi::PipelineHandle active_wp = use_water_shader
                                                      ? water_pipe
                                                      : (trans_pipe.is_valid() ? trans_pipe : mesh_pipe);
            c->bind_pipeline(active_wp);
            for (usize i = 0; i < water_list.size(); ++i) {
                const auto& witem = water_list[i];
                const auto& item = witem.draw;
                const auto& wv = witem.volume;
                const bool cam_under_this = wv.contains_xz(item.model.cols[3].xyz(), camera_pos.x, camera_pos.z) &&
                                            camera_pos.y < wv.surface_y;
                c->bind_group(active_wp, 0, water_groups[i]);
                c->bind_vertex_buffer(0, item.mesh->vertex_buffer, 0);
                c->bind_index_buffer(item.mesh->index_buffer, 0, false);
                if (use_water_shader) {
                    const WaterPushConstants wpc{
                        .model = item.model,
                        .shallow_color = wv.shallow_color.to_vec4(),
                        .deep_color = wv.deep_color.to_vec4(),
                        .wave_params = {elapsed_time_sec_, wv.wave_amplitude, wv.wave_speed, wv.surface_y},
                        .optical_params = {0.85f, 0.03f, 1.15f, cam_under_this ? 1.0f : 0.0f},
                    };
                    c->push_constants(active_wp, std::as_bytes(std::span{&wpc, 1}), 0);
                } else {
                    const DrawPushConstants pc{
                        .model = item.model,
                        .base_color = wv.shallow_color.to_vec4(),
                        .pbr_params = {
                            math::saturate(item.material.metallic),
                            math::clamp(item.material.roughness, 0.04f, 1.0f),
                            math::saturate(item.material.ao),
                            std::max(item.material.emissive_strength, 0.0f),
                        },
                        .extra_params = {item.normal_scale, item.material.terrain_sea_level ? 1.0f : 0.0f,
                                     item.material.terrain_sea_level.value_or(0.0f),
                                     shading_model_to_extra_w(item.material.shading_model)},
                    };
                    c->push_constants(active_wp, std::as_bytes(std::span{&pc, 1}), 0);
                }
                c->draw_indexed(item.mesh->index_count);
            }
        }

        // 绘制半透明 PBR 网格（不写深度，按远到近排序）
        if (!transparent_list.empty()) {
            const rhi::PipelineHandle active_tp = trans_pipe.is_valid() ? trans_pipe : mesh_pipe;
            c->bind_pipeline(active_tp);
            for (usize i = 0; i < transparent_list.size(); ++i) {
                const auto& item = transparent_list[i];
                const DrawPushConstants pc{
                    .model = item.model,
                    .base_color = item.base_color.to_vec4(),
                    .pbr_params = {
                        math::saturate(item.material.metallic),
                        math::clamp(item.material.roughness, 0.04f, 1.0f),
                        math::saturate(item.material.ao),
                        std::max(item.material.emissive_strength, 0.0f),
                    },
                    .extra_params = {item.normal_scale, item.layered ? -3.0f :
                                     (item.mesh->double_sided ? -1.0f : (item.material.terrain_sea_level ? 1.0f : 0.0f)),
                                     item.material.terrain_sea_level.value_or(0.0f),
                                     shading_model_to_extra_w(item.material.shading_model)},
                };
                c->bind_group(active_tp, 0, trans_groups[i]);
                c->bind_vertex_buffer(0, item.mesh->vertex_buffer, 0);
                c->bind_index_buffer(item.mesh->index_buffer, 0, false);
                c->push_constants(active_tp, std::as_bytes(std::span{&pc, 1}), 0);
                c->draw_indexed(item.mesh->index_count);
            }
        }

        // 绘制半透明蒙皮子网格（双面、不写深度，支持分层发片边缘层）
        if (!skinned_trans_draws.empty()) {
            const auto active_skin_trans = use_hdr ? hdr_skinned_transparent_pipeline_ : skinned_transparent_pipeline_;
            if (active_skin_trans.is_valid()) {
                c->bind_pipeline(active_skin_trans);
                for (const auto& sd : skinned_trans_draws) {
                    c->bind_vertex_buffer(0, sd.vb, 0);
                    c->bind_index_buffer(sd.ib, 0, false);
                    c->bind_group(active_skin_trans, 0, sd.bg);
                    c->push_constants(active_skin_trans, std::as_bytes(std::span{&sd.pc, 1}), 0);
                    c->draw_indexed(sd.index_count, 1, sd.index_offset, 0, 0);
                }
            }
        }

        // 绘制 3D 广告牌粒子
        if (particle_renderer_.has_pipeline() && particle_renderer_.particle_count() > 0) {
            particle_renderer_.flush(device, c, vp_draw, use_hdr);
        }
    };

    if (use_hdr) {
        const auto rg_scene = graph.create_resource("scene_hdr");
        const auto rg_hdr = motion ? graph.create_resource("scene_with_motion") : rg_scene;
        const auto rg_ssao_raw = graph.create_resource("ssao_raw");
        const auto rg_ssao_out = graph.create_resource("ssao_blur");
        const auto rg_bloom_a = graph.create_resource("bloom_extract");
        const auto rg_bloom_b = graph.create_resource("bloom_blur_h");
        const auto rg_bloom_out = graph.create_resource("bloom_blur_v");

        graph.add_pass("scene_hdr", {rg_shadow}, {rg_scene}, [&](const rhi::RenderPassContext& ctx) {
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
            draw_scene_geometry(ctx.cmd, hdr_mesh_pipeline_, hdr_transparent_pipeline_, hdr_water_pipeline_);
            ctx.cmd->end_rendering();
            ctx.cmd->transition_texture(hdr_color_, rhi::TextureLayout::ShaderReadOnly);
            if (!motion) {
                ctx.cmd->transition_texture(hdr_depth_, rhi::TextureLayout::ShaderReadOnly);
                ctx.cmd->transition_texture(motion_texture_, rhi::TextureLayout::ShaderReadOnly);
            }
        });

        if (motion) {
            graph.add_pass("motion_vectors", {rg_scene}, {rg_hdr}, [&](const rhi::RenderPassContext& ctx) {
                if (!ctx.cmd) return;
                if (motion_draws_.empty()) {
                    ctx.cmd->transition_texture(hdr_depth_, rhi::TextureLayout::ShaderReadOnly);
                    ctx.cmd->transition_texture(motion_texture_, rhi::TextureLayout::ShaderReadOnly);
                    return;
                }
                draw_motion(*ctx.cmd);
                stats.motion_draw_calls = static_cast<u32>(motion_draws_.size());
                resolve.effects.w = 2.0f;
            });
        }

        graph.add_pass("ssao", {rg_hdr}, {rg_ssao_raw}, [&](const rhi::RenderPassContext& ctx) {
            if (!ctx.cmd || (!use_offscreen && is_vulkan_headless)) return;
            if (!use_ssao_fxaa || !pp.enable_ssao || !bg_ssao_.is_valid()) {
                ctx.cmd->transition_texture(ssao_b_, rhi::TextureLayout::ColorAttachment);
                rhi::RenderingDesc clr{};
                clr.render_area = {0, 0, bloom_size_.x, bloom_size_.y};
                clr.color_attachments.push_back({
                    .texture = ssao_b_,
                    .load_op = rhi::LoadOp::Clear,
                    .store_op = rhi::StoreOp::Store,
                    .clear_color = {1.0f, 1.0f, 1.0f, 1.0f},
                });
                ctx.cmd->begin_rendering(clr);
                ctx.cmd->end_rendering();
                ctx.cmd->transition_texture(ssao_b_, rhi::TextureLayout::ShaderReadOnly);
                return;
            }
            ctx.cmd->transition_texture(ssao_a_, rhi::TextureLayout::ColorAttachment);
            rhi::RenderingDesc pass{};
            pass.render_area = {0, 0, bloom_size_.x, bloom_size_.y};
            pass.color_attachments.push_back({
                .texture = ssao_a_,
                .load_op = rhi::LoadOp::DontCare,
                .store_op = rhi::StoreOp::Store,
            });
            ctx.cmd->begin_rendering(pass);
            ctx.cmd->set_viewport({0.0f, 0.0f, static_cast<f32>(bloom_size_.x), static_cast<f32>(bloom_size_.y), 0.0f, 1.0f});
            ctx.cmd->set_scissor({0, 0, bloom_size_.x, bloom_size_.y});
            ctx.cmd->bind_pipeline(ssao_pipeline_);
            ctx.cmd->bind_group(ssao_pipeline_, 0, bg_ssao_);
            ctx.cmd->draw(3);
            ctx.cmd->end_rendering();
            ctx.cmd->transition_texture(ssao_a_, rhi::TextureLayout::ShaderReadOnly);
        });

        graph.add_pass("ssao_blur", {rg_ssao_raw}, {rg_ssao_out}, [&](const rhi::RenderPassContext& ctx) {
            if (!ctx.cmd || !use_ssao_fxaa || !pp.enable_ssao || !bg_ssao_blur_.is_valid() || (!use_offscreen && is_vulkan_headless)) return;
            ctx.cmd->transition_texture(ssao_b_, rhi::TextureLayout::ColorAttachment);
            rhi::RenderingDesc pass{};
            pass.render_area = {0, 0, bloom_size_.x, bloom_size_.y};
            pass.color_attachments.push_back({
                .texture = ssao_b_,
                .load_op = rhi::LoadOp::DontCare,
                .store_op = rhi::StoreOp::Store,
            });
            ctx.cmd->begin_rendering(pass);
            ctx.cmd->set_viewport({0.0f, 0.0f, static_cast<f32>(bloom_size_.x), static_cast<f32>(bloom_size_.y), 0.0f, 1.0f});
            ctx.cmd->set_scissor({0, 0, bloom_size_.x, bloom_size_.y});
            const math::Vec4 params{
                1.0f / static_cast<f32>(bloom_size_.x),
                1.0f / static_cast<f32>(bloom_size_.y),
                240.0f,
                0.0f,
            };
            ctx.cmd->bind_pipeline(ssao_blur_pipeline_);
            ctx.cmd->bind_group(ssao_blur_pipeline_, 0, bg_ssao_blur_);
            ctx.cmd->push_constants(ssao_blur_pipeline_, std::as_bytes(std::span{&params, 1}), 0);
            ctx.cmd->draw(3);
            ctx.cmd->end_rendering();
            ctx.cmd->transition_texture(ssao_b_, rhi::TextureLayout::ShaderReadOnly);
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

        if (use_ssao_fxaa) {
            const auto rg_ldr = graph.create_resource("ldr_tonemap");
            graph.add_pass("tonemap", {rg_hdr, rg_bloom_out, rg_ssao_out}, {rg_ldr}, [&](const rhi::RenderPassContext& ctx) {
                if (!ctx.cmd || !bg_tonemap_.is_valid() || (!use_offscreen && is_vulkan_headless)) return;
                ctx.cmd->transition_texture(history_color_, rhi::TextureLayout::ShaderReadOnly);
                ctx.cmd->transition_texture(ldr_color_, rhi::TextureLayout::ColorAttachment);
                rhi::RenderingDesc pass{};
                pass.render_area = {0, 0, scene_size.x, scene_size.y};
                pass.color_attachments.push_back({
                    .texture = ldr_color_,
                    .load_op = rhi::LoadOp::DontCare,
                    .store_op = rhi::StoreOp::Store,
                });
                ctx.cmd->begin_rendering(pass);
                ctx.cmd->set_viewport({0.0f, 0.0f, static_cast<f32>(scene_size.x), static_cast<f32>(scene_size.y), 0.0f, 1.0f});
                ctx.cmd->set_scissor({0, 0, scene_size.x, scene_size.y});
                ctx.cmd->bind_pipeline(tonemap_pipeline_);
                ctx.cmd->bind_group(tonemap_pipeline_, 0, bg_tonemap_);
                ctx.cmd->push_constants(tonemap_pipeline_, std::as_bytes(std::span{&resolve, 1}), 0);
                ctx.cmd->draw(3);
                ctx.cmd->end_rendering();
                ctx.cmd->transition_texture(ldr_color_, rhi::TextureLayout::ShaderReadOnly);
            });

            graph.add_pass("fxaa", {rg_ldr}, {rg_color}, [&](const rhi::RenderPassContext& ctx) {
                if (!ctx.cmd || !bg_fxaa_.is_valid() || (!use_offscreen && is_vulkan_headless)) return;
                if (use_offscreen) {
                    ctx.cmd->transition_texture(offscreen_color_, rhi::TextureLayout::ColorAttachment);
                    ctx.cmd->transition_texture(hdr_depth_, rhi::TextureLayout::DepthStencilAttachment);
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
                const std::array<math::Vec4, 2> params{
                    math::Vec4{
                        1.0f / static_cast<f32>(std::max<u32>(scene_size.x, 1u)),
                        1.0f / static_cast<f32>(std::max<u32>(scene_size.y, 1u)),
                        pp.enable_fxaa ? 1.0f : 0.0f,
                        0.0f,
                    },
                    math::Vec4{pp.fxaa_contrast_threshold, pp.fxaa_relative_threshold, pp.fxaa_subpix_quality, 0.0f},
                };
                ctx.cmd->bind_pipeline(fxaa_pipeline_);
                ctx.cmd->bind_group(fxaa_pipeline_, 0, bg_fxaa_);
                ctx.cmd->push_constants(fxaa_pipeline_, std::as_bytes(std::span{params}), 0);
                // 描述符已经绑定，下一帧才使用交换后的目标。
                std::swap(ldr_color_, history_color_);
                std::swap(bg_tonemap_, history_tonemap_);
                std::swap(bg_fxaa_, history_fxaa_);
                previous_vp_ = vp_draw;
                history_valid_ = temporal;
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
            graph.add_pass("tonemap", {rg_hdr, rg_bloom_out, rg_ssao_out}, {rg_color}, [&](const rhi::RenderPassContext& ctx) {
                if (!ctx.cmd || !bg_tonemap_.is_valid() || (!use_offscreen && is_vulkan_headless)) return;
                ctx.cmd->transition_texture(history_color_, rhi::TextureLayout::ShaderReadOnly);
                if (use_offscreen) {
                    ctx.cmd->transition_texture(offscreen_color_, rhi::TextureLayout::ColorAttachment);
                    ctx.cmd->transition_texture(hdr_depth_, rhi::TextureLayout::DepthStencilAttachment);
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
                ctx.cmd->bind_pipeline(tonemap_pipeline_);
                ctx.cmd->bind_group(tonemap_pipeline_, 0, bg_tonemap_);
                ctx.cmd->push_constants(tonemap_pipeline_, std::as_bytes(std::span{&resolve, 1}), 0);
                ctx.cmd->draw(3);
                if (use_offscreen && debug_draw_.has_pipeline() && debug_draw_.line_count() > 0) {
                    debug_draw_.flush(device, ctx.cmd, vp_draw);
                }
                ctx.cmd->end_rendering();
                if (use_offscreen) {
                    ctx.cmd->transition_texture(offscreen_color_, rhi::TextureLayout::ShaderReadOnly);
                }
            });
        }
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
            draw_scene_geometry(ctx.cmd, pipeline_, transparent_pipeline_, water_pipeline_);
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
        const bool capture = is_vulkan_headless && overlay_color_.is_valid() && overlay_depth_.is_valid();
        if (!ctx.cmd || (is_vulkan_headless && !capture) || viewport_size.x == 0 || viewport_size.y == 0) {
            return;
        }
        if (!use_offscreen && !has_debug && !has_sprites && !has_ui) {
            return;
        }
        rhi::RenderingDesc pass{};
        pass.render_area = {0, 0, viewport_size.x, viewport_size.y};
        if (capture) {
            ctx.cmd->transition_texture(overlay_color_, rhi::TextureLayout::ColorAttachment);
            ctx.cmd->transition_texture(overlay_depth_, rhi::TextureLayout::DepthStencilAttachment);
        }
        pass.color_attachments.push_back({
            .texture = capture ? overlay_color_ : rhi::TextureHandle::invalid(),
            .load_op = use_offscreen ? rhi::LoadOp::Clear : rhi::LoadOp::Load,
            .store_op = rhi::StoreOp::Store,
            .clear_color = {0.05f, 0.06f, 0.09f, 1.0f},
        });
        pass.depth_attachment = rhi::DepthAttachment{
            .texture = capture ? overlay_depth_ : rhi::TextureHandle::invalid(),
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
        if (capture) ctx.cmd->transition_texture(overlay_color_, rhi::TextureLayout::ShaderReadOnly);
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

    if (motion) std::erase_if(motion_history_, [this](const auto& entry) {
        return entry.second.frame != temporal_frame_;
    });
    if (!exec_res || !draw_status) reset_temporal_history();
    if (!exec_res) {
        return std::unexpected(exec_res.error());
    }
    if (!draw_status) {
        return std::unexpected(draw_status.error());
    }
    return stats;
}

} // namespace vx::engine
