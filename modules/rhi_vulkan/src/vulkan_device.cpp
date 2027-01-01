module vx.rhi.vulkan;

import std;
import vulkan;
import vx.core;
import vx.math;
import vx.containers;
import vx.platform;
import vx.rhi;

namespace vx::rhi::vulkan {

namespace {

// 枚举格式映射：RHI Format -> vk::Format
vk::Format to_vk_format(Format fmt) noexcept {
    switch (fmt) {
    case Format::Undefined: return vk::Format::eUndefined;
    case Format::R8G8B8A8_Unorm: return vk::Format::eR8G8B8A8Unorm;
    case Format::R8G8B8A8_Srgb: return vk::Format::eR8G8B8A8Srgb;
    case Format::B8G8R8A8_Unorm: return vk::Format::eB8G8R8A8Unorm;
    case Format::B8G8R8A8_Srgb: return vk::Format::eB8G8R8A8Srgb;
    case Format::R32_Float: return vk::Format::eR32Sfloat;
    case Format::R32G32_Float: return vk::Format::eR32G32Sfloat;
    case Format::R32G32B32_Float: return vk::Format::eR32G32B32Sfloat;
    case Format::R32G32B32A32_Float: return vk::Format::eR32G32B32A32Sfloat;
    case Format::R16G16B16A16_Float: return vk::Format::eR16G16B16A16Sfloat;
    case Format::D32_Float: return vk::Format::eD32Sfloat;
    case Format::D24_Unorm_S8_Uint: return vk::Format::eD24UnormS8Uint;
    }
    return vk::Format::eUndefined;
}

Format from_vk_format(vk::Format fmt) noexcept {
    switch (fmt) {
    case vk::Format::eR8G8B8A8Unorm: return Format::R8G8B8A8_Unorm;
    case vk::Format::eR8G8B8A8Srgb: return Format::R8G8B8A8_Srgb;
    case vk::Format::eB8G8R8A8Unorm: return Format::B8G8R8A8_Unorm;
    case vk::Format::eB8G8R8A8Srgb: return Format::B8G8R8A8_Srgb;
    case vk::Format::eR32Sfloat: return Format::R32_Float;
    case vk::Format::eR32G32Sfloat: return Format::R32G32_Float;
    case vk::Format::eR32G32B32Sfloat: return Format::R32G32B32_Float;
    case vk::Format::eR32G32B32A32Sfloat: return Format::R32G32B32A32_Float;
    case vk::Format::eR16G16B16A16Sfloat: return Format::R16G16B16A16_Float;
    case vk::Format::eD32Sfloat: return Format::D32_Float;
    case vk::Format::eD24UnormS8Uint: return Format::D24_Unorm_S8_Uint;
    default: return Format::Undefined;
    }
}

vk::BufferUsageFlags to_vk_buffer_usage(Flags<BufferUsage> usage) noexcept {
    vk::BufferUsageFlags flags{};
    if (usage.has(BufferUsage::Vertex)) flags |= vk::BufferUsageFlagBits::eVertexBuffer;
    if (usage.has(BufferUsage::Index)) flags |= vk::BufferUsageFlagBits::eIndexBuffer;
    if (usage.has(BufferUsage::Uniform)) flags |= vk::BufferUsageFlagBits::eUniformBuffer;
    if (usage.has(BufferUsage::Storage)) flags |= vk::BufferUsageFlagBits::eStorageBuffer;
    if (usage.has(BufferUsage::TransferSrc)) flags |= vk::BufferUsageFlagBits::eTransferSrc;
    if (usage.has(BufferUsage::TransferDst)) flags |= vk::BufferUsageFlagBits::eTransferDst;
    return flags;
}

vk::MemoryPropertyFlags to_vk_memory_props(MemoryUsage memory) noexcept {
    switch (memory) {
    case MemoryUsage::GpuOnly:
        return vk::MemoryPropertyFlagBits::eDeviceLocal;
    case MemoryUsage::CpuToGpu:
        return vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent;
    case MemoryUsage::GpuToCpu:
        return vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCached;
    }
    return vk::MemoryPropertyFlagBits::eDeviceLocal;
}

vk::ShaderStageFlagBits to_vk_shader_stage(ShaderStage stage) noexcept {
    switch (stage) {
    case ShaderStage::Vertex: return vk::ShaderStageFlagBits::eVertex;
    case ShaderStage::Fragment: return vk::ShaderStageFlagBits::eFragment;
    case ShaderStage::Compute: return vk::ShaderStageFlagBits::eCompute;
    }
    return vk::ShaderStageFlagBits::eVertex;
}

vk::PrimitiveTopology to_vk_topology(PrimitiveTopology topology) noexcept {
    switch (topology) {
    case PrimitiveTopology::TriangleList: return vk::PrimitiveTopology::eTriangleList;
    case PrimitiveTopology::TriangleStrip: return vk::PrimitiveTopology::eTriangleStrip;
    case PrimitiveTopology::LineList: return vk::PrimitiveTopology::eLineList;
    case PrimitiveTopology::PointList: return vk::PrimitiveTopology::ePointList;
    }
    return vk::PrimitiveTopology::eTriangleList;
}

vk::CullModeFlags to_vk_cull_mode(CullMode cull) noexcept {
    switch (cull) {
    case CullMode::None: return vk::CullModeFlagBits::eNone;
    case CullMode::Front: return vk::CullModeFlagBits::eFront;
    case CullMode::Back: return vk::CullModeFlagBits::eBack;
    }
    return vk::CullModeFlagBits::eNone;
}

vk::FrontFace to_vk_front_face(FrontFace face) noexcept {
    return face == FrontFace::Clockwise
               ? vk::FrontFace::eClockwise
               : vk::FrontFace::eCounterClockwise;
}

vk::AttachmentLoadOp to_vk_load_op(LoadOp op) noexcept {
    switch (op) {
    case LoadOp::Load: return vk::AttachmentLoadOp::eLoad;
    case LoadOp::Clear: return vk::AttachmentLoadOp::eClear;
    case LoadOp::DontCare: return vk::AttachmentLoadOp::eDontCare;
    }
    return vk::AttachmentLoadOp::eClear;
}

vk::AttachmentStoreOp to_vk_store_op(StoreOp op) noexcept {
    switch (op) {
    case StoreOp::Store: return vk::AttachmentStoreOp::eStore;
    case StoreOp::DontCare: return vk::AttachmentStoreOp::eDontCare;
    }
    return vk::AttachmentStoreOp::eStore;
}

vk::CompareOp to_vk_compare_op(CompareOp op) noexcept {
    switch (op) {
    case CompareOp::Never: return vk::CompareOp::eNever;
    case CompareOp::Less: return vk::CompareOp::eLess;
    case CompareOp::Equal: return vk::CompareOp::eEqual;
    case CompareOp::LessOrEqual: return vk::CompareOp::eLessOrEqual;
    case CompareOp::Greater: return vk::CompareOp::eGreater;
    case CompareOp::NotEqual: return vk::CompareOp::eNotEqual;
    case CompareOp::GreaterOrEqual: return vk::CompareOp::eGreaterOrEqual;
    case CompareOp::Always: return vk::CompareOp::eAlways;
    }
    return vk::CompareOp::eLess;
}

vk::Filter to_vk_filter(FilterMode filter) noexcept {
    return filter == FilterMode::Nearest ? vk::Filter::eNearest : vk::Filter::eLinear;
}

vk::SamplerAddressMode to_vk_address_mode(AddressMode mode) noexcept {
    switch (mode) {
    case AddressMode::Repeat: return vk::SamplerAddressMode::eRepeat;
    case AddressMode::MirroredRepeat: return vk::SamplerAddressMode::eMirroredRepeat;
    case AddressMode::ClampToEdge: return vk::SamplerAddressMode::eClampToEdge;
    case AddressMode::ClampToBorder: return vk::SamplerAddressMode::eClampToBorder;
    }
    return vk::SamplerAddressMode::eRepeat;
}

vk::ImageLayout to_vk_image_layout(TextureLayout layout) noexcept {
    switch (layout) {
    case TextureLayout::Undefined: return vk::ImageLayout::eUndefined;
    case TextureLayout::ColorAttachment: return vk::ImageLayout::eColorAttachmentOptimal;
    case TextureLayout::DepthStencilAttachment: return vk::ImageLayout::eDepthStencilAttachmentOptimal;
    case TextureLayout::ShaderReadOnly: return vk::ImageLayout::eShaderReadOnlyOptimal;
    }
    return vk::ImageLayout::eUndefined;
}

vk::DescriptorType to_vk_descriptor_type(BindingType type) noexcept {
    switch (type) {
    case BindingType::UniformBuffer: return vk::DescriptorType::eUniformBuffer;
    case BindingType::CombinedImageSampler: return vk::DescriptorType::eCombinedImageSampler;
    }
    return vk::DescriptorType::eUniformBuffer;
}

vk::ImageUsageFlags to_vk_texture_usage(Flags<TextureUsage> usage) noexcept {
    vk::ImageUsageFlags flags{};
    if (usage.has(TextureUsage::Sampled)) {
        flags |= vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst;
    }
    if (usage.has(TextureUsage::Storage)) flags |= vk::ImageUsageFlagBits::eStorage;
    if (usage.has(TextureUsage::ColorAttachment)) flags |= vk::ImageUsageFlagBits::eColorAttachment;
    if (usage.has(TextureUsage::DepthStencilAttachment)) flags |= vk::ImageUsageFlagBits::eDepthStencilAttachment;
    if (usage.has(TextureUsage::TransferSrc)) flags |= vk::ImageUsageFlagBits::eTransferSrc;
    if (usage.has(TextureUsage::TransferDst)) flags |= vk::ImageUsageFlagBits::eTransferDst;
    return flags;
}

bool is_depth_format(Format fmt) noexcept {
    return fmt == Format::D32_Float || fmt == Format::D24_Unorm_S8_Uint;
}

bool has_extension(const std::vector<vk::ExtensionProperties>& list, std::string_view name) noexcept {
    for (const auto& ext : list) {
        if (std::string_view{ext.extensionName.data()} == name) {
            return true;
        }
    }
    return false;
}

bool has_layer(const std::vector<vk::LayerProperties>& list, std::string_view name) noexcept {
    for (const auto& layer : list) {
        if (std::string_view{layer.layerName.data()} == name) {
            return true;
        }
    }
    return false;
}

// 验证层日志回调，直接转发至 vx::log
vk::Bool32 vulkan_debug_callback(
    vk::DebugUtilsMessageSeverityFlagBitsEXT severity,
    vk::DebugUtilsMessageTypeFlagsEXT,
    const vk::DebugUtilsMessengerCallbackDataEXT* callback_data,
    void*) {
    if (!callback_data || !callback_data->pMessage) {
        return vk::False;
    }
    const std::string_view msg{callback_data->pMessage};
    if (severity >= vk::DebugUtilsMessageSeverityFlagBitsEXT::eError) {
        log::error("[Vulkan] {}", msg);
    } else if (severity >= vk::DebugUtilsMessageSeverityFlagBitsEXT::eWarning) {
        log::warn("[Vulkan] {}", msg);
    } else {
        log::debug("[Vulkan] {}", msg);
    }
    return vk::False;
}

// 创建 Vulkan-Hpp RAII Instance（自动适配验证层与 macOS MoltenVK 可移植扩展）
std::pair<vk::raii::Instance, bool> create_instance(
    const vk::raii::Context& context,
    const std::string& app_name,
    const std::vector<std::string>& extra_extensions,
    bool request_validation) {
    const auto available_exts = context.enumerateInstanceExtensionProperties();
    const auto available_layers = context.enumerateInstanceLayerProperties();

    std::vector<const char*> extensions;
    for (const auto& ext : extra_extensions) {
        extensions.push_back(ext.c_str());
    }

    const bool portability = has_extension(available_exts, "VK_KHR_portability_enumeration");
    if (portability) {
        extensions.push_back("VK_KHR_portability_enumeration");
    }

    bool validation_enabled = false;
    std::vector<const char*> layers;
    if (request_validation && has_layer(available_layers, "VK_LAYER_KHRONOS_validation")) {
        layers.push_back("VK_LAYER_KHRONOS_validation");
        if (has_extension(available_exts, "VK_EXT_debug_utils")) {
            extensions.push_back("VK_EXT_debug_utils");
        }
        validation_enabled = true;
    }

    const vk::ApplicationInfo app_info{
        app_name.c_str(),
        vk::makeApiVersion(0, 0, 1, 0),
        "VitaminX",
        vk::makeApiVersion(0, 0, 1, 0),
        vk::ApiVersion13,
    };

    vk::InstanceCreateFlags flags{};
    if (portability) {
        flags |= vk::InstanceCreateFlagBits::eEnumeratePortabilityKHR;
    }

    const vk::InstanceCreateInfo create_info{
        flags,
        &app_info,
        layers,
        extensions,
    };

    return {vk::raii::Instance{context, create_info}, validation_enabled};
}

// 前向声明：内部 GPU 资源结构
// 注意：严格先声明 memory，再声明 buffer/image/view，确保逆序析构时先销毁资源句柄再释放显存
struct VkBufferResource {
    vk::raii::DeviceMemory memory{nullptr};
    vk::raii::Buffer buffer{nullptr};
    usize size{0};
    bool host_visible{false};
    vk::DeviceSize frame_stride{0};

