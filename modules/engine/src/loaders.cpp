module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.io;

namespace vx::engine {

namespace {

std::array<u8, 4> color_to_rgba8(math::Color c) noexcept {
    const auto to_u8 = [](f32 v) -> u8 {
        return static_cast<u8>(math::saturate(v) * 255.0f + 0.5f);
    };
    return {to_u8(c.r), to_u8(c.g), to_u8(c.b), to_u8(c.a)};
}

// 轻量 Base64 解码器（供 glTF data URI 内联缓冲使用）
Result<std::vector<byte>> decode_base64(std::string_view input) {
    auto char_value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        if (c == '=') return -1;
        return -2;
    };

    std::vector<byte> out;
    out.reserve((input.size() * 3u) / 4u);

    int val = 0;
    int bits = -8;
    for (char c : input) {
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            continue;
        }
        const int d = char_value(c);
        if (d == -1) {
            break;
        }
        if (d == -2) {
            return err(ErrorCode::InvalidArgument, "glTF Base64 URI 包含非法字符");
        }
        val = (val << 6) + d;
        bits += 6;
        if (bits >= 0) {
            out.push_back(static_cast<byte>((val >> bits) & 0xFF));
            bits -= 8;
        }
    }
    return out;
}

std::string parent_virtual_dir(std::string_view path) {
    const usize slash = path.find_last_of('/');
    if (slash == std::string_view::npos) {
        return "/";
    }
    if (slash == 0) {
        return "/";
    }
    return std::string{path.substr(0, slash)};
}

std::string join_virtual_path(std::string_view dir, std::string_view rel) {
    if (!rel.empty() && rel.front() == '/') {
        return std::string{rel};
    }
    if (dir.empty() || dir == "/") {
        return std::string{"/"} + std::string{rel};
    }
    return std::string{dir} + "/" + std::string{rel};
}

// 读取 glTF 访问器元数据
struct AccessorView {
    const byte* base_ptr{nullptr};
    usize stride{0};
    usize count{0};
    i64 component_type{0};
    std::string type{};
};

usize component_byte_size(i64 component_type) noexcept {
    switch (component_type) {
    case 5120: // BYTE
    case 5121: // UNSIGNED_BYTE
        return 1;
    case 5122: // SHORT
    case 5123: // UNSIGNED_SHORT
        return 2;
    case 5125: // UNSIGNED_INT
    case 5126: // FLOAT
        return 4;
    default:
        return 0;
    }
}

usize accessor_component_count(std::string_view type) noexcept {
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    if (type == "MAT2") return 4;
    if (type == "MAT3") return 9;
    if (type == "MAT4") return 16;
    return 0;
}

