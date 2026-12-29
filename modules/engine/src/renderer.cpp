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
    TextureAssetHandle texture{TextureAssetHandle::invalid()};
    math::Mat4 model{math::Mat4::identity()};
    math::Color base_color{math::Color::white()};
    MaterialParams material{};
    f32 view_depth{0.0f};
};

} // namespace

Status SceneRenderer::initialize(
    rhi::IDevice& device,
    AssetManager& assets,
    const SceneRendererConfig& config) {
    shutdown(device);
    config_ = config;

    // 按需初始化 DebugDraw 与 Renderer2D 子渲染器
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

    // 1. 创建 320B 场景 UBO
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

    // 2. 创建离屏方向光 D32_Float 阴影贴图与边界采样器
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

    // 3. 创建纯深度阴影管线（无片元着色器、无颜色附件、启用深度偏移防止阴影痤疮）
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
            .vertex_attributes = {
                {0, 0, rhi::Format::R32G32B32_Float, 0},
            },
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

    // 4. 创建主 PBR 图形管线（Set 0: 0=UBO, 1=albedo, 2=shadow_map）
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

    const rhi::GraphicsPipelineDesc desc{
        .vertex_shader = *vs,
        .fragment_shader = *fs,
        .vertex_bindings = {
            {0, static_cast<u32>(sizeof(Vertex3D)), false},
        },
        .vertex_attributes = {
            {0, 0, rhi::Format::R32G32B32_Float, 0},
            {1, 0, rhi::Format::R32G32B32_Float, static_cast<u32>(sizeof(math::Vec3))},
            {2, 0, rhi::Format::R32G32B32A32_Float, static_cast<u32>(sizeof(math::Vec3) * 2)},
            {3, 0, rhi::Format::R32G32_Float, static_cast<u32>(sizeof(math::Vec3) * 2 + sizeof(math::Color))},
        },
        .topology = rhi::PrimitiveTopology::TriangleList,
        .cull_mode = config_.enable_backface_culling ? rhi::CullMode::Back : rhi::CullMode::None,
        .front_face = rhi::FrontFace::CounterClockwise,
        .color_format = device.swapchain_format(),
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
        },
        .debug_name = "engine_pbr_pipeline",
    };

    auto pipe_res = device.create_graphics_pipeline(desc);
    if (!pipe_res) {
        shutdown(device);
        return std::unexpected(pipe_res.error());
    }
    pipeline_ = *pipe_res;
    return ok();
}

void SceneRenderer::shutdown(rhi::IDevice& device) {
    disable_viewport_target(device);
    debug_draw_.shutdown(device);
    renderer2d_.shutdown(device);
    ui_renderer_.shutdown(device);

    for (const auto& [key, entry] : bind_group_cache_) {
        (void)key;
        if (entry.group.is_valid()) {
            device.destroy_bind_group(entry.group);
        }
    }
    bind_group_cache_.clear();

    if (pipeline_.is_valid()) {
        device.destroy_pipeline(pipeline_);
        pipeline_ = rhi::PipelineHandle::invalid();
    }
    if (shadow_pipeline_.is_valid()) {
        device.destroy_pipeline(shadow_pipeline_);
        shadow_pipeline_ = rhi::PipelineHandle::invalid();
    }
    if (shadow_sampler_.is_valid()) {
        device.destroy_sampler(shadow_sampler_);
        shadow_sampler_ = rhi::SamplerHandle::invalid();
    }
    if (shadow_texture_.is_valid()) {
        device.destroy_texture(shadow_texture_);
        shadow_texture_ = rhi::TextureHandle::invalid();
    }
    if (scene_ubo_.is_valid()) {
        device.destroy_buffer(scene_ubo_);
        scene_ubo_ = rhi::BufferHandle::invalid();
    }
}