    vk::DeviceSize frame_offset(u32 slot) const noexcept { return slot * frame_stride; }
};

struct VkTextureResource {
    vk::raii::DeviceMemory memory{nullptr};
    vk::raii::Image image{nullptr};
    vk::raii::ImageView view{nullptr};
    u32 width{0};
    u32 height{0};
    Format format{Format::R8G8B8A8_Srgb};
    vk::ImageLayout current_layout{vk::ImageLayout::eUndefined};
    bool readable{false};
    u32 mip_levels{1};
};

struct VkSamplerResource {
    vk::raii::Sampler sampler{nullptr};
};

struct VkBindGroupResource {
    vk::raii::DescriptorSetLayout layout{nullptr};
    vk::raii::DescriptorSets sets{nullptr};
};

struct VkShaderResource {
    vk::raii::ShaderModule module{nullptr};
    ShaderStage stage{ShaderStage::Vertex};
    std::string entry_point{"main"};
};

struct VkPipelineResource {
    vk::raii::DescriptorSetLayout set_layout{nullptr};
    vk::raii::PipelineLayout layout{nullptr};
    vk::raii::Pipeline pipeline{nullptr};
    u32 push_constant_size{0};
    vk::ShaderStageFlags push_constant_stages{vk::ShaderStageFlagBits::eVertex};
};

// 按帧延迟回收批次：成员顺序确保逆序析构时先释放管线/描述符集再释放着色器/采样器/纹理/缓冲
struct DeferredDeletionBatch {
    std::vector<VkBufferResource> buffers{};
    std::vector<VkTextureResource> textures{};
    std::vector<VkSamplerResource> samplers{};
    std::vector<VkShaderResource> shaders{};
    std::vector<VkBindGroupResource> bind_groups{};
    std::vector<VkPipelineResource> pipelines{};
    u32 frames_remaining{0};

    bool empty() const noexcept {
        return buffers.empty() && textures.empty() && samplers.empty() &&
               shaders.empty() && bind_groups.empty() && pipelines.empty();
    }
};

// 基于 vk::raii::CommandBuffer 的命令列表实现
class VulkanCommandList final : public ICommandList {
public:
    void bind_target(
        vk::raii::CommandBuffer* cmd,
        u32 frame_slot,
        vk::ImageView swapchain_view,
        vk::ImageView swapchain_depth_view,
        vk::Extent2D extent,
        const SlotMap<VkBufferResource, BufferTag>* buffers,
        SlotMap<VkTextureResource, TextureTag>* textures,
        const SlotMap<VkPipelineResource, PipelineTag>* pipelines,
        const SlotMap<VkBindGroupResource, BindGroupTag>* bind_groups) noexcept {
        cmd_ = cmd;
        frame_slot_ = frame_slot;
        swapchain_view_ = swapchain_view;
        swapchain_depth_view_ = swapchain_depth_view;
        swapchain_extent_ = extent;
        buffers_ = buffers;
        textures_ = textures;
        pipelines_ = pipelines;
        bind_groups_ = bind_groups;
    }

    void begin_rendering(const RenderingDesc& desc) override {
        if (!cmd_) {
            return;
        }
        std::vector<vk::RenderingAttachmentInfo> color_atts;
        color_atts.reserve(desc.color_attachments.size());
        for (const auto& att : desc.color_attachments) {
            vk::ImageView view = swapchain_view_;
            if (att.texture.is_valid() && textures_) {
                if (const auto* tex = textures_->get(att.texture)) {
                    view = *tex->view;
                }
            }
            vk::ClearValue clear_val{};
            clear_val.color = vk::ClearColorValue{std::array<float, 4>{
                att.clear_color.r, att.clear_color.g, att.clear_color.b, att.clear_color.a}};
            vk::RenderingAttachmentInfo info{};
            info.imageView = view;
            info.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
            info.loadOp = to_vk_load_op(att.load_op);
            info.storeOp = to_vk_store_op(att.store_op);
            info.clearValue = clear_val;
            color_atts.push_back(info);
        }

        vk::Rect2D area{};
        if (desc.render_area.width > 0 && desc.render_area.height > 0) {
            area = vk::Rect2D{
                {desc.render_area.x, desc.render_area.y},
                {desc.render_area.width, desc.render_area.height},
            };
        } else {
            area = vk::Rect2D{{0, 0}, swapchain_extent_};
        }

        vk::RenderingAttachmentInfo depth_info{};
        bool has_depth = false;
        if (desc.depth_attachment.has_value()) {
            const auto& datt = *desc.depth_attachment;
            vk::ImageView dview = swapchain_depth_view_;
            if (datt.texture.is_valid() && textures_) {
                if (const auto* tex = textures_->get(datt.texture)) {
                    dview = *tex->view;
                }
            }
            if (dview) {
                vk::ClearValue dclear{};
                dclear.depthStencil = vk::ClearDepthStencilValue{datt.clear_depth, datt.clear_stencil};
                depth_info.imageView = dview;
                depth_info.imageLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal;
                depth_info.loadOp = to_vk_load_op(datt.load_op);
                depth_info.storeOp = to_vk_store_op(datt.store_op);
                depth_info.clearValue = dclear;
                has_depth = true;
            }
        }

        vk::RenderingInfo rendering_info{};
        rendering_info.setRenderArea(area)
            .setLayerCount(1)
            .setColorAttachments(color_atts);
        if (has_depth) {
            rendering_info.setPDepthAttachment(&depth_info);
        }
        cmd_->beginRendering(rendering_info);
    }

    void end_rendering() override {
        if (cmd_) {
            cmd_->endRendering();
        }
    }

    void transition_texture(TextureHandle texture, TextureLayout new_layout) override {
        if (!cmd_ || !textures_) {
            return;
        }
        auto* tex = textures_->get(texture);
        if (!tex) {
            return;
        }
        const vk::ImageLayout target = to_vk_image_layout(new_layout);
        // 颜色通道写入的深度会由运动矢量通道原布局加载，仍需显式同步。
        if (tex->current_layout == target && target != vk::ImageLayout::eDepthStencilAttachmentOptimal) {
            return;
        }

        const bool depth = is_depth_format(tex->format);
        vk::PipelineStageFlags2 src_stage = vk::PipelineStageFlagBits2::eTopOfPipe;
        vk::AccessFlags2 src_access = vk::AccessFlagBits2::eNone;
        if (tex->current_layout == vk::ImageLayout::eDepthStencilAttachmentOptimal) {
            src_stage = vk::PipelineStageFlagBits2::eEarlyFragmentTests |
                        vk::PipelineStageFlagBits2::eLateFragmentTests;
            src_access = vk::AccessFlagBits2::eDepthStencilAttachmentWrite;
        } else if (tex->current_layout == vk::ImageLayout::eColorAttachmentOptimal) {
            src_stage = vk::PipelineStageFlagBits2::eColorAttachmentOutput;
            src_access = vk::AccessFlagBits2::eColorAttachmentWrite;
        } else if (tex->current_layout == vk::ImageLayout::eShaderReadOnlyOptimal) {
            src_stage = vk::PipelineStageFlagBits2::eFragmentShader;
            src_access = vk::AccessFlagBits2::eShaderRead;
        }

        vk::PipelineStageFlags2 dst_stage = vk::PipelineStageFlagBits2::eBottomOfPipe;
        vk::AccessFlags2 dst_access = vk::AccessFlagBits2::eNone;
        if (target == vk::ImageLayout::eDepthStencilAttachmentOptimal) {
            dst_stage = vk::PipelineStageFlagBits2::eEarlyFragmentTests |
                        vk::PipelineStageFlagBits2::eLateFragmentTests;
            dst_access = vk::AccessFlagBits2::eDepthStencilAttachmentRead |
                         vk::AccessFlagBits2::eDepthStencilAttachmentWrite;
        } else if (target == vk::ImageLayout::eColorAttachmentOptimal) {
            dst_stage = vk::PipelineStageFlagBits2::eColorAttachmentOutput;
            dst_access = vk::AccessFlagBits2::eColorAttachmentRead |
                         vk::AccessFlagBits2::eColorAttachmentWrite;
        } else if (target == vk::ImageLayout::eShaderReadOnlyOptimal) {
            dst_stage = vk::PipelineStageFlagBits2::eFragmentShader;
            dst_access = vk::AccessFlagBits2::eShaderRead;
        }

        vk::ImageMemoryBarrier2 barrier{};
        barrier.srcStageMask = src_stage;
        barrier.srcAccessMask = src_access;
        barrier.dstStageMask = dst_stage;
        barrier.dstAccessMask = dst_access;
        barrier.oldLayout = tex->current_layout;
        barrier.newLayout = target;
        barrier.image = *tex->image;
        barrier.subresourceRange = {
            depth ? vk::ImageAspectFlagBits::eDepth : vk::ImageAspectFlagBits::eColor,
            0, tex->mip_levels, 0, 1,
        };
        cmd_->pipelineBarrier2({{}, {}, {}, barrier});
        tex->current_layout = target;
    }