Result<AccessorView> resolve_accessor(
    const io::JsonValue& doc,
    const std::vector<std::vector<byte>>& buffers,
    usize accessor_idx) {
    const auto* accessors_val = doc.find("accessors");
    const auto* views_val = doc.find("bufferViews");
    if (!accessors_val || !accessors_val->is_array() || !views_val || !views_val->is_array()) {
        return err(ErrorCode::InvalidArgument, "glTF 缺少 accessors 或 bufferViews");
    }
    const auto& accessors = *accessors_val->as_array();
    const auto& views = *views_val->as_array();
    if (accessor_idx >= accessors.size()) {
        return err(ErrorCode::OutOfRange, "glTF accessor 索引越界");
    }
    const auto& acc = accessors[accessor_idx];

    const auto* view_idx_val = acc.find("bufferView");
    const auto* comp_type_val = acc.find("componentType");
    const auto* count_val = acc.find("count");
    const auto* type_val = acc.find("type");
    if (!view_idx_val || !comp_type_val || !count_val || !type_val) {
        return err(ErrorCode::InvalidArgument, "glTF accessor 字段不完整");
    }

    auto view_idx_res = view_idx_val->as_i64();
    auto comp_type_res = comp_type_val->as_i64();
    auto count_res = count_val->as_i64();
    auto type_res = type_val->as_string();
    if (!view_idx_res || !comp_type_res || !count_res || !type_res) {
        return err(ErrorCode::InvalidArgument, "glTF accessor 字段类型错误");
    }
    if (*view_idx_res < 0 || static_cast<usize>(*view_idx_res) >= views.size()) {
        return err(ErrorCode::OutOfRange, "glTF bufferView 索引越界");
    }

    const auto& view = views[static_cast<usize>(*view_idx_res)];
    const auto* buf_idx_val = view.find("buffer");
    const auto* byte_len_val = view.find("byteLength");
    if (!buf_idx_val || !byte_len_val) {
        return err(ErrorCode::InvalidArgument, "glTF bufferView 字段不完整");
    }
    auto buf_idx_res = buf_idx_val->as_i64();
    auto byte_len_res = byte_len_val->as_i64();
    if (!buf_idx_res || !byte_len_res || *buf_idx_res < 0 ||
        static_cast<usize>(*buf_idx_res) >= buffers.size()) {
        return err(ErrorCode::InvalidArgument, "glTF buffer 索引无效");
    }

    usize view_offset = 0;
    if (const auto* vo = view.find("byteOffset")) {
        if (auto r = vo->as_i64(); r && *r >= 0) view_offset = static_cast<usize>(*r);
    }
    usize acc_offset = 0;
    if (const auto* ao = acc.find("byteOffset")) {
        if (auto r = ao->as_i64(); r && *r >= 0) acc_offset = static_cast<usize>(*r);
    }

    const usize elem_size = component_byte_size(*comp_type_res) * accessor_component_count(*type_res);
    if (elem_size == 0) {
        return err(ErrorCode::Unsupported, "不支持的 glTF accessor 组件类型");
    }

    usize stride = elem_size;
    if (const auto* st = view.find("byteStride")) {
        if (auto r = st->as_i64(); r && *r > 0) stride = static_cast<usize>(*r);
    }

    const auto& buf = buffers[static_cast<usize>(*buf_idx_res)];
    const usize start = view_offset + acc_offset;
    const usize count = static_cast<usize>(std::max<i64>(0, *count_res));
    if (count > 0) {
        const usize needed = start + (count - 1) * stride + elem_size;
        if (start > buf.size() || needed > buf.size()) {
            return err(ErrorCode::OutOfRange, "glTF accessor 访问超出 buffer 边界");
        }
    }

    return AccessorView{
        .base_ptr = buf.data() + start,
        .stride = stride,
        .count = count,
        .component_type = *comp_type_res,
        .type = std::string{*type_res},
    };
}

f32 read_f32_le(const byte* ptr) noexcept {
    u32 bits = 0;
    std::memcpy(&bits, ptr, sizeof(u32));
    return std::bit_cast<f32>(bits);
}

u16 read_u16_le(const byte* ptr) noexcept {
    u16 v = 0;
    std::memcpy(&v, ptr, sizeof(u16));
    return v;
}

u32 read_u32_le(const byte* ptr) noexcept {
    u32 v = 0;
    std::memcpy(&v, ptr, sizeof(u32));
    return v;
}

} // namespace

ImageData make_solid_image(u32 width, u32 height, math::Color color) {
    ImageData img{};
    img.width = width;
    img.height = height;
    img.rgba8.resize(static_cast<usize>(width) * static_cast<usize>(height) * 4u);
    const auto px = color_to_rgba8(color);
    for (usize i = 0; i < img.rgba8.size(); i += 4) {
        img.rgba8[i + 0] = px[0];
        img.rgba8[i + 1] = px[1];
        img.rgba8[i + 2] = px[2];
        img.rgba8[i + 3] = px[3];
    }
    return img;
}

