// ============================================================================
// 模块分区：vx.engine:loaders（C++23 图像与 glTF 2.0 资产加载器）
// 功能：实现程序化纹理生成、TGA（24/32 位未压缩与 RLE）编解码、
//       BMP、JPEG（stb_image）解码、PNG 编解码、Radiance HDR 编解码以及高性能
//       glTF 2.0（.gltf + .bin/data-URI 与 .glb）多部件场景/材质/内嵌贴图解析。
// 核心接口：
//   ImageData{width, height, rgba8, is_valid}
//   GltfMaterialData, GltfSubMeshData, GltfSceneData
//   make_solid_image(), make_checkerboard_image()
//   decode_image_auto(), decode_jpeg()
//   decode_tga(), encode_tga(), decode_bmp(), decode_png(), encode_png()
//   decode_hdr(), encode_hdr(), pack_hdr_to_rgba16f()
//   load_gltf_scene(vfs, virtual_path), load_gltf_mesh(vfs, virtual_path)
// 用法：
//   import vx.engine;
//   auto scene = vx::engine::load_gltf_scene(vfs, "/assets/character.glb");
//   auto mesh = vx::engine::load_gltf_mesh(vfs, "/assets/model.glb");
// ============================================================================
export module vx.engine:loaders;

import std;
import vx.core;
import vx.math;
import vx.io;
import :assets;

export namespace vx::engine {

// RGBA8 像素图像容器（行优先、左上角原点，每像素 4 字节）
struct ImageData {
    u32 width{0};
    u32 height{0};
    std::vector<u8> rgba8{};

    bool is_valid() const noexcept {
        return width > 0 && height > 0 &&
               rgba8.size() == static_cast<usize>(width) * static_cast<usize>(height) * 4u;
    }

    std::span<const byte> as_bytes() const noexcept {
        return std::as_bytes(std::span{rgba8});
    }
};

// 程序化纹理生成
ImageData make_solid_image(u32 width, u32 height, math::Color color);
ImageData make_checkerboard_image(
    u32 width,
    u32 height,
    u32 tile_size,
    math::Color color_a,
    math::Color color_b);
// 程序化切线空间法线贴图生成（平坦法线 / 斜面地砖凹凸法线）
ImageData make_flat_normal_image(u32 width = 1, u32 height = 1);
ImageData make_bevel_normal_image(u32 width, u32 height, u32 tile_size, f32 strength = 2.0f);

// 按文件头、媒体类型或路径识别格式，统一输出 RGBA8。
Result<ImageData> decode_image_auto(std::span<const byte> bytes, std::string_view hint = {});
Result<ImageData> decode_jpeg(std::span<const byte> bytes);

// TGA 图像编解码（支持 24/32 位未压缩 type 2 与 RLE type 10）
Result<ImageData> decode_tga(std::span<const byte> bytes);
Result<std::vector<byte>> encode_tga(const ImageData& image);

// BMP 图像解码（支持 24/32 位无压缩 Windows BITMAPINFOHEADER）
Result<ImageData> decode_bmp(std::span<const byte> bytes);

// 纯 C++23 PNG 图像编解码（支持 Gray/RGB/RGBA/Palette + 全部 5 种滤波 + 完整 Inflate）
Result<ImageData> decode_png(std::span<const byte> bytes);
Result<std::vector<byte>> encode_png(const ImageData& image);

// 线性浮点 HDR 图像容器（RGBA32F，行优先、左上角原点，每像素 4 个 float）
struct HdrImageData {
    u32 width{0};
    u32 height{0};
    std::vector<f32> rgba32f{};

    bool is_valid() const noexcept {
        return width > 0 && height > 0 &&
               rgba32f.size() == static_cast<usize>(width) * static_cast<usize>(height) * 4u;
    }

    std::span<const byte> as_bytes() const noexcept {
        return std::as_bytes(std::span{rgba32f});
    }
};

// 纯 C++23 Radiance (.hdr / RGBE) 图像编解码（支持未压缩与自适应 RLE 扫描线）
Result<HdrImageData> decode_hdr(std::span<const byte> bytes);
Result<std::vector<byte>> encode_hdr(const HdrImageData& image);

// 将 RGBA32F 精确转换为 IEEE-754 RGBA16F（钳制极值避免半精度 Inf/NaN）
std::vector<u16> pack_hdr_to_rgba16f(const HdrImageData& image);

// glTF 2.0 材质元数据（图像索引 -1 表示无贴图）
struct GltfMaterialData {
    std::string name{};
    math::Color base_color_factor{math::Color::white()};
    f32 metallic_factor{0.0f};
    f32 roughness_factor{0.65f};
    math::Vec3 emissive_factor{0.0f, 0.0f, 0.0f};
    i32 base_color_image{-1};
    i32 normal_image{-1};
    f32 normal_scale{1.0f};
    i32 metallic_roughness_image{-1};
    i32 emissive_image{-1};
    std::string alpha_mode{"OPAQUE"};
    f32 alpha_cutoff{0.5f};
    bool double_sided{false};
    SurfaceShadingModel shading_model{SurfaceShadingModel::Standard};
};

// glTF 2.0 子网格（已应用节点世界变换并按索引压缩顶点）
struct GltfSubMeshData {
    std::string name{};
    MeshData mesh{};
    i32 material_index{-1};
};

// 完整 glTF 2.0 多部件场景数据（含按需解码的内嵌/外链贴图与材质）
struct GltfSceneData {
    std::vector<ImageData> images{};
    std::vector<GltfMaterialData> materials{};
    std::vector<GltfSubMeshData> submeshes{};
    // 仅供导入时兼容用全黑顶点色占位的多材质模型，原始解析保留源数据。
    bool repair_placeholder_colors();
    bool self_contained{true};
    math::Aabb bounds{math::Aabb::empty()};
};

Result<GltfSceneData> parse_gltf_scene(const io::VirtualFileSystem& vfs, std::string_view virtual_path, std::span<const byte> file_bytes);

// 纯 C++23 glTF 2.0 完整多部件场景加载器（支持选择性高速 JSON 扫描、节点层级变换、顶点压缩与内嵌贴图）
Result<GltfSceneData> load_gltf_scene(const io::VirtualFileSystem& vfs, std::string_view virtual_path);

// 纯 C++23 glTF 2.0 网格加载器（复用 load_gltf_scene 合并全部子网格，支持 .glb 与 .gltf）
Result<MeshData> load_gltf_mesh(const io::VirtualFileSystem& vfs, std::string_view virtual_path);

} // namespace vx::engine
