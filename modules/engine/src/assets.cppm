// ============================================================================
// 模块分区：vx.engine:assets（程序化网格与 GPU 资产管理器）
// 功能：定义含 UV 坐标的标准 3D 顶点格式 Vertex3D、程序化几何体工厂（四边形/
//       立方体/金字塔/UV 球），以及通过 RHI 与 VFS 集中托管网格、纹理、采样器
//       与 SPIR-V 着色器（含白色兜底纹理与按名缓存）的 AssetManager。
// 核心接口：
//   Vertex3D（position/normal/color/uv/tangent，64 字节平凡可拷贝）
//   MeshData（recompute_bounds）, make_quad/make_cube/make_pyramid/make_uv_sphere
//   GpuMesh, GpuTexture
//   AssetManager（create/get_or_create/load/get/find/destroy 网格、纹理与着色器）
//   AssetManager::default_sampler/white_texture/load_spirv_words/clear
// 用法：
//   import vx.engine;
//   vx::engine::AssetManager assets{device, vfs};
//   auto mesh = assets.get_or_create_mesh("cube", vx::engine::make_cube(1.0f));
//   auto tex = assets.load_texture("/assets/albedo.tga");
// ============================================================================
export module vx.engine:assets;

import std;
import vx.core;
import vx.containers;
import vx.math;
import vx.io;
import vx.rhi;
import :components;

export namespace vx::engine {

// 标准 3D 顶点布局（位置 12B + 法线 12B + RGBA 颜色 16B + UV 8B + 切线及手性 16B = 64B）
struct Vertex3D {
    math::Vec3 position{math::Vec3::zero()};
    math::Vec3 normal{math::Vec3::up()};
    math::Color color{math::Color::white()};
    math::Vec2 uv{0.0f, 0.0f};
    math::Vec4 tangent{0.0f, 0.0f, 0.0f, 0.0f}; // xyz=切线，w=副切线手性(±1；0表示回退屏幕导数)
};

static_assert(std::is_trivially_copyable_v<Vertex3D> && sizeof(Vertex3D) == 64);

// CPU 侧网格数据（右手 Y-up，正面 CCW 外法线）
struct MeshData {
    std::vector<Vertex3D> vertices{};
    std::vector<u32> indices{};
    math::Aabb bounds{math::Aabb::empty()};

    void recompute_bounds() noexcept;
};

// 程序化基础几何体工厂函数（自动生成标准 [0, 1] UV 坐标）
MeshData make_quad(f32 width = 1.0f, f32 height = 1.0f, math::Color color = math::Color::white());
// 位于 XZ 平面（y=0，法线 +Y，CCW）的细分水平水面网格
MeshData make_water_grid(
    f32 width = 1.0f,
    f32 depth = 1.0f,
    u32 seg_x = 32,
    u32 seg_z = 32,
    math::Color color = math::Color::white());
MeshData make_cube(f32 size = 1.0f, math::Color color = math::Color::white());
MeshData make_pyramid(f32 base_size = 1.0f, f32 height = 1.0f, math::Color color = math::Color::white());
MeshData make_uv_sphere(
    f32 radius = 0.5f,
    u32 segments = 24,
    u32 rings = 16,
    math::Color color = math::Color::white());

// glTF / PBR 材质透明混合模式
enum class AlphaMode : u8 {
    Opaque = 0,
    Mask = 1,
    Blend = 2,
};

// GPU 网格资产描述
struct GpuMesh {
    std::string name{};
    rhi::BufferHandle vertex_buffer{rhi::BufferHandle::invalid()};
    rhi::BufferHandle index_buffer{rhi::BufferHandle::invalid()};
    u32 vertex_count{0};
    u32 index_count{0};
    math::Aabb bounds{math::Aabb::empty()};
    bool grass_instances{false};
    bool double_sided{false};
    bool alpha_mask{false};
    f32 alpha_cutoff{0.5f};
    bool alpha_blend{false};
    // 有接近不透明的主体和透明间隙的双面贴图，例如发片和睫毛。
    TextureAssetHandle layered_albedo{TextureAssetHandle::invalid()};
};

// GPU 纹理资产描述
struct GpuTexture {
    std::string name{};
    rhi::TextureHandle texture{rhi::TextureHandle::invalid()};
    u32 width{0};
    u32 height{0};
    u32 mip_levels{1};
    usize byte_size{0};
};

enum class MipKind : u8 { Color, Normal, Coverage, Linear };

// 按连续层级生成 RGBA8 数据，底层颜色使用线性空间滤波。
std::vector<byte> build_mip_chain(u32 width, u32 height, std::span<const byte> rgba, MipKind kind);

// 已上传 GPU 的 glTF 2.0 多部件子项
struct LoadedGltfPart {
    std::string name{};
    MeshHandle mesh{MeshHandle::invalid()};
    std::string mesh_key{};
    TextureAssetHandle albedo_texture{TextureAssetHandle::invalid()};
    std::string albedo_key{};
    TextureAssetHandle normal_texture{TextureAssetHandle::invalid()};
    std::string normal_key{};
    f32 normal_scale{1.0f};
    math::Color base_color{math::Color::white()};
    f32 metallic{0.0f};
    f32 roughness{0.65f};
    f32 emissive_strength{0.0f};
    SurfaceShadingModel shading_model{SurfaceShadingModel::Standard};
    math::Aabb bounds{math::Aabb::empty()};
};

// 已上传 GPU 的完整 glTF 2.0 场景缓存
struct LoadedGltfScene {
    std::vector<LoadedGltfPart> parts{};
    math::Aabb bounds{math::Aabb::empty()};
    u32 total_vertices{0};
    u32 total_triangles{0};
    usize texture_count{0};
    usize texture_bytes{0}, mesh_bytes{0}, cache_bytes{0};
    f64 load_ms{0};
    bool disk_hit{false}, memory_hit{false};
};

// 资产管理器：集中托管 GPU 网格、纹理、采样器与通过 VFS 加载的 SPIR-V 着色器
class AssetManager : public NonMovable {
public:
    AssetManager(rhi::IDevice& device, io::VirtualFileSystem& vfs) noexcept;
    ~AssetManager();
    void set_model_cache_dir(std::string dir) { model_cache_dir_ = std::move(dir); }
    std::string_view model_cache_dir() const noexcept { return model_cache_dir_; }
    // 在首次创建默认采样器前设置，实际倍率由设备能力限制。
    void set_texture_sampling(f32 anisotropy, f32 bias) noexcept {
        anisotropy_ = std::clamp(anisotropy, 1.0f, 16.0f);
        lod_bias_ = std::clamp(bias, -2.0f, 2.0f);
    }