ImageData make_checkerboard_image(
    u32 width,
    u32 height,
    u32 tile_size,
    math::Color color_a,
    math::Color color_b) {
    const u32 safe_tile = std::max<u32>(tile_size, 1u);
    ImageData img{};
    img.width = width;
    img.height = height;
    img.rgba8.resize(static_cast<usize>(width) * static_cast<usize>(height) * 4u);
    const auto pa = color_to_rgba8(color_a);
    const auto pb = color_to_rgba8(color_b);
    for (u32 y = 0; y < height; ++y) {
        for (u32 x = 0; x < width; ++x) {
            const bool even = (((x / safe_tile) + (y / safe_tile)) & 1u) == 0u;
            const auto& px = even ? pa : pb;
            const usize off = (static_cast<usize>(y) * static_cast<usize>(width) + static_cast<usize>(x)) * 4u;
            img.rgba8[off + 0] = px[0];
            img.rgba8[off + 1] = px[1];
            img.rgba8[off + 2] = px[2];
            img.rgba8[off + 3] = px[3];
        }
    }
    return img;
}

Result<ImageData> decode_tga(std::span<const byte> bytes) {
    if (bytes.size() < 18) {
        return err(ErrorCode::InvalidArgument, "TGA 文件头过短");
    }
    io::ByteReader reader{bytes, io::Endian::Little};
    const auto id_len = *reader.read_u8();
    const auto color_map_type = *reader.read_u8();
    const auto image_type = *reader.read_u8();
    (void)reader.skip(5); // 跳过调色板字段
    (void)reader.skip(4); // 跳过原点 X/Y
    const auto width = static_cast<u32>(*reader.read_u16());
    const auto height = static_cast<u32>(*reader.read_u16());
    const auto bpp = *reader.read_u8();
    const auto descriptor = *reader.read_u8();

    if (color_map_type != 0 || (image_type != 2 && image_type != 10)) {
        return err(ErrorCode::Unsupported, "仅支持未压缩(2)或 RLE(10) 真彩色 TGA");
    }
    if (bpp != 24 && bpp != 32) {
        return err(ErrorCode::Unsupported, "仅支持 24 位或 32 位 TGA 图像");
    }
    if (width == 0 || height == 0) {
        return err(ErrorCode::InvalidArgument, "TGA 图像尺寸无效");
    }
    if (auto st = reader.skip(id_len); !st) {
        return std::unexpected(st.error());
    }

    const usize pixel_count = static_cast<usize>(width) * static_cast<usize>(height);
    const usize bytes_per_pixel = static_cast<usize>(bpp / 8);
    const bool origin_top = (descriptor & 0x20u) != 0u;

    ImageData img{};
    img.width = width;
    img.height = height;
    img.rgba8.resize(pixel_count * 4u);

    auto write_pixel = [&](usize linear_idx, u8 b, u8 g, u8 r, u8 a) {
        const usize x = linear_idx % width;
        const usize raw_y = linear_idx / width;
        const usize y = origin_top ? raw_y : (height - 1u - raw_y);
        const usize off = (y * width + x) * 4u;
        img.rgba8[off + 0] = r;
        img.rgba8[off + 1] = g;
        img.rgba8[off + 2] = b;
        img.rgba8[off + 3] = a;
    };

    if (image_type == 2) {
        for (usize i = 0; i < pixel_count; ++i) {
            auto px = reader.read_bytes(bytes_per_pixel);
            if (!px) {
                return std::unexpected(px.error());
            }
            const u8 b = static_cast<u8>((*px)[0]);
            const u8 g = static_cast<u8>((*px)[1]);
            const u8 r = static_cast<u8>((*px)[2]);
            const u8 a = bytes_per_pixel == 4 ? static_cast<u8>((*px)[3]) : 255u;
            write_pixel(i, b, g, r, a);
        }
    } else {
        usize i = 0;
        while (i < pixel_count) {
            auto hdr = reader.read_u8();
            if (!hdr) {
                return std::unexpected(hdr.error());
            }
            const usize run_len = static_cast<usize>(*hdr & 0x7Fu) + 1u;
            if ((*hdr & 0x80u) != 0u) {
                auto px = reader.read_bytes(bytes_per_pixel);
                if (!px) {
                    return std::unexpected(px.error());
                }
                const u8 b = static_cast<u8>((*px)[0]);
                const u8 g = static_cast<u8>((*px)[1]);
                const u8 r = static_cast<u8>((*px)[2]);
                const u8 a = bytes_per_pixel == 4 ? static_cast<u8>((*px)[3]) : 255u;
                for (usize k = 0; k < run_len && i < pixel_count; ++k, ++i) {
                    write_pixel(i, b, g, r, a);
                }
            } else {
                for (usize k = 0; k < run_len && i < pixel_count; ++k, ++i) {
                    auto px = reader.read_bytes(bytes_per_pixel);
                    if (!px) {
                        return std::unexpected(px.error());
                    }
                    const u8 b = static_cast<u8>((*px)[0]);
                    const u8 g = static_cast<u8>((*px)[1]);
                    const u8 r = static_cast<u8>((*px)[2]);
                    const u8 a = bytes_per_pixel == 4 ? static_cast<u8>((*px)[3]) : 255u;
                    write_pixel(i, b, g, r, a);
                }
            }
        }
    }

    return img;
}

