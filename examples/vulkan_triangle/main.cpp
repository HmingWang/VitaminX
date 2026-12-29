import std;
import vx.core;
import vx.math;
import vx.text;
import vx.event;
import vx.io;
import vx.platform;
import vx.rhi;
import vx.rhi.vulkan;

namespace {

// 顶点结构：二维坐标 + RGB 颜色
struct Vertex {
    vx::math::Vec2 pos;
    vx::math::Vec3 color;
};

// 从磁盘读取 glslc 编译生成的 SPIR-V 二进制（按 u32 对齐）
vx::Result<std::vector<vx::u32>> load_spirv(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return vx::err(vx::ErrorCode::NotFound,
                       std::format("无法打开着色器文件: {}", path.string()));
    }
    const auto byte_size = static_cast<vx::usize>(file.tellg());
    if (byte_size == 0 || (byte_size % sizeof(vx::u32)) != 0) {
        return vx::err(vx::ErrorCode::InvalidArgument,
                       std::format("SPIR-V 文件大小非法: {}", path.string()));
    }
    std::vector<vx::u32> words(byte_size / sizeof(vx::u32));
    file.seekg(0, std::ios::beg);
    file.read(reinterpret_cast<char*>(words.data()), static_cast<std::streamsize>(byte_size));
    return words;
}

} // namespace

