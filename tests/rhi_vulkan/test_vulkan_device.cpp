import std;
import vx.core;
import vx.rhi;
import vx.rhi.vulkan;
import vx.test;

namespace {

#if defined(VX_TEST_SHADER_DIR) || defined(VX_TEST_ENGINE_SHADER_DIR)
std::optional<std::vector<vx::u32>> try_load_spv(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return std::nullopt;
    }
    const auto sz = static_cast<vx::usize>(file.tellg());
    if (sz == 0 || (sz % sizeof(vx::u32)) != 0) {
        return std::nullopt;
    }
    std::vector<vx::u32> words(sz / sizeof(vx::u32));
    file.seekg(0, std::ios::beg);
    file.read(reinterpret_cast<char*>(words.data()), static_cast<std::streamsize>(sz));
    return words;
}
#endif

const vx::test::TestRegistrar t_vk_headless{"vulkan", "cpp_raii_device_buffer_pipeline_and_submit", [] {
    const auto adapters = vx::rhi::vulkan::enumerate_vulkan_adapters();
    if (!adapters && adapters.error().code == vx::ErrorCode::Unsupported)
        vx::test::skip_current_test(adapters.error().format());
    vx::test::require_true(adapters.has_value(), "枚举 Vulkan 设备失败");
    if (adapters->empty()) vx::test::skip_current_test("没有 Vulkan 物理设备");

    auto dev_res = vx::rhi::vulkan::create_vulkan_device({
        .app_name = "VitaminX-Vulkan-Test",
        .window = nullptr,
        .enable_validation = vx::platform::kIsDebug,
    });
    vx::test::require_true(dev_res.has_value(), "创建无头 Vulkan-Hpp RAII 设备失败");
    auto& dev = *dev_res;
    vx::test::expect_eq(dev->info().backend, vx::rhi::BackendType::Vulkan);
    vx::test::expect_true(dev->info().headless);

    // 测试真实 GPU HostVisible 缓冲区分配与写入
    auto vb = dev->create_buffer({
        .size = 256,
        .usage = vx::Flags<vx::rhi::BufferUsage>{vx::rhi::BufferUsage::Vertex},
        .memory = vx::rhi::MemoryUsage::CpuToGpu,
        .debug_name = "test_vb",
    });
    vx::test::expect_ok(vb);
    std::array<vx::byte, 64> payload{};
    payload[0] = vx::byte{0x42};
    vx::test::expect_ok(dev->write_buffer(*vb, payload));

    // 若示例着色器已编译，进一步验证真实 SPIR-V ShaderModule 与动态渲染管线创建
#ifdef VX_TEST_SHADER_DIR
    const std::filesystem::path shader_dir{VX_TEST_SHADER_DIR};
    const auto vs_spv = try_load_spv(shader_dir / "triangle.vert.spv");
    const auto fs_spv = try_load_spv(shader_dir / "triangle.frag.spv");
    if (vs_spv && fs_spv) {
        auto vs = dev->create_shader({vx::rhi::ShaderStage::Vertex, *vs_spv});
        auto fs = dev->create_shader({vx::rhi::ShaderStage::Fragment, *fs_spv});
        vx::test::expect_ok(vs);
        vx::test::expect_ok(fs);

        auto pipe = dev->create_graphics_pipeline({
            .vertex_shader = *vs,
            .fragment_shader = *fs,
            .vertex_bindings = {{0, 20, false}},
            .vertex_attributes = {
                {0, 0, vx::rhi::Format::R32G32_Float, 0},
                {1, 0, vx::rhi::Format::R32G32B32_Float, 8},
            },
            .color_format = vx::rhi::Format::B8G8R8A8_Srgb,
            .push_constant_size = 64,
        });
        vx::test::expect_ok(pipe);
        dev->destroy_pipeline(*pipe);
        dev->destroy_shader(*fs);
        dev->destroy_shader(*vs);
    }
#endif

    // 测试真实 GPU 纹理 Staging 上传、采样器、Uniform 缓冲、BindGroup 与 D32_Float 深度管线
    vx::test::expect_eq(dev->swapchain_depth_format(), vx::rhi::Format::D32_Float);

    auto tex = dev->create_texture({
        .width = 4,
        .height = 4,
        .mip_levels = 3,
        .format = vx::rhi::Format::R8G8B8A8_Srgb,
        .usage = vx::Flags<vx::rhi::TextureUsage>{vx::rhi::TextureUsage::Sampled},
        .debug_name = "test_tex",
    });
    vx::test::expect_ok(tex);
    std::array<vx::byte, (16 + 4 + 1) * 4> tex_pixels{};
    tex_pixels.fill(vx::byte{0xFF});
    vx::test::expect_ok(dev->write_texture(*tex, tex_pixels));

    auto smp = dev->create_sampler({
        .min_filter = vx::rhi::FilterMode::Linear,
        .mag_filter = vx::rhi::FilterMode::Linear,
        .max_anisotropy = 8.0f,
    });
    vx::test::expect_ok(smp);

    // 离屏 D32_Float 阴影贴图与 ClampToBorder 采样器
    auto shadow_tex = dev->create_texture({
        .width = 256,
        .height = 256,
        .format = vx::rhi::Format::D32_Float,
        .usage = vx::Flags<vx::rhi::TextureUsage>{vx::rhi::TextureUsage::DepthStencilAttachment} |
                 vx::rhi::TextureUsage::Sampled,
        .debug_name = "test_shadow_map",
    });
    vx::test::expect_ok(shadow_tex);
    auto shadow_smp = dev->create_sampler({
        .min_filter = vx::rhi::FilterMode::Linear,
        .mag_filter = vx::rhi::FilterMode::Linear,
        .address_u = vx::rhi::AddressMode::ClampToBorder,
        .address_v = vx::rhi::AddressMode::ClampToBorder,
        .address_w = vx::rhi::AddressMode::ClampToBorder,
    });
    vx::test::expect_ok(shadow_smp);

    // 与 mesh3d 的场景常量及八个采样器保持一致。
    std::array<float, 592 / sizeof(float)> scene{};
    auto ubo = dev->create_buffer({
        .size = sizeof(scene),
        .usage = vx::Flags<vx::rhi::BufferUsage>{vx::rhi::BufferUsage::Uniform},
        .memory = vx::rhi::MemoryUsage::CpuToGpu,
        .debug_name = "test_ubo",
        .per_frame_uniform = true,
    });
    vx::test::require_true(ubo.has_value());
    // 写入及描述符范围均受单帧大小限制，不能借用对齐填充或下一帧的空间。
    vx::test::expect_err(dev->write_buffer(*ubo, payload, sizeof(scene)), vx::ErrorCode::OutOfRange);
    vx::test::expect_err(dev->create_bind_group({
        .bindings = {{.buffer = *ubo, .buffer_range = sizeof(scene) + 1}},
    }), vx::ErrorCode::OutOfRange);
    vx::rhi::BindGroupDesc group{};
    group.bindings.push_back({.binding = 0, .type = vx::rhi::BindingType::UniformBuffer, .buffer = *ubo});
    for (vx::u32 i = 1; i <= 8; ++i) {
        group.bindings.push_back({.binding = i, .type = vx::rhi::BindingType::CombinedImageSampler,
                                  .texture = i == 2 ? *shadow_tex : *tex, .sampler = i == 2 ? *shadow_smp : *smp});
    }
    auto bg = dev->create_bind_group(group);
    vx::test::require_true(bg.has_value());

#ifdef VX_TEST_ENGINE_SHADER_DIR
    const std::filesystem::path eng_shader_dir{VX_TEST_ENGINE_SHADER_DIR};
    const auto mvs_spv = try_load_spv(eng_shader_dir / "mesh3d.vert.spv");
    const auto mfs_spv = try_load_spv(eng_shader_dir / "mesh3d.frag.spv");
    const auto svs_spv = try_load_spv(eng_shader_dir / "shadow_depth.vert.spv");
    const auto dvs_spv = try_load_spv(eng_shader_dir / "debug_line.vert.spv");
    const auto dfs_spv = try_load_spv(eng_shader_dir / "debug_line.frag.spv");
    const auto pvs_spv = try_load_spv(eng_shader_dir / "sprite2d.vert.spv");
    const auto pfs_spv = try_load_spv(eng_shader_dir / "sprite2d.frag.spv");

    if (mvs_spv && mfs_spv && svs_spv && dvs_spv && dfs_spv && pvs_spv && pfs_spv) {
        auto mvs = dev->create_shader({vx::rhi::ShaderStage::Vertex, *mvs_spv});
        auto mfs = dev->create_shader({vx::rhi::ShaderStage::Fragment, *mfs_spv});
        auto svs = dev->create_shader({vx::rhi::ShaderStage::Vertex, *svs_spv});
        auto dvs = dev->create_shader({vx::rhi::ShaderStage::Vertex, *dvs_spv});
        auto dfs = dev->create_shader({vx::rhi::ShaderStage::Fragment, *dfs_spv});
        auto pvs = dev->create_shader({vx::rhi::ShaderStage::Vertex, *pvs_spv});
        auto pfs = dev->create_shader({vx::rhi::ShaderStage::Fragment, *pfs_spv});
        vx::test::expect_ok(mvs); vx::test::expect_ok(mfs);
        vx::test::expect_ok(svs);
        vx::test::expect_ok(dvs); vx::test::expect_ok(dfs);
        vx::test::expect_ok(pvs); vx::test::expect_ok(pfs);

        // 1) PBR 主管线
        std::vector<vx::rhi::BindingType> layout;
        for (const auto& binding : group.bindings) layout.push_back(binding.type);
        auto eng_pipe = dev->create_graphics_pipeline({
            .vertex_shader = *mvs,
            .fragment_shader = *mfs,
            .vertex_bindings = {{0, 64, false}},
            .vertex_attributes = {
                {0, 0, vx::rhi::Format::R32G32B32_Float, 0},
                {1, 0, vx::rhi::Format::R32G32B32_Float, 12},
                {2, 0, vx::rhi::Format::R32G32B32A32_Float, 24},
                {3, 0, vx::rhi::Format::R32G32_Float, 40},
                {4, 0, vx::rhi::Format::R32G32B32A32_Float, 48},
            },
            .cull_mode = vx::rhi::CullMode::None,
            .color_format = vx::rhi::Format::R8G8B8A8_Unorm,
            .depth_format = vx::rhi::Format::D32_Float,
            .depth_test_enable = true,
            .depth_write_enable = true,
            .depth_compare_op = vx::rhi::CompareOp::Less,
            .push_constant_size = 112,
            .bind_group_layout = layout,
        });
        vx::test::require_true(eng_pipe.has_value());

        // 模拟起跳、腾空与落地，两个帧槽复用时都要反转中心像素的覆盖状态。
        constexpr float triangle[][16] = {
            {-1,-1,0.5f, 0,0,1, 1,1,1,1, 0,0, 1,0,0,1},
            { 3,-1,0.5f, 0,0,1, 1,1,1,1, 1,0, 1,0,0,1},
            {-1, 3,0.5f, 0,0,1, 1,1,1,1, 0,1, 1,0,0,1},
        };
        vx::test::expect_ok(dev->write_buffer(*vb, std::as_bytes(std::span{triangle})));
        std::array<float, 112 / sizeof(float)> draw{};
        draw[0] = draw[5] = draw[10] = draw[15] = 1.0f;
        draw[16] = draw[17] = draw[18] = draw[19] = 1.0f;
        scene[0] = scene[5] = scene[10] = scene[15] = 1.0f;
        auto depth = dev->create_texture({
            .width = 8, .height = 8, .format = vx::rhi::Format::D32_Float,
            .usage = vx::Flags{vx::rhi::TextureUsage::DepthStencilAttachment} | vx::rhi::TextureUsage::Sampled,
        });
        vx::test::require_true(depth.has_value());
        constexpr std::array<bool, 4> visible{true, false, false, true};
        std::array<vx::rhi::TextureHandle, visible.size()> targets{};
        for (auto& target : targets) {
            auto color = dev->create_texture({
                .width = 8, .height = 8, .format = vx::rhi::Format::R8G8B8A8_Unorm,
                .usage = vx::Flags{vx::rhi::TextureUsage::ColorAttachment} |
                         vx::rhi::TextureUsage::Sampled | vx::rhi::TextureUsage::TransferSrc,
            });
            vx::test::require_true(color.has_value());
            target = *color;
        }
        for (vx::usize i = 0; i < targets.size(); ++i) {
            auto frame = dev->begin_frame();
            vx::test::require_true(frame.has_value());
            auto* cmd = *frame;
            scene[13] = visible[i] ? 0.0f : 4.0f;
            vx::test::expect_ok(dev->write_buffer(*ubo, std::as_bytes(std::span{scene})));
            cmd->transition_texture(*shadow_tex, vx::rhi::TextureLayout::ShaderReadOnly);
            cmd->transition_texture(targets[i], vx::rhi::TextureLayout::ColorAttachment);
            cmd->transition_texture(*depth, vx::rhi::TextureLayout::DepthStencilAttachment);
            cmd->begin_rendering({
                .render_area = {0, 0, 8, 8},
                .color_attachments = {{.texture = targets[i], .clear_color = {0, 0, 0, 0}}},
                .depth_attachment = vx::rhi::DepthAttachment{.texture = *depth},
            });
            cmd->set_viewport({0, 0, 8, 8, 0, 1});
            cmd->set_scissor({0, 0, 8, 8});
            cmd->bind_pipeline(*eng_pipe);
            cmd->bind_group(*eng_pipe, 0, *bg);
            cmd->bind_vertex_buffer(0, *vb);
            cmd->push_constants(*eng_pipe, std::as_bytes(std::span{draw}));
            cmd->draw(3);
            cmd->end_rendering();
            cmd->transition_texture(*depth, vx::rhi::TextureLayout::ShaderReadOnly);
            cmd->transition_texture(targets[i], vx::rhi::TextureLayout::ShaderReadOnly);
            vx::test::expect_ok(dev->end_frame());
        }
        for (vx::usize i = 0; i < targets.size(); ++i) {
            const auto pixels = dev->read_rgba8(targets[i]);
            vx::test::require_true(pixels && pixels->size() == 8 * 8 * 4);
            vx::test::expect_eq((*pixels)[(4 * 8 + 4) * 4 + 3], static_cast<vx::u8>(visible[i] ? 255 : 0));
            dev->destroy_texture(targets[i]);
        }
        dev->destroy_texture(*depth);

        // 2) 纯深度阴影管线
        auto shadow_pipe = dev->create_graphics_pipeline({
            .vertex_shader = *svs,
            .fragment_shader = vx::rhi::ShaderHandle::invalid(),
            .vertex_bindings = {{0, 64, false}},
            .vertex_attributes = {{0, 0, vx::rhi::Format::R32G32B32_Float, 0}},
            .cull_mode = vx::rhi::CullMode::Back,
            .color_format = vx::rhi::Format::Undefined,
            .depth_format = vx::rhi::Format::D32_Float,
            .depth_test_enable = true,
            .depth_write_enable = true,
            .depth_bias_enable = true,
            .push_constant_size = 64,
        });
        vx::test::expect_ok(shadow_pipe);

        // 3) DebugDraw 线框管线
        auto dbg_pipe = dev->create_graphics_pipeline({
            .vertex_shader = *dvs,
            .fragment_shader = *dfs,
            .vertex_bindings = {{0, 28, false}},
            .vertex_attributes = {
                {0, 0, vx::rhi::Format::R32G32B32_Float, 0},
                {1, 0, vx::rhi::Format::R32G32B32A32_Float, 12},
            },
            .topology = vx::rhi::PrimitiveTopology::LineList,
            .color_format = vx::rhi::Format::B8G8R8A8_Srgb,
            .depth_format = vx::rhi::Format::D32_Float,
            .depth_test_enable = true,
            .depth_write_enable = false,
            .enable_blend = true,
            .push_constant_size = 64,
        });
        vx::test::expect_ok(dbg_pipe);

        // 4) Renderer2D 精灵管线
        auto spr_pipe = dev->create_graphics_pipeline({
            .vertex_shader = *pvs,
            .fragment_shader = *pfs,
            .vertex_bindings = {{0, 32, false}},
            .vertex_attributes = {
                {0, 0, vx::rhi::Format::R32G32_Float, 0},
                {1, 0, vx::rhi::Format::R32G32_Float, 8},
                {2, 0, vx::rhi::Format::R32G32B32A32_Float, 16},
            },
            .color_format = vx::rhi::Format::B8G8R8A8_Srgb,
            .depth_format = vx::rhi::Format::D32_Float,
            .enable_blend = true,
            .push_constant_size = 64,
            .bind_group_layout = {vx::rhi::BindingType::CombinedImageSampler},
        });
        vx::test::expect_ok(spr_pipe);

        dev->destroy_pipeline(*spr_pipe);
        dev->destroy_pipeline(*dbg_pipe);
        dev->destroy_pipeline(*shadow_pipe);
        dev->destroy_pipeline(*eng_pipe);
        dev->destroy_shader(*pfs); dev->destroy_shader(*pvs);
        dev->destroy_shader(*dfs); dev->destroy_shader(*dvs);
        dev->destroy_shader(*svs);
        dev->destroy_shader(*mfs); dev->destroy_shader(*mvs);
    }
#endif

    // 提交一帧并验证离屏阴影纹理布局转换（Undefined -> DepthStencilAttachment -> ShaderReadOnly）
    auto cmd = dev->begin_frame();
    vx::test::expect_ok(cmd);
    (*cmd)->transition_texture(*shadow_tex, vx::rhi::TextureLayout::DepthStencilAttachment);
    (*cmd)->transition_texture(*shadow_tex, vx::rhi::TextureLayout::ShaderReadOnly);
    vx::test::expect_ok(dev->end_frame());
    dev->wait_idle();

    dev->destroy_bind_group(*bg);
    dev->destroy_buffer(*ubo);
    dev->destroy_sampler(*shadow_smp);
    dev->destroy_texture(*shadow_tex);
    dev->destroy_sampler(*smp);
    dev->destroy_texture(*tex);
    dev->destroy_buffer(*vb);
}};

} // namespace
