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

// 高性能扁平 glTF bufferView / accessor 结构（避免对 20 万+ 项构造 std::map DOM）
struct RawGltfBufferView {
    i32 buffer{-1};
    usize byte_offset{0};
    usize byte_length{0};
    usize byte_stride{0};
};

struct RawGltfSparse {
    usize count{0};
    i32 indices_buffer_view{-1};
    usize indices_byte_offset{0};
    i32 indices_component_type{0};
    i32 values_buffer_view{-1};
    usize values_byte_offset{0};
};

struct RawGltfAccessor {
    i32 buffer_view{-1};
    usize byte_offset{0};
    i32 component_type{0};
    usize count{0};
    u8 component_count{0}; // SCALAR=1, VEC2=2, VEC3=3, VEC4=4, MAT2=4, MAT3=9, MAT4=16
    bool normalized{false};
    std::optional<RawGltfSparse> sparse{};
};

struct AccessorView {
    const byte* base_ptr{nullptr};
    usize stride{0};
    usize count{0};
    i32 component_type{0};
    u8 component_count{0};
    bool normalized{false};
};

usize component_byte_size(i32 component_type) noexcept {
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

u8 accessor_component_count(std::string_view type) noexcept {
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    if (type == "MAT2") return 4;
    if (type == "MAT3") return 9;
    if (type == "MAT4") return 16;
    return 0;
}

void skip_json_ws(std::string_view s, usize& pos) noexcept {
    while (pos < s.size()) {
        const char c = s[pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++pos;
        } else {
            break;
        }
    }
}

bool skip_json_string(std::string_view s, usize& pos, std::string_view* out_raw = nullptr) noexcept {
    if (pos >= s.size() || s[pos] != '"') {
        return false;
    }
    const usize start = pos + 1;
    ++pos;
    while (pos < s.size()) {
        const char c = s[pos++];
        if (c == '\\') {
            if (pos >= s.size()) {
                return false;
            }
            ++pos;
        } else if (c == '"') {
            if (out_raw) {
                *out_raw = s.substr(start, (pos - 1) - start);
            }
            return true;
        }
    }
    return false;
}

bool skip_json_value(std::string_view s, usize& pos) noexcept {
    skip_json_ws(s, pos);
    if (pos >= s.size()) {
        return false;
    }
    const char first = s[pos];
    if (first == '"') {
        return skip_json_string(s, pos);
    }
    if (first == '{' || first == '[') {
        int depth = 0;
        while (pos < s.size()) {
            const char c = s[pos];
            if (c == '"') {
                if (!skip_json_string(s, pos)) {
                    return false;
                }
                continue;
            }
            if (c == '{' || c == '[') {
                ++depth;
            } else if (c == '}' || c == ']') {
                --depth;
                ++pos;
                if (depth == 0) {
                    return true;
                }
                continue;
            }
            ++pos;
        }
        return false;
    }
    while (pos < s.size()) {
        const char c = s[pos];
        if (c == ',' || c == '}' || c == ']' || c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            return true;
        }
        ++pos;
    }
    return true;
}

Result<std::unordered_map<std::string, std::string_view>> extract_gltf_top_level_slices(std::string_view json) {
    std::unordered_map<std::string, std::string_view> out;
    usize pos = 0;
    skip_json_ws(json, pos);
    if (pos >= json.size() || json[pos] != '{') {
        return err(ErrorCode::InvalidArgument, "glTF 根节点不是 JSON 对象");
    }
    ++pos;
    while (pos < json.size()) {
        skip_json_ws(json, pos);
        if (pos >= json.size()) {
            break;
        }
        if (json[pos] == '}') {
            return out;
        }
        std::string_view key;
        if (!skip_json_string(json, pos, &key)) {
            return err(ErrorCode::InvalidArgument, "glTF 顶层键解析失败");
        }
        skip_json_ws(json, pos);
        if (pos >= json.size() || json[pos] != ':') {
            return err(ErrorCode::InvalidArgument, "glTF 顶层键缺少冒号");
        }
        ++pos;
        skip_json_ws(json, pos);
        const usize val_start = pos;
        if (!skip_json_value(json, pos)) {
            return err(ErrorCode::InvalidArgument, std::format("glTF 顶层键 '{}' 值解析失败", key));
        }
        out.emplace(std::string{key}, json.substr(val_start, pos - val_start));
        skip_json_ws(json, pos);
        if (pos < json.size() && json[pos] == ',') {
            ++pos;
        }
    }
    return out;
}

bool parse_fast_i64(std::string_view sv, i64& out) noexcept {
    const auto* begin = sv.data();
    const auto* end = sv.data() + sv.size();
    auto res = std::from_chars(begin, end, out);
    return res.ec == std::errc{};
}

Result<std::vector<RawGltfBufferView>> parse_gltf_buffer_views(std::string_view arr_slice) {
    std::vector<RawGltfBufferView> out;
    usize pos = 0;
    skip_json_ws(arr_slice, pos);
    if (pos >= arr_slice.size() || arr_slice[pos] != '[') {
        return err(ErrorCode::InvalidArgument, "glTF bufferViews 不是数组");
    }
    ++pos;
    out.reserve(64);
    while (pos < arr_slice.size()) {
        skip_json_ws(arr_slice, pos);
        if (pos >= arr_slice.size() || arr_slice[pos] == ']') {
            break;
        }
        if (arr_slice[pos] != '{') {
            if (!skip_json_value(arr_slice, pos)) {
                return err(ErrorCode::InvalidArgument, "glTF bufferView 条目语法错误");
            }
        } else {
            ++pos;
            RawGltfBufferView bv{};
            while (pos < arr_slice.size()) {
                skip_json_ws(arr_slice, pos);
                if (pos >= arr_slice.size() || arr_slice[pos] == '}') {
                    if (pos < arr_slice.size()) ++pos;
                    break;
                }
                std::string_view key;
                if (!skip_json_string(arr_slice, pos, &key)) {
                    return err(ErrorCode::InvalidArgument, "glTF bufferView 字段名错误");
                }
                skip_json_ws(arr_slice, pos);
                if (pos >= arr_slice.size() || arr_slice[pos] != ':') {
                    return err(ErrorCode::InvalidArgument, "glTF bufferView 缺少冒号");
                }
                ++pos;
                skip_json_ws(arr_slice, pos);
                const usize vstart = pos;
                if (!skip_json_value(arr_slice, pos)) {
                    return err(ErrorCode::InvalidArgument, "glTF bufferView 字段值错误");
                }
                const std::string_view val = arr_slice.substr(vstart, pos - vstart);
                i64 num = 0;
                if (key == "buffer" && parse_fast_i64(val, num)) {
                    bv.buffer = static_cast<i32>(num);
                } else if (key == "byteOffset" && parse_fast_i64(val, num) && num >= 0) {
                    bv.byte_offset = static_cast<usize>(num);
                } else if (key == "byteLength" && parse_fast_i64(val, num) && num >= 0) {
                    bv.byte_length = static_cast<usize>(num);
                } else if (key == "byteStride" && parse_fast_i64(val, num) && num > 0) {
                    bv.byte_stride = static_cast<usize>(num);
                }
                skip_json_ws(arr_slice, pos);
                if (pos < arr_slice.size() && arr_slice[pos] == ',') {
                    ++pos;
                }
            }
            out.push_back(bv);
        }
        skip_json_ws(arr_slice, pos);
        if (pos < arr_slice.size() && arr_slice[pos] == ',') {
            ++pos;
        }
    }
    return out;
}

Result<std::vector<RawGltfAccessor>> parse_gltf_accessors(std::string_view arr_slice) {
    std::vector<RawGltfAccessor> out;
    usize pos = 0;
    skip_json_ws(arr_slice, pos);
    if (pos >= arr_slice.size() || arr_slice[pos] != '[') {
        return err(ErrorCode::InvalidArgument, "glTF accessors 不是数组");
    }
    ++pos;
    out.reserve(64);
    while (pos < arr_slice.size()) {
        skip_json_ws(arr_slice, pos);
        if (pos >= arr_slice.size() || arr_slice[pos] == ']') {
            break;
        }
        if (arr_slice[pos] != '{') {
            if (!skip_json_value(arr_slice, pos)) {
                return err(ErrorCode::InvalidArgument, "glTF accessor 条目语法错误");
            }
        } else {
            ++pos;
            RawGltfAccessor acc{};
            while (pos < arr_slice.size()) {
                skip_json_ws(arr_slice, pos);
                if (pos >= arr_slice.size() || arr_slice[pos] == '}') {
                    if (pos < arr_slice.size()) ++pos;
                    break;
                }
                std::string_view key;
                if (!skip_json_string(arr_slice, pos, &key)) {
                    return err(ErrorCode::InvalidArgument, "glTF accessor 字段名错误");
                }
                skip_json_ws(arr_slice, pos);
                if (pos >= arr_slice.size() || arr_slice[pos] != ':') {
                    return err(ErrorCode::InvalidArgument, "glTF accessor 缺少冒号");
                }
                ++pos;
                skip_json_ws(arr_slice, pos);
                const usize vstart = pos;
                if (!skip_json_value(arr_slice, pos)) {
                    return err(ErrorCode::InvalidArgument, "glTF accessor 字段值错误");
                }
                const std::string_view val = arr_slice.substr(vstart, pos - vstart);
                i64 num = 0;
                if (key == "bufferView" && parse_fast_i64(val, num)) {
                    acc.buffer_view = static_cast<i32>(num);
                } else if (key == "byteOffset" && parse_fast_i64(val, num) && num >= 0) {
                    acc.byte_offset = static_cast<usize>(num);
                } else if (key == "componentType" && parse_fast_i64(val, num)) {
                    acc.component_type = static_cast<i32>(num);
                } else if (key == "count" && parse_fast_i64(val, num) && num >= 0) {
                    acc.count = static_cast<usize>(num);
                } else if (key == "normalized") {
                    acc.normalized = (val == "true");
                } else if (key == "type" && val.size() >= 2 && val.front() == '"' && val.back() == '"') {
                    acc.component_count = accessor_component_count(val.substr(1, val.size() - 2));
                } else if (key == "sparse" && val.size() >= 2 && val.front() == '{') {
                    RawGltfSparse sp{};
                    usize spos = 1;
                    while (spos < val.size()) {
                        skip_json_ws(val, spos);
                        if (spos >= val.size() || val[spos] == '}') break;
                        std::string_view skey;
                        if (!skip_json_string(val, spos, &skey)) break;
                        skip_json_ws(val, spos);
                        if (spos >= val.size() || val[spos] != ':') break;
                        ++spos;
                        skip_json_ws(val, spos);
                        const usize svstart = spos;
                        if (!skip_json_value(val, spos)) break;
                        const std::string_view sval = val.substr(svstart, spos - svstart);
                        i64 snum = 0;
                        if (skey == "count" && parse_fast_i64(sval, snum) && snum >= 0) {
                            sp.count = static_cast<usize>(snum);
                        } else if ((skey == "indices" || skey == "values") && sval.size() >= 2 && sval.front() == '{') {
                            const bool is_idx = (skey == "indices");
                            usize ipos = 1;
                            while (ipos < sval.size()) {
                                skip_json_ws(sval, ipos);
                                if (ipos >= sval.size() || sval[ipos] == '}') break;
                                std::string_view ikey;
                                if (!skip_json_string(sval, ipos, &ikey)) break;
                                skip_json_ws(sval, ipos);
                                if (ipos >= sval.size() || sval[ipos] != ':') break;
                                ++ipos;
                                skip_json_ws(sval, ipos);
                                const usize ivstart = ipos;
                                if (!skip_json_value(sval, ipos)) break;
                                const std::string_view ival = sval.substr(ivstart, ipos - ivstart);
                                i64 inum = 0;
                                if (parse_fast_i64(ival, inum)) {
                                    if (is_idx) {
                                        if (ikey == "bufferView") sp.indices_buffer_view = static_cast<i32>(inum);
                                        else if (ikey == "byteOffset" && inum >= 0) sp.indices_byte_offset = static_cast<usize>(inum);
                                        else if (ikey == "componentType") sp.indices_component_type = static_cast<i32>(inum);
                                    } else {
                                        if (ikey == "bufferView") sp.values_buffer_view = static_cast<i32>(inum);
                                        else if (ikey == "byteOffset" && inum >= 0) sp.values_byte_offset = static_cast<usize>(inum);
                                    }
                                }
                                skip_json_ws(sval, ipos);
                                if (ipos < sval.size() && sval[ipos] == ',') ++ipos;
                            }
                        }
                        skip_json_ws(val, spos);
                        if (spos < val.size() && val[spos] == ',') ++spos;
                    }
                    acc.sparse = sp;
                }
                skip_json_ws(arr_slice, pos);
                if (pos < arr_slice.size() && arr_slice[pos] == ',') {
                    ++pos;
                }
            }
            out.push_back(acc);
        }
        skip_json_ws(arr_slice, pos);
        if (pos < arr_slice.size() && arr_slice[pos] == ',') {
            ++pos;
        }
    }
    return out;
}

Result<AccessorView> resolve_raw_accessor(
    const std::vector<RawGltfAccessor>& accessors,
    const std::vector<RawGltfBufferView>& views,
    const std::vector<std::vector<byte>>& buffers,
    usize accessor_idx) {
    if (accessor_idx >= accessors.size()) {
        return err(ErrorCode::OutOfRange, "glTF accessor 索引越界");
    }
    const auto& acc = accessors[accessor_idx];
    if (acc.buffer_view < 0 || static_cast<usize>(acc.buffer_view) >= views.size()) {
        return err(ErrorCode::OutOfRange, "glTF bufferView 索引越界");
    }
    const auto& view = views[static_cast<usize>(acc.buffer_view)];
    if (view.buffer < 0 || static_cast<usize>(view.buffer) >= buffers.size()) {
        return err(ErrorCode::OutOfRange, "glTF buffer 索引无效");
    }
    const usize elem_size = component_byte_size(acc.component_type) * static_cast<usize>(acc.component_count);
    if (elem_size == 0) {
        return err(ErrorCode::Unsupported, "不支持的 glTF accessor 组件类型");
    }
    const usize stride = view.byte_stride > 0 ? view.byte_stride : elem_size;
    const auto& buf = buffers[static_cast<usize>(view.buffer)];
    const usize start = view.byte_offset + acc.byte_offset;
    if (acc.count > 0) {
        const usize needed = start + (acc.count - 1u) * stride + elem_size;
        if (start > buf.size() || needed > buf.size()) {
            return err(ErrorCode::OutOfRange, "glTF accessor 访问超出 buffer 边界");
        }
    }
    return AccessorView{
        .base_ptr = buf.data() + start,
        .stride = stride,
        .count = acc.count,
        .component_type = acc.component_type,
        .component_count = acc.component_count,
        .normalized = acc.normalized,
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

bool resolve_sparse_streams(
    const RawGltfSparse& sp,
    const std::vector<RawGltfBufferView>& views,
    const std::vector<std::vector<byte>>& buffers,
    const byte*& out_idx_ptr,
    usize& out_idx_stride,
    const byte*& out_val_ptr,
    usize& out_val_stride) noexcept {
    if (sp.count == 0) return false;
    if (sp.indices_buffer_view < 0 || static_cast<usize>(sp.indices_buffer_view) >= views.size()) return false;
    if (sp.values_buffer_view < 0 || static_cast<usize>(sp.values_buffer_view) >= views.size()) return false;
    const usize idx_elem = component_byte_size(sp.indices_component_type);
    if (idx_elem != 1 && idx_elem != 2 && idx_elem != 4) return false;
    const auto& iv = views[static_cast<usize>(sp.indices_buffer_view)];
    const auto& vv = views[static_cast<usize>(sp.values_buffer_view)];
    if (iv.buffer < 0 || static_cast<usize>(iv.buffer) >= buffers.size()) return false;
    if (vv.buffer < 0 || static_cast<usize>(vv.buffer) >= buffers.size()) return false;
    const auto& ibuf = buffers[static_cast<usize>(iv.buffer)];
    const auto& vbuf = buffers[static_cast<usize>(vv.buffer)];
    const usize idx_stride = iv.byte_stride > 0 ? iv.byte_stride : idx_elem;
    const usize val_elem = 12u; // VEC3 FLOAT
    const usize val_stride = vv.byte_stride > 0 ? vv.byte_stride : val_elem;
    const usize idx_start = iv.byte_offset + sp.indices_byte_offset;
    const usize val_start = vv.byte_offset + sp.values_byte_offset;
    if (idx_start > ibuf.size() || (sp.count - 1u) * idx_stride + idx_elem > ibuf.size() - idx_start) return false;
    if (val_start > vbuf.size() || (sp.count - 1u) * val_stride + val_elem > vbuf.size() - val_start) return false;
    out_idx_ptr = ibuf.data() + idx_start;
    out_idx_stride = idx_stride;
    out_val_ptr = vbuf.data() + val_start;
    out_val_stride = val_stride;
    return true;
}

u32 read_sparse_index_le(const byte* ptr, i32 comp_type) noexcept {
    switch (comp_type) {
    case 5121: return static_cast<u32>(*ptr);
    case 5123: return static_cast<u32>(read_u16_le(ptr));
    case 5125: return read_u32_le(ptr);
    default: return std::numeric_limits<u32>::max();
    }
}

bool materialize_vec3_accessor(
    const std::vector<RawGltfAccessor>& accessors,
    const std::vector<RawGltfBufferView>& views,
    const std::vector<std::vector<byte>>& buffers,
    usize accessor_idx,
    std::vector<math::Vec3>& out) {
    if (accessor_idx >= accessors.size()) return false;
    const auto& acc = accessors[accessor_idx];
    if (acc.component_type != 5126 || acc.component_count != 3) return false;
    out.assign(acc.count, math::Vec3::zero());
    if (acc.buffer_view >= 0) {
        auto v = resolve_raw_accessor(accessors, views, buffers, accessor_idx);
        if (!v) return false;
        for (usize i = 0; i < v->count; ++i) {
            const byte* p = v->base_ptr + i * v->stride;
            out[i] = {read_f32_le(p), read_f32_le(p + 4), read_f32_le(p + 8)};
        }
    }
    if (acc.sparse && acc.sparse->count > 0) {
        const byte* ip = nullptr;
        const byte* vp = nullptr;
        usize is = 0, vs = 0;
        if (!resolve_sparse_streams(*acc.sparse, views, buffers, ip, is, vp, vs)) return false;
        for (usize k = 0; k < acc.sparse->count; ++k) {
            const u32 idx = read_sparse_index_le(ip + k * is, acc.sparse->indices_component_type);
            if (idx >= out.size()) continue;
            const byte* p = vp + k * vs;
            out[idx] = {read_f32_le(p), read_f32_le(p + 4), read_f32_le(p + 8)};
        }
    }
    return true;
}

void accumulate_morph_vec3_accessor(
    const std::vector<RawGltfAccessor>& accessors,
    const std::vector<RawGltfBufferView>& views,
    const std::vector<std::vector<byte>>& buffers,
    usize accessor_idx,
    f32 weight,
    std::vector<math::Vec3>& dst) {
    if (accessor_idx >= accessors.size() || std::abs(weight) <= 1e-6f) return;
    const auto& acc = accessors[accessor_idx];
    if (acc.component_type != 5126 || acc.component_count != 3) return;
    if (acc.sparse && acc.sparse->count > 0 && acc.buffer_view < 0) {
        const byte* ip = nullptr;
        const byte* vp = nullptr;
        usize is = 0, vs = 0;
        if (!resolve_sparse_streams(*acc.sparse, views, buffers, ip, is, vp, vs)) return;
        for (usize k = 0; k < acc.sparse->count; ++k) {
            const u32 idx = read_sparse_index_le(ip + k * is, acc.sparse->indices_component_type);
            if (idx >= dst.size()) continue;
            const byte* p = vp + k * vs;
            dst[idx].x += weight * read_f32_le(p);
            dst[idx].y += weight * read_f32_le(p + 4);
            dst[idx].z += weight * read_f32_le(p + 8);
        }
        return;
    }
    if (acc.sparse && acc.sparse->count > 0) {
        std::vector<math::Vec3> tmp;
        if (!materialize_vec3_accessor(accessors, views, buffers, accessor_idx, tmp)) return;
        const usize n = std::min(tmp.size(), dst.size());
        for (usize i = 0; i < n; ++i) {
            dst[i] += tmp[i] * weight;
        }
        return;
    }
    if (auto v = resolve_raw_accessor(accessors, views, buffers, accessor_idx)) {
        const usize n = std::min(v->count, dst.size());
        for (usize i = 0; i < n; ++i) {
            const byte* p = v->base_ptr + i * v->stride;
            dst[i].x += weight * read_f32_le(p);
            dst[i].y += weight * read_f32_le(p + 4);
            dst[i].z += weight * read_f32_le(p + 8);
        }
    }
}

f32 read_attr_scalar(const byte* ptr, i32 comp_type, bool normalized) noexcept {
    switch (comp_type) {
    case 5126: // FLOAT
        return read_f32_le(ptr);
    case 5121: // UNSIGNED_BYTE
        return normalized ? (static_cast<f32>(static_cast<u8>(*ptr)) / 255.0f)
                          : static_cast<f32>(static_cast<u8>(*ptr));
    case 5123: // UNSIGNED_SHORT
        return normalized ? (static_cast<f32>(read_u16_le(ptr)) / 65535.0f)
                          : static_cast<f32>(read_u16_le(ptr));
    default:
        return 0.0f;
    }
}

math::Mat4 compute_node_local_matrix(const io::JsonValue& node) {
    if (const auto* mat_val = node.find("matrix"); mat_val && mat_val->is_array()) {
        const auto& arr = *mat_val->as_array();
        if (arr.size() == 16) {
            math::Mat4 m{};
            for (usize col = 0; col < 4; ++col) {
                for (usize row = 0; row < 4; ++row) {
                    m.cols[col][row] = static_cast<f32>(arr[col * 4u + row].as_f64().value_or(col == row ? 1.0 : 0.0));
                }
            }
            return m;
        }
    }
    math::Transform tf = math::Transform::identity();
    if (const auto* t_val = node.find("translation"); t_val && t_val->is_array()) {
        const auto& arr = *t_val->as_array();
        if (arr.size() == 3) {
            tf.position = {
                static_cast<f32>(arr[0].as_f64().value_or(0.0)),
                static_cast<f32>(arr[1].as_f64().value_or(0.0)),
                static_cast<f32>(arr[2].as_f64().value_or(0.0)),
            };
        }
    }
    if (const auto* r_val = node.find("rotation"); r_val && r_val->is_array()) {
        const auto& arr = *r_val->as_array();
        if (arr.size() == 4) {
            tf.rotation = math::Quat{
                static_cast<f32>(arr[0].as_f64().value_or(0.0)),
                static_cast<f32>(arr[1].as_f64().value_or(0.0)),
                static_cast<f32>(arr[2].as_f64().value_or(0.0)),
                static_cast<f32>(arr[3].as_f64().value_or(1.0)),
            };
        }
    }
    if (const auto* s_val = node.find("scale"); s_val && s_val->is_array()) {
        const auto& arr = *s_val->as_array();
        if (arr.size() == 3) {
            tf.scale = {
                static_cast<f32>(arr[0].as_f64().value_or(1.0)),
                static_cast<f32>(arr[1].as_f64().value_or(1.0)),
                static_cast<f32>(arr[2].as_f64().value_or(1.0)),
            };
        }
    }
    return tf.to_mat4();
}

i32 texture_info_to_image_index(
    const io::JsonValue* tex_info,
    const io::JsonValue* textures_doc) {
    if (!tex_info || !tex_info->is_object() || !textures_doc || !textures_doc->is_array()) {
        return -1;
    }
    const auto* idx_val = tex_info->find("index");
    if (!idx_val) {
        return -1;
    }
    auto tex_idx = idx_val->as_i64();
    const auto& textures = *textures_doc->as_array();
    if (!tex_idx || *tex_idx < 0 || static_cast<usize>(*tex_idx) >= textures.size()) {
        return -1;
    }
    const auto* src_val = textures[static_cast<usize>(*tex_idx)].find("source");
    if (!src_val) {
        return -1;
    }
    auto img_idx = src_val->as_i64();
    return (img_idx && *img_idx >= 0) ? static_cast<i32>(*img_idx) : -1;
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

Result<GltfSceneData> load_gltf_scene(const io::VirtualFileSystem& vfs, std::string_view virtual_path) {
    auto file_bytes_res = vfs.read_bytes(virtual_path);
    if (!file_bytes_res) {
        return std::unexpected(file_bytes_res.error());
    }
    return parse_gltf_scene(vfs, virtual_path, *file_bytes_res);
}

Result<GltfSceneData> parse_gltf_scene(const io::VirtualFileSystem& vfs, std::string_view virtual_path, std::span<const byte> file_bytes) {
    bool external = false;
    if (file_bytes.empty()) {
        return err(ErrorCode::InvalidArgument, "glTF 文件为空");
    }

    std::string_view json_slice{};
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
                    json_slice = std::string_view{
                        reinterpret_cast<const char*>(chunk_data->data()), chunk_data->size()};
                } else if (chunk_type == 0x004E4942u) { // "BIN\0"
                    embedded_bin.assign(chunk_data->begin(), chunk_data->end());
                }
            }
        }
    }

    if (!is_glb) {
        json_slice = std::string_view{
            reinterpret_cast<const char*>(file_bytes.data()), file_bytes.size()};
    }

    // 选择性切分顶层键：直接跳过动辄数十 MB 的 animations/skins 等段
    auto slices_res = extract_gltf_top_level_slices(json_slice);
    if (!slices_res) {
        return std::unexpected(slices_res.error());
    }
    const auto& slices = *slices_res;

    auto parse_slice = [&](std::string_view key) -> Result<std::optional<io::JsonValue>> {
        const auto it = slices.find(std::string{key});
        if (it == slices.end()) {
            return std::optional<io::JsonValue>{std::nullopt};
        }
        auto doc = io::parse_json(it->second);
        if (!doc) {
            return std::unexpected(doc.error());
        }
        return std::optional<io::JsonValue>{std::move(*doc)};
    };

    std::vector<RawGltfBufferView> raw_views;
    if (const auto it = slices.find("bufferViews"); it != slices.end()) {
        auto vr = parse_gltf_buffer_views(it->second);
        if (!vr) {
            return std::unexpected(vr.error());
        }
        raw_views = std::move(*vr);
    }

    std::vector<RawGltfAccessor> raw_accessors;
    if (const auto it = slices.find("accessors"); it != slices.end()) {
        auto ar = parse_gltf_accessors(it->second);
        if (!ar) {
            return std::unexpected(ar.error());
        }
        raw_accessors = std::move(*ar);
    }

    auto buffers_opt = parse_slice("buffers");
    auto meshes_opt = parse_slice("meshes");
    auto scenes_opt = parse_slice("scenes");
    auto scene_idx_opt = parse_slice("scene");
    auto nodes_opt = parse_slice("nodes");
    auto materials_opt = parse_slice("materials");
    auto textures_opt = parse_slice("textures");
    auto images_opt = parse_slice("images");
    if (!buffers_opt || !meshes_opt || !scenes_opt || !scene_idx_opt ||
        !nodes_opt || !materials_opt || !textures_opt || !images_opt) {
        return err(ErrorCode::InvalidArgument, "glTF 核心段 JSON 解析失败");
    }

    // 1. 加载 buffers
    std::vector<std::vector<byte>> buffers;
    const std::string base_dir = parent_virtual_dir(virtual_path);
    if (*buffers_opt && (*buffers_opt)->is_array()) {
        const auto& bufs_arr = *(*buffers_opt)->as_array();
        buffers.reserve(bufs_arr.size());
        for (usize i = 0; i < bufs_arr.size(); ++i) {
            const auto* uri_val = bufs_arr[i].find("uri");
            if (!uri_val) {
                if (i == 0 && !embedded_bin.empty()) {
                    buffers.push_back(std::move(embedded_bin));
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
                    external = true;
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

    if (!*meshes_opt || !(*meshes_opt)->is_array() || (*meshes_opt)->as_array()->empty()) {
        return err(ErrorCode::NotFound, "glTF 文件中未找到 meshes");
    }
    const auto& meshes_arr = *(*meshes_opt)->as_array();

    GltfSceneData scene_out{};

    // 2. 解析材质元数据
    const io::JsonValue* textures_ptr = (*textures_opt && (*textures_opt)->is_array()) ? &(**textures_opt) : nullptr;
    if (*materials_opt && (*materials_opt)->is_array()) {
        const auto& mats_arr = *(*materials_opt)->as_array();
        scene_out.materials.reserve(mats_arr.size());
        for (const auto& mat_val : mats_arr) {
            GltfMaterialData m{};
            if (const auto* n = mat_val.find("name")) {
                if (auto s = n->as_string()) m.name = std::string{*s};
            }
            if (const auto* pbr = mat_val.find("pbrMetallicRoughness"); pbr && pbr->is_object()) {
                if (const auto* bc = pbr->find("baseColorFactor"); bc && bc->is_array() && bc->as_array()->size() == 4) {
                    const auto& a = *bc->as_array();
                    m.base_color_factor = {
                        static_cast<f32>(a[0].as_f64().value_or(1.0)),
                        static_cast<f32>(a[1].as_f64().value_or(1.0)),
                        static_cast<f32>(a[2].as_f64().value_or(1.0)),
                        static_cast<f32>(a[3].as_f64().value_or(1.0)),
                    };
                }
                m.base_color_image = texture_info_to_image_index(pbr->find("baseColorTexture"), textures_ptr);
                m.metallic_roughness_image = texture_info_to_image_index(pbr->find("metallicRoughnessTexture"), textures_ptr);
                const bool has_mr = (m.metallic_roughness_image >= 0);
                if (const auto* mf = pbr->find("metallicFactor")) {
                    m.metallic_factor = static_cast<f32>(mf->as_f64().value_or(has_mr ? 1.0 : 0.0));
                } else if (has_mr) {
                    m.metallic_factor = 1.0f;
                }
                if (const auto* rf = pbr->find("roughnessFactor")) {
                    m.roughness_factor = static_cast<f32>(rf->as_f64().value_or(has_mr ? 1.0 : 0.65));
                } else if (has_mr) {
                    m.roughness_factor = 1.0f;
                }
            }
            if (const auto* ef = mat_val.find("emissiveFactor"); ef && ef->is_array() && ef->as_array()->size() == 3) {
                const auto& a = *ef->as_array();
                m.emissive_factor = {
                    static_cast<f32>(a[0].as_f64().value_or(0.0)),
                    static_cast<f32>(a[1].as_f64().value_or(0.0)),
                    static_cast<f32>(a[2].as_f64().value_or(0.0)),
                };
            }
            if (const auto* norm_info = mat_val.find("normalTexture"); norm_info && norm_info->is_object()) {
                m.normal_image = texture_info_to_image_index(norm_info, textures_ptr);
                if (const auto* sc = norm_info->find("scale")) {
                    m.normal_scale = static_cast<f32>(sc->as_f64().value_or(1.0));
                }
            }
            m.emissive_image = texture_info_to_image_index(mat_val.find("emissiveTexture"), textures_ptr);
            if (const auto* am = mat_val.find("alphaMode")) {
                if (auto s = am->as_string()) m.alpha_mode = std::string{*s};
            }
            if (const auto* ac = mat_val.find("alphaCutoff")) {
                m.alpha_cutoff = static_cast<f32>(ac->as_f64().value_or(0.5));
            }
            if (const auto* ds = mat_val.find("doubleSided")) {
                m.double_sided = ds->as_bool().value_or(false);
            }
            m.shading_model = classify_character_shading_model(m.name, m.metallic_factor);
            scene_out.materials.push_back(std::move(m));
        }
    }

    // 3. 收集活动场景中所有需要渲染的 (mesh_idx, world_mat, node_name)
    struct MeshDrawRef {
        usize mesh_index{0};
        math::Mat4 world_matrix{math::Mat4::identity()};
        std::string node_name{};
        std::vector<f32> node_weights{};
    };
    std::vector<MeshDrawRef> draw_refs;

    if (*nodes_opt && (*nodes_opt)->is_array()) {
        const auto& nodes_arr = *(*nodes_opt)->as_array();
        auto visit = [&](auto&& self, usize node_idx, const math::Mat4& parent_world, u32 depth) -> void {
            if (node_idx >= nodes_arr.size() || depth > 256u) {
                return;
            }
            const auto& node = nodes_arr[node_idx];
            const math::Mat4 world = parent_world * compute_node_local_matrix(node);
            if (const auto* mesh_val = node.find("mesh")) {
                if (auto mi = mesh_val->as_i64(); mi && *mi >= 0 && static_cast<usize>(*mi) < meshes_arr.size()) {
                    std::string nname;
                    if (const auto* nv = node.find("name")) {
                        if (auto s = nv->as_string()) nname = std::string{*s};
                    }
                    std::vector<f32> nweights;
                    if (const auto* wv = node.find("weights"); wv && wv->is_array()) {
                        nweights.reserve(wv->as_array()->size());
                        for (const auto& item : *wv->as_array()) {
                            nweights.push_back(static_cast<f32>(item.as_f64().value_or(0.0)));
                        }
                    }
                    draw_refs.push_back(MeshDrawRef{
                        .mesh_index = static_cast<usize>(*mi),
                        .world_matrix = world,
                        .node_name = std::move(nname),
                        .node_weights = std::move(nweights),
                    });
                }
            }
            if (const auto* ch_val = node.find("children"); ch_val && ch_val->is_array()) {
                for (const auto& c : *ch_val->as_array()) {
                    if (auto ci = c.as_i64(); ci && *ci >= 0) {
                        self(self, static_cast<usize>(*ci), world, depth + 1u);
                    }
                }
            }
        };

        if (*scenes_opt && (*scenes_opt)->is_array() && !(*scenes_opt)->as_array()->empty()) {
            usize active_scene = 0;
            if (*scene_idx_opt) {
                if (auto si = (*scene_idx_opt)->as_i64(); si && *si >= 0 &&
                    static_cast<usize>(*si) < (*scenes_opt)->as_array()->size()) {
                    active_scene = static_cast<usize>(*si);
                }
            }
            const auto& sc = (*(*scenes_opt)->as_array())[active_scene];
            if (const auto* root_nodes = sc.find("nodes"); root_nodes && root_nodes->is_array()) {
                for (const auto& rn : *root_nodes->as_array()) {
                    if (auto ni = rn.as_i64(); ni && *ni >= 0) {
                        visit(visit, static_cast<usize>(*ni), math::Mat4::identity(), 0u);
                    }
                }
            }
        }
    }

    if (draw_refs.empty()) {
        for (usize mi = 0; mi < meshes_arr.size(); ++mi) {
            std::string mname;
            if (const auto* nv = meshes_arr[mi].find("name")) {
                if (auto s = nv->as_string()) mname = std::string{*s};
            }
            draw_refs.push_back(MeshDrawRef{
                .mesh_index = mi,
                .world_matrix = math::Mat4::identity(),
                .node_name = std::move(mname),
            });
        }
    }

    // 4. 解析并按索引压缩每个子网格（消除共享巨型顶点缓冲的未引用顶点）
    std::unordered_set<i32> used_images;
    scene_out.bounds = math::Aabb::empty();

    for (const auto& ref : draw_refs) {
        const auto& mesh_obj = meshes_arr[ref.mesh_index];
        const auto* prims_val = mesh_obj.find("primitives");
        if (!prims_val || !prims_val->is_array() || prims_val->as_array()->empty()) {
            continue;
        }
        const auto& prims_arr = *prims_val->as_array();
        const math::Mat4& world = ref.world_matrix;
        const bool is_identity = (world == math::Mat4::identity());
        math::Mat4 normal_mat = math::Mat4::identity();
        f32 handedness_sign = 1.0f;
        if (!is_identity) {
            if (auto inv = world.inverse()) {
                normal_mat = inv->transpose();
            } else {
                normal_mat = world;
            }
            const f32 det3 = math::dot(
                math::cross(world.cols[0].xyz(), world.cols[1].xyz()),
                world.cols[2].xyz());
            if (det3 < 0.0f) {
                handedness_sign = -1.0f;
            }
        }

        for (usize pi = 0; pi < prims_arr.size(); ++pi) {
            const auto& prim = prims_arr[pi];
            if (const auto* mode_val = prim.find("mode")) {
                if (auto mode = mode_val->as_i64(); mode && *mode != 4) {
                    continue; // 仅处理 TRIANGLES
                }
            }
            const auto* attrs = prim.find("attributes");
            if (!attrs || !attrs->is_object()) {
                continue;
            }
            const auto* pos_idx_val = attrs->find("POSITION");
            if (!pos_idx_val) {
                continue;
            }
            auto pos_idx = pos_idx_val->as_i64();
            if (!pos_idx || *pos_idx < 0 || static_cast<usize>(*pos_idx) >= raw_accessors.size()) {
                continue;
            }
            const auto& pos_acc = raw_accessors[static_cast<usize>(*pos_idx)];
            if (pos_acc.component_count != 3 || pos_acc.component_type != 5126) {
                continue;
            }
            const usize vertex_count = pos_acc.count;
            std::optional<AccessorView> pos_view;
            std::vector<math::Vec3> morphed_pos;
            if (pos_acc.sparse || pos_acc.buffer_view < 0) {
                if (!materialize_vec3_accessor(raw_accessors, raw_views, buffers, static_cast<usize>(*pos_idx), morphed_pos)) {
                    continue;
                }
            } else {
                auto pv = resolve_raw_accessor(raw_accessors, raw_views, buffers, static_cast<usize>(*pos_idx));
                if (!pv) continue;
                pos_view = *pv;
            }

            std::optional<AccessorView> norm_view;
            std::vector<math::Vec3> morphed_norm;
            bool has_norm = false;
            if (const auto* nv = attrs->find("NORMAL")) {
                if (auto idx = nv->as_i64(); idx && *idx >= 0 && static_cast<usize>(*idx) < raw_accessors.size()) {
                    const auto& nacc = raw_accessors[static_cast<usize>(*idx)];
                    if (nacc.component_count == 3 && nacc.component_type == 5126) {
                        if (nacc.sparse || nacc.buffer_view < 0) {
                            if (materialize_vec3_accessor(raw_accessors, raw_views, buffers, static_cast<usize>(*idx), morphed_norm)) {
                                has_norm = true;
                            }
                        } else if (auto r = resolve_raw_accessor(raw_accessors, raw_views, buffers, static_cast<usize>(*idx))) {
                            norm_view = *r;
                            has_norm = true;
                        }
                    }
                }
            }

            std::optional<AccessorView> tan_view;
            std::vector<math::Vec4> morphed_tan;
            bool has_tan = false;
            if (const auto* tv = attrs->find("TANGENT")) {
                if (auto idx = tv->as_i64(); idx && *idx >= 0 && static_cast<usize>(*idx) < raw_accessors.size()) {
                    const auto& tacc = raw_accessors[static_cast<usize>(*idx)];
                    if (tacc.component_count == 4 && tacc.component_type == 5126 && !tacc.sparse && tacc.buffer_view >= 0) {
                        if (auto r = resolve_raw_accessor(raw_accessors, raw_views, buffers, static_cast<usize>(*idx))) {
                            tan_view = *r;
                            has_tan = true;
                        }
                    }
                }
            }

            // 应用 Morph Target 默认权重（优先 node.weights，否则 mesh.weights）
            if (const auto* targets_val = prim.find("targets"); targets_val && targets_val->is_array()) {
                std::vector<f32> mesh_weights;
                const std::vector<f32>* weights_ptr = nullptr;
                if (!ref.node_weights.empty()) {
                    weights_ptr = &ref.node_weights;
                } else if (const auto* mw = mesh_obj.find("weights"); mw && mw->is_array()) {
                    mesh_weights.reserve(mw->as_array()->size());
                    for (const auto& item : *mw->as_array()) {
                        mesh_weights.push_back(static_cast<f32>(item.as_f64().value_or(0.0)));
                    }
                    weights_ptr = &mesh_weights;
                }
                if (weights_ptr) {
                    const auto& targets_arr = *targets_val->as_array();
                    const usize tcount = std::min(targets_arr.size(), weights_ptr->size());
                    bool any_nz = false;
                    for (usize ti = 0; ti < tcount; ++ti) {
                        if (std::abs((*weights_ptr)[ti]) > 1e-6f) {
                            any_nz = true;
                            break;
                        }
                    }
                    if (any_nz) {
                        if (morphed_pos.empty() && pos_view) {
                            morphed_pos.resize(vertex_count);
                            for (usize vi = 0; vi < vertex_count; ++vi) {
                                const byte* p = pos_view->base_ptr + vi * pos_view->stride;
                                morphed_pos[vi] = {read_f32_le(p), read_f32_le(p + 4), read_f32_le(p + 8)};
                            }
                        }
                        if (has_norm && morphed_norm.empty() && norm_view) {
                            morphed_norm.resize(norm_view->count);
                            for (usize vi = 0; vi < norm_view->count; ++vi) {
                                const byte* n = norm_view->base_ptr + vi * norm_view->stride;
                                morphed_norm[vi] = {read_f32_le(n), read_f32_le(n + 4), read_f32_le(n + 8)};
                            }
                        }
                        if (has_tan && morphed_tan.empty() && tan_view) {
                            morphed_tan.resize(tan_view->count);
                            for (usize vi = 0; vi < tan_view->count; ++vi) {
                                const byte* tp = tan_view->base_ptr + vi * tan_view->stride;
                                morphed_tan[vi] = {
                                    read_f32_le(tp), read_f32_le(tp + 4),
                                    read_f32_le(tp + 8), read_f32_le(tp + 12),
                                };
                            }
                        }
                        for (usize ti = 0; ti < tcount; ++ti) {
                            const f32 w = (*weights_ptr)[ti];
                            if (std::abs(w) <= 1e-6f || !targets_arr[ti].is_object()) continue;
                            if (const auto* tp = targets_arr[ti].find("POSITION")) {
                                if (auto ai = tp->as_i64(); ai && *ai >= 0) {
                                    accumulate_morph_vec3_accessor(
                                        raw_accessors, raw_views, buffers, static_cast<usize>(*ai), w, morphed_pos);
                                }
                            }
                            if (has_norm) {
                                if (const auto* tn = targets_arr[ti].find("NORMAL")) {
                                    if (auto ai = tn->as_i64(); ai && *ai >= 0) {
                                        accumulate_morph_vec3_accessor(
                                            raw_accessors, raw_views, buffers, static_cast<usize>(*ai), w, morphed_norm);
                                    }
                                }
                            }
                            if (has_tan && !morphed_tan.empty()) {
                                if (const auto* tt = targets_arr[ti].find("TANGENT")) {
                                    if (auto ai = tt->as_i64(); ai && *ai >= 0) {
                                        std::vector<math::Vec3> tan_deltas(morphed_tan.size(), math::Vec3::zero());
                                        accumulate_morph_vec3_accessor(
                                            raw_accessors, raw_views, buffers, static_cast<usize>(*ai), w, tan_deltas);
                                        for (usize vi = 0; vi < morphed_tan.size(); ++vi) {
                                            morphed_tan[vi].x += tan_deltas[vi].x;
                                            morphed_tan[vi].y += tan_deltas[vi].y;
                                            morphed_tan[vi].z += tan_deltas[vi].z;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            std::optional<AccessorView> uv_view;
            if (const auto* uvv = attrs->find("TEXCOORD_0")) {
                if (auto idx = uvv->as_i64(); idx && *idx >= 0) {
                    if (auto r = resolve_raw_accessor(raw_accessors, raw_views, buffers, static_cast<usize>(*idx))) {
                        if (r->component_count == 2) uv_view = *r;
                    }
                }
            }
            std::optional<AccessorView> col_view;
            if (const auto* cv = attrs->find("COLOR_0")) {
                if (auto idx = cv->as_i64(); idx && *idx >= 0) {
                    if (auto r = resolve_raw_accessor(raw_accessors, raw_views, buffers, static_cast<usize>(*idx))) {
                        if (r->component_count == 3 || r->component_count == 4) col_view = *r;
                    }
                }
            }

            auto read_vertex = [&](usize vi) -> Vertex3D {
                Vertex3D v{};
                math::Vec3 raw_pos{};
                if (!morphed_pos.empty()) {
                    raw_pos = morphed_pos[vi];
                } else {
                    const byte* p = pos_view->base_ptr + vi * pos_view->stride;
                    raw_pos = {read_f32_le(p), read_f32_le(p + 4), read_f32_le(p + 8)};
                }
                v.position = is_identity ? raw_pos : world.transform_point(raw_pos);
                if (!morphed_norm.empty() && vi < morphed_norm.size()) {
                    const math::Vec3 raw_n = morphed_norm[vi];
                    v.normal = math::normalize_safe(
                        is_identity ? raw_n : normal_mat.transform_vector(raw_n),
                        math::Vec3::up());
                } else if (norm_view && vi < norm_view->count) {
                    const byte* n = norm_view->base_ptr + vi * norm_view->stride;
                    const math::Vec3 raw_n{read_f32_le(n), read_f32_le(n + 4), read_f32_le(n + 8)};
                    v.normal = math::normalize_safe(
                        is_identity ? raw_n : normal_mat.transform_vector(raw_n),
                        math::Vec3::up());
                }
                if (uv_view && vi < uv_view->count) {
                    const byte* t = uv_view->base_ptr + vi * uv_view->stride;
                    const usize csz = component_byte_size(uv_view->component_type);
                    v.uv = {
                        read_attr_scalar(t, uv_view->component_type, uv_view->normalized),
                        read_attr_scalar(t + csz, uv_view->component_type, uv_view->normalized),
                    };
                }
                if (col_view && vi < col_view->count) {
                    const byte* c = col_view->base_ptr + vi * col_view->stride;
                    const usize csz = component_byte_size(col_view->component_type);
                    v.color = {
                        read_attr_scalar(c, col_view->component_type, col_view->normalized),
                        read_attr_scalar(c + csz, col_view->component_type, col_view->normalized),
                        read_attr_scalar(c + csz * 2u, col_view->component_type, col_view->normalized),
                        col_view->component_count == 4
                            ? read_attr_scalar(c + csz * 3u, col_view->component_type, col_view->normalized)
                            : 1.0f,
                    };
                }
                if (has_tan) {
                    math::Vec4 raw_t{1.0f, 0.0f, 0.0f, 1.0f};
                    if (!morphed_tan.empty() && vi < morphed_tan.size()) {
                        raw_t = morphed_tan[vi];
                    } else if (tan_view && vi < tan_view->count) {
                        const byte* tp = tan_view->base_ptr + vi * tan_view->stride;
                        raw_t = {read_f32_le(tp), read_f32_le(tp + 4), read_f32_le(tp + 8), read_f32_le(tp + 12)};
                    }
                    const math::Vec3 tw = is_identity ? raw_t.xyz() : world.transform_vector(raw_t.xyz());
                    const math::Vec3 ref_axis = (std::abs(v.normal.y) < 0.9f) ? math::Vec3::up() : math::Vec3::right();
                    const math::Vec3 fallback_t = math::normalize_safe(math::cross(ref_axis, v.normal), math::Vec3::forward());
                    const math::Vec3 ortho_t = math::normalize_safe(tw - v.normal * math::dot(v.normal, tw), fallback_t);
                    const f32 sign_w = ((raw_t.w < 0.0f) ? -1.0f : 1.0f) * handedness_sign;
                    v.tangent = {ortho_t.x, ortho_t.y, ortho_t.z, sign_w};
                }
                return v;
            };

            GltfSubMeshData sub{};
            if (!ref.node_name.empty()) {
                sub.name = prims_arr.size() > 1
                               ? std::format("{}_prim{}", ref.node_name, pi)
                               : ref.node_name;
            } else {
                sub.name = std::format("mesh{}_prim{}", ref.mesh_index, pi);
            }
            if (const auto* mat_idx_val = prim.find("material")) {
                if (auto mi = mat_idx_val->as_i64(); mi && *mi >= 0 &&
                    static_cast<usize>(*mi) < scene_out.materials.size()) {
                    sub.material_index = static_cast<i32>(*mi);
                    const auto& md = scene_out.materials[static_cast<usize>(*mi)];
                    if (md.base_color_image >= 0) used_images.insert(md.base_color_image);
                    if (md.normal_image >= 0) used_images.insert(md.normal_image);
                    if (md.metallic_roughness_image >= 0) used_images.insert(md.metallic_roughness_image);
                    if (md.emissive_image >= 0) used_images.insert(md.emissive_image);
                }
            }

            if (const auto* indices_idx_val = prim.find("indices")) {
                auto idx = indices_idx_val->as_i64();
                if (!idx || *idx < 0) {
                    return err(ErrorCode::InvalidArgument, "glTF indices 索引无效");
                }
                auto idx_view = resolve_raw_accessor(raw_accessors, raw_views, buffers, static_cast<usize>(*idx));
                if (!idx_view) {
                    return std::unexpected(idx_view.error());
                }
                sub.mesh.indices.reserve(idx_view->count);
                constexpr u32 kUnmapped = std::numeric_limits<u32>::max();
                std::vector<u32> dense_remap;
                std::unordered_map<u32, u32> sparse_remap;
                const bool use_dense = (vertex_count <= 500'000u);
                if (use_dense) {
                    dense_remap.assign(vertex_count, kUnmapped);
                }

                for (usize i = 0; i < idx_view->count; ++i) {
                    const byte* ptr = idx_view->base_ptr + i * idx_view->stride;
                    u32 src_vi = 0;
                    if (idx_view->component_type == 5121) {
                        src_vi = static_cast<u32>(*ptr);
                    } else if (idx_view->component_type == 5123) {
                        src_vi = static_cast<u32>(read_u16_le(ptr));
                    } else if (idx_view->component_type == 5125) {
                        src_vi = read_u32_le(ptr);
                    } else {
                        return err(ErrorCode::Unsupported, "不支持的 glTF 索引类型");
                    }
                    if (src_vi >= vertex_count) {
                        return err(ErrorCode::OutOfRange, "glTF 顶点索引越界");
                    }

                    u32 dst_vi = 0;
                    if (use_dense) {
                        if (dense_remap[src_vi] == kUnmapped) {
                            dst_vi = static_cast<u32>(sub.mesh.vertices.size());
                            dense_remap[src_vi] = dst_vi;
                            sub.mesh.vertices.push_back(read_vertex(src_vi));
                        } else {
                            dst_vi = dense_remap[src_vi];
                        }
                    } else {
                        auto [it, inserted] = sparse_remap.emplace(src_vi, static_cast<u32>(sub.mesh.vertices.size()));
                        if (inserted) {
                            sub.mesh.vertices.push_back(read_vertex(src_vi));
                        }
                        dst_vi = it->second;
                    }
                    sub.mesh.indices.push_back(dst_vi);
                }
            } else {
                sub.mesh.vertices.reserve(vertex_count);
                sub.mesh.indices.reserve(vertex_count);
                for (usize i = 0; i < vertex_count; ++i) {
                    sub.mesh.vertices.push_back(read_vertex(i));
                    sub.mesh.indices.push_back(static_cast<u32>(i));
                }
            }

            if (sub.mesh.vertices.empty() || sub.mesh.indices.empty()) {
                continue;
            }

            if (!has_norm) {
                for (auto& v : sub.mesh.vertices) {
                    v.normal = math::Vec3::zero();
                }
                for (usize i = 0; i + 2 < sub.mesh.indices.size(); i += 3) {
                    auto& v0 = sub.mesh.vertices[sub.mesh.indices[i + 0]];
                    auto& v1 = sub.mesh.vertices[sub.mesh.indices[i + 1]];
                    auto& v2 = sub.mesh.vertices[sub.mesh.indices[i + 2]];
                    const math::Vec3 fn = math::cross(v1.position - v0.position, v2.position - v0.position);
                    v0.normal += fn;
                    v1.normal += fn;
                    v2.normal += fn;
                }
                for (auto& v : sub.mesh.vertices) {
                    v.normal = math::normalize_safe(v.normal, math::Vec3::up());
                }
            }

            // 若 glTF 未提供显式 TANGENT 且包含有效 UV，按三角形面积与 UV 梯度自动生成正交切线与手性
            if (!has_tan && uv_view) {
                const usize nv = sub.mesh.vertices.size();
                std::vector<math::Vec3> tan1(nv, math::Vec3::zero());
                std::vector<math::Vec3> tan2(nv, math::Vec3::zero());
                for (usize i = 0; i + 2 < sub.mesh.indices.size(); i += 3) {
                    const u32 i0 = sub.mesh.indices[i + 0];
                    const u32 i1 = sub.mesh.indices[i + 1];
                    const u32 i2 = sub.mesh.indices[i + 2];
                    const auto& v0 = sub.mesh.vertices[i0];
                    const auto& v1 = sub.mesh.vertices[i1];
                    const auto& v2 = sub.mesh.vertices[i2];
                    const math::Vec3 q1 = v1.position - v0.position;
                    const math::Vec3 q2 = v2.position - v0.position;
                    const f32 du1 = v1.uv.x - v0.uv.x;
                    const f32 dv1 = v1.uv.y - v0.uv.y;
                    const f32 du2 = v2.uv.x - v0.uv.x;
                    const f32 dv2 = v2.uv.y - v0.uv.y;
                    const f32 det = du1 * dv2 - du2 * dv1;
                    if (std::abs(det) <= 1e-10f) continue;
                    const f32 area = math::length(math::cross(q1, q2));
                    if (area <= 1e-10f) continue;
                    const f32 s = (det >= 0.0f) ? 1.0f : -1.0f;
                    const math::Vec3 sdir = math::normalize_safe((q1 * dv2 - q2 * dv1) * s, math::Vec3::zero()) * area;
                    const math::Vec3 tdir = math::normalize_safe((q2 * du1 - q1 * du2) * s, math::Vec3::zero()) * area;
                    tan1[i0] += sdir; tan1[i1] += sdir; tan1[i2] += sdir;
                    tan2[i0] += tdir; tan2[i1] += tdir; tan2[i2] += tdir;
                }
                for (usize vi = 0; vi < nv; ++vi) {
                    auto& v = sub.mesh.vertices[vi];
                    const math::Vec3 n = v.normal;
                    const math::Vec3 ref_axis = (std::abs(n.y) < 0.9f) ? math::Vec3::up() : math::Vec3::right();
                    const math::Vec3 fallback_t = math::normalize_safe(math::cross(ref_axis, n), math::Vec3::forward());
                    const math::Vec3 t = math::normalize_safe(tan1[vi] - n * math::dot(n, tan1[vi]), fallback_t);
                    const f32 w = (math::dot(math::cross(n, t), tan2[vi]) < 0.0f) ? -1.0f : 1.0f;
                    v.tangent = {t.x, t.y, t.z, w};
                }
            }

            sub.mesh.recompute_bounds();
            if (sub.mesh.bounds.is_valid()) {
                scene_out.bounds.expand(sub.mesh.bounds.min);
                scene_out.bounds.expand(sub.mesh.bounds.max);
            }
            scene_out.submeshes.push_back(std::move(sub));
        }
    }

    if (scene_out.submeshes.empty()) {
        return err(ErrorCode::NotFound, "glTF 文件中未解析到任何有效三角形子网格");
    }

    // 5. 按需并发解码被引用的内嵌/外链贴图（主线程先读取 VFS 外链字节）
    if (*images_opt && (*images_opt)->is_array()) {
        const auto& imgs_arr = *(*images_opt)->as_array();
        scene_out.images.resize(imgs_arr.size());
        struct ImageDecodeJob {
            i32 img_idx{-1};
            std::span<const byte> view{};
            std::vector<byte> owned{};
            std::string hint{};
        };
        std::vector<ImageDecodeJob> jobs;
        jobs.reserve(used_images.size());
        for (i32 img_idx : used_images) {
            if (img_idx < 0 || static_cast<usize>(img_idx) >= imgs_arr.size()) {
                continue;
            }
            const auto& img_obj = imgs_arr[static_cast<usize>(img_idx)];
            std::string mime;
            if (const auto* mv = img_obj.find("mimeType")) {
                if (auto s = mv->as_string()) mime = std::string{*s};
            }
            if (const auto* bv_val = img_obj.find("bufferView")) {
                if (auto bvi = bv_val->as_i64(); bvi && *bvi >= 0 && static_cast<usize>(*bvi) < raw_views.size()) {
                    const auto& bv = raw_views[static_cast<usize>(*bvi)];
                    if (bv.buffer >= 0 && static_cast<usize>(bv.buffer) < buffers.size()) {
                        const auto& buf = buffers[static_cast<usize>(bv.buffer)];
                        if (bv.byte_offset <= buf.size() && bv.byte_length <= (buf.size() - bv.byte_offset)) {
                            jobs.push_back(ImageDecodeJob{
                                .img_idx = img_idx,
                                .view = {buf.data() + bv.byte_offset, bv.byte_length},
                                .hint = std::move(mime),
                            });
                        }
                    }
                }
            } else if (const auto* uri_val = img_obj.find("uri")) {
                if (auto uri_res = uri_val->as_string()) {
                    const std::string_view uri = *uri_res;
                    if (uri.starts_with("data:")) {
                        if (const usize comma = uri.find(','); comma != std::string_view::npos) {
                            if (auto decoded = decode_base64(uri.substr(comma + 1))) {
                                jobs.push_back(ImageDecodeJob{
                                    .img_idx = img_idx,
                                    .owned = std::move(*decoded),
                                    .hint = std::move(mime),
                                });
                            }
                        }
                    } else {
                        external = true;
                        if (auto bytes = vfs.read_bytes(join_virtual_path(base_dir, uri))) {
                            jobs.push_back(ImageDecodeJob{
                                .img_idx = img_idx,
                                .owned = std::move(*bytes),
                                .hint = std::string{uri},
                            });
                        }
                    }
                }
            }
        }

        std::vector<std::optional<Error>> errors(jobs.size());
        auto run_job = [&](usize ji) {
            const auto& job = jobs[ji];
            const std::span<const byte> span = job.owned.empty() ? job.view : std::span<const byte>{job.owned};
            if (auto dec = decode_image_auto(span, job.hint)) {
                scene_out.images[static_cast<usize>(job.img_idx)] = std::move(*dec);
            } else {
                errors[ji] = dec.error();
            }
        };

        if (jobs.size() > 1) {
            const usize worker_count = std::min<usize>(
                jobs.size(), std::max<unsigned>(1u, std::thread::hardware_concurrency()));
            std::atomic<usize> next_idx{0};
            std::vector<std::jthread> workers;
            workers.reserve(worker_count);
            for (usize w = 0; w < worker_count; ++w) {
                workers.emplace_back([&]() {
                    while (true) {
                        const usize ji = next_idx.fetch_add(1, std::memory_order_relaxed);
                        if (ji >= jobs.size()) break;
                        run_job(ji);
                    }
                });
            }
        } else {
            for (usize ji = 0; ji < jobs.size(); ++ji) {
                run_job(ji);
            }
        }
        for (usize ji = 0; ji < jobs.size(); ++ji) {
            if (errors[ji]) {
                log::warn("[glTF] 解码内嵌贴图 #{} 失败: {}", jobs[ji].img_idx, errors[ji]->format());
            }
        }
    }

    scene_out.self_contained = !external;
    return scene_out;
}

bool GltfSceneData::repair_placeholder_colors() {
    // 单个黑色部件可能是有意着色。要求整个模型均为黑色且至少有两种不同的有效底色贴图。
    i32 first_image = -1;
    bool multiple = false;
    for (const auto& sub : submeshes) {
        if (!std::ranges::all_of(sub.mesh.vertices, [](const Vertex3D& v) {
            return v.color.r == 0 && v.color.g == 0 && v.color.b == 0;
        })) return false;
        if (sub.material_index < 0 || static_cast<usize>(sub.material_index) >= materials.size()) continue;
        const auto idx = materials[static_cast<usize>(sub.material_index)].base_color_image;
        if (idx < 0 || static_cast<usize>(idx) >= images.size() || !images[static_cast<usize>(idx)].is_valid()) continue;
        if (first_image < 0) first_image = idx;
        multiple |= first_image != idx;
    }
    if (!multiple) return false;
    for (auto& sub : submeshes) {
        for (auto& v : sub.mesh.vertices) v.color = {1, 1, 1, v.color.a};
    }
    // 部分导出器还会将透明发片的底色乘数清零，保留贴图本身的颜色及透明度。
    for (auto& mat : materials) {
        auto& c = mat.base_color_factor;
        if (mat.alpha_mode == "BLEND" && mat.base_color_image >= 0 && c.r == 0 && c.g == 0 && c.b == 0)
            c = {1, 1, 1, c.a};
    }
    return true;
}

Result<MeshData> load_gltf_mesh(const io::VirtualFileSystem& vfs, std::string_view virtual_path) {
    auto scene_res = load_gltf_scene(vfs, virtual_path);
    if (!scene_res) {
        return std::unexpected(scene_res.error());
    }
    scene_res->repair_placeholder_colors();
    MeshData merged{};
    for (const auto& sub : scene_res->submeshes) {
        const auto base = static_cast<u32>(merged.vertices.size());
        merged.vertices.insert(merged.vertices.end(), sub.mesh.vertices.begin(), sub.mesh.vertices.end());
        merged.indices.reserve(merged.indices.size() + sub.mesh.indices.size());
        for (u32 idx : sub.mesh.indices) {
            merged.indices.push_back(base + idx);
        }
    }
    merged.recompute_bounds();
    return merged;
}

// ============================================================================
// 程序化切线空间法线贴图与纯 C++23 PNG 编解码器（RFC 1950/1951 Inflate）
// ============================================================================

namespace {

u32 read_u32_be(const u8* p) noexcept {
    return (static_cast<u32>(p[0]) << 24) |
           (static_cast<u32>(p[1]) << 16) |
           (static_cast<u32>(p[2]) << 8) |
           static_cast<u32>(p[3]);
}

void write_u32_be(std::vector<byte>& out, u32 v) {
    out.push_back(static_cast<byte>((v >> 24) & 0xFFu));
    out.push_back(static_cast<byte>((v >> 16) & 0xFFu));
    out.push_back(static_cast<byte>((v >> 8) & 0xFFu));
    out.push_back(static_cast<byte>(v & 0xFFu));
}

u32 crc32_ieee(std::span<const u8> data) noexcept {
    u32 crc = 0xFFFFFFFFu;
    for (u8 b : data) {
        crc ^= b;
        for (int i = 0; i < 8; ++i) {
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
        }
    }
    return ~crc;
}

u32 adler32_checksum(std::span<const u8> data) noexcept {
    u32 a = 1;
    u32 b = 0;
    for (u8 v : data) {
        a = (a + v) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

struct BitReader {
    const u8* data{nullptr};
    usize size{0};
    usize byte_pos{0};
    u64 bit_buf{0};
    int bit_count{0};

    void ensure(int n) noexcept {
        while (bit_count < n && byte_pos < size) {
            bit_buf |= static_cast<u64>(data[byte_pos++]) << bit_count;
            bit_count += 8;
        }
    }

    Result<u32> read_bits(int n) noexcept {
        ensure(n);
        if (bit_count < n) {
            return err(ErrorCode::InvalidArgument, "Deflate 数据流意外结束");
        }
        const u32 mask = (n >= 32) ? 0xFFFFFFFFu : ((1u << n) - 1u);
        const u32 v = static_cast<u32>(bit_buf) & mask;
        bit_buf >>= n;
        bit_count -= n;
        return v;
    }

    void align_byte() noexcept {
        const int drop = bit_count & 7;
        bit_buf >>= drop;
        bit_count -= drop;
    }
};

struct HuffTable {
    static constexpr int kMaxBits = 15;
    std::array<int, kMaxBits + 1> count{};
    std::vector<int> symbols{};

    Status build(std::span<const int> lengths) {
        count.fill(0);
        for (int len : lengths) {
            if (len < 0 || len > kMaxBits) {
                return err(ErrorCode::InvalidArgument, "Huffman 码长超出范围");
            }
            if (len > 0) {
                ++count[static_cast<usize>(len)];
            }
        }
        std::array<int, kMaxBits + 1> offsets{};
        for (int i = 1; i < kMaxBits; ++i) {
            offsets[static_cast<usize>(i + 1)] =
                offsets[static_cast<usize>(i)] + count[static_cast<usize>(i)];
        }
        symbols.assign(lengths.size(), 0);
        for (usize sym = 0; sym < lengths.size(); ++sym) {
            const int len = lengths[sym];
            if (len > 0) {
                symbols[static_cast<usize>(offsets[static_cast<usize>(len)]++)] = static_cast<int>(sym);
            }
        }
        return ok();
    }

    Result<int> decode(BitReader& br) const {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            auto bit = br.read_bits(1);
            if (!bit) {
                return std::unexpected(bit.error());
            }
            code |= static_cast<int>(*bit);
            const int cnt = count[static_cast<usize>(len)];
            if (code - cnt < first) {
                const usize pos = static_cast<usize>(index + (code - first));
                if (pos >= symbols.size()) {
                    return err(ErrorCode::InvalidArgument, "Huffman 解码索引越界");
                }
                return symbols[pos];
            }
            index += cnt;
            first += cnt;
            first <<= 1;
            code <<= 1;
        }
        return err(ErrorCode::InvalidArgument, "无效的 Huffman 编码");
    }
};

Result<std::vector<u8>> inflate_zlib(std::span<const u8> zlib, usize expected_size = 0) {
    if (zlib.size() < 6) {
        return err(ErrorCode::InvalidArgument, "zlib 数据长度过短");
    }
    const u8 cmf = zlib[0];
    const u8 flg = zlib[1];
    if ((cmf & 0x0Fu) != 8u || (((static_cast<u32>(cmf) << 8) + flg) % 31u) != 0u) {
        return err(ErrorCode::InvalidArgument, "无效的 zlib 头");
    }
    if ((flg & 0x20u) != 0u) {
        return err(ErrorCode::Unsupported, "不支持预设字典的 zlib 数据");
    }

    static constexpr std::array<int, 29> kLenBase = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static constexpr std::array<int, 29> kLenExtra = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static constexpr std::array<int, 30> kDistBase = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    static constexpr std::array<int, 30> kDistExtra = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };
    static constexpr std::array<int, 19> kCodeLenOrder = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };

    BitReader br{zlib.data() + 2, zlib.size() - 6};
    std::vector<u8> out;
    if (expected_size > 0) {
        out.reserve(expected_size);
    }
    bool bfinal = false;
    while (!bfinal) {
        auto bf = br.read_bits(1);
        auto bt = br.read_bits(2);
        if (!bf || !bt) {
            return err(ErrorCode::InvalidArgument, "Deflate 块头解析失败");
        }
        bfinal = (*bf != 0u);
        if (*bt == 0u) {
            br.align_byte();
            auto lo = br.read_bits(16);
            auto nlo = br.read_bits(16);
            if (!lo || !nlo || ((*lo ^ 0xFFFFu) != *nlo)) {
                return err(ErrorCode::InvalidArgument, "Deflate 无压缩块长度校验失败");
            }
            const usize len = *lo;
            for (usize i = 0; i < len; ++i) {
                auto bv = br.read_bits(8);
                if (!bv) {
                    return std::unexpected(bv.error());
                }
                out.push_back(static_cast<u8>(*bv));
            }
            continue;
        }
        if (*bt == 3u) {
            return err(ErrorCode::InvalidArgument, "Deflate 保留块类型无效");
        }

        HuffTable litlen{};
        HuffTable dist{};
        if (*bt == 1u) {
            std::vector<int> ll(288, 8);
            for (int i = 144; i <= 255; ++i) ll[static_cast<usize>(i)] = 9;
            for (int i = 256; i <= 279; ++i) ll[static_cast<usize>(i)] = 7;
            if (auto st = litlen.build(ll); !st) return std::unexpected(st.error());
            std::vector<int> dl(32, 5);
            if (auto st = dist.build(dl); !st) return std::unexpected(st.error());
        } else {
            auto hlit_r = br.read_bits(5);
            auto hdist_r = br.read_bits(5);
            auto hclen_r = br.read_bits(4);
            if (!hlit_r || !hdist_r || !hclen_r) {
                return err(ErrorCode::InvalidArgument, "Deflate 动态 Huffman 头解析失败");
            }
            const usize hlit = *hlit_r + 257u;
            const usize hdist = *hdist_r + 1u;
            const usize hclen = *hclen_r + 4u;
            std::array<int, 19> cl_lens{};
            for (usize i = 0; i < hclen; ++i) {
                auto v = br.read_bits(3);
                if (!v) return std::unexpected(v.error());
                cl_lens[static_cast<usize>(kCodeLenOrder[i])] = static_cast<int>(*v);
            }
            HuffTable cl_tab{};
            if (auto st = cl_tab.build(cl_lens); !st) return std::unexpected(st.error());

            std::vector<int> all_lens;
            all_lens.reserve(hlit + hdist);
            while (all_lens.size() < hlit + hdist) {
                auto sym_r = cl_tab.decode(br);
                if (!sym_r) return std::unexpected(sym_r.error());
                const int sym = *sym_r;
                if (sym < 16) {
                    all_lens.push_back(sym);
                } else if (sym == 16) {
                    if (all_lens.empty()) return err(ErrorCode::InvalidArgument, "Huffman 重复前码无前值");
                    auto ex = br.read_bits(2);
                    if (!ex) return std::unexpected(ex.error());
                    all_lens.insert(all_lens.end(), static_cast<usize>(*ex + 3u), all_lens.back());
                } else if (sym == 17) {
                    auto ex = br.read_bits(3);
                    if (!ex) return std::unexpected(ex.error());
                    all_lens.insert(all_lens.end(), static_cast<usize>(*ex + 3u), 0);
                } else if (sym == 18) {
                    auto ex = br.read_bits(7);
                    if (!ex) return std::unexpected(ex.error());
                    all_lens.insert(all_lens.end(), static_cast<usize>(*ex + 11u), 0);
                } else {
                    return err(ErrorCode::InvalidArgument, "无效的码长符号");
                }
            }
            if (auto st = litlen.build(std::span{all_lens.data(), hlit}); !st) {
                return std::unexpected(st.error());
            }
            if (auto st = dist.build(std::span{all_lens.data() + hlit, hdist}); !st) {
                return std::unexpected(st.error());
            }
        }

        while (true) {
            auto sym_r = litlen.decode(br);
            if (!sym_r) return std::unexpected(sym_r.error());
            const int sym = *sym_r;
            if (sym < 256) {
                out.push_back(static_cast<u8>(sym));
            } else if (sym == 256) {
                break;
            } else {
                const int li = sym - 257;
                if (li < 0 || li >= 29) {
                    return err(ErrorCode::InvalidArgument, "Deflate 长度符号越界");
                }
                auto lex = br.read_bits(kLenExtra[static_cast<usize>(li)]);
                if (!lex) return std::unexpected(lex.error());
                const usize copy_len = static_cast<usize>(kLenBase[static_cast<usize>(li)] + static_cast<int>(*lex));

                auto ds_r = dist.decode(br);
                if (!ds_r) return std::unexpected(ds_r.error());
                const int di = *ds_r;
                if (di < 0 || di >= 30) {
                    return err(ErrorCode::InvalidArgument, "Deflate 距离符号越界");
                }
                auto dex = br.read_bits(kDistExtra[static_cast<usize>(di)]);
                if (!dex) return std::unexpected(dex.error());
                const usize back = static_cast<usize>(kDistBase[static_cast<usize>(di)] + static_cast<int>(*dex));
                if (back == 0 || back > out.size()) {
                    return err(ErrorCode::InvalidArgument, "Deflate 回溯距离越界");
                }
                for (usize i = 0; i < copy_len; ++i) {
                    out.push_back(out[out.size() - back]);
                }
            }
        }
    }
    return out;
}

u8 paeth_predictor(int a, int b, int c) noexcept {
    const int p = a + b - c;
    const int pa = std::abs(p - a);
    const int pb = std::abs(p - b);
    const int pc = std::abs(p - c);
    if (pa <= pb && pa <= pc) return static_cast<u8>(a);
    if (pb <= pc) return static_cast<u8>(b);
    return static_cast<u8>(c);
}

} // namespace

ImageData make_flat_normal_image(u32 width, u32 height) {
    ImageData img{};
    img.width = std::max<u32>(width, 1u);
    img.height = std::max<u32>(height, 1u);
    const usize count = static_cast<usize>(img.width) * static_cast<usize>(img.height);
    img.rgba8.resize(count * 4u);
    for (usize i = 0; i < count; ++i) {
        img.rgba8[i * 4u + 0u] = 128;
        img.rgba8[i * 4u + 1u] = 128;
        img.rgba8[i * 4u + 2u] = 255;
        img.rgba8[i * 4u + 3u] = 255;
    }
    return img;
}

ImageData make_bevel_normal_image(u32 width, u32 height, u32 tile_size, f32 strength) {
    ImageData img{};
    img.width = std::max<u32>(width, 4u);
    img.height = std::max<u32>(height, 4u);
    const u32 ts = std::max<u32>(tile_size, 4u);
    img.rgba8.resize(static_cast<usize>(img.width) * static_cast<usize>(img.height) * 4u);

    auto height_at = [&](u32 x, u32 y) -> f32 {
        const u32 tx = x % ts;
        const u32 ty = y % ts;
        const f32 edge = static_cast<f32>(std::min({tx, ty, ts - 1u - tx, ts - 1u - ty}));
        return math::saturate(edge / std::max(1.0f, static_cast<f32>(ts) * 0.14f));
    };

    for (u32 y = 0; y < img.height; ++y) {
        for (u32 x = 0; x < img.width; ++x) {
            const f32 hl = height_at((x + img.width - 1u) % img.width, y);
            const f32 hr = height_at((x + 1u) % img.width, y);
            const f32 hd = height_at(x, (y + img.height - 1u) % img.height);
            const f32 hu = height_at(x, (y + 1u) % img.height);
            const math::Vec3 n = math::normalize_safe(
                {(hl - hr) * strength, (hd - hu) * strength, 1.0f},
                {0.0f, 0.0f, 1.0f});
            const usize off = (static_cast<usize>(y) * img.width + x) * 4u;
            img.rgba8[off + 0u] = static_cast<u8>(math::saturate(n.x * 0.5f + 0.5f) * 255.0f + 0.5f);
            img.rgba8[off + 1u] = static_cast<u8>(math::saturate(n.y * 0.5f + 0.5f) * 255.0f + 0.5f);
            img.rgba8[off + 2u] = static_cast<u8>(math::saturate(n.z * 0.5f + 0.5f) * 255.0f + 0.5f);
            img.rgba8[off + 3u] = 255;
        }
    }
    return img;
}

Result<ImageData> decode_png(std::span<const byte> bytes) {
    static constexpr std::array<u8, 8> kSig = {137, 80, 78, 71, 13, 10, 26, 10};
    if (bytes.size() < 8) {
        return err(ErrorCode::InvalidArgument, "PNG 文件过短");
    }
    const auto* raw = reinterpret_cast<const u8*>(bytes.data());
    if (std::memcmp(raw, kSig.data(), 8) != 0) {
        return err(ErrorCode::InvalidArgument, "PNG 文件签名无效");
    }

    u32 w = 0, h = 0;
    u8 bit_depth = 0, color_type = 0, interlace = 0;
    std::vector<u8> idat;
    std::vector<u8> plte;
    std::vector<u8> trns;

    usize pos = 8;
    while (pos + 12 <= bytes.size()) {
        const u32 len = read_u32_be(raw + pos);
        const char* type = reinterpret_cast<const char*>(raw + pos + 4);
        if (pos + 12 + len > bytes.size()) {
            return err(ErrorCode::InvalidArgument, "PNG 块长度越界");
        }
        const u8* payload = raw + pos + 8;
        if (std::memcmp(type, "IHDR", 4) == 0) {
            if (len != 13) return err(ErrorCode::InvalidArgument, "PNG IHDR 长度无效");
            w = read_u32_be(payload);
            h = read_u32_be(payload + 4);
            bit_depth = payload[8];
            color_type = payload[9];
            interlace = payload[12];
            if (bit_depth != 8 || interlace != 0) {
                return err(ErrorCode::Unsupported, "当前纯 C++ PNG 解码器仅支持 8-bit 非隔行格式");
            }
        } else if (std::memcmp(type, "PLTE", 4) == 0) {
            plte.assign(payload, payload + len);
        } else if (std::memcmp(type, "tRNS", 4) == 0) {
            trns.assign(payload, payload + len);
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), payload, payload + len);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        pos += 12 + len;
    }

    if (w == 0 || h == 0 || idat.empty()) {
        return err(ErrorCode::InvalidArgument, "PNG 缺少 IHDR 或 IDAT 数据");
    }
    usize bpp = 0;
    switch (color_type) {
    case 0: bpp = 1; break; // Gray
    case 2: bpp = 3; break; // RGB
    case 3: bpp = 1; break; // Palette
    case 4: bpp = 2; break; // GrayA
    case 6: bpp = 4; break; // RGBA
    default: return err(ErrorCode::Unsupported, "不支持的 PNG 颜色类型");
    }

    const usize stride = static_cast<usize>(w) * bpp;
    const usize expected = static_cast<usize>(h) * (stride + 1u);
    auto inflated = inflate_zlib(idat, expected);
    if (!inflated) {
        return std::unexpected(inflated.error());
    }
    if (inflated->size() < expected) {
        return err(ErrorCode::InvalidArgument, "PNG 解压后像素数据不足");
    }

    std::vector<u8> recon(static_cast<usize>(h) * stride, 0);
    for (u32 y = 0; y < h; ++y) {
        const u8 filter = (*inflated)[static_cast<usize>(y) * (stride + 1u)];
        const u8* src = inflated->data() + static_cast<usize>(y) * (stride + 1u) + 1u;
        u8* dst = recon.data() + static_cast<usize>(y) * stride;
        const u8* prev = (y > 0) ? (recon.data() + static_cast<usize>(y - 1u) * stride) : nullptr;
        for (usize i = 0; i < stride; ++i) {
            const u8 a = (i >= bpp) ? dst[i - bpp] : 0;
            const u8 b = prev ? prev[i] : 0;
            const u8 c = (prev && i >= bpp) ? prev[i - bpp] : 0;
            switch (filter) {
            case 0: dst[i] = src[i]; break;
            case 1: dst[i] = static_cast<u8>(src[i] + a); break;
            case 2: dst[i] = static_cast<u8>(src[i] + b); break;
            case 3: dst[i] = static_cast<u8>(src[i] + ((static_cast<int>(a) + b) >> 1)); break;
            case 4: dst[i] = static_cast<u8>(src[i] + paeth_predictor(a, b, c)); break;
            default: return err(ErrorCode::InvalidArgument, "未知的 PNG 行滤波类型");
            }
        }
    }

    ImageData img{};
    img.width = w;
    img.height = h;
    img.rgba8.resize(static_cast<usize>(w) * static_cast<usize>(h) * 4u);
    for (u32 y = 0; y < h; ++y) {
        const u8* row = recon.data() + static_cast<usize>(y) * stride;
        for (u32 x = 0; x < w; ++x) {
            const usize out_i = (static_cast<usize>(y) * w + x) * 4u;
            if (color_type == 0) {
                const u8 g = row[x];
                img.rgba8[out_i + 0] = g;
                img.rgba8[out_i + 1] = g;
                img.rgba8[out_i + 2] = g;
                img.rgba8[out_i + 3] = 255;
            } else if (color_type == 2) {
                img.rgba8[out_i + 0] = row[x * 3u + 0u];
                img.rgba8[out_i + 1] = row[x * 3u + 1u];
                img.rgba8[out_i + 2] = row[x * 3u + 2u];
                img.rgba8[out_i + 3] = 255;
            } else if (color_type == 3) {
                const usize pi = static_cast<usize>(row[x]);
                if (pi * 3u + 2u >= plte.size()) {
                    return err(ErrorCode::InvalidArgument, "PNG 调色板索引越界");
                }
                img.rgba8[out_i + 0] = plte[pi * 3u + 0u];
                img.rgba8[out_i + 1] = plte[pi * 3u + 1u];
                img.rgba8[out_i + 2] = plte[pi * 3u + 2u];
                img.rgba8[out_i + 3] = (pi < trns.size()) ? trns[pi] : 255;
            } else if (color_type == 4) {
                const u8 g = row[x * 2u + 0u];
                img.rgba8[out_i + 0] = g;
                img.rgba8[out_i + 1] = g;
                img.rgba8[out_i + 2] = g;
                img.rgba8[out_i + 3] = row[x * 2u + 1u];
            } else {
                img.rgba8[out_i + 0] = row[x * 4u + 0u];
                img.rgba8[out_i + 1] = row[x * 4u + 1u];
                img.rgba8[out_i + 2] = row[x * 4u + 2u];
                img.rgba8[out_i + 3] = row[x * 4u + 3u];
            }
        }
    }
    return img;
}

Result<std::vector<byte>> encode_png(const ImageData& image) {
    if (!image.is_valid()) {
        return err(ErrorCode::InvalidArgument, "encode_png 图像数据无效");
    }
    const usize row_bytes = static_cast<usize>(image.width) * 4u;
    std::vector<u8> raw_scan;
    raw_scan.reserve(static_cast<usize>(image.height) * (row_bytes + 1u));
    for (u32 y = 0; y < image.height; ++y) {
        raw_scan.push_back(0); // filter = None
        const u8* src = image.rgba8.data() + static_cast<usize>(y) * row_bytes;
        raw_scan.insert(raw_scan.end(), src, src + row_bytes);
    }

    // 封装为标准 zlib 存储块（RFC 1950/1951 无压缩 Deflate 块，兼容性 100%）
    std::vector<u8> zdata;
    zdata.push_back(0x78);
    zdata.push_back(0x01);
    usize off = 0;
    while (off < raw_scan.size()) {
        const usize chunk = std::min<usize>(65535u, raw_scan.size() - off);
        const bool is_final = (off + chunk >= raw_scan.size());
        zdata.push_back(is_final ? 0x01u : 0x00u);
        const auto len16 = static_cast<u16>(chunk);
        const auto nlen16 = static_cast<u16>(~len16);
        zdata.push_back(static_cast<u8>(len16 & 0xFFu));
        zdata.push_back(static_cast<u8>((len16 >> 8) & 0xFFu));
        zdata.push_back(static_cast<u8>(nlen16 & 0xFFu));
        zdata.push_back(static_cast<u8>((nlen16 >> 8) & 0xFFu));
        zdata.insert(zdata.end(), raw_scan.data() + off, raw_scan.data() + off + chunk);
        off += chunk;
    }
    const u32 adler = adler32_checksum(raw_scan);
    zdata.push_back(static_cast<u8>((adler >> 24) & 0xFFu));
    zdata.push_back(static_cast<u8>((adler >> 16) & 0xFFu));
    zdata.push_back(static_cast<u8>((adler >> 8) & 0xFFu));
    zdata.push_back(static_cast<u8>(adler & 0xFFu));

    std::vector<byte> out;
    auto write_chunk = [&](const char tag[4], std::span<const u8> payload) {
        write_u32_be(out, static_cast<u32>(payload.size()));
        const usize crc_start = out.size();
        for (int i = 0; i < 4; ++i) {
            out.push_back(static_cast<byte>(tag[i]));
        }
        for (u8 v : payload) {
            out.push_back(static_cast<byte>(v));
        }
        const std::span<const u8> crc_span{
            reinterpret_cast<const u8*>(out.data() + crc_start),
            payload.size() + 4u};
        write_u32_be(out, crc32_ieee(crc_span));
    };

    static constexpr std::array<u8, 8> kSig = {137, 80, 78, 71, 13, 10, 26, 10};
    for (u8 v : kSig) out.push_back(static_cast<byte>(v));

    std::array<u8, 13> ihdr{};
    ihdr[0] = static_cast<u8>((image.width >> 24) & 0xFFu);
    ihdr[1] = static_cast<u8>((image.width >> 16) & 0xFFu);
    ihdr[2] = static_cast<u8>((image.width >> 8) & 0xFFu);
    ihdr[3] = static_cast<u8>(image.width & 0xFFu);
    ihdr[4] = static_cast<u8>((image.height >> 24) & 0xFFu);
    ihdr[5] = static_cast<u8>((image.height >> 16) & 0xFFu);
    ihdr[6] = static_cast<u8>((image.height >> 8) & 0xFFu);
    ihdr[7] = static_cast<u8>(image.height & 0xFFu);
    ihdr[8] = 8; // bit depth
    ihdr[9] = 6; // RGBA
    write_chunk("IHDR", ihdr);
    write_chunk("IDAT", zdata);
    write_chunk("IEND", {});
    return out;
}

namespace {

u16 float_to_half_bits(f32 value) noexcept {
    if (!std::isfinite(value)) {
        value = (value > 0.0f) ? 65000.0f : 0.0f;
    }
    value = std::clamp(value, -65000.0f, 65000.0f);
    const u32 bits = std::bit_cast<u32>(value);
    const u32 sign = (bits >> 16) & 0x8000u;
    const i32 exp = static_cast<i32>((bits >> 23) & 0xFFu) - 127 + 15;
    u32 mant = bits & 0x007FFFFFu;

    if (exp <= 0) {
        if (exp < -10) {
            return static_cast<u16>(sign);
        }
        mant = (mant | 0x00800000u) >> static_cast<u32>(1 - exp);
        return static_cast<u16>(sign | ((mant + 0x00001000u) >> 13));
    }
    if (exp >= 31) {
        return static_cast<u16>(sign | 0x7BFFu);
    }
    return static_cast<u16>(sign | (static_cast<u32>(exp) << 10) | ((mant + 0x00001000u) >> 13));
}

void rgbe_to_rgb(u8 r, u8 g, u8 b, u8 e, f32& out_r, f32& out_g, f32& out_b) noexcept {
    if (e == 0) {
        out_r = out_g = out_b = 0.0f;
        return;
    }
    const f32 scale = std::ldexp(1.0f, static_cast<int>(e) - (128 + 8));
    out_r = static_cast<f32>(r) * scale;
    out_g = static_cast<f32>(g) * scale;
    out_b = static_cast<f32>(b) * scale;
}

void rgb_to_rgbe(f32 r, f32 g, f32 b, u8 out[4]) noexcept {
    r = std::max(0.0f, std::isfinite(r) ? r : 0.0f);
    g = std::max(0.0f, std::isfinite(g) ? g : 0.0f);
    b = std::max(0.0f, std::isfinite(b) ? b : 0.0f);
    const f32 v = std::max({r, g, b});
    if (v < 1e-32f) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    int exp = 0;
    const f32 scale = std::frexp(v, &exp) * 256.0f / v;
    out[0] = static_cast<u8>(std::clamp(r * scale, 0.0f, 255.0f));
    out[1] = static_cast<u8>(std::clamp(g * scale, 0.0f, 255.0f));
    out[2] = static_cast<u8>(std::clamp(b * scale, 0.0f, 255.0f));
    out[3] = static_cast<u8>(std::clamp(exp + 128, 0, 255));
}

bool read_hdr_line(const u8* data, usize size, usize& pos, std::string& out_line) {
    out_line.clear();
    if (pos >= size) return false;
    while (pos < size) {
        const char ch = static_cast<char>(data[pos++]);
        if (ch == '\n') return true;
        if (ch != '\r') out_line.push_back(ch);
    }
    return !out_line.empty();
}

} // namespace

Result<HdrImageData> decode_hdr(std::span<const byte> bytes) {
    if (bytes.size() < 16) {
        return err(ErrorCode::InvalidArgument, "HDR 数据过短");
    }
    const auto* raw = reinterpret_cast<const u8*>(bytes.data());
    const usize size = bytes.size();
    usize pos = 0;

    std::string line;
    if (!read_hdr_line(raw, size, pos, line) ||
        (!line.starts_with("#?RADIANCE") && !line.starts_with("#?RGBE"))) {
        return err(ErrorCode::InvalidArgument, "无效的 Radiance HDR 文件签名");
    }

    bool format_ok = false;
    while (read_hdr_line(raw, size, pos, line)) {
        if (line.empty()) break;
        if (line.starts_with("FORMAT=")) {
            format_ok = (line.find("32-bit_rle_rgbe") != std::string::npos);
        }
    }
    (void)format_ok;

    if (!read_hdr_line(raw, size, pos, line)) {
        return err(ErrorCode::InvalidArgument, "HDR 缺少分辨率声明行");
    }

    // 解析 "-Y <H> +X <W>" 或其他常见方向
    i64 height = 0;
    i64 width = 0;
    std::istringstream iss{line};
    std::string t0, t2;
    iss >> t0 >> height >> t2 >> width;
    if (width <= 0 || height <= 0 || width > 8192 || height > 8192) {
        return err(ErrorCode::InvalidArgument, std::format("无效的 HDR 分辨率: {}", line));
    }

    const u32 w = static_cast<u32>(width);
    const u32 h = static_cast<u32>(height);
    HdrImageData out{};
    out.width = w;
    out.height = h;
    out.rgba32f.resize(static_cast<usize>(w) * static_cast<usize>(h) * 4u, 1.0f);

    std::vector<u8> scanline(static_cast<usize>(w) * 4u, 0);
    for (u32 y = 0; y < h; ++y) {
        if (pos + 4 > size) {
            return err(ErrorCode::InvalidArgument, "HDR 扫描线数据截断");
        }
        const u8 b0 = raw[pos];
        const u8 b1 = raw[pos + 1];
        const u8 b2 = raw[pos + 2];
        const u8 b3 = raw[pos + 3];

        const bool is_new_rle = (b0 == 2 && b1 == 2 && (b2 & 0x80u) == 0 && w >= 8 && w <= 0x7FFFu &&
                                 ((static_cast<u32>(b2) << 8) | static_cast<u32>(b3)) == w);
        if (is_new_rle) {
            pos += 4;
            for (u32 ch = 0; ch < 4; ++ch) {
                u32 x = 0;
                while (x < w) {
                    if (pos >= size) {
                        return err(ErrorCode::InvalidArgument, "HDR RLE 流提前结束");
                    }
                    const u8 count = raw[pos++];
                    if (count > 128) {
                        if (pos >= size) return err(ErrorCode::InvalidArgument, "HDR RLE 重复值缺失");
                        const u32 run = static_cast<u32>(count - 128);
                        const u8 val = raw[pos++];
                        if (x + run > w) return err(ErrorCode::InvalidArgument, "HDR RLE 重复计数越界");
                        for (u32 k = 0; k < run; ++k) {
                            scanline[static_cast<usize>(x + k) * 4u + ch] = val;
                        }
                        x += run;
                    } else {
                        const u32 run = static_cast<u32>(count);
                        if (run == 0 || x + run > w || pos + run > size) {
                            return err(ErrorCode::InvalidArgument, "HDR RLE 字面量计数越界");
                        }
                        for (u32 k = 0; k < run; ++k) {
                            scanline[static_cast<usize>(x + k) * 4u + ch] = raw[pos++];
                        }
                        x += run;
                    }
                }
            }
        } else {
            const usize need = static_cast<usize>(w) * 4u;
            if (pos + need > size) {
                return err(ErrorCode::InvalidArgument, "HDR 未压缩扫描线数据截断");
            }
            std::memcpy(scanline.data(), raw + pos, need);
            pos += need;
        }

        const usize row_base = static_cast<usize>(y) * static_cast<usize>(w) * 4u;
        for (u32 x = 0; x < w; ++x) {
            f32 r = 0.0f, g = 0.0f, b = 0.0f;
            rgbe_to_rgb(
                scanline[static_cast<usize>(x) * 4u + 0u],
                scanline[static_cast<usize>(x) * 4u + 1u],
                scanline[static_cast<usize>(x) * 4u + 2u],
                scanline[static_cast<usize>(x) * 4u + 3u],
                r, g, b);
            out.rgba32f[row_base + static_cast<usize>(x) * 4u + 0u] = r;
            out.rgba32f[row_base + static_cast<usize>(x) * 4u + 1u] = g;
            out.rgba32f[row_base + static_cast<usize>(x) * 4u + 2u] = b;
            out.rgba32f[row_base + static_cast<usize>(x) * 4u + 3u] = 1.0f;
        }
    }
    return out;
}

Result<std::vector<byte>> encode_hdr(const HdrImageData& image) {
    if (!image.is_valid()) {
        return err(ErrorCode::InvalidArgument, "无效的 HdrImageData，无法编码为 .hdr");
    }
    std::string header = std::format(
        "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y {} +X {}\n",
        image.height, image.width);

    const usize pixel_count = static_cast<usize>(image.width) * static_cast<usize>(image.height);
    std::vector<byte> out;
    out.reserve(header.size() + pixel_count * 4u);
    for (char ch : header) {
        out.push_back(static_cast<byte>(static_cast<u8>(ch)));
    }
    for (usize i = 0; i < pixel_count; ++i) {
        u8 rgbe[4]{};
        rgb_to_rgbe(
            image.rgba32f[i * 4u + 0u],
            image.rgba32f[i * 4u + 1u],
            image.rgba32f[i * 4u + 2u],
            rgbe);
        for (u8 b : rgbe) {
            out.push_back(static_cast<byte>(b));
        }
    }
    return out;
}

std::vector<u16> pack_hdr_to_rgba16f(const HdrImageData& image) {
    if (!image.is_valid()) {
        return {};
    }
    std::vector<u16> out;
    out.resize(image.rgba32f.size());
    for (usize i = 0; i < image.rgba32f.size(); ++i) {
        out[i] = float_to_half_bits(image.rgba32f[i]);
    }
    return out;
}

} // namespace vx::engine