int main(int argc, char** argv) {
    bool headless = false;
    vx::u64 max_frames = 0; // 0 表示持续运行直到关闭窗口

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--headless") {
            headless = true;
        } else if (arg.starts_with("--frames=")) {
            if (auto parsed = vx::text::parse_u64(arg.substr(9)); parsed) {
                max_frames = *parsed;
            }
        }
    }

    vx::log::default_logger().set_level(vx::log::Level::Info);
    vx::log::CategoryLogger app_log("triangle");

    // 1. 创建窗口（无头模式下跳过窗口创建）
    std::unique_ptr<vx::platform::IWindow> window;
    if (!headless) {
        auto win_res = vx::platform::create_window({
            .title = "VitaminX - Vulkan C++ (vk::raii) 三角形",
            .width = 1280,
            .height = 720,
            .resizable = true,
            .vulkan_compatible = true,
        });
        if (!win_res) {
            app_log.error("创建窗口失败: {}", win_res.error().format());
            return 1;
        }
        window = std::move(*win_res);
    }

    // 2. 创建 Vulkan-Hpp C++ RAII 设备
    auto dev_res = vx::rhi::vulkan::create_vulkan_device({
        .app_name = "VitaminX-Triangle",
        .window = window.get(),
        .enable_validation = vx::platform::kIsDebug,
        .vsync = true,
    });
    if (!dev_res) {
        app_log.error("创建 Vulkan 设备失败: {}", dev_res.error().format());
        return 1;
    }
    auto device = std::move(*dev_res);

    // 3. 监听窗口尺寸变化并通知设备重建交换链
    vx::event::ScopedConnection resize_conn;
    if (window) {
        resize_conn = window->events().subscribe_scoped<vx::platform::WindowResizeEvent>(
            [&](const vx::platform::WindowResizeEvent& e) {
                device->on_resize(e.framebuffer_width, e.framebuffer_height);
            });
    }

    // 4. 加载 SPIR-V 着色器
    const std::filesystem::path shader_dir{VX_SHADER_DIR};
    const auto vert_spv = load_spirv(shader_dir / "triangle.vert.spv");
    const auto frag_spv = load_spirv(shader_dir / "triangle.frag.spv");
    if (!vert_spv || !frag_spv) {
        app_log.error("加载着色器失败");
        return 1;
    }

    auto vs = device->create_shader({vx::rhi::ShaderStage::Vertex, *vert_spv, "main", "triangle.vert"});
    auto fs = device->create_shader({vx::rhi::ShaderStage::Fragment, *frag_spv, "main", "triangle.frag"});
    if (!vs || !fs) {
        app_log.error("创建着色器模块失败");
        return 1;
    }

    // 5. 创建图形管线（动态渲染，无需 VkRenderPass）
    const vx::rhi::GraphicsPipelineDesc pipe_desc{
        .vertex_shader = *vs,
        .fragment_shader = *fs,
        .vertex_bindings = {{0, static_cast<vx::u32>(sizeof(Vertex)), false}},
        .vertex_attributes = {
            {0, 0, vx::rhi::Format::R32G32_Float, 0},
            {1, 0, vx::rhi::Format::R32G32B32_Float, static_cast<vx::u32>(sizeof(vx::math::Vec2))},
        },
        .topology = vx::rhi::PrimitiveTopology::TriangleList,
        .cull_mode = vx::rhi::CullMode::None,
        .front_face = vx::rhi::FrontFace::CounterClockwise,
        .color_format = device->swapchain_format(),
        .push_constant_size = static_cast<vx::u32>(sizeof(vx::math::Mat4)),
        .debug_name = "triangle_pipeline",
    };
    auto pipeline = device->create_graphics_pipeline(pipe_desc);
    if (!pipeline) {
        app_log.error("创建图形管线失败: {}", pipeline.error().format());
        return 1;
    }

    // 6. 创建并上传三角形顶点缓冲
    const std::array<Vertex, 3> vertices{{
        {{0.0f, -0.55f}, {1.0f, 0.25f, 0.25f}},
        {{0.55f, 0.45f}, {0.25f, 0.95f, 0.45f}},
        {{-0.55f, 0.45f}, {0.25f, 0.55f, 1.0f}},
    }};
    auto vb = device->create_buffer({
        .size = sizeof(vertices),
        .usage = vx::Flags<vx::rhi::BufferUsage>{vx::rhi::BufferUsage::Vertex},
        .memory = vx::rhi::MemoryUsage::CpuToGpu,
        .debug_name = "triangle_vb",
    });
    if (!vb) {
        app_log.error("创建顶点缓冲失败: {}", vb.error().format());
        return 1;
    }
    if (auto st = device->write_buffer(*vb, std::as_bytes(std::span{vertices})); !st) {
        app_log.error("上传顶点数据失败: {}", st.error().format());
        return 1;
    }

    // 7. 主渲染循环
    vx::time::FrameTimer timer(1.0 / 60.0);
    vx::u64 frame_index = 0;
    vx::f32 angle = 0.0f;

    while ((!window || !window->should_close()) && (max_frames == 0 || frame_index < max_frames)) {
        if (window) {
            window->poll_events();
            if (window->input().is_key_pressed(vx::platform::KeyCode::Escape)) {
                window->request_close();
            }
        }

        const vx::f32 dt = static_cast<vx::f32>(timer.tick());
        angle += dt * 1.2f;

        auto cmd_res = device->begin_frame();
        if (!cmd_res) {
            continue;
        }
        vx::rhi::ICommandList* cmd = *cmd_res;

        if (!headless) {
            const auto ext = device->swapchain_extent();
            const vx::f32 aspect = ext.y > 0 ? static_cast<vx::f32>(ext.x) / static_cast<vx::f32>(ext.y) : 1.0f;
            const vx::math::Mat4 mvp =
                vx::math::Mat4::scale({1.0f / aspect, 1.0f, 1.0f}) *
                vx::math::Mat4::rotation_z(angle);

            vx::rhi::RenderingDesc pass{};
            pass.render_area = {0, 0, ext.x, ext.y};
            pass.color_attachments.push_back({
                .load_op = vx::rhi::LoadOp::Clear,
                .store_op = vx::rhi::StoreOp::Store,
                .clear_color = {0.07f, 0.08f, 0.11f, 1.0f},
            });

            cmd->begin_rendering(pass);
            cmd->set_viewport({0.0f, 0.0f, static_cast<vx::f32>(ext.x), static_cast<vx::f32>(ext.y), 0.0f, 1.0f});
            cmd->set_scissor({0, 0, ext.x, ext.y});
            cmd->bind_pipeline(*pipeline);
            cmd->bind_vertex_buffer(0, *vb, 0);
            cmd->push_constants(*pipeline, std::as_bytes(std::span{&mvp, 1}));
            cmd->draw(3);
            cmd->end_rendering();
        }

        if (auto st = device->end_frame(); !st) {
            app_log.error("end_frame 失败: {}", st.error().format());
            break;
        }
        ++frame_index;
    }

    device->wait_idle();
    device->destroy_buffer(*vb);
    device->destroy_pipeline(*pipeline);
    device->destroy_shader(*fs);
    device->destroy_shader(*vs);

    app_log.info("Vulkan 三角形示例运行结束，共渲染 {} 帧（无头={}）", frame_index, headless);
    return 0;
}