Result<std::vector<byte>> encode_tga(const ImageData& image) {
    if (!image.is_valid()) {
        return err(ErrorCode::InvalidArgument, "待编码 ImageData 无效");
    }
    if (image.width > 65535u || image.height > 65535u) {
        return err(ErrorCode::OutOfRange, "TGA 图像尺寸超出 16 位上限");
    }

    io::ByteWriter writer{io::Endian::Little};
    writer.reserve(18u + image.rgba8.size());
    writer.write_u8(0);    // id_length
    writer.write_u8(0);    // color_map_type
    writer.write_u8(2);    // 未压缩真彩色
    writer.write_u16(0);
    writer.write_u16(0);
    writer.write_u8(0);
    writer.write_u16(0);
    writer.write_u16(0);
    writer.write_u16(static_cast<u16>(image.width));
    writer.write_u16(static_cast<u16>(image.height));
    writer.write_u8(32);   // 32 位 BGRA
    writer.write_u8(0x28); // 左上原点 + 8 位 alpha

    for (usize i = 0; i < image.rgba8.size(); i += 4) {
        writer.write_u8(image.rgba8[i + 2]); // B
        writer.write_u8(image.rgba8[i + 1]); // G
        writer.write_u8(image.rgba8[i + 0]); // R
        writer.write_u8(image.rgba8[i + 3]); // A
    }
    return writer.take();
}

