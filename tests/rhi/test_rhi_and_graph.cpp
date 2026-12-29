import std;
import vx.core;
import vx.rhi;
import vx.test;

namespace {

const vx::test::TestRegistrar t_null_rhi{"rhi", "null_device_lifecycle_and_frame", [] {
    auto dev = vx::rhi::create_null_device("Test Null GPU");
    vx::test::expect_eq(dev->info().backend, vx::rhi::BackendType::Null);

    auto vb = dev->create_buffer({
        .size = 128,
        .usage = vx::Flags<vx::rhi::BufferUsage>{vx::rhi::BufferUsage::Vertex},
        .memory = vx::rhi::MemoryUsage::CpuToGpu,
    });
    vx::test::expect_ok(vb);
    std::array<vx::byte, 16> data{};
    vx::test::expect_ok(dev->write_buffer(*vb, data));
    vx::test::expect_err(dev->write_buffer(*vb, data, 120), vx::ErrorCode::OutOfRange);

    const std::array<vx::u32, 4> dummy_spv{0x07230203u, 0u, 0u, 0u};
    auto vs = dev->create_shader({vx::rhi::ShaderStage::Vertex, dummy_spv});
    auto fs = dev->create_shader({vx::rhi::ShaderStage::Fragment, dummy_spv});
    vx::test::expect_ok(vs);
    vx::test::expect_ok(fs);

    auto pipe = dev->create_graphics_pipeline({
        .vertex_shader = *vs,
        .fragment_shader = *fs,
    });
    vx::test::expect_ok(pipe);

    auto cmd = dev->begin_frame();
    vx::test::expect_ok(cmd);
    (*cmd)->begin_rendering({});
    (*cmd)->bind_pipeline(*pipe);
    (*cmd)->bind_vertex_buffer(0, *vb);
    (*cmd)->draw(3);
    (*cmd)->end_rendering();
    vx::test::expect_ok(dev->end_frame());

    // 测试深度格式、纹理、采样器与 BindGroup 生命周期及参数校验
    vx::test::expect_eq(dev->swapchain_depth_format(), vx::rhi::Format::D32_Float);
    auto tex = dev->create_texture({
        .width = 2,
        .height = 2,
        .format = vx::rhi::Format::R8G8B8A8_Srgb,
        .usage = vx::Flags<vx::rhi::TextureUsage>{vx::rhi::TextureUsage::Sampled},
    });
    vx::test::expect_ok(tex);
    std::array<vx::byte, 16> pixels{};
    vx::test::expect_ok(dev->write_texture(*tex, pixels));
    std::array<vx::byte, 8> bad_pixels{};
    vx::test::expect_err(dev->write_texture(*tex, bad_pixels), vx::ErrorCode::InvalidArgument);

    auto smp = dev->create_sampler({
        .address_u = vx::rhi::AddressMode::ClampToBorder,
        .address_v = vx::rhi::AddressMode::ClampToBorder,
    });
    vx::test::expect_ok(smp);

    // 验证纯深度专用阴影管线（无片元着色器、无颜色附件）与布局转换接口
    auto shadow_pipe = dev->create_graphics_pipeline({
        .vertex_shader = *vs,
        .fragment_shader = vx::rhi::ShaderHandle::invalid(),
        .color_format = vx::rhi::Format::Undefined,
        .depth_format = vx::rhi::Format::D32_Float,
        .depth_test_enable = true,
        .depth_write_enable = true,
        .depth_bias_enable = true,
    });
    vx::test::expect_ok(shadow_pipe);
    auto cmd2 = dev->begin_frame();
    vx::test::expect_ok(cmd2);
    (*cmd2)->transition_texture(*tex, vx::rhi::TextureLayout::ShaderReadOnly);
    vx::test::expect_ok(dev->end_frame());
    dev->destroy_pipeline(*shadow_pipe);

    auto ubo = dev->create_buffer({
        .size = 64,
        .usage = vx::Flags<vx::rhi::BufferUsage>{vx::rhi::BufferUsage::Uniform},
        .memory = vx::rhi::MemoryUsage::CpuToGpu,
    });
    vx::test::expect_ok(ubo);

    auto bg = dev->create_bind_group({
        .bindings = {
            {.binding = 0, .type = vx::rhi::BindingType::UniformBuffer, .buffer = *ubo},
            {.binding = 1, .type = vx::rhi::BindingType::CombinedImageSampler, .texture = *tex, .sampler = *smp},
        },
    });
    vx::test::expect_ok(bg);

    dev->destroy_bind_group(*bg);
    dev->destroy_buffer(*ubo);
    dev->destroy_sampler(*smp);
    dev->destroy_texture(*tex);

    dev->destroy_buffer(*vb);
    dev->destroy_pipeline(*pipe);
    dev->destroy_shader(*fs);
    dev->destroy_shader(*vs);
}};

const vx::test::TestRegistrar t_graph{"rhi", "render_graph_sort_cull_and_cycle", [] {
    vx::rhi::RenderGraph graph;
    const auto shadow = graph.create_resource("shadow_map");
    const auto gbuffer = graph.create_resource("gbuffer");
    const auto color = graph.create_resource("color");
    const auto dead_tex = graph.create_resource("unused");

    std::vector<std::string> exec_order;
    graph.add_pass("shadow", {}, {shadow}, [&](const vx::rhi::RenderPassContext&) {
        exec_order.push_back("shadow");
    });
    graph.add_pass("unused_pass", {}, {dead_tex}, [&](const vx::rhi::RenderPassContext&) {
        exec_order.push_back("unused_pass");
    });
    graph.add_pass("geometry", {}, {gbuffer}, [&](const vx::rhi::RenderPassContext&) {
        exec_order.push_back("geometry");
    });
    graph.add_pass("lighting", {shadow, gbuffer}, {color}, [&](const vx::rhi::RenderPassContext&) {
        exec_order.push_back("lighting");
    });
    graph.mark_output(color);

    const auto compiled = graph.compile();
    vx::test::expect_ok(compiled);
    // unused_pass 应被自动裁剪，仅保留 3 个有效 Pass 且 lighting 位于最后
    vx::test::require_true(compiled->size() == 3, "无用 Pass 应被裁剪");
    vx::test::expect_eq(compiled->back(), std::string{"lighting"});

    auto dev = vx::rhi::create_null_device();
    auto cmd = dev->begin_frame();
    vx::test::expect_ok(graph.execute(*cmd));
    vx::test::expect_eq(exec_order.size(), vx::usize{3});
    vx::test::expect_eq(exec_order.back(), std::string{"lighting"});
    (void)dev->end_frame();
}};

} // namespace
