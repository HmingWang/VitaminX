module vx.rhi;

import std;
import vx.core;
import vx.math;
import vx.containers;
import :types;
import :command;
import :device;

namespace vx::rhi {

namespace {

// 无头命令列表实现：仅记录绘制调用计数，用于单元测试验证管线流程
class NullCommandList final : public ICommandList {
public:
    void begin_rendering(const RenderingDesc&) override { in_rendering_ = true; }
    void end_rendering() override { in_rendering_ = false; }
    void transition_texture(TextureHandle, TextureLayout) override {}
    void set_viewport(const Viewport&) override {}
    void set_scissor(const Rect2D&) override {}
    void bind_pipeline(PipelineHandle) override {}
    void bind_group(PipelineHandle, u32, BindGroupHandle) override {}
    void bind_vertex_buffer(u32, BufferHandle, usize) override {}
    void bind_index_buffer(BufferHandle, usize, bool) override {}
    void push_constants(PipelineHandle, std::span<const byte>, u32) override {}

    void draw(u32, u32, u32, u32) override {
        ensure(in_rendering_, "draw 必须在 begin_rendering 与 end_rendering 之间调用");
        ++draw_calls_;
    }

    void draw_indexed(u32, u32, u32, i32, u32) override {
        ensure(in_rendering_, "draw_indexed 必须在 begin_rendering 与 end_rendering 之间调用");
        ++draw_calls_;
    }

    void reset() noexcept {
        in_rendering_ = false;
        draw_calls_ = 0;
    }

private:
    bool in_rendering_{false};
    u64 draw_calls_{0};
};

// 无头 RHI 设备实现，使用 SlotMap 精确校验全部资源句柄生命周期
class NullDevice final : public IDevice {
public:
    explicit NullDevice(std::string adapter_name) {
        info_.backend = BackendType::Null;
        info_.adapter_name = std::move(adapter_name);
        info_.headless = true;
    }

    const DeviceInfo& info() const noexcept override { return info_; }
    Format swapchain_format() const noexcept override { return Format::B8G8R8A8_Srgb; }
    Format swapchain_depth_format() const noexcept override { return Format::D32_Float; }
    math::Vec2u swapchain_extent() const noexcept override { return extent_; }

    Result<BufferHandle> create_buffer(const BufferDesc& desc) override {
        if (desc.size == 0) {
            return err(ErrorCode::InvalidArgument, "缓冲区大小必须大于 0");
        }
        return buffers_.emplace(BufferData{std::vector<byte>(desc.size)});
    }

    void destroy_buffer(BufferHandle handle) override {
        (void)buffers_.erase(handle);
    }

    Status write_buffer(BufferHandle handle, std::span<const byte> data, usize offset) override {
        auto* buf = buffers_.get(handle);
        if (!buf) {
            return err(ErrorCode::NotFound, "无效的 BufferHandle");
        }
        if (offset > buf->bytes.size() || data.size() > buf->bytes.size() - offset) {
            return err(ErrorCode::OutOfRange, "write_buffer 写入范围越界");
        }
        if (!data.empty()) {
            std::memcpy(buf->bytes.data() + offset, data.data(), data.size());
        }
        return ok();
    }

    Result<TextureHandle> create_texture(const TextureDesc& desc) override {
        if (!texture_upload_bytes(desc.width, desc.height, 1, desc.mip_levels)) {
            return err(ErrorCode::InvalidArgument, "纹理尺寸或 Mipmap 层数无效");
        }
        return textures_.emplace(TextureData{desc.width, desc.height, desc.format, {}, desc.mip_levels});
    }

    void destroy_texture(TextureHandle handle) override {
        (void)textures_.erase(handle);
    }