Result<ImageData> decode_bmp(std::span<const byte> bytes) {
    if (bytes.size() < 54) {
        return err(ErrorCode::InvalidArgument, "BMP 文件头过短");
    }
    io::ByteReader reader{bytes, io::Endian::Little};
    const auto b0 = *reader.read_u8();
    const auto b1 = *reader.read_u8();
    if (b0 != 'B' || b1 != 'M') {
        return err(ErrorCode::InvalidArgument, "BMP 魔数非法（期望 'BM'）");
    }
    (void)reader.skip(8); // file_size + reserved
    const auto pixel_offset = static_cast<usize>(*reader.read_u32());
    const auto dib_size = *reader.read_u32();
    if (dib_size < 40) {
        return err(ErrorCode::Unsupported, "仅支持 BITMAPINFOHEADER 及以上的 BMP");
    }
    const auto width_i32 = *reader.read_i32();
    const auto height_i32 = *reader.read_i32();
    (void)reader.skip(2); // planes
    const auto bpp = *reader.read_u16();
    const auto compression = *reader.read_u32();

    if (compression != 0) {
        return err(ErrorCode::Unsupported, "仅支持无压缩 BMP（BI_RGB）");
    }
    if (bpp != 24 && bpp != 32) {
        return err(ErrorCode::Unsupported, "仅支持 24 位或 32 位 BMP 图像");
    }
    if (width_i32 <= 0 || height_i32 == 0) {
        return err(ErrorCode::InvalidArgument, "BMP 图像尺寸无效");
    }

    const auto width = static_cast<u32>(width_i32);
    const bool origin_top = (height_i32 < 0);
    const auto height = static_cast<u32>(origin_top ? -height_i32 : height_i32);
    const usize bytes_per_pixel = static_cast<usize>(bpp / 8);
    const usize row_stride = ((static_cast<usize>(width) * bytes_per_pixel) + 3u) & ~usize{3u};

    if (pixel_offset > bytes.size() || row_stride * static_cast<usize>(height) > bytes.size() - pixel_offset) {
        return err(ErrorCode::OutOfRange, "BMP 像素数据越界");
    }

    ImageData img{};
    img.width = width;
    img.height = height;
    img.rgba8.resize(static_cast<usize>(width) * static_cast<usize>(height) * 4u);

    for (u32 raw_y = 0; raw_y < height; ++raw_y) {
        const u32 y = origin_top ? raw_y : (height - 1u - raw_y);
        const byte* row = bytes.data() + pixel_offset + static_cast<usize>(raw_y) * row_stride;
        for (u32 x = 0; x < width; ++x) {
            const byte* px = row + static_cast<usize>(x) * bytes_per_pixel;
            const usize off = (static_cast<usize>(y) * static_cast<usize>(width) + static_cast<usize>(x)) * 4u;
            img.rgba8[off + 0] = static_cast<u8>(px[2]); // R
            img.rgba8[off + 1] = static_cast<u8>(px[1]); // G
            img.rgba8[off + 2] = static_cast<u8>(px[0]); // B
            img.rgba8[off + 3] = bytes_per_pixel == 4 ? static_cast<u8>(px[3]) : 255u;
        }
    }

    return img;
}