    void set_viewport(const Viewport& vp) override {
        if (!cmd_) {
            return;
        }
        const vk::Viewport vk_vp{vp.x, vp.y, vp.width, vp.height, vp.min_depth, vp.max_depth};
        cmd_->setViewport(0, vk_vp);
    }

    void set_scissor(const Rect2D& scissor) override {
        if (!cmd_) {
            return;
        }
        const vk::Rect2D vk_sc{{scissor.x, scissor.y}, {scissor.width, scissor.height}};
        cmd_->setScissor(0, vk_sc);
    }

    void bind_pipeline(PipelineHandle pipeline) override {
        if (!cmd_ || !pipelines_) {
            return;
        }
        if (const auto* res = pipelines_->get(pipeline)) {
            cmd_->bindPipeline(vk::PipelineBindPoint::eGraphics, *res->pipeline);
        }
    }

    void bind_group(PipelineHandle pipeline, u32 set_index, BindGroupHandle group) override {
        if (!cmd_ || !pipelines_ || !bind_groups_) {
            return;
        }
        const auto* pipe = pipelines_->get(pipeline);
        const auto* bg = bind_groups_->get(group);
        if (pipe && bg) {
            const auto& set = bg->sets[bg->sets.size() == 1 ? 0 : frame_slot_];
            cmd_->bindDescriptorSets(vk::PipelineBindPoint::eGraphics, *pipe->layout, set_index, *set, {});
        }
    }

    void bind_vertex_buffer(u32 binding, BufferHandle buffer, usize offset) override {
        if (!cmd_ || !buffers_) {
            return;
        }
        if (const auto* res = buffers_->get(buffer)) {
            cmd_->bindVertexBuffers(binding, *res->buffer, static_cast<vk::DeviceSize>(offset));
        }
    }

    void bind_index_buffer(BufferHandle buffer, usize offset, bool use_u16) override {
        if (!cmd_ || !buffers_) {
            return;
        }
        if (const auto* res = buffers_->get(buffer)) {
            cmd_->bindIndexBuffer(
                *res->buffer,
                static_cast<vk::DeviceSize>(offset),
                use_u16 ? vk::IndexType::eUint16 : vk::IndexType::eUint32);
        }
    }

    void push_constants(PipelineHandle pipeline, std::span<const byte> data, u32 offset) override {
        if (!cmd_ || !pipelines_ || data.empty()) {
            return;
        }
        if (const auto* res = pipelines_->get(pipeline)) {
            cmd_->pushConstants<byte>(
                *res->layout,
                res->push_constant_stages,
                offset,
                data);
        }
    }

    void draw(u32 vertex_count, u32 instance_count, u32 first_vertex, u32 first_instance) override {
        if (cmd_) {
            cmd_->draw(vertex_count, instance_count, first_vertex, first_instance);
        }
    }

    void draw_indexed(
        u32 index_count,
        u32 instance_count,
        u32 first_index,
        i32 vertex_offset,
        u32 first_instance) override {
        if (cmd_) {
            cmd_->drawIndexed(index_count, instance_count, first_index, vertex_offset, first_instance);
        }
    }

private:
    vk::raii::CommandBuffer* cmd_{nullptr};
    u32 frame_slot_{0};
    vk::ImageView swapchain_view_{};
    vk::ImageView swapchain_depth_view_{};
    vk::Extent2D swapchain_extent_{};
    const SlotMap<VkBufferResource, BufferTag>* buffers_{nullptr};
    SlotMap<VkTextureResource, TextureTag>* textures_{nullptr};
    const SlotMap<VkPipelineResource, PipelineTag>* pipelines_{nullptr};
    const SlotMap<VkBindGroupResource, BindGroupTag>* bind_groups_{nullptr};
};

// 基于 Khronos 官方 Vulkan-Hpp（vk::raii）的 RHI 设备实现
class VulkanDevice final : public IDevice {
public:
    static constexpr u32 kMaxFramesInFlight = 2;

    static Result<std::unique_ptr<IDevice>> create(const VulkanDeviceDesc& desc) {
        try {
            auto dev = std::unique_ptr<VulkanDevice>(new VulkanDevice());
            if (auto st = dev->init(desc); !st) {
                return std::unexpected(st.error());
            }
            return std::unique_ptr<IDevice>(std::move(dev));
        } catch (const vk::SystemError& ex) {
            return err(ErrorCode::InternalError, std::format("Vulkan 系统异常: {}", ex.what()));
        } catch (const std::exception& ex) {
            return err(ErrorCode::InternalError, std::format("Vulkan 初始化异常: {}", ex.what()));
        }
    }

    ~VulkanDevice() override {
        // 严格确保析构全部 RAII 句柄前 GPU 空闲
        wait_idle();
    }

    const DeviceInfo& info() const noexcept override { return info_; }
    Format swapchain_format() const noexcept override { return from_vk_format(swapchain_format_); }
    Format swapchain_depth_format() const noexcept override { return Format::D32_Float; }
    math::Vec2u swapchain_extent() const noexcept override {
        return {swapchain_extent_.width, swapchain_extent_.height};
    }

    Result<BufferHandle> create_buffer(const BufferDesc& desc) override {
        if (desc.size == 0) {
            return err(ErrorCode::InvalidArgument, "缓冲区大小必须大于 0");
        }
        // 各在途帧独占对齐后的常量区间，帧槽由 begin_frame 的围栏保护。
        vk::DeviceSize stride = 0;
        if (desc.per_frame_uniform) {
            if (desc.memory != MemoryUsage::CpuToGpu || desc.usage.raw() != static_cast<u32>(BufferUsage::Uniform) ||
                desc.size > max_uniform_range_) {
                return err(ErrorCode::InvalidArgument, "逐帧常量缓冲区的用途、内存类型或大小无效");
            }
            stride = (desc.size + uniform_alignment_ - 1) / uniform_alignment_ * uniform_alignment_;
        }
        try {
            const vk::BufferCreateInfo buffer_info{
                {},
                stride ? stride * kMaxFramesInFlight : static_cast<vk::DeviceSize>(desc.size),
                to_vk_buffer_usage(desc.usage),
                vk::SharingMode::eExclusive,
            };
            vk::raii::Buffer buffer{device_, buffer_info};
            const vk::MemoryRequirements req = buffer.getMemoryRequirements();
            const vk::MemoryPropertyFlags desired = to_vk_memory_props(desc.memory);
            const auto mem_type = find_memory_type(req.memoryTypeBits, desired);
            if (!mem_type) {
                return err(ErrorCode::OutOfMemory, "未找到满足要求的 Vulkan 内存类型");
            }
            const vk::MemoryAllocateInfo alloc_info{req.size, *mem_type};
            vk::raii::DeviceMemory memory{device_, alloc_info};
            buffer.bindMemory(*memory, 0);

            VkBufferResource resource;
            resource.buffer = std::move(buffer);
            resource.memory = std::move(memory);
            resource.size = desc.size;
            resource.frame_stride = stride;
            resource.host_visible = (desc.memory != MemoryUsage::GpuOnly);
            return buffers_.emplace(std::move(resource));
        } catch (const vk::SystemError& ex) {
            return err(ErrorCode::InternalError, std::format("创建 Vulkan 缓冲区失败: {}", ex.what()));
        }
    }

    void destroy_buffer(BufferHandle handle) override {
        if (auto* res = buffers_.get(handle)) {
            current_trash_.buffers.push_back(std::move(*res));
            (void)buffers_.erase(handle);
        }
    }

    Status write_buffer(BufferHandle handle, std::span<const byte> data, usize offset) override {
        auto* res = buffers_.get(handle);
        if (!res) {
            return err(ErrorCode::NotFound, "无效的 BufferHandle");
        }
        if (!res->host_visible) {
            return err(ErrorCode::Unsupported, "当前仅支持直接写入 HostVisible 缓冲区");
        }
        if (offset > res->size || data.size() > res->size - offset) {
            return err(ErrorCode::OutOfRange, "write_buffer 写入范围越界");
        }
        if (!data.empty()) {
            void* mapped = res->memory.mapMemory(
                res->frame_offset(current_frame_) + offset,
                static_cast<vk::DeviceSize>(data.size()));
            std::memcpy(mapped, data.data(), data.size());
            res->memory.unmapMemory();
        }
        return ok();
    }

