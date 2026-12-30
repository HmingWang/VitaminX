// ============================================================================
// 模块分区：vx.rhi:device（GPU 设备抽象接口）
// 功能：统一封装缓冲、纹理、采样器、绑定组、着色器、图形管线的创建与销毁，
//       以及帧生命周期（begin/end）、交换链格式/深度格式/尺寸查询与空闲等待，
//       并提供无 GPU 环境使用的 Null 设备实现。
// 核心接口：
//   IDevice（info/swapchain_format/swapchain_depth_format/swapchain_extent）
//   create_*/destroy_*/write_buffer/write_texture/begin_frame/end_frame/on_resize/wait_idle
//   create_null_device(adapter_name)
// 用法：
//   import vx.rhi;
//   auto dev = vx::rhi::create_null_device();
//   auto buf = dev->create_buffer({.size = 64, .usage = vx::rhi::BufferUsage::Uniform});
//   dev->destroy_buffer(*buf);
// ============================================================================
export module vx.rhi:device;

import std;
import vx.core;
import vx.math;
import :types;
import :command;

export namespace vx::rhi {

// 跨后端 GPU 设备抽象接口
class IDevice : public NonMovable {
public:
    virtual ~IDevice() = default;

    // 查询设备与后端信息
    virtual const DeviceInfo& info() const noexcept = 0;

    // 查询当前交换链输出格式、深度缓冲格式与像素尺寸（无头模式下返回默认值）
    virtual Format swapchain_format() const noexcept = 0;
    virtual Format swapchain_depth_format() const noexcept = 0;
    virtual math::Vec2u swapchain_extent() const noexcept = 0;

    // 资源创建与销毁
    virtual Result<BufferHandle> create_buffer(const BufferDesc& desc) = 0;
    virtual void destroy_buffer(BufferHandle handle) = 0;
    virtual Status write_buffer(BufferHandle handle, std::span<const byte> data, usize offset = 0) = 0;

    virtual Result<TextureHandle> create_texture(const TextureDesc& desc) = 0;
    virtual void destroy_texture(TextureHandle handle) = 0;
    virtual Status write_texture(TextureHandle handle, std::span<const byte> rgba_pixels) = 0;

    virtual Result<SamplerHandle> create_sampler(const SamplerDesc& desc) = 0;
    virtual void destroy_sampler(SamplerHandle handle) = 0;

    virtual Result<BindGroupHandle> create_bind_group(const BindGroupDesc& desc) = 0;
    virtual void destroy_bind_group(BindGroupHandle handle) = 0;

    virtual Result<ShaderHandle> create_shader(const ShaderDesc& desc) = 0;
    virtual void destroy_shader(ShaderHandle handle) = 0;

    virtual Result<PipelineHandle> create_graphics_pipeline(const GraphicsPipelineDesc& desc) = 0;
    virtual void destroy_pipeline(PipelineHandle handle) = 0;

    // 帧生命周期控制
    virtual Result<ICommandList*> begin_frame() = 0;
    virtual Status end_frame() = 0;

    // 通知设备重建交换链尺寸（窗口大小变化时调用）
    virtual void on_resize(u32 width, u32 height) = 0;

    // 等待 GPU 所有在途工作完成
    // 同步读取已完成的离屏颜色附件，返回按行排列的 RGBA8 像素。
    virtual Result<std::vector<u8>> read_rgba8(TextureHandle) {
        return err(ErrorCode::Unsupported, "当前后端不支持离屏回读");
    }
    virtual void wait_idle() = 0;
};

// 创建无头 Null 设备（主要用于单元测试与无 GPU 环境）
std::unique_ptr<IDevice> create_null_device(std::string adapter_name = "Null Adapter");

} // namespace vx::rhi