    // 网格资产管理
    Result<MeshHandle> create_mesh(std::string name, const MeshData& data, bool grass_instances = false);
    Result<MeshHandle> get_or_create_mesh(std::string name, const MeshData& data);
    Result<MeshHandle> load_gltf_mesh(std::string_view virtual_path);
    // 加载完整 glTF 2.0 多部件场景（自动缓存子网格与内嵌 PBR 贴图）
    Result<LoadedGltfScene> load_gltf_scene(std::string_view virtual_path);
    // 原位热重载 glTF 网格（保留既有 MeshHandle，自动等待 GPU 空闲并替换缓冲）
    Result<MeshHandle> reload_gltf_mesh(std::string_view virtual_path);
    const GpuMesh* get_mesh(MeshHandle handle) const noexcept;
    MeshHandle find_mesh(std::string_view name) const noexcept;
    bool destroy_mesh(MeshHandle handle);

    // 纹理资产管理（RGBA8 上传，支持经 VFS 自动解码 .tga / .bmp / .png / .jpg / .jpeg）
    Result<TextureAssetHandle> create_texture(
        std::string name,
        u32 width,
        u32 height,
        std::span<const byte> rgba_pixels,
        rhi::Format format = rhi::Format::R8G8B8A8_Srgb);
    Result<TextureAssetHandle> get_or_create_texture(
        std::string name,
        u32 width,
        u32 height,
        std::span<const byte> rgba_pixels,
        rhi::Format format = rhi::Format::R8G8B8A8_Srgb);
    Result<TextureAssetHandle> load_texture(std::string_view virtual_path);
    Result<TextureAssetHandle> get_or_create_normal(std::string name, u32 width, u32 height,
        std::span<const byte> rgba_pixels);
    Result<TextureAssetHandle> get_or_create_coverage_texture(std::string name, u32 width, u32 height,
        std::span<const byte> rgba_pixels);
    // 原位热重载纹理（保留既有 TextureAssetHandle；同尺寸原地上传，变尺寸重建底层纹理）
    Result<TextureAssetHandle> reload_texture(std::string_view virtual_path);
    const GpuTexture* get_texture(TextureAssetHandle handle) const noexcept;
    TextureAssetHandle find_texture(std::string_view name) const noexcept;
    bool destroy_texture(TextureAssetHandle handle);

    // 延迟创建的默认线性重复采样器、像素最近邻采样器、1x1 白色兜底纹理与平坦法线纹理
    Result<rhi::SamplerHandle> default_sampler();
    Result<rhi::SamplerHandle> nearest_sampler();
    Result<TextureAssetHandle> white_texture();
    Result<TextureAssetHandle> flat_normal_texture();

    // 从 VFS 读取并校验 SPIR-V 字节码（按 4 字节 u32 对齐）
    Result<std::vector<u32>> load_spirv_words(std::string_view virtual_path) const;

    // 从 VFS 加载并缓存着色器模块
    Result<rhi::ShaderHandle> load_shader(
        std::string_view virtual_path,
        rhi::ShaderStage stage,
        std::string_view entry_point = "main");

    usize mesh_count() const noexcept { return meshes_.size(); }
    usize texture_count() const noexcept { return textures_.size(); }
    usize shader_count() const noexcept { return shader_cache_.size(); }

    // 释放全部已创建的 GPU 网格、纹理、采样器与着色器资源
    void clear();

private:
    std::string model_cache_dir_;
    f32 anisotropy_{8.0f}, lod_bias_{0.0f};
    Result<TextureAssetHandle> upload_texture(std::string name, u32 width, u32 height,
        std::span<const byte> pixels, rhi::Format format, u32 levels);
    rhi::IDevice* device_{nullptr};
    io::VirtualFileSystem* vfs_{nullptr};
    SlotMap<GpuMesh, MeshAssetTag> meshes_{};
    SlotMap<GpuTexture, TextureAssetTag> textures_{};
    std::unordered_map<std::string, MeshHandle> mesh_names_{};
    std::unordered_map<std::string, TextureAssetHandle> texture_names_{};
    std::unordered_map<std::string, LoadedGltfScene> gltf_scene_cache_{};
    std::unordered_map<std::string, rhi::ShaderHandle> shader_cache_{};
    rhi::SamplerHandle default_sampler_{rhi::SamplerHandle::invalid()};
    rhi::SamplerHandle nearest_sampler_{rhi::SamplerHandle::invalid()};
    TextureAssetHandle white_texture_{TextureAssetHandle::invalid()};
    TextureAssetHandle flat_normal_texture_{TextureAssetHandle::invalid()};
};

} // namespace vx::engine