    Status write_texture(TextureHandle handle, std::span<const byte> rgba_pixels) override {
        auto* tex = textures_.get(handle);
        if (!tex) {
            return err(ErrorCode::NotFound, "无效的 TextureHandle");
        }
        const u32 bpp = format_bytes_per_pixel(tex->format);
        if (bpp == 0) {
            return err(ErrorCode::Unsupported, "当前 write_texture 不支持该纹理格式");
        }
        const usize expected = texture_upload_bytes(tex->width, tex->height, bpp, tex->mip_levels);
        if (!expected || rgba_pixels.size() != expected) {
            return err(ErrorCode::InvalidArgument,
                       std::format("write_texture 字节数不匹配：期望 {}，实际 {}", expected, rgba_pixels.size()));
        }
        tex->pixels.assign(rgba_pixels.begin(), rgba_pixels.end());
        return ok();
    }

    Result<SamplerHandle> create_sampler(const SamplerDesc& desc) override {
        return samplers_.emplace(desc.min_filter);
    }

    void destroy_sampler(SamplerHandle handle) override {
        (void)samplers_.erase(handle);
    }

    Result<BindGroupHandle> create_bind_group(const BindGroupDesc& desc) override {
        if (desc.bindings.empty()) {
            return err(ErrorCode::InvalidArgument, "BindGroup 绑定列表不能为空");
        }
        for (const auto& b : desc.bindings) {
            if (b.type == BindingType::UniformBuffer) {
                if (!buffers_.contains(b.buffer)) {
                    return err(ErrorCode::NotFound, "BindGroup 引用的 Uniform Buffer 无效");
                }
            } else if (b.type == BindingType::CombinedImageSampler) {
                if (!textures_.contains(b.texture) || !samplers_.contains(b.sampler)) {
                    return err(ErrorCode::NotFound, "BindGroup 引用的纹理或采样器无效");
                }
            }
        }
        return bind_groups_.emplace(static_cast<u32>(desc.bindings.size()));
    }

    void destroy_bind_group(BindGroupHandle handle) override {
        (void)bind_groups_.erase(handle);
    }

    Result<ShaderHandle> create_shader(const ShaderDesc& desc) override {
        if (desc.spirv_code.empty()) {
            return err(ErrorCode::InvalidArgument, "SPIR-V 字节码不能为空");
        }
        return shaders_.emplace(desc.stage);
    }

    void destroy_shader(ShaderHandle handle) override {
        (void)shaders_.erase(handle);
    }

    Result<PipelineHandle> create_graphics_pipeline(const GraphicsPipelineDesc& desc) override {
        if (!shaders_.contains(desc.vertex_shader)) {
            return err(ErrorCode::InvalidArgument, "管线引用的顶点着色器句柄无效");
        }
        // 允许 fragment_shader 为 invalid（例如深度专用阴影管线）
        if (desc.fragment_shader.is_valid() && !shaders_.contains(desc.fragment_shader)) {
            return err(ErrorCode::InvalidArgument, "管线引用的片元着色器句柄无效");
        }
        return pipelines_.emplace(desc.push_constant_size);
    }

    void destroy_pipeline(PipelineHandle handle) override {
        (void)pipelines_.erase(handle);
    }

    Result<ICommandList*> begin_frame() override {
        cmd_.reset();
        return &cmd_;
    }

    Status end_frame() override {
        return ok();
    }

    void on_resize(u32 width, u32 height) override {
        extent_ = {width, height};
    }

    void wait_idle() override {}

private:
    struct BufferData {
        std::vector<byte> bytes;
    };

    struct TextureData {
        u32 width{0};
        u32 height{0};
        Format format{Format::R8G8B8A8_Srgb};
        std::vector<byte> pixels{};
        u32 mip_levels{1};
    };

    DeviceInfo info_{};
    math::Vec2u extent_{1280, 720};
    NullCommandList cmd_{};
    SlotMap<BufferData, BufferTag> buffers_{};
    SlotMap<TextureData, TextureTag> textures_{};
    SlotMap<FilterMode, SamplerTag> samplers_{};
    SlotMap<u32, BindGroupTag> bind_groups_{};
    SlotMap<ShaderStage, ShaderTag> shaders_{};
    SlotMap<u32, PipelineTag> pipelines_{};
};

} // namespace

std::unique_ptr<IDevice> create_null_device(std::string adapter_name) {
    return std::make_unique<NullDevice>(std::move(adapter_name));
}

} // namespace vx::rhi
