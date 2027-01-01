module;

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_MAX_DIMENSIONS 16384
#include <stb_image.h>

module vx.engine;

import std;
import vx.core;
import vx.text;

namespace vx::engine {

namespace {

Result<ImageData> decode_stb(std::span<const byte> bytes, std::string_view fmt_name) {
    if (bytes.empty() || bytes.size() > static_cast<usize>(std::numeric_limits<int>::max())) {
        return err(ErrorCode::InvalidArgument, std::format("{} 数据长度无效", fmt_name));
    }
    int w = 0, h = 0;
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels{
        stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()),
                              static_cast<int>(bytes.size()), &w, &h, nullptr, STBI_rgb_alpha),
        &stbi_image_free};
    if (!pixels) {
        return err(ErrorCode::InvalidArgument, std::format("{} 解码失败，数据损坏或尺寸超限", fmt_name));
    }
    const usize size = static_cast<usize>(w) * static_cast<usize>(h) * 4;
    return ImageData{static_cast<u32>(w), static_cast<u32>(h), {pixels.get(), pixels.get() + size}};
}

} // namespace

Result<ImageData> decode_jpeg(std::span<const byte> bytes) {
    return decode_stb(bytes, "JPEG");
}

Result<ImageData> decode_image_auto(std::span<const byte> bytes, std::string_view hint) {
    // 优先匹配文件头，兼容未填写或错误填写 MIME 的模型导出器。
    const auto* data = reinterpret_cast<const u8*>(bytes.data());
    if (bytes.size() >= 3 && data[0] == 0xff && data[1] == 0xd8 && data[2] == 0xff)
        return decode_stb(bytes, "JPEG");
    if (bytes.size() >= 4 && data[0] == 137 && data[1] == 80 && data[2] == 78 && data[3] == 71)
        return decode_stb(bytes, "PNG");
    if (bytes.size() >= 2 && data[0] == 'B' && data[1] == 'M') return decode_bmp(bytes);

    const auto lower = text::to_lower_ascii(hint);
    if (lower == "image/jpeg" || lower == "image/jpg" || lower.ends_with(".jpg") || lower.ends_with(".jpeg"))
        return decode_stb(bytes, "JPEG");
    if (lower == "image/png" || lower.ends_with(".png")) return decode_stb(bytes, "PNG");
    if (lower == "image/bmp" || lower.ends_with(".bmp")) return decode_bmp(bytes);
    // TGA 没有固定魔数，仅在格式明确或文件头符合真彩色布局时尝试。
    if (lower == "image/tga" || lower == "image/x-tga" || lower.ends_with(".tga") ||
        (bytes.size() >= 18 && data[1] == 0 && (data[2] == 2 || data[2] == 10) &&
         (data[16] == 24 || data[16] == 32))) return decode_tga(bytes);
    return err(ErrorCode::Unsupported, std::format("无法识别贴图格式（{}，{} 字节）", hint, bytes.size()));
}

} // namespace vx::engine