    Result<TextureHandle> create_texture(const TextureDesc& desc) override {
        if (!texture_upload_bytes(desc.width, desc.height, 1, desc.mip_levels)) {
            return err(ErrorCode::InvalidArgument, "纹理尺寸或 Mipmap 层数无效");
        }
        try {
            const vk::Format vk_fmt = to_vk_format(desc.format);
            if (vk_fmt == vk::Format::eUndefined) {
                return err(ErrorCode::InvalidArgument, "不支持的纹理格式");
            }
            const bool depth = is_depth_format(desc.format);

            vk::ImageCreateInfo img_info{};
            img_info.imageType = vk::ImageType::e2D;
            img_info.format = vk_fmt;
            img_info.extent = vk::Extent3D{desc.width, desc.height, 1};
            img_info.mipLevels = std::max<u32>(desc.mip_levels, 1u);
            img_info.arrayLayers = 1;
            img_info.samples = vk::SampleCountFlagBits::e1;
            img_info.tiling = vk::ImageTiling::eOptimal;
            img_info.usage = to_vk_texture_usage(desc.usage);
            img_info.sharingMode = vk::SharingMode::eExclusive;
            img_info.initialLayout = vk::ImageLayout::eUndefined;

            vk::raii::Image image{device_, img_info};
            const vk::MemoryRequirements req = image.getMemoryRequirements();
            const auto mem_type = find_memory_type(req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal);
            if (!mem_type) {
                return err(ErrorCode::OutOfMemory, "未找到满足纹理要求的 Vulkan 显存类型");
            }
            vk::raii::DeviceMemory memory{device_, vk::MemoryAllocateInfo{req.size, *mem_type}};
            image.bindMemory(*memory, 0);

            vk::ImageViewCreateInfo view_info{};
            view_info.image = *image;
            view_info.viewType = vk::ImageViewType::e2D;
            view_info.format = vk_fmt;
            view_info.subresourceRange = {
                depth ? vk::ImageAspectFlagBits::eDepth : vk::ImageAspectFlagBits::eColor,
                0,
                img_info.mipLevels,
                0,
                1,
            };
            vk::raii::ImageView view{device_, view_info};

            VkTextureResource res;
            res.image = std::move(image);
            res.memory = std::move(memory);
            res.view = std::move(view);
            res.width = desc.width;
            res.height = desc.height;
            res.mip_levels = desc.mip_levels;
            res.format = desc.format;
            res.readable = desc.usage.has(TextureUsage::TransferSrc);
            res.current_layout = vk::ImageLayout::eUndefined;
            return textures_.emplace(std::move(res));
        } catch (const vk::SystemError& ex) {
            return err(ErrorCode::InternalError, std::format("创建 Vulkan 纹理失败: {}", ex.what()));
        }
    }

    void destroy_texture(TextureHandle handle) override {
        if (auto* res = textures_.get(handle)) {
            current_trash_.textures.push_back(std::move(*res));
            (void)textures_.erase(handle);
        }
    }

    Status write_texture(TextureHandle handle, std::span<const byte> rgba_pixels) override {
        auto* tex = textures_.get(handle);
        if (!tex) {
            return err(ErrorCode::NotFound, "无效的 TextureHandle");
        }
        const u32 bpp = format_bytes_per_pixel(tex->format);
        if (is_depth_format(tex->format) || bpp == 0) {
            return err(ErrorCode::Unsupported, "当前 write_texture 不支持深度或未知纹理格式");
        }
        const usize expected = texture_upload_bytes(tex->width, tex->height, bpp, tex->mip_levels);
        if (!expected || rgba_pixels.size() != expected) {
            return err(ErrorCode::InvalidArgument,
                       std::format("write_texture 字节数不匹配：期望 {}，实际 {}", expected, rgba_pixels.size()));
        }

        try {
            // 创建临时 Staging 缓冲上传像素数据（先声明 memory 确保析构时先销毁 buffer）
            const vk::BufferCreateInfo staging_info{
                {},
                static_cast<vk::DeviceSize>(rgba_pixels.size()),
                vk::BufferUsageFlagBits::eTransferSrc,
                vk::SharingMode::eExclusive,
            };
            vk::raii::DeviceMemory staging_mem{nullptr};
            vk::raii::Buffer staging_buf{device_, staging_info};
            const vk::MemoryRequirements req = staging_buf.getMemoryRequirements();
            const auto mem_type = find_memory_type(
                req.memoryTypeBits,
                vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
            if (!mem_type) {
                return err(ErrorCode::OutOfMemory, "未找到满足 Staging 缓冲要求的 Vulkan 内存类型");
            }
            staging_mem = vk::raii::DeviceMemory{device_, vk::MemoryAllocateInfo{req.size, *mem_type}};
            staging_buf.bindMemory(*staging_mem, 0);

            void* mapped = staging_mem.mapMemory(0, static_cast<vk::DeviceSize>(rgba_pixels.size()));
            std::memcpy(mapped, rgba_pixels.data(), rgba_pixels.size());
            staging_mem.unmapMemory();

            // 分配一次性命令缓冲执行布局转换与拷贝
            const vk::CommandBufferAllocateInfo alloc_info{
                *command_pool_,
                vk::CommandBufferLevel::ePrimary,
                1,
            };
            vk::raii::CommandBuffers cmds{device_, alloc_info};
            auto& cmd = cmds[0];
            cmd.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});

            vk::ImageMemoryBarrier2 to_transfer{};
            to_transfer.srcStageMask = vk::PipelineStageFlagBits2::eTopOfPipe;
            to_transfer.srcAccessMask = vk::AccessFlagBits2::eNone;
            to_transfer.dstStageMask = vk::PipelineStageFlagBits2::eTransfer;
            to_transfer.dstAccessMask = vk::AccessFlagBits2::eTransferWrite;
            to_transfer.oldLayout = tex->current_layout;
            to_transfer.newLayout = vk::ImageLayout::eTransferDstOptimal;
            to_transfer.image = *tex->image;
            to_transfer.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, tex->mip_levels, 0, 1};
            cmd.pipelineBarrier2({{}, {}, {}, to_transfer});

            std::vector<vk::BufferImageCopy> regions(tex->mip_levels);
            vk::DeviceSize offset = 0;
            for (u32 level = 0; level < tex->mip_levels; ++level) {
                const auto w = std::max(1u, tex->width >> level);
                const auto h = std::max(1u, tex->height >> level);
                auto& region = regions[level];
                region.bufferOffset = offset;
                region.imageSubresource = {vk::ImageAspectFlagBits::eColor, level, 0, 1};
                region.imageExtent = vk::Extent3D{w, h, 1};
                offset += static_cast<vk::DeviceSize>(w) * h * bpp;
            }
            cmd.copyBufferToImage(*staging_buf, *tex->image, vk::ImageLayout::eTransferDstOptimal, regions);

            vk::ImageMemoryBarrier2 to_shader{};
            to_shader.srcStageMask = vk::PipelineStageFlagBits2::eTransfer;
            to_shader.srcAccessMask = vk::AccessFlagBits2::eTransferWrite;
            to_shader.dstStageMask = vk::PipelineStageFlagBits2::eFragmentShader;
            to_shader.dstAccessMask = vk::AccessFlagBits2::eShaderRead;
            to_shader.oldLayout = vk::ImageLayout::eTransferDstOptimal;
            to_shader.newLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
            to_shader.image = *tex->image;
            to_shader.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, tex->mip_levels, 0, 1};
            cmd.pipelineBarrier2({{}, {}, {}, to_shader});

            cmd.end();

            vk::raii::Fence upload_fence{device_, vk::FenceCreateInfo{}};
            const vk::CommandBuffer raw_cmd = *cmd;
            vk::SubmitInfo submit{};
            submit.setCommandBuffers(raw_cmd);
            graphics_queue_.submit(submit, *upload_fence);
            (void)device_.waitForFences(*upload_fence, vk::True, std::numeric_limits<u64>::max());

