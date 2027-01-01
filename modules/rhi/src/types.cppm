// ============================================================================
// 模块分区：vx.rhi:types（RHI 句柄、枚举与描述符）
// 功能：定义强类型 GPU 资源句柄（Buffer/Texture/Sampler/Shader/Pipeline/BindGroup）
//       以及与具体后端解耦的格式、采样器、绑定组、深度测试、管线状态与动态渲染附件。
// 核心接口：
//   BufferHandle, TextureHandle, SamplerHandle, ShaderHandle, PipelineHandle, BindGroupHandle
//   BackendType, to_string(), Format, BufferUsage, MemoryUsage, TextureUsage
//   ShaderStage, PrimitiveTopology, CullMode, FrontFace, LoadOp, StoreOp
//   CompareOp, FilterMode, AddressMode, TextureLayout, BindingType
//   DeviceInfo, BufferDesc, TextureDesc, SamplerDesc, ShaderDesc, VertexBinding/Attribute
//   BindGroupBindingDesc, BindGroupDesc, GraphicsPipelineDesc（支持纯深度管线与深度偏移）
//   Viewport, Rect2D, RenderAttachment, DepthAttachment, RenderingDesc
// 用法：
//   import vx.rhi;
//   vx::rhi::BufferDesc desc{.size = 256, .usage = vx::rhi::BufferUsage::Vertex,
//                            .memory = vx::rhi::MemoryUsage::CpuToGpu};
// ============================================================================
export module vx.rhi:types;

import std;
import vx.core;
import vx.math;

