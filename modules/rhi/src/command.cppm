// ============================================================================
// 模块分区：vx.rhi:command（图形命令录制接口）
// 功能：面向现代动态渲染（Dynamic Rendering）定义帧内命令录制接口，
//       覆盖渲染作用域、视口/裁剪、管线与绑定组（Descriptor Set）/资源绑定、
//       Push Constants 以及绘制调用。
// 核心接口：
//   ICommandList（begin_rendering/end_rendering/transition_texture/set_viewport/set_scissor）
//   bind_pipeline/bind_group/bind_vertex_buffer/bind_index_buffer/push_constants/draw/draw_indexed
// 用法：
//   import vx.rhi;
//   // 在 device->begin_frame() 成功后录制：
//   cmd->begin_rendering(pass_desc);
//   cmd->bind_pipeline(pipeline);
//   cmd->bind_group(pipeline, 0, bind_group);
//   cmd->draw(3);
//   cmd->end_rendering();
// ============================================================================
export module vx.rhi:command;

import std;
import vx.core;
import :types;

export namespace vx::rhi {

// 图形命令录制抽象接口（每帧在 begin_frame 成功后获取）
class ICommandList {
public:
    virtual ~ICommandList() = default;

    // 开始/结束动态渲染作用域
    virtual void begin_rendering(const RenderingDesc& desc) = 0;
    virtual void end_rendering() = 0;

    // 显式转换纹理图像布局（例如在离屏深度渲染与着色器采样之间切换）
    virtual void transition_texture(TextureHandle texture, TextureLayout new_layout) = 0;

    // 设置视口与裁剪区域
    virtual void set_viewport(const Viewport& viewport) = 0;
    virtual void set_scissor(const Rect2D& scissor) = 0;

    // 绑定管线、描述符绑定组与顶点/索引缓冲
    virtual void bind_pipeline(PipelineHandle pipeline) = 0;
    virtual void bind_group(PipelineHandle pipeline, u32 set_index, BindGroupHandle group) = 0;
    virtual void bind_vertex_buffer(u32 binding, BufferHandle buffer, usize offset = 0) = 0;
    virtual void bind_index_buffer(BufferHandle buffer, usize offset = 0, bool use_u16 = false) = 0;

    // 推送常量数据
    virtual void push_constants(PipelineHandle pipeline, std::span<const byte> data, u32 offset = 0) = 0;

    // 绘制调用
    virtual void draw(u32 vertex_count, u32 instance_count = 1, u32 first_vertex = 0, u32 first_instance = 0) = 0;
    virtual void draw_indexed(
        u32 index_count,
        u32 instance_count = 1,
        u32 first_index = 0,
        i32 vertex_offset = 0,
        u32 first_instance = 0) = 0;
};

} // namespace vx::rhi