Result<MeshData> load_gltf_mesh(const io::VirtualFileSystem& vfs, std::string_view virtual_path) {
    auto file_bytes_res = vfs.read_bytes(virtual_path);
    if (!file_bytes_res) {
        return std::unexpected(file_bytes_res.error());
    }
    const auto& file_bytes = *file_bytes_res;
    if (file_bytes.empty()) {
        return err(ErrorCode::InvalidArgument, "glTF 文件为空");
    }

    std::string json_text;
    std::vector<byte> embedded_bin;
    bool is_glb = false;

    if (file_bytes.size() >= 12) {
        io::ByteReader hdr{file_bytes, io::Endian::Little};
        const u32 magic = *hdr.read_u32();
        if (magic == 0x46546C67u) { // "glTF"
            is_glb = true;
            const u32 version = *hdr.read_u32();
            const u32 length = *hdr.read_u32();
            if (version != 2u || length > file_bytes.size()) {
                return err(ErrorCode::InvalidArgument, "不支持的 GLB 版本或长度越界");
            }

            while (hdr.position() + 8 <= length) {
                const u32 chunk_len = *hdr.read_u32();
                const u32 chunk_type = *hdr.read_u32();
                auto chunk_data = hdr.read_bytes(chunk_len);
                if (!chunk_data) {
                    return std::unexpected(chunk_data.error());
                }
                if (chunk_type == 0x4E4F534Au) { // "JSON"
                    json_text.assign(reinterpret_cast<const char*>(chunk_data->data()), chunk_data->size());
                } else if (chunk_type == 0x004E4942u) { // "BIN\0"
                    embedded_bin.assign(chunk_data->begin(), chunk_data->end());
                }
            }
        }
    }

    if (!is_glb) {
        json_text.assign(reinterpret_cast<const char*>(file_bytes.data()), file_bytes.size());
    }

    auto doc_res = io::parse_json(json_text);
    if (!doc_res) {
        return std::unexpected(doc_res.error());
    }
    const auto& doc = *doc_res;

    // 加载 buffers 数组
    std::vector<std::vector<byte>> buffers;
    const std::string base_dir = parent_virtual_dir(virtual_path);
    if (const auto* bufs_val = doc.find("buffers"); bufs_val && bufs_val->is_array()) {
        const auto& bufs_arr = *bufs_val->as_array();
        buffers.reserve(bufs_arr.size());
        for (usize i = 0; i < bufs_arr.size(); ++i) {
            const auto* uri_val = bufs_arr[i].find("uri");
            if (!uri_val) {
                if (i == 0 && !embedded_bin.empty()) {
                    buffers.push_back(embedded_bin);
                } else {
                    return err(ErrorCode::InvalidArgument, "glTF buffer 缺少 uri 且无内嵌 BIN 块");
                }
            } else if (auto uri_res = uri_val->as_string()) {
                const std::string_view uri = *uri_res;
                if (uri.starts_with("data:")) {
                    const usize comma = uri.find(',');
                    if (comma == std::string_view::npos) {
                        return err(ErrorCode::InvalidArgument, "glTF data URI 格式非法");
                    }
                    auto decoded = decode_base64(uri.substr(comma + 1));
                    if (!decoded) {
                        return std::unexpected(decoded.error());
                    }
                    buffers.push_back(std::move(*decoded));
                } else {
                    auto bin_res = vfs.read_bytes(join_virtual_path(base_dir, uri));
                    if (!bin_res) {
                        return std::unexpected(bin_res.error());
                    }
                    buffers.push_back(std::move(*bin_res));
                }
            } else {
                return err(ErrorCode::InvalidArgument, "glTF buffer uri 不是字符串");
            }
        }
    }

    const auto* meshes_val = doc.find("meshes");
    if (!meshes_val || !meshes_val->is_array() || meshes_val->as_array()->empty()) {
        return err(ErrorCode::NotFound, "glTF 文件中未找到 meshes");
    }
    const auto& first_mesh = (*meshes_val->as_array())[0];
    const auto* prims_val = first_mesh.find("primitives");
    if (!prims_val || !prims_val->is_array() || prims_val->as_array()->empty()) {
        return err(ErrorCode::NotFound, "glTF mesh 中未找到 primitives");
    }

    MeshData out{};
    for (const auto& prim : *prims_val->as_array()) {
        const auto* attrs = prim.find("attributes");
        if (!attrs || !attrs->is_object()) {
            return err(ErrorCode::InvalidArgument, "glTF primitive 缺少 attributes");
        }

        const auto* pos_idx_val = attrs->find("POSITION");
        if (!pos_idx_val) {
            return err(ErrorCode::InvalidArgument, "glTF primitive 缺少必需的 POSITION 属性");
        }
        auto pos_idx = pos_idx_val->as_i64();
        if (!pos_idx || *pos_idx < 0) {
            return err(ErrorCode::InvalidArgument, "glTF POSITION 索引无效");
        }
        auto pos_view = resolve_accessor(doc, buffers, static_cast<usize>(*pos_idx));
        if (!pos_view) {
            return std::unexpected(pos_view.error());
        }
        if (pos_view->type != "VEC3" || pos_view->component_type != 5126) {
            return err(ErrorCode::Unsupported, "glTF POSITION 必须是 float VEC3");
        }

        std::optional<AccessorView> norm_view;
        if (const auto* norm_idx_val = attrs->find("NORMAL")) {
            if (auto idx = norm_idx_val->as_i64(); idx && *idx >= 0) {
                if (auto r = resolve_accessor(doc, buffers, static_cast<usize>(*idx))) {
                    if (r->type == "VEC3" && r->component_type == 5126) norm_view = *r;
                }
            }
        }

        std::optional<AccessorView> uv_view;
        if (const auto* uv_idx_val = attrs->find("TEXCOORD_0")) {
            if (auto idx = uv_idx_val->as_i64(); idx && *idx >= 0) {
                if (auto r = resolve_accessor(doc, buffers, static_cast<usize>(*idx))) {
                    if (r->type == "VEC2" && r->component_type == 5126) uv_view = *r;
                }
            }
        }

        std::optional<AccessorView> col_view;
        if (const auto* col_idx_val = attrs->find("COLOR_0")) {
            if (auto idx = col_idx_val->as_i64(); idx && *idx >= 0) {
                if (auto r = resolve_accessor(doc, buffers, static_cast<usize>(*idx))) {
                    if (r->component_type == 5126 && (r->type == "VEC3" || r->type == "VEC4")) {
                        col_view = *r;
                    }
                }
            }
        }

        const auto base_vertex = static_cast<u32>(out.vertices.size());
        out.vertices.reserve(out.vertices.size() + pos_view->count);
        for (usize i = 0; i < pos_view->count; ++i) {
            Vertex3D v{};
            const byte* p = pos_view->base_ptr + i * pos_view->stride;
            v.position = {read_f32_le(p), read_f32_le(p + 4), read_f32_le(p + 8)};
            if (norm_view && i < norm_view->count) {
                const byte* n = norm_view->base_ptr + i * norm_view->stride;
                v.normal = {read_f32_le(n), read_f32_le(n + 4), read_f32_le(n + 8)};
            }
            if (uv_view && i < uv_view->count) {
                const byte* t = uv_view->base_ptr + i * uv_view->stride;
                v.uv = {read_f32_le(t), read_f32_le(t + 4)};
            }
            if (col_view && i < col_view->count) {
                const byte* c = col_view->base_ptr + i * col_view->stride;
                v.color = {
                    read_f32_le(c),
                    read_f32_le(c + 4),
                    read_f32_le(c + 8),
                    col_view->type == "VEC4" ? read_f32_le(c + 12) : 1.0f,
                };
            }
            out.vertices.push_back(v);
        }

        const usize base_index = out.indices.size();
        if (const auto* indices_idx_val = prim.find("indices")) {
            auto idx = indices_idx_val->as_i64();
            if (!idx || *idx < 0) {
                return err(ErrorCode::InvalidArgument, "glTF indices 索引无效");
            }
            auto idx_view = resolve_accessor(doc, buffers, static_cast<usize>(*idx));
            if (!idx_view) {
                return std::unexpected(idx_view.error());
            }
            out.indices.reserve(out.indices.size() + idx_view->count);
            for (usize i = 0; i < idx_view->count; ++i) {
                const byte* ptr = idx_view->base_ptr + i * idx_view->stride;
                u32 v_idx = 0;
                if (idx_view->component_type == 5121) { // UNSIGNED_BYTE
                    v_idx = static_cast<u32>(*ptr);
                } else if (idx_view->component_type == 5123) { // UNSIGNED_SHORT
                    v_idx = static_cast<u32>(read_u16_le(ptr));
                } else if (idx_view->component_type == 5125) { // UNSIGNED_INT
                    v_idx = read_u32_le(ptr);
                } else {
                    return err(ErrorCode::Unsupported, "不支持的 glTF 索引类型");
                }
                out.indices.push_back(base_vertex + v_idx);
            }
        } else {
            out.indices.reserve(out.indices.size() + pos_view->count);
            for (u32 i = 0; i < static_cast<u32>(pos_view->count); ++i) {
                out.indices.push_back(base_vertex + i);
            }
        }

        // 若原始 glTF 缺少法线，则自动按三角形面法线累加平滑计算
        if (!norm_view) {
            for (usize i = base_vertex; i < out.vertices.size(); ++i) {
                out.vertices[i].normal = math::Vec3::zero();
            }
            for (usize i = base_index; i + 2 < out.indices.size(); i += 3) {
                auto& v0 = out.vertices[out.indices[i + 0]];
                auto& v1 = out.vertices[out.indices[i + 1]];
                auto& v2 = out.vertices[out.indices[i + 2]];
                const math::Vec3 fn = math::cross(v1.position - v0.position, v2.position - v0.position);
                v0.normal += fn;
                v1.normal += fn;
                v2.normal += fn;
            }
            for (usize i = base_vertex; i < out.vertices.size(); ++i) {
                out.vertices[i].normal = math::normalize_safe(out.vertices[i].normal, math::Vec3::up());
            }
        }
    }

    out.recompute_bounds();
    return out;
}

} // namespace vx::engine
