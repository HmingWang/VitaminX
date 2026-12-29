// ============================================================================
// 模块分区：vx.engine:loaders（纯 C++23 图像与 glTF 2.0 资产加载器）
// 功能：零第三方依赖实现程序化纹理生成、TGA（24/32 位未压缩与 RLE）编解码、
//       BMP（24/32 位无压缩）解码以及 glTF 2.0（.gltf + .bin/data-URI 与 .glb）
//       网格解析，直接复用 vx.io 的 ByteReader/JsonValue/VirtualFileSystem。
// 核心接口：
//   ImageData{width, height, rgba8, is_valid}
//   make_solid_image(), make_checkerboard_image()
//   decode_tga(), encode_tga(), decode_bmp()
//   load_gltf_mesh(vfs, virtual_path)
// 用法：
//   import vx.engine;
//   auto checker = vx::engine::make_checkerboard_image(64, 64, 8,
//       vx::math::Color::white(), {0.2f, 0.25f, 0.35f, 1.0f});
//   auto tga_bytes = vx::engine::encode_tga(checker);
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

// 纯 C++23 glTF 2.0 网格加载器（支持 .glb 与 .gltf + 外部 .bin / base64 data URI）
Result<MeshData> load_gltf_mesh(const io::VirtualFileSystem& vfs, std::string_view virtual_path);

} // namespace vx::engine