            tex->current_layout = vk::ImageLayout::eShaderReadOnlyOptimal;
            return ok();
        } catch (const vk::SystemError& ex) {
            return err(ErrorCode::InternalError, std::format("上传 Vulkan 纹理数据失败: {}", ex.what()));
        }
    }

    Result<std::vector<u8>> read_rgba8(TextureHandle handle) override {
        auto* tex = textures_.get(handle);
        if (!tex || !tex->readable || tex->current_layout != vk::ImageLayout::eShaderReadOnlyOptimal)
            return err(ErrorCode::InvalidArgument, "离屏附件尚未完成或未启用回读");
        const bool bgra = tex->format == Format::B8G8R8A8_Srgb || tex->format == Format::B8G8R8A8_Unorm;
        if (!bgra && tex->format != Format::R8G8B8A8_Srgb && tex->format != Format::R8G8B8A8_Unorm)
            return err(ErrorCode::Unsupported, "仅支持四通道八位颜色回读");
        try {
            device_.waitIdle();
            const usize size = static_cast<usize>(tex->width) * tex->height * 4u;
            vk::raii::DeviceMemory mem{nullptr};
            vk::raii::Buffer buffer{device_, vk::BufferCreateInfo{{}, size, vk::BufferUsageFlagBits::eTransferDst}};
            const auto req = buffer.getMemoryRequirements();
            const auto type = find_memory_type(req.memoryTypeBits,
                vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
            if (!type) return err(ErrorCode::OutOfMemory, "缺少可回读显存");
            mem = vk::raii::DeviceMemory{device_, vk::MemoryAllocateInfo{req.size, *type}};
            buffer.bindMemory(*mem, 0);
            vk::raii::CommandBuffers cmds{device_, vk::CommandBufferAllocateInfo{*command_pool_, vk::CommandBufferLevel::ePrimary, 1}};
            auto& cmd = cmds[0];
            cmd.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
            vk::ImageMemoryBarrier2 barrier{};
            barrier.srcStageMask = vk::PipelineStageFlagBits2::eAllCommands;
            barrier.srcAccessMask = vk::AccessFlagBits2::eMemoryWrite | vk::AccessFlagBits2::eMemoryRead;
            barrier.dstStageMask = vk::PipelineStageFlagBits2::eTransfer;
            barrier.dstAccessMask = vk::AccessFlagBits2::eTransferRead;
            barrier.oldLayout = tex->current_layout;
            barrier.newLayout = vk::ImageLayout::eTransferSrcOptimal;
            barrier.image = *tex->image;
            barrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
            cmd.pipelineBarrier2({{}, {}, {}, barrier});
            vk::BufferImageCopy copy{};
            copy.imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1};
            copy.imageExtent = vk::Extent3D{tex->width, tex->height, 1};
            cmd.copyImageToBuffer(*tex->image, barrier.newLayout, *buffer, copy);
            std::swap(barrier.oldLayout, barrier.newLayout);
            std::swap(barrier.srcStageMask, barrier.dstStageMask);
            std::swap(barrier.srcAccessMask, barrier.dstAccessMask);
            cmd.pipelineBarrier2({{}, {}, {}, barrier});
            cmd.end();
            const vk::CommandBuffer raw = *cmd;
            vk::SubmitInfo submit{};
            submit.setCommandBuffers(raw);
            graphics_queue_.submit(submit, {});
            graphics_queue_.waitIdle();
            std::vector<u8> pixels(size);
            std::memcpy(pixels.data(), mem.mapMemory(0, size), size);
            mem.unmapMemory();
            if (bgra) for (usize i = 0; i < size; i += 4) std::swap(pixels[i], pixels[i + 2]);
            return pixels;
        } catch (const vk::SystemError& ex) {
            return err(ErrorCode::InternalError, std::format("离屏回读失败：{}", ex.what()));
        }
    }

    Result<SamplerHandle> create_sampler(const SamplerDesc& desc) override {
        try {
            vk::SamplerCreateInfo info{};
            info.magFilter = to_vk_filter(desc.mag_filter);
            info.minFilter = to_vk_filter(desc.min_filter);
            info.mipmapMode = vk::SamplerMipmapMode::eLinear;
            info.addressModeU = to_vk_address_mode(desc.address_u);
            info.addressModeV = to_vk_address_mode(desc.address_v);
            info.addressModeW = to_vk_address_mode(desc.address_w);
            info.maxLod = 32.0f;
            info.mipLodBias = std::clamp(desc.mip_lod_bias, -max_bias_, max_bias_);
            info.maxAnisotropy = std::clamp(desc.max_anisotropy, 1.0f, max_anisotropy_);
            info.anisotropyEnable = info.maxAnisotropy > 1.0f;
            info.borderColor = (desc.address_u == AddressMode::ClampToBorder ||
                                desc.address_v == AddressMode::ClampToBorder ||
                                desc.address_w == AddressMode::ClampToBorder)
                                   ? vk::BorderColor::eFloatOpaqueWhite
                                   : vk::BorderColor::eIntOpaqueBlack;

            VkSamplerResource res;
            res.sampler = vk::raii::Sampler{device_, info};
            return samplers_.emplace(std::move(res));
        } catch (const vk::SystemError& ex) {
            return err(ErrorCode::InternalError, std::format("创建 Vulkan 采样器失败: {}", ex.what()));
        }
    }

    void destroy_sampler(SamplerHandle handle) override {
        if (auto* res = samplers_.get(handle)) {
            current_trash_.samplers.push_back(std::move(*res));
            (void)samplers_.erase(handle);
        }
    }

    Result<BindGroupHandle> create_bind_group(const BindGroupDesc& desc) override {
        if (desc.bindings.empty()) {
            return err(ErrorCode::InvalidArgument, "BindGroup 绑定列表不能为空");
        }
        try {
            std::vector<vk::DescriptorSetLayoutBinding> layout_bindings;
            layout_bindings.reserve(desc.bindings.size());
            u32 set_count = 1;
            for (const auto& b : desc.bindings) {
                if (b.type == BindingType::UniformBuffer) {
                    const auto* buf = buffers_.get(b.buffer);
                    if (!buf) {
                        return err(ErrorCode::NotFound, "BindGroup 引用的 Uniform Buffer 无效");
                    }
                    if (b.buffer_offset >= buf->size || b.buffer_range > buf->size - b.buffer_offset) {
                        return err(ErrorCode::OutOfRange, "常量缓冲区绑定范围越界");
                    }
                    if (buf->frame_stride != 0) set_count = kMaxFramesInFlight;
                } else if (b.type == BindingType::CombinedImageSampler) {
                    if (!textures_.get(b.texture) || !samplers_.get(b.sampler)) {
                        return err(ErrorCode::NotFound, "BindGroup 引用的纹理或采样器无效");
                    }
                }
                vk::DescriptorSetLayoutBinding lb{};
                lb.binding = b.binding;
                lb.descriptorType = to_vk_descriptor_type(b.type);
                lb.descriptorCount = 1;
                lb.stageFlags = vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment;
                layout_bindings.push_back(lb);
            }

            vk::DescriptorSetLayoutCreateInfo layout_info{};
            layout_info.setBindings(layout_bindings);
            vk::raii::DescriptorSetLayout set_layout{device_, layout_info};

            // 纯纹理或静态绑定仍使用一个描述符集，含逐帧常量时按帧槽预建。
            std::array<vk::DescriptorSetLayout, kMaxFramesInFlight> layouts{};
            layouts.fill(*set_layout);
            vk::DescriptorSetAllocateInfo alloc_info{*descriptor_pool_, set_count, layouts.data()};
            auto sets = vk::raii::DescriptorSets{device_, alloc_info};

            // 预留 vector 容量，确保 updateDescriptorSets 引用的指针在整个调用期间保持稳定
            std::vector<vk::DescriptorBufferInfo> buf_infos;
            std::vector<vk::DescriptorImageInfo> img_infos;
            buf_infos.reserve(desc.bindings.size());
            img_infos.reserve(desc.bindings.size());

            std::vector<vk::WriteDescriptorSet> writes;
            writes.reserve(desc.bindings.size());
            for (u32 slot = 0; slot < set_count; ++slot) {
                buf_infos.clear();
                img_infos.clear();
                writes.clear();
                for (const auto& b : desc.bindings) {
                    vk::WriteDescriptorSet w{};
                    w.dstSet = *sets[slot];
                    w.dstBinding = b.binding;
                    w.descriptorCount = 1;
                    w.descriptorType = to_vk_descriptor_type(b.type);
                    if (b.type == BindingType::UniformBuffer) {
                        const auto* buf = buffers_.get(b.buffer);
                        const vk::DeviceSize range = b.buffer_range > 0
                                                         ? static_cast<vk::DeviceSize>(b.buffer_range)
                                                         : static_cast<vk::DeviceSize>(buf->size - b.buffer_offset);
                        buf_infos.push_back({*buf->buffer, buf->frame_offset(slot) + b.buffer_offset, range});
                        w.pBufferInfo = &buf_infos.back();
                    } else {
                        const auto* tex = textures_.get(b.texture);
                        const auto* smp = samplers_.get(b.sampler);
                        img_infos.push_back({*smp->sampler, *tex->view, vk::ImageLayout::eShaderReadOnlyOptimal});
                        w.pImageInfo = &img_infos.back();
                    }
                    writes.push_back(w);
                }
                device_.updateDescriptorSets(writes, {});
            }

            VkBindGroupResource res;
            res.layout = std::move(set_layout);
            res.sets = std::move(sets);
            return bind_groups_.emplace(std::move(res));
        } catch (const vk::SystemError& ex) {
            return err(ErrorCode::InternalError, std::format("创建 Vulkan BindGroup 失败: {}", ex.what()));
        }
    }

    void destroy_bind_group(BindGroupHandle handle) override {
        if (auto* res = bind_groups_.get(handle)) {
            current_trash_.bind_groups.push_back(std::move(*res));
            (void)bind_groups_.erase(handle);
        }
    }

    Result<ShaderHandle> create_shader(const ShaderDesc& desc) override {
        if (desc.spirv_code.empty()) {
            return err(ErrorCode::InvalidArgument, "SPIR-V 字节码不能为空");
        }
        try {
            const vk::ShaderModuleCreateInfo create_info{
                {},
                desc.spirv_code.size_bytes(),
                desc.spirv_code.data(),
            };
            VkShaderResource res;
            res.module = vk::raii::ShaderModule{device_, create_info};
            res.stage = desc.stage;
            res.entry_point = desc.entry_point;
            return shaders_.emplace(std::move(res));
        } catch (const vk::SystemError& ex) {
            return err(ErrorCode::InternalError, std::format("创建 ShaderModule 失败: {}", ex.what()));
        }
    }

    void destroy_shader(ShaderHandle handle) override {
        if (auto* res = shaders_.get(handle)) {
            current_trash_.shaders.push_back(std::move(*res));
            (void)shaders_.erase(handle);
        }
    }

    Result<PipelineHandle> create_graphics_pipeline(const GraphicsPipelineDesc& desc) override {
        const auto* vs = shaders_.get(desc.vertex_shader);
        if (!vs) {
            return err(ErrorCode::InvalidArgument, "管线引用的顶点着色器句柄无效");
        }
        const VkShaderResource* fs = nullptr;
        if (desc.fragment_shader.is_valid()) {
            fs = shaders_.get(desc.fragment_shader);
            if (!fs) {
                return err(ErrorCode::InvalidArgument, "管线引用的片元着色器句柄无效");
            }
        }

        try {
            std::vector<vk::PipelineShaderStageCreateInfo> stages;
            stages.reserve(2);
            stages.push_back(vk::PipelineShaderStageCreateInfo{
                {}, to_vk_shader_stage(vs->stage), *vs->module, vs->entry_point.c_str()});
            if (fs) {
                stages.push_back(vk::PipelineShaderStageCreateInfo{
                    {}, to_vk_shader_stage(fs->stage), *fs->module, fs->entry_point.c_str()});
            }

            std::vector<vk::VertexInputBindingDescription> bindings;
            bindings.reserve(desc.vertex_bindings.size());
            for (const auto& b : desc.vertex_bindings) {
                bindings.push_back({
                    b.binding,
                    b.stride,
                    b.per_instance ? vk::VertexInputRate::eInstance : vk::VertexInputRate::eVertex,
                });
            }

            std::vector<vk::VertexInputAttributeDescription> attrs;
            attrs.reserve(desc.vertex_attributes.size());
            for (const auto& a : desc.vertex_attributes) {
                attrs.push_back({a.location, a.binding, to_vk_format(a.format), a.offset});
            }

            const vk::PipelineVertexInputStateCreateInfo vertex_input{{}, bindings, attrs};
            const vk::PipelineInputAssemblyStateCreateInfo input_assembly{{}, to_vk_topology(desc.topology), vk::False};
            const vk::PipelineViewportStateCreateInfo viewport_state{{}, 1, nullptr, 1, nullptr};

            vk::PipelineRasterizationStateCreateInfo raster{};
            raster.polygonMode = vk::PolygonMode::eFill;
            raster.cullMode = to_vk_cull_mode(desc.cull_mode);
            raster.frontFace = to_vk_front_face(desc.front_face);
            raster.depthBiasEnable = desc.depth_bias_enable ? vk::True : vk::False;
            raster.depthBiasConstantFactor = desc.depth_bias_constant;
            raster.depthBiasSlopeFactor = desc.depth_bias_slope;
            raster.lineWidth = 1.0f;

            vk::PipelineMultisampleStateCreateInfo multisample{};
            multisample.rasterizationSamples = vk::SampleCountFlagBits::e1;

            vk::PipelineDepthStencilStateCreateInfo depth_stencil{};
            depth_stencil.depthTestEnable = desc.depth_test_enable ? vk::True : vk::False;
            depth_stencil.depthWriteEnable = desc.depth_write_enable ? vk::True : vk::False;
            depth_stencil.depthCompareOp = to_vk_compare_op(desc.depth_compare_op);
            depth_stencil.depthBoundsTestEnable = vk::False;
            depth_stencil.stencilTestEnable = vk::False;

            const bool has_color = (desc.color_format != Format::Undefined);
            vk::PipelineColorBlendAttachmentState color_blend_att{};
            color_blend_att.colorWriteMask =
                vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;
            if (desc.enable_blend) {
                color_blend_att.blendEnable = vk::True;
                color_blend_att.srcColorBlendFactor = vk::BlendFactor::eSrcAlpha;
                color_blend_att.dstColorBlendFactor =
                    (desc.blend_mode == BlendMode::Additive)
                        ? vk::BlendFactor::eOne
                        : vk::BlendFactor::eOneMinusSrcAlpha;
                color_blend_att.colorBlendOp = vk::BlendOp::eAdd;
                color_blend_att.srcAlphaBlendFactor = vk::BlendFactor::eOne;
                color_blend_att.dstAlphaBlendFactor =
                    (desc.blend_mode == BlendMode::Additive)
                        ? vk::BlendFactor::eOne
                        : vk::BlendFactor::eZero;
                if (desc.blend_mode == BlendMode::AlphaKeepDestination) {
                    color_blend_att.srcAlphaBlendFactor = vk::BlendFactor::eZero;
                    color_blend_att.dstAlphaBlendFactor = vk::BlendFactor::eOne;
                }
                color_blend_att.alphaBlendOp = vk::BlendOp::eAdd;
            }
            vk::PipelineColorBlendStateCreateInfo color_blend{};
            color_blend.logicOpEnable = vk::False;
            color_blend.logicOp = vk::LogicOp::eCopy;
            if (has_color) {
                color_blend.attachmentCount = 1;
                color_blend.pAttachments = &color_blend_att;
            }

            const std::array<vk::DynamicState, 2> dynamic_states{
                vk::DynamicState::eViewport,
                vk::DynamicState::eScissor,
            };
            const vk::PipelineDynamicStateCreateInfo dynamic_state{{}, dynamic_states};

            // 可选创建 Set 0 描述符集布局
            vk::raii::DescriptorSetLayout set_layout{nullptr};
            std::vector<vk::DescriptorSetLayout> raw_set_layouts;
            if (!desc.bind_group_layout.empty()) {
                std::vector<vk::DescriptorSetLayoutBinding> layout_bindings;
                layout_bindings.reserve(desc.bind_group_layout.size());
                for (u32 i = 0; i < static_cast<u32>(desc.bind_group_layout.size()); ++i) {
                    vk::DescriptorSetLayoutBinding lb{};
                    lb.binding = i;
                    lb.descriptorType = to_vk_descriptor_type(desc.bind_group_layout[i]);
                    lb.descriptorCount = 1;
                    lb.stageFlags = vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment;
                    layout_bindings.push_back(lb);
                }
                vk::DescriptorSetLayoutCreateInfo set_layout_info{};
                set_layout_info.setBindings(layout_bindings);
                set_layout = vk::raii::DescriptorSetLayout{device_, set_layout_info};
                raw_set_layouts.push_back(*set_layout);
            }

            std::vector<vk::PushConstantRange> push_ranges;
            vk::ShaderStageFlags push_stages = vk::ShaderStageFlagBits::eVertex;
            if (fs) {
                push_stages |= vk::ShaderStageFlagBits::eFragment;
            }
            if (desc.push_constant_size > 0) {
                push_ranges.push_back({push_stages, 0, desc.push_constant_size});
            }
            vk::PipelineLayoutCreateInfo layout_info{};
            layout_info.setSetLayouts(raw_set_layouts)
                .setPushConstantRanges(push_ranges);
            vk::raii::PipelineLayout layout{device_, layout_info};

            const vk::Format color_vk_fmt = to_vk_format(desc.color_format);
            const vk::Format depth_vk_fmt = to_vk_format(desc.depth_format);

            vk::PipelineRenderingCreateInfo rendering_info{};
            if (has_color) {
                rendering_info.colorAttachmentCount = 1;
                rendering_info.pColorAttachmentFormats = &color_vk_fmt;
            }
            rendering_info.depthAttachmentFormat = depth_vk_fmt;

            vk::GraphicsPipelineCreateInfo pipe_info{};
            pipe_info.setPNext(&rendering_info)
                .setStages(stages)
                .setPVertexInputState(&vertex_input)
                .setPInputAssemblyState(&input_assembly)
                .setPViewportState(&viewport_state)
                .setPRasterizationState(&raster)
                .setPMultisampleState(&multisample)
                .setPDepthStencilState(&depth_stencil)
                .setPColorBlendState(&color_blend)
                .setPDynamicState(&dynamic_state)
                .setLayout(*layout);

            vk::raii::Pipeline pipeline{device_, nullptr, pipe_info};

            VkPipelineResource res;
            res.set_layout = std::move(set_layout);
            res.layout = std::move(layout);
            res.pipeline = std::move(pipeline);
            res.push_constant_size = desc.push_constant_size;
            res.push_constant_stages = push_stages;
            return pipelines_.emplace(std::move(res));
        } catch (const vk::SystemError& ex) {
            return err(ErrorCode::InternalError, std::format("创建图形管线失败: {}", ex.what()));
        }
    }

    void destroy_pipeline(PipelineHandle handle) override {
        if (auto* res = pipelines_.get(handle)) {
            current_trash_.pipelines.push_back(std::move(*res));
            (void)pipelines_.erase(handle);
        }
    }

    Result<ICommandList*> begin_frame() override {
        try {
            const auto& fence = in_flight_fences_[current_frame_];
            (void)device_.waitForFences(*fence, vk::True, std::numeric_limits<u64>::max());
            advance_deferred_deletions();

            if (headless_) {
                device_.resetFences(*fence);
                auto& cmd = command_buffers_[current_frame_];
                cmd.reset();
                cmd.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
                active_cmd_.bind_target(
                    &cmd, current_frame_, {}, {}, swapchain_extent_, &buffers_, &textures_, &pipelines_, &bind_groups_);
                return &active_cmd_;
            }

            if (needs_swapchain_recreate_) {
                recreate_swapchain();
            }
            if (swapchain_extent_.width == 0 || swapchain_extent_.height == 0) {
                return err(ErrorCode::Timeout, "窗口处于最小化状态，跳过当前帧");
            }

            const auto [acquire_res, image_idx] = swapchain_.acquireNextImage(
                std::numeric_limits<u64>::max(),
                *image_available_semaphores_[current_frame_]);
            if (acquire_res == vk::Result::eErrorOutOfDateKHR) {
                needs_swapchain_recreate_ = true;
                return err(ErrorCode::Timeout, "交换链过期，下一帧将自动重建");
            }
            current_image_index_ = image_idx;
            device_.resetFences(*fence);

            auto& cmd = command_buffers_[current_frame_];
            cmd.reset();
            cmd.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});

            // 使用 Vulkan 1.3 Synchronization2 转换交换链图像布局：Undefined -> ColorAttachmentOptimal
            vk::ImageMemoryBarrier2 to_color{};
            to_color.srcStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput;
            to_color.srcAccessMask = vk::AccessFlagBits2::eNone;
            to_color.dstStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput;
            to_color.dstAccessMask = vk::AccessFlagBits2::eColorAttachmentWrite;
            to_color.oldLayout = vk::ImageLayout::eUndefined;
            to_color.newLayout = vk::ImageLayout::eColorAttachmentOptimal;
            to_color.image = swapchain_images_[current_image_index_];
            to_color.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
            cmd.pipelineBarrier2({{}, {}, {}, to_color});

            // 同步转换交换链深度图像布局：Undefined -> DepthStencilAttachmentOptimal
            if (*swapchain_depth_image_) {
                vk::ImageMemoryBarrier2 to_depth{};
                to_depth.srcStageMask = vk::PipelineStageFlagBits2::eEarlyFragmentTests |
                                        vk::PipelineStageFlagBits2::eLateFragmentTests;
                to_depth.srcAccessMask = vk::AccessFlagBits2::eNone;
                to_depth.dstStageMask = vk::PipelineStageFlagBits2::eEarlyFragmentTests |
                                        vk::PipelineStageFlagBits2::eLateFragmentTests;
                to_depth.dstAccessMask = vk::AccessFlagBits2::eDepthStencilAttachmentRead |
                                         vk::AccessFlagBits2::eDepthStencilAttachmentWrite;
                to_depth.oldLayout = vk::ImageLayout::eUndefined;
                to_depth.newLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal;
                to_depth.image = *swapchain_depth_image_;
                to_depth.subresourceRange = {vk::ImageAspectFlagBits::eDepth, 0, 1, 0, 1};
                cmd.pipelineBarrier2({{}, {}, {}, to_depth});
            }

            active_cmd_.bind_target(
                &cmd,
                current_frame_,
                *swapchain_image_views_[current_image_index_],
                *swapchain_depth_view_,
                swapchain_extent_,
                &buffers_,
                &textures_,
                &pipelines_,
                &bind_groups_);
            return &active_cmd_;
        } catch (const vk::OutOfDateKHRError&) {
            needs_swapchain_recreate_ = true;
            return err(ErrorCode::Timeout, "交换链过期，下一帧将自动重建");
        } catch (const vk::SystemError& ex) {
            return err(ErrorCode::InternalError, std::format("begin_frame 失败: {}", ex.what()));
        }
    }

    Status end_frame() override {
        try {
            auto& cmd = command_buffers_[current_frame_];
            auto& fence = in_flight_fences_[current_frame_];

            if (headless_) {
                cmd.end();
                const vk::CommandBuffer raw_cmd = *cmd;
                vk::SubmitInfo submit{};
                submit.setCommandBuffers(raw_cmd);
                graphics_queue_.submit(submit, *fence);
                current_frame_ = (current_frame_ + 1) % kMaxFramesInFlight;
                return ok();
            }

            // 转换交换链图像布局：ColorAttachmentOptimal -> PresentSrcKHR
            vk::ImageMemoryBarrier2 to_present{};
            to_present.srcStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput;
            to_present.srcAccessMask = vk::AccessFlagBits2::eColorAttachmentWrite;
            to_present.dstStageMask = vk::PipelineStageFlagBits2::eBottomOfPipe;
            to_present.dstAccessMask = vk::AccessFlagBits2::eNone;
            to_present.oldLayout = vk::ImageLayout::eColorAttachmentOptimal;
            to_present.newLayout = vk::ImageLayout::ePresentSrcKHR;
            to_present.image = swapchain_images_[current_image_index_];
            to_present.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
            cmd.pipelineBarrier2({{}, {}, {}, to_present});
            cmd.end();

            const vk::Semaphore wait_sem = *image_available_semaphores_[current_frame_];
            const vk::Semaphore signal_sem = *render_finished_semaphores_[current_image_index_];
            const vk::PipelineStageFlags wait_stage = vk::PipelineStageFlagBits::eColorAttachmentOutput;
            const vk::CommandBuffer raw_cmd = *cmd;

            vk::SubmitInfo submit{};
            submit.waitSemaphoreCount = 1;
            submit.pWaitSemaphores = &wait_sem;
            submit.pWaitDstStageMask = &wait_stage;
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &raw_cmd;
            submit.signalSemaphoreCount = 1;
            submit.pSignalSemaphores = &signal_sem;
            graphics_queue_.submit(submit, *fence);

            const vk::SwapchainKHR raw_swapchain = *swapchain_;
            vk::PresentInfoKHR present{};
            present.waitSemaphoreCount = 1;
            present.pWaitSemaphores = &signal_sem;
            present.swapchainCount = 1;
            present.pSwapchains = &raw_swapchain;
            present.pImageIndices = &current_image_index_;

            const vk::Result present_res = graphics_queue_.presentKHR(present);
            if (present_res == vk::Result::eSuboptimalKHR || present_res == vk::Result::eErrorOutOfDateKHR) {
                needs_swapchain_recreate_ = true;
            }
            current_frame_ = (current_frame_ + 1) % kMaxFramesInFlight;
            return ok();
        } catch (const vk::OutOfDateKHRError&) {
            needs_swapchain_recreate_ = true;
            return ok();
        } catch (const vk::SystemError& ex) {
            return err(ErrorCode::InternalError, std::format("end_frame 失败: {}", ex.what()));
        }
    }

    void on_resize(u32 width, u32 height) override {
        if (!headless_ && (width != swapchain_extent_.width || height != swapchain_extent_.height)) {
            needs_swapchain_recreate_ = true;
        }
    }

    void wait_idle() override {
        if (*device_) {
            device_.waitIdle();
            flush_deferred_deletions_all();
        }
    }