Result<rhi::BindGroupHandle> SceneRenderer::get_or_create_bind_group(
    rhi::IDevice& device,
    AssetManager& assets,
    TextureAssetHandle tex_handle) {
    TextureAssetHandle resolved = tex_handle;
    if (!resolved.is_valid() || !assets.get_texture(resolved)) {
        auto white_res = assets.white_texture();
        if (!white_res) {
            return std::unexpected(white_res.error());
        }
        resolved = *white_res;
    }

    const GpuTexture* gpu_tex = assets.get_texture(resolved);
    if (!gpu_tex) {
        return err(ErrorCode::NotFound, "无法解析纹理资产用于 BindGroup");
    }

    if (auto it = bind_group_cache_.find(resolved.raw()); it != bind_group_cache_.end()) {
        if (it->second.rhi_texture == gpu_tex->texture && it->second.group.is_valid()) {
            return it->second.group;
        }
        // 热重载更换底层纹理句柄时销毁旧 BindGroup 并重建
        if (it->second.group.is_valid()) {
            device.destroy_bind_group(it->second.group);
        }
        bind_group_cache_.erase(it);
    }

    auto sampler_res = assets.default_sampler();
    if (!sampler_res) {
        return std::unexpected(sampler_res.error());
    }

    rhi::BindGroupDesc bg_desc{};
    bg_desc.bindings.push_back({
        .binding = 0,
        .type = rhi::BindingType::UniformBuffer,
        .buffer = scene_ubo_,
        .buffer_offset = 0,
        .buffer_range = sizeof(SceneUniformData),
    });
    bg_desc.bindings.push_back({
        .binding = 1,
        .type = rhi::BindingType::CombinedImageSampler,
        .texture = gpu_tex->texture,
        .sampler = *sampler_res,
    });
    bg_desc.bindings.push_back({
        .binding = 2,
        .type = rhi::BindingType::CombinedImageSampler,
        .texture = shadow_texture_,
        .sampler = shadow_sampler_,
    });

    auto bg_res = device.create_bind_group(bg_desc);
    if (!bg_res) {
        return std::unexpected(bg_res.error());
    }
    bind_group_cache_.emplace(resolved.raw(), CachedBindGroup{gpu_tex->texture, *bg_res});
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
        .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::ColorAttachment} |
                 rhi::TextureUsage::Sampled,
        .debug_name = "editor_viewport_color",
    });
    if (!color_res) {
        return std::unexpected(color_res.error());
    }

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
    if (offscreen_depth_.is_valid()) {
        device.destroy_texture(offscreen_depth_);
        offscreen_depth_ = rhi::TextureHandle::invalid();
    }
    if (offscreen_color_.is_valid()) {
        device.destroy_texture(offscreen_color_);
        offscreen_color_ = rhi::TextureHandle::invalid();
    }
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

    // 1. 解析相机观察矩阵、投影矩阵（优先使用外部编辑相机覆盖）与方向光阴影矩阵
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

    // 2. 收集场景点光源（最多 4 盏）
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
            .point_lights = gpu_lights,
        };
        if (auto st = device.write_buffer(scene_ubo_, std::as_bytes(std::span{&ubo, 1}), 0); !st) {
            return std::unexpected(st.error());
        }
    }

    // 3. 收集可见与投射阴影网格对象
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
                .texture = mr.texture,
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

    stats.visible_draw_calls = static_cast<u32>(draw_list.size());
    stats.shadow_draw_calls = shadows_active ? static_cast<u32>(shadow_list.size()) : 0u;
    for (const auto& item : draw_list) {
        stats.triangle_count += item.mesh->index_count / 3u;
    }

    stats.debug_line_count = static_cast<u32>(debug_draw_.line_count());
    stats.sprite_count = renderer2d_.stats().sprite_count;
    stats.sprite_batch_count = renderer2d_.stats().batch_count;
    stats.ui_draw_cmd_count = ui_renderer_.stats().draw_cmd_count;
    stats.ui_vertex_count = ui_renderer_.stats().vertex_count;

    const bool is_vulkan_headless =
        (device.info().backend == rhi::BackendType::Vulkan && device.info().headless);

    // 4. 通过 3-Pass RenderGraph 编排：shadow_map -> scene_main -> overlay
    Status draw_status = ok();
    rhi::RenderGraph graph;
    const auto rg_shadow = graph.create_resource("shadow_map");
    const auto rg_color = graph.create_resource("scene_color");
    const auto rg_backbuffer = graph.create_resource("backbuffer");

    graph.add_pass("shadow_map", {}, {rg_shadow}, [&](const rhi::RenderPassContext& ctx) {
        if (!ctx.cmd || !shadows_active) {
            return;
        }
        // 离屏阴影 Pass 面向独立 D32_Float 纹理，无头 Vulkan 模式下也可真实提交 GPU 执行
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

    graph.add_pass("scene_main", {rg_shadow}, {rg_color}, [&](const rhi::RenderPassContext& ctx) {
        if (!ctx.cmd || !pipeline_.is_valid()) {
            return;
        }
        if (!use_offscreen && is_vulkan_headless) {
            return;
        }
        if (scene_size.x == 0 || scene_size.y == 0) {
            return;
        }

        std::vector<rhi::BindGroupHandle> groups;
        groups.reserve(draw_list.size());
        for (const auto& item : draw_list) {
            auto bg = get_or_create_bind_group(device, assets, item.texture);
            if (!bg) {
                draw_status = std::unexpected(bg.error());
                return;
            }
            groups.push_back(*bg);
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
        ctx.cmd->set_viewport({
            0.0f, 0.0f,
            static_cast<f32>(scene_size.x),
            static_cast<f32>(scene_size.y),
            0.0f, 1.0f,
        });
        ctx.cmd->set_scissor({0, 0, scene_size.x, scene_size.y});
        ctx.cmd->bind_pipeline(pipeline_);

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
            };

            ctx.cmd->bind_group(pipeline_, 0, groups[i]);
            ctx.cmd->bind_vertex_buffer(0, item.mesh->vertex_buffer, 0);
            ctx.cmd->bind_index_buffer(item.mesh->index_buffer, 0, false);
            ctx.cmd->push_constants(pipeline_, std::as_bytes(std::span{&pc, 1}), 0);
            ctx.cmd->draw_indexed(item.mesh->index_count);
        }

        // 离屏模式下将 3D 调试线框（网格、选中 AABB、射线）直接绘制到视口纹理中
        if (use_offscreen && debug_draw_.has_pipeline() && debug_draw_.line_count() > 0) {
            debug_draw_.flush(device, ctx.cmd, vp_draw);
        }

        ctx.cmd->end_rendering();
        if (use_offscreen) {
            ctx.cmd->transition_texture(offscreen_color_, rhi::TextureLayout::ShaderReadOnly);
        }
    });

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
        ctx.cmd->set_viewport({
            0.0f, 0.0f,
            static_cast<f32>(viewport_size.x),
            static_cast<f32>(viewport_size.y),
            0.0f, 1.0f,
        });
        ctx.cmd->set_scissor({0, 0, viewport_size.x, viewport_size.y});

        if (has_debug) {
            debug_draw_.flush(device, ctx.cmd, vp_draw);
        }
        if (has_sprites) {
            renderer2d_.flush(device, assets, ctx.cmd);
        }
        if (has_ui) {
            ui_renderer_.flush(device, ctx.cmd, viewport_size);
        }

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

    if (!exec_res) {
        return std::unexpected(exec_res.error());
    }
    if (!draw_status) {
        return std::unexpected(draw_status.error());
    }
    return stats;
}

} // namespace vx::engine