export namespace vx::rhi {

// 强类型 GPU 资源句柄标签
struct BufferTag {};
struct TextureTag {};
struct SamplerTag {};
struct ShaderTag {};
struct PipelineTag {};
struct BindGroupTag {};

using BufferHandle = Handle<BufferTag>;
using TextureHandle = Handle<TextureTag>;
using SamplerHandle = Handle<SamplerTag>;
using ShaderHandle = Handle<ShaderTag>;
using PipelineHandle = Handle<PipelineTag>;
using BindGroupHandle = Handle<BindGroupTag>;

// RHI 后端类型
enum class BackendType : u8 {
    Null = 0,
    Vulkan,
    Metal,
    DirectX12,
};

constexpr std::string_view to_string(BackendType type) noexcept {
    switch (type) {
    case BackendType::Null: return "Null";
    case BackendType::Vulkan: return "Vulkan";
    case BackendType::Metal: return "Metal";
    case BackendType::DirectX12: return "DirectX12";
    }
    return "Unknown";
}

// 像素与顶点数据格式
enum class Format : u8 {
    Undefined = 0,
    R8G8B8A8_Unorm,
    R8G8B8A8_Srgb,
    B8G8R8A8_Unorm,
    B8G8R8A8_Srgb,
    R32_Float,
    R32G32_Float,
    R32G32B32_Float,
    R32G32B32A32_Float,
    R16G16B16A16_Float,
    D32_Float,
    D24_Unorm_S8_Uint,
};

// 返回常见颜色/数值像素格式的每像素字节数（未知或深度格式返回 0）
constexpr u32 format_bytes_per_pixel(Format fmt) noexcept {
    switch (fmt) {
    case Format::R8G8B8A8_Unorm:
    case Format::R8G8B8A8_Srgb:
    case Format::B8G8R8A8_Unorm:
    case Format::B8G8R8A8_Srgb:
    case Format::R32_Float:
        return 4;
    case Format::R32G32_Float:
    case Format::R16G16B16A16_Float:
        return 8;
    case Format::R32G32B32A32_Float:
        return 16;
    default:
        return 0;
    }
}

// 混合模式
enum class BlendMode : u8 {
    Alpha = 0,
    Additive,
    AlphaKeepDestination, // 混合颜色并保留目标的透明度标记
};

// 缓冲区用途标志
enum class BufferUsage : u32 {
    None = 0,
    Vertex = 1u << 0,
    Index = 1u << 1,
    Uniform = 1u << 2,
    Storage = 1u << 3,
    TransferSrc = 1u << 4,
    TransferDst = 1u << 5,
};

// 内存驻留策略
enum class MemoryUsage : u8 {
    GpuOnly = 0,
    CpuToGpu,
    GpuToCpu,
};

// 纹理用途标志
enum class TextureUsage : u32 {
    None = 0,
    Sampled = 1u << 0,
    Storage = 1u << 1,
    ColorAttachment = 1u << 2,
    DepthStencilAttachment = 1u << 3,
    TransferSrc = 1u << 4,
    TransferDst = 1u << 5,
};

// 着色器阶段
enum class ShaderStage : u8 {
    Vertex = 0,
    Fragment,
    Compute,
};

// 图元拓扑
enum class PrimitiveTopology : u8 {
    TriangleList = 0,
    TriangleStrip,
    LineList,
    PointList,
};

// 剔除模式
enum class CullMode : u8 {
    None = 0,
    Front,
    Back,
};

// 正面绕序
enum class FrontFace : u8 {
    CounterClockwise = 0,
    Clockwise,
};

// 动态渲染附件加载/存储操作
enum class LoadOp : u8 {
    Load = 0,
    Clear,
    DontCare,
};

enum class StoreOp : u8 {
    Store = 0,
    DontCare,
};

// 深度比较函数
enum class CompareOp : u8 {
    Never = 0,
    Less,
    Equal,
    LessOrEqual,
    Greater,
    NotEqual,
    GreaterOrEqual,
    Always,
};

// 纹理采样过滤模式
enum class FilterMode : u8 {
    Nearest = 0,
    Linear,
};

// 纹理坐标寻址模式
enum class AddressMode : u8 {
    Repeat = 0,
    MirroredRepeat,
    ClampToEdge,
    ClampToBorder,
};

// 纹理图像布局状态（供显式屏障转换）
enum class TextureLayout : u8 {
    Undefined = 0,
    ColorAttachment,
    DepthStencilAttachment,
    ShaderReadOnly,
};

// 描述符绑定类型
enum class BindingType : u8 {
    UniformBuffer = 0,
    CombinedImageSampler,
};

// GPU 设备信息
struct DeviceInfo {
    BackendType backend{BackendType::Null};
    std::string adapter_name{};
    u32 api_major{0};
    u32 api_minor{0};
    u32 api_patch{0};
    bool validation_enabled{false};
    bool headless{false};
};

// 缓冲区创建描述
struct BufferDesc {
    usize size{0};
    Flags<BufferUsage> usage{};
    MemoryUsage memory{MemoryUsage::GpuOnly};
    std::string debug_name{};
    // 逐帧更新的常量缓冲区，每次 begin_frame 成功后、绑定前完整写入。
    bool per_frame_uniform{false};
};

// 纹理创建描述
struct TextureDesc {
    u32 width{1};
    u32 height{1};
    u32 mip_levels{1};
    Format format{Format::R8G8B8A8_Srgb};
    Flags<TextureUsage> usage{};
    std::string debug_name{};
};

// 上传数据按从大到小的层级紧密排列，每层长宽减半并向下取整。
constexpr usize texture_upload_bytes(u32 width, u32 height, u32 bpp, u32 levels) noexcept {
    if (!width || !height || !bpp || !levels || levels > static_cast<u32>(std::bit_width(std::max(width, height)))) return 0;
    usize total = 0;
    for (u32 i = 0; i < levels; ++i) {
        if ((std::numeric_limits<usize>::max() - total) / bpp / height < width) return 0;
        total += static_cast<usize>(width) * height * bpp;
        width = std::max(1u, width / 2);
        height = std::max(1u, height / 2);
    }
    return total;
}

// 采样器创建描述
struct SamplerDesc {
    FilterMode min_filter{FilterMode::Linear};
    FilterMode mag_filter{FilterMode::Linear};
    AddressMode address_u{AddressMode::Repeat};
    AddressMode address_v{AddressMode::Repeat};
    AddressMode address_w{AddressMode::Repeat};
    f32 max_anisotropy{1.0f};
    f32 mip_lod_bias{0.0f};
    std::string debug_name{};
};

// 描述符绑定项描述（支持 Uniform 缓冲与组合图像采样器）
struct BindGroupBindingDesc {
    u32 binding{0};
    BindingType type{BindingType::UniformBuffer};
    BufferHandle buffer{BufferHandle::invalid()};
    usize buffer_offset{0};
    usize buffer_range{0}; // 为 0 时表示绑定整个缓冲
    TextureHandle texture{TextureHandle::invalid()};
    SamplerHandle sampler{SamplerHandle::invalid()};
};

// 绑定组（Descriptor Set）创建描述
struct BindGroupDesc {
    std::vector<BindGroupBindingDesc> bindings{};
    std::string debug_name{};
};

// 着色器模块创建描述（目前接受 SPIR-V 二进制字节码）
struct ShaderDesc {
    ShaderStage stage{ShaderStage::Vertex};
    std::span<const u32> spirv_code{};
    std::string entry_point{"main"};
    std::string debug_name{};
};

// 顶点属性描述
struct VertexAttribute {
    u32 location{0};
    u32 binding{0};
    Format format{Format::R32G32B32_Float};
    u32 offset{0};
};

// 顶点缓冲绑定描述
struct VertexBinding {
    u32 binding{0};
    u32 stride{0};
    bool per_instance{false};
};

// 图形管线创建描述（面向动态渲染，无需传统 RenderPass 对象）
struct GraphicsPipelineDesc {
    ShaderHandle vertex_shader{};
    ShaderHandle fragment_shader{};
    std::vector<VertexBinding> vertex_bindings{};
    std::vector<VertexAttribute> vertex_attributes{};
    PrimitiveTopology topology{PrimitiveTopology::TriangleList};
    CullMode cull_mode{CullMode::None};
    FrontFace front_face{FrontFace::CounterClockwise};
    Format color_format{Format::B8G8R8A8_Srgb};
    Format depth_format{Format::Undefined};
    bool depth_test_enable{false};
    bool depth_write_enable{false};
    CompareOp depth_compare_op{CompareOp::Less};
    bool depth_bias_enable{false};
    f32 depth_bias_constant{1.25f};
    f32 depth_bias_slope{1.75f};
    bool enable_blend{false};
    BlendMode blend_mode{BlendMode::Alpha};
    u32 push_constant_size{0};
    std::vector<BindingType> bind_group_layout{}; // Set 0 中 binding 0..N-1 的类型布局
    std::string debug_name{};
};

// 视口与裁剪矩形
struct Viewport {
    f32 x{0.0f};
    f32 y{0.0f};
    f32 width{0.0f};
    f32 height{0.0f};
    f32 min_depth{0.0f};
    f32 max_depth{1.0f};
};

struct Rect2D {
    i32 x{0};
    i32 y{0};
    u32 width{0};
    u32 height{0};
};

// 动态渲染附件描述
struct RenderAttachment {
    TextureHandle texture{}; // 为 invalid 时表示使用当前交换链后备缓冲
    LoadOp load_op{LoadOp::Clear};
    StoreOp store_op{StoreOp::Store};
    math::Color clear_color{0.08f, 0.09f, 0.12f, 1.0f};
};

// 深度附件描述
struct DepthAttachment {
    TextureHandle texture{}; // 为 invalid 时表示使用当前交换链深度缓冲
    LoadOp load_op{LoadOp::Clear};
    StoreOp store_op{StoreOp::DontCare};
    f32 clear_depth{1.0f};
    u32 clear_stencil{0};
};

struct RenderingDesc {
    Rect2D render_area{};
    std::vector<RenderAttachment> color_attachments{};
    std::optional<DepthAttachment> depth_attachment{};
};

} // namespace vx::rhi