private:
    VulkanDevice() = default;

    void advance_deferred_deletions() {
        if (!current_trash_.empty()) {
            current_trash_.frames_remaining = kMaxFramesInFlight + 1;
            retired_trash_.push_back(std::move(current_trash_));
            current_trash_ = DeferredDeletionBatch{};
        }
        for (auto& batch : retired_trash_) {
            if (batch.frames_remaining > 0) {
                --batch.frames_remaining;
            }
        }
        while (!retired_trash_.empty() && retired_trash_.front().frames_remaining == 0) {
            retired_trash_.pop_front();
        }
    }

    void flush_deferred_deletions_all() {
        retired_trash_.clear();
        current_trash_ = DeferredDeletionBatch{};
    }

    Status init(const VulkanDeviceDesc& desc) {
        window_ = desc.window;
        headless_ = (window_ == nullptr);
        vsync_ = desc.vsync;

        std::vector<std::string> extra_exts;
        if (window_) {
            extra_exts = window_->vulkan_instance_extensions();
        }

        auto [inst, validation_active] = create_instance(
            context_, desc.app_name, extra_exts, desc.enable_validation);
        instance_ = std::move(inst);

        if (validation_active) {
            const auto available_exts = context_.enumerateInstanceExtensionProperties();
            if (has_extension(available_exts, "VK_EXT_debug_utils")) {
                vk::DebugUtilsMessengerCreateInfoEXT dbg_info{};
                dbg_info.messageSeverity =
                    vk::DebugUtilsMessageSeverityFlagBitsEXT::eWarning |
                    vk::DebugUtilsMessageSeverityFlagBitsEXT::eError;
                dbg_info.messageType =
                    vk::DebugUtilsMessageTypeFlagBitsEXT::eGeneral |
                    vk::DebugUtilsMessageTypeFlagBitsEXT::eValidation |
                    vk::DebugUtilsMessageTypeFlagBitsEXT::ePerformance;
                dbg_info.pfnUserCallback = &vulkan_debug_callback;
                debug_messenger_ = vk::raii::DebugUtilsMessengerEXT{instance_, dbg_info};
            }
        }

        if (window_) {
            const auto raw_surface = window_->create_vulkan_surface_raw(static_cast<vk::Instance::CType>(*instance_));
            if (!raw_surface) {
                return std::unexpected(raw_surface.error());
            }
            surface_ = vk::raii::SurfaceKHR{instance_, reinterpret_cast<vk::SurfaceKHR::CType>(*raw_surface)};
        }

        // 选择支持 Vulkan 1.3 动态渲染与图形队列的物理设备（优先独立显卡）
        const auto physical_devices = instance_.enumeratePhysicalDevices();
        if (physical_devices.empty()) {
            return err(ErrorCode::NotFound, "未检测到可用的 Vulkan 物理设备");
        }

        vk::raii::PhysicalDevice chosen{nullptr};
        u32 chosen_family = 0;
        int best_score = -1;

        for (const auto& pd : physical_devices) {
            const auto props = pd.getProperties();
            const auto queues = pd.getQueueFamilyProperties();
            std::optional<u32> gfx_idx;
            for (u32 i = 0; i < static_cast<u32>(queues.size()); ++i) {
                const bool has_gfx = static_cast<bool>(queues[i].queueFlags & vk::QueueFlagBits::eGraphics);
                const bool can_present = headless_ || pd.getSurfaceSupportKHR(i, *surface_);
                if (has_gfx && can_present) {
                    gfx_idx = i;
                    break;
                }
            }
            if (!gfx_idx) {
                continue;
            }
            int score = 1;
            if (props.deviceType == vk::PhysicalDeviceType::eDiscreteGpu) {
                score += 100;
            } else if (props.deviceType == vk::PhysicalDeviceType::eIntegratedGpu) {
                score += 50;
            }
            if (score > best_score) {
                best_score = score;
                chosen = pd;
                chosen_family = *gfx_idx;
            }
        }

        if (!*chosen) {
            return err(ErrorCode::NotFound, "未找到支持图形（与呈现）队列的 Vulkan 设备");
        }

        physical_device_ = std::move(chosen);
        graphics_queue_family_ = chosen_family;

        const auto dev_exts = physical_device_.enumerateDeviceExtensionProperties();
        std::vector<const char*> enabled_exts;
        if (!headless_) {
            enabled_exts.push_back("VK_KHR_swapchain");
        }
        // macOS MoltenVK 兼容
        if (has_extension(dev_exts, "VK_KHR_portability_subset")) {
            enabled_exts.push_back("VK_KHR_portability_subset");
        }

        const float queue_priority = 1.0f;
        const vk::DeviceQueueCreateInfo queue_info{{}, graphics_queue_family_, 1, &queue_priority};

        vk::PhysicalDeviceVulkan13Features features13{};
        features13.dynamicRendering = vk::True;
        features13.synchronization2 = vk::True;

        vk::PhysicalDeviceFeatures features{};
        features.samplerAnisotropy = physical_device_.getFeatures().samplerAnisotropy;
        const auto limits = physical_device_.getProperties().limits;
        max_anisotropy_ = features.samplerAnisotropy ? limits.maxSamplerAnisotropy : 1.0f;
        max_bias_ = limits.maxSamplerLodBias;
        vk::DeviceCreateInfo device_info{};
        device_info.pEnabledFeatures = &features;
        device_info.setPNext(&features13)
            .setQueueCreateInfos(queue_info)
            .setPEnabledExtensionNames(enabled_exts);

        device_ = vk::raii::Device{physical_device_, device_info};
        graphics_queue_ = vk::raii::Queue{device_, graphics_queue_family_, 0};

        const vk::CommandPoolCreateInfo pool_info{
            vk::CommandPoolCreateFlagBits::eResetCommandBuffer,
            graphics_queue_family_,
        };
        command_pool_ = vk::raii::CommandPool{device_, pool_info};

        // 为逐帧常量绑定及多材质蒙皮角色预留足够的描述符集配额。
        constexpr u32 capacity = 1024 * kMaxFramesInFlight;
        const std::array<vk::DescriptorPoolSize, 2> pool_sizes{
            vk::DescriptorPoolSize{vk::DescriptorType::eUniformBuffer, capacity * 2u},
            vk::DescriptorPoolSize{vk::DescriptorType::eCombinedImageSampler, capacity * 8u},
        };
        vk::DescriptorPoolCreateInfo desc_pool_info{};
        desc_pool_info.setFlags(vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet)
            .setMaxSets(capacity)
            .setPoolSizes(pool_sizes);
        descriptor_pool_ = vk::raii::DescriptorPool{device_, desc_pool_info};

        const vk::CommandBufferAllocateInfo cmd_alloc{
            *command_pool_,
            vk::CommandBufferLevel::ePrimary,
            kMaxFramesInFlight,
        };
        command_buffers_ = vk::raii::CommandBuffers{device_, cmd_alloc};

        in_flight_fences_.reserve(kMaxFramesInFlight);
        for (u32 i = 0; i < kMaxFramesInFlight; ++i) {
            in_flight_fences_.emplace_back(device_, vk::FenceCreateInfo{vk::FenceCreateFlagBits::eSignaled});
        }

        if (!headless_) {
            image_available_semaphores_.reserve(kMaxFramesInFlight);
            for (u32 i = 0; i < kMaxFramesInFlight; ++i) {
                image_available_semaphores_.emplace_back(device_, vk::SemaphoreCreateInfo{});
            }
            recreate_swapchain();
        }

        const auto props = physical_device_.getProperties();
        uniform_alignment_ = props.limits.minUniformBufferOffsetAlignment;
        max_uniform_range_ = props.limits.maxUniformBufferRange;
        info_.backend = BackendType::Vulkan;
        info_.adapter_name = std::string{props.deviceName.data()};
        info_.api_major = vk::apiVersionMajor(props.apiVersion);
        info_.api_minor = vk::apiVersionMinor(props.apiVersion);
        info_.api_patch = vk::apiVersionPatch(props.apiVersion);
        info_.validation_enabled = validation_active;
        info_.headless = headless_;

        log::info("[Vulkan] 已创建 C++ RAII 设备: {} (API {}.{}.{}, 验证层={}, 无头={})",
                  info_.adapter_name, info_.api_major, info_.api_minor, info_.api_patch,
                  info_.validation_enabled, info_.headless);
        return ok();
    }

    std::optional<u32> find_memory_type(u32 type_filter, vk::MemoryPropertyFlags properties) const noexcept {
        const auto mem_props = physical_device_.getMemoryProperties();
        for (u32 i = 0; i < mem_props.memoryTypeCount; ++i) {
            if ((type_filter & (1u << i)) &&
                (mem_props.memoryTypes[i].propertyFlags & properties) == properties) {
                return i;
            }
        }
        return std::nullopt;
    }

    void recreate_swapchain() {
        const auto fb = window_->framebuffer_size();
        if (fb.x == 0 || fb.y == 0) {
            swapchain_extent_ = vk::Extent2D{0, 0};
            return;
        }
        wait_idle();

        swapchain_image_views_.clear();
        render_finished_semaphores_.clear();
        swapchain_depth_view_ = nullptr;
        swapchain_depth_image_ = nullptr;
        swapchain_depth_memory_ = nullptr;
        swapchain_ = nullptr;

        const auto caps = physical_device_.getSurfaceCapabilitiesKHR(*surface_);
        const auto formats = physical_device_.getSurfaceFormatsKHR(*surface_);
        const auto present_modes = physical_device_.getSurfacePresentModesKHR(*surface_);

        vk::SurfaceFormatKHR chosen_fmt = formats.front();
        for (const auto& f : formats) {
            if (f.format == vk::Format::eB8G8R8A8Srgb && f.colorSpace == vk::ColorSpaceKHR::eSrgbNonlinear) {
                chosen_fmt = f;
                break;
            }
        }

        vk::PresentModeKHR chosen_mode = vk::PresentModeKHR::eFifo;
        if (!vsync_) {
            for (auto m : present_modes) {
                if (m == vk::PresentModeKHR::eMailbox) {
                    chosen_mode = m;
                    break;
                }
            }
        }

        vk::Extent2D extent = caps.currentExtent;
        if (extent.width == std::numeric_limits<u32>::max()) {
            extent.width = std::clamp(fb.x, caps.minImageExtent.width, caps.maxImageExtent.width);
            extent.height = std::clamp(fb.y, caps.minImageExtent.height, caps.maxImageExtent.height);
        }

        u32 image_count = caps.minImageCount + 1;
        if (caps.maxImageCount > 0 && image_count > caps.maxImageCount) {
            image_count = caps.maxImageCount;
        }

        vk::SwapchainCreateInfoKHR sc_info{};
        sc_info.surface = *surface_;
        sc_info.minImageCount = image_count;
        sc_info.imageFormat = chosen_fmt.format;
        sc_info.imageColorSpace = chosen_fmt.colorSpace;
        sc_info.imageExtent = extent;
        sc_info.imageArrayLayers = 1;
        sc_info.imageUsage = vk::ImageUsageFlagBits::eColorAttachment;
        sc_info.imageSharingMode = vk::SharingMode::eExclusive;
        sc_info.preTransform = caps.currentTransform;
        sc_info.compositeAlpha = vk::CompositeAlphaFlagBitsKHR::eOpaque;
        sc_info.presentMode = chosen_mode;
        sc_info.clipped = vk::True;

        swapchain_ = vk::raii::SwapchainKHR{device_, sc_info};
        swapchain_format_ = chosen_fmt.format;
        swapchain_extent_ = extent;
        swapchain_images_ = swapchain_.getImages();

        swapchain_image_views_.reserve(swapchain_images_.size());
        render_finished_semaphores_.reserve(swapchain_images_.size());
        for (vk::Image img : swapchain_images_) {
            vk::ImageViewCreateInfo view_info{};
            view_info.image = img;
            view_info.viewType = vk::ImageViewType::e2D;
            view_info.format = swapchain_format_;
            view_info.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
            swapchain_image_views_.emplace_back(device_, view_info);
            render_finished_semaphores_.emplace_back(device_, vk::SemaphoreCreateInfo{});
        }

        // 创建与交换链同尺寸的 D32_Float 深度附件
        vk::ImageCreateInfo depth_img_info{};
        depth_img_info.imageType = vk::ImageType::e2D;
        depth_img_info.format = vk::Format::eD32Sfloat;
        depth_img_info.extent = vk::Extent3D{extent.width, extent.height, 1};
        depth_img_info.mipLevels = 1;
        depth_img_info.arrayLayers = 1;
        depth_img_info.samples = vk::SampleCountFlagBits::e1;
        depth_img_info.tiling = vk::ImageTiling::eOptimal;
        depth_img_info.usage = vk::ImageUsageFlagBits::eDepthStencilAttachment;
        depth_img_info.sharingMode = vk::SharingMode::eExclusive;
        depth_img_info.initialLayout = vk::ImageLayout::eUndefined;
        swapchain_depth_image_ = vk::raii::Image{device_, depth_img_info};

        const vk::MemoryRequirements depth_req = swapchain_depth_image_.getMemoryRequirements();
        const auto depth_mem_type = find_memory_type(
            depth_req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal);
        if (depth_mem_type) {
            swapchain_depth_memory_ = vk::raii::DeviceMemory{
                device_, vk::MemoryAllocateInfo{depth_req.size, *depth_mem_type}};
            swapchain_depth_image_.bindMemory(*swapchain_depth_memory_, 0);

            vk::ImageViewCreateInfo depth_view_info{};
            depth_view_info.image = *swapchain_depth_image_;
            depth_view_info.viewType = vk::ImageViewType::e2D;
            depth_view_info.format = vk::Format::eD32Sfloat;
            depth_view_info.subresourceRange = {vk::ImageAspectFlagBits::eDepth, 0, 1, 0, 1};
            swapchain_depth_view_ = vk::raii::ImageView{device_, depth_view_info};
        }

        needs_swapchain_recreate_ = false;
    }

    // 严格按照依赖顺序声明，析构时自动逆序安全释放全部 Vulkan RAII 对象
    // 注意：descriptor_pool_ 必须早于 bind_groups_ 声明，确保 DescriptorSet 先于池释放
    vk::raii::Context context_{};
    vk::raii::Instance instance_{nullptr};
    vk::raii::DebugUtilsMessengerEXT debug_messenger_{nullptr};
    vk::raii::SurfaceKHR surface_{nullptr};
    f32 max_anisotropy_{1.0f}, max_bias_{0.0f};
    vk::raii::PhysicalDevice physical_device_{nullptr};
    vk::raii::Device device_{nullptr};
    vk::raii::Queue graphics_queue_{nullptr};
    vk::raii::CommandPool command_pool_{nullptr};
    vk::raii::DescriptorPool descriptor_pool_{nullptr};

    SlotMap<VkBufferResource, BufferTag> buffers_{};
    SlotMap<VkTextureResource, TextureTag> textures_{};
    SlotMap<VkSamplerResource, SamplerTag> samplers_{};
    SlotMap<VkBindGroupResource, BindGroupTag> bind_groups_{};
    SlotMap<VkShaderResource, ShaderTag> shaders_{};
    SlotMap<VkPipelineResource, PipelineTag> pipelines_{};
    DeferredDeletionBatch current_trash_{};
    std::deque<DeferredDeletionBatch> retired_trash_{};

    vk::raii::SwapchainKHR swapchain_{nullptr};
    std::vector<vk::Image> swapchain_images_{};
    std::vector<vk::raii::ImageView> swapchain_image_views_{};
    vk::raii::DeviceMemory swapchain_depth_memory_{nullptr};
    vk::raii::Image swapchain_depth_image_{nullptr};
    vk::raii::ImageView swapchain_depth_view_{nullptr};
    vk::Format swapchain_format_{vk::Format::eB8G8R8A8Srgb};
    vk::Extent2D swapchain_extent_{1280, 720};

    vk::raii::CommandBuffers command_buffers_{nullptr};
    std::vector<vk::raii::Semaphore> image_available_semaphores_{};
    std::vector<vk::raii::Semaphore> render_finished_semaphores_{};
    std::vector<vk::raii::Fence> in_flight_fences_{};

    VulkanCommandList active_cmd_{};
    platform::IWindow* window_{nullptr};
    u32 graphics_queue_family_{0};
    vk::DeviceSize uniform_alignment_{1};
    u32 max_uniform_range_{0};
    u32 current_frame_{0};
    u32 current_image_index_{0};
    bool headless_{false};
    bool vsync_{true};
    bool needs_swapchain_recreate_{false};
    DeviceInfo info_{};
};

} // namespace

Result<std::vector<std::string>> enumerate_vulkan_adapters() {
    try {
        vk::raii::Context context;
        auto [instance, validation] = create_instance(context, "VitaminX-Probe", {}, false);
        (void)validation;
        const auto devices = instance.enumeratePhysicalDevices();
        std::vector<std::string> names;
        names.reserve(devices.size());
        for (const auto& pd : devices) {
            names.emplace_back(pd.getProperties().deviceName.data());
        }
        return names;
    } catch (const vk::IncompatibleDriverError& ex) {
        return err(ErrorCode::Unsupported, std::format("无兼容的 Vulkan 驱动: {}", ex.what()));
    } catch (const std::exception& ex) {
        return err(ErrorCode::InternalError, std::format("枚举 Vulkan 设备失败: {}", ex.what()));
    }
}

Result<std::unique_ptr<IDevice>> create_vulkan_device(const VulkanDeviceDesc& desc) {
    return VulkanDevice::create(desc);
}

} // namespace vx::rhi::vulkan
