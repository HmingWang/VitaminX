module vx.engine;

import std;
import vx.core;
import vx.containers;
import vx.math;
import vx.io;
import vx.rhi;

namespace vx::engine {
Result<SkeletonAsset> decode_fbx_character(const io::VirtualFileSystem&, std::string_view,
                                           std::span<const byte>, bool&);
namespace {
// 本机派生缓存，只包含当前渲染路径使用的材质字段与贴图。布局或滤波算法变化时升级版本。
constexpr u32 cache_version = 3;
constexpr u32 cache_magic = 0x444d5856;
constexpr u32 skin_cache_version = 2;
constexpr u32 skin_cache_magic = 0x4b535856; // "VXSK"
constexpr usize max_entries = 65536;
constexpr usize max_skin_verts = 8'000'000;
constexpr usize max_skin_indices = 32'000'000;
constexpr usize max_skin_keyframes = 2'000'000;

static_assert(std::is_trivially_copyable_v<math::Mat4> && sizeof(math::Mat4) == 64);
static_assert(std::is_trivially_copyable_v<math::Vec3> && sizeof(math::Vec3) == 12);
static_assert(std::is_trivially_copyable_v<math::Quat> && sizeof(math::Quat) == 16);

bool is_glb_bytes(std::span<const byte> data) noexcept {
    if (data.size() < 4) return false;
    return static_cast<char>(data[0]) == 'g' && static_cast<char>(data[1]) == 'l' &&
           static_cast<char>(data[2]) == 'T' && static_cast<char>(data[3]) == 'F';
}

struct Maps {
    u32 w{}, h{};
    bool layered{};
    std::vector<byte> color, normal;
    std::span<const byte> cached_color, cached_normal;
};
struct PreparedModel {
    // 缓存命中时直接从文件缓冲上传各层，不再复制整套贴图。
    std::vector<byte> backing;
    GltfSceneData scene;
    std::vector<Maps> maps;
};

// 按字读取，避免在调试构建中逐字节遍历数百兆的缓存。
u64 fingerprint(std::span<const byte> data) {
    u64 h = 14695981039346656037ull ^ data.size();
    const auto *p = data.data();
    const auto words = data.size() / 8;
    for (usize i = 0; i < words; ++i, p += 8) {
        u64 word;
        std::memcpy(&word, p, 8);
        h = (h ^ word) * 1099511628211ull;
    }
    u64 tail{};
    if (data.size() % 8)
        std::memcpy(&tail, p, data.size() % 8);
    return (h ^ tail) * 1099511628211ull;
}

bool layered_image(const ImageData &image) {
    usize solid = 0, clear = 0;
    for (usize a = 3; a < image.rgba8.size(); a += 4) {
        solid += image.rgba8[a] >= 230;
        clear += image.rgba8[a] <= 25;
    }
    const usize minimum = std::max<usize>(1, image.rgba8.size() / 400);
    return solid >= minimum && clear >= minimum;
}

PreparedModel prepare(GltfSceneData scene) {
    scene.repair_placeholder_colors();
    PreparedModel model;
    model.maps.resize(scene.images.size());
    std::unordered_set<i32> colors, normals, layers, coverage;
    for (const auto &mat : scene.materials) {
        colors.insert(mat.base_color_image);
        normals.insert(mat.normal_image);
        if (mat.alpha_mode == "MASK")
            coverage.insert(mat.base_color_image);
        if (mat.double_sided && mat.alpha_mode == "BLEND")
            layers.insert(mat.base_color_image);
    }
    for (usize i = 0; i < scene.images.size(); ++i) {
        auto &image = scene.images[i];
        if (!image.is_valid())
            continue;
        const auto idx = static_cast<i32>(i);
        auto &map = model.maps[i];
        map.w = image.width;
        map.h = image.height;
        map.layered = layers.contains(idx) && layered_image(image);
        if (colors.contains(idx))
            map.color = build_mip_chain(map.w, map.h, image.as_bytes(),
                (map.layered || coverage.contains(idx)) ? MipKind::Coverage : MipKind::Color);
        if (normals.contains(idx))
            map.normal = build_mip_chain(map.w, map.h, image.as_bytes(), MipKind::Normal);
        image = {};
    }
    scene.images.clear();
    model.scene = std::move(scene);
    return model;
}

std::vector<byte> encode_model(const PreparedModel &model, u64 source) {
    io::ByteWriter out{io::Endian::Little};
    usize size = 128;
    for (const auto &m : model.maps)
        size += m.color.size() + m.normal.size() + 16;
    for (const auto &s : model.scene.submeshes)
        size += s.mesh.vertices.size() * sizeof(Vertex3D) + s.mesh.indices.size() * sizeof(u32) + s.name.size() + 32;
    out.reserve(size + model.scene.materials.size() * 64);
    out.write_u32(cache_magic);
    out.write_u32(cache_version);
    out.write_u64(source);
    out.write_u32(static_cast<u32>(model.maps.size()));
    for (const auto &m : model.maps) {
        out.write_u32(m.w);
        out.write_u32(m.h);
        out.write_bool(m.layered);
        for (const auto *pixels : {&m.color, &m.normal}) {
            out.write_bool(!pixels->empty());
            out.write_bytes(*pixels);
        }
    }
    out.write_u32(static_cast<u32>(model.scene.materials.size()));
    for (const auto &m : model.scene.materials) {
        out.write_i32(m.base_color_image);
        out.write_i32(m.normal_image);
        out.write_bool(m.double_sided);
        const u8 amode = m.alpha_mode == "BLEND" ? 2u : (m.alpha_mode == "MASK" ? 1u : 0u);
        out.write_u8(amode);
        out.write_u8(static_cast<u8>(m.shading_model));
        const auto c = m.base_color_factor;
        for (f32 v : {c.r, c.g, c.b, c.a, m.metallic_factor, m.roughness_factor, m.emissive_factor.x,
                      m.emissive_factor.y, m.emissive_factor.z, m.alpha_cutoff, m.normal_scale})
            out.write_f32(v);
    }
    out.write_u32(static_cast<u32>(model.scene.submeshes.size()));
    for (const auto &s : model.scene.submeshes) {
        out.write_string(s.name);
        out.write_i32(s.material_index);
        out.write_u32(static_cast<u32>(s.mesh.vertices.size()));
        out.write_u32(static_cast<u32>(s.mesh.indices.size()));
        out.write_bytes(std::as_bytes(std::span{s.mesh.vertices}));
        out.write_bytes(std::as_bytes(std::span{s.mesh.indices}));
    }
    out.write_u64(fingerprint(out.bytes()));
    return out.take();
}

std::optional<PreparedModel> decode_model(std::span<const byte> bytes, u64 source) {
    if (bytes.size() < 36)
        return {};
    io::ByteReader in{bytes.first(bytes.size() - 8), io::Endian::Little};
    io::ByteReader check{bytes.last(8), io::Endian::Little};
    try {
        if (in.read_u32().value() != cache_magic || in.read_u32().value() != cache_version ||
            in.read_u64().value() != source || check.read_u64().value() != fingerprint(bytes.first(bytes.size() - 8)))
            return {};
        PreparedModel model;
        const auto images = in.read_u32().value();
        if (images > max_entries)
            return {};
        model.maps.resize(images);
        for (auto &m : model.maps) {
            m.w = in.read_u32().value();
            m.h = in.read_u32().value();
            m.layered = in.read_bool().value();
            const usize size = rhi::texture_upload_bytes(m.w, m.h, 4, std::bit_width(std::max(m.w, m.h)));
            for (auto *pixels : {&m.cached_color, &m.cached_normal}) {
                if (!in.read_bool().value())
                    continue;
                if (!size || size > in.remaining())
                    return {};
                *pixels = in.read_bytes(size).value();
            }
        }
        const auto materials = in.read_u32().value();
        if (materials > max_entries)
            return {};
        model.scene.materials.resize(materials);
        for (auto &m : model.scene.materials) {
            m.base_color_image = in.read_i32().value();
            m.normal_image = in.read_i32().value();
            m.double_sided = in.read_bool().value();
            const u8 amode = in.read_u8().value();
            if (amode == 2u) m.alpha_mode = "BLEND";
            else if (amode == 1u) m.alpha_mode = "MASK";
            else m.alpha_mode = "OPAQUE";
            const u8 smodel = in.read_u8().value();
            m.shading_model = (smodel <= static_cast<u8>(SurfaceShadingModel::Cloth))
                ? static_cast<SurfaceShadingModel>(smodel)
                : SurfaceShadingModel::Standard;
            auto &c = m.base_color_factor;
            for (auto *v : {&c.r, &c.g, &c.b, &c.a, &m.metallic_factor, &m.roughness_factor, &m.emissive_factor.x,
                            &m.emissive_factor.y, &m.emissive_factor.z, &m.alpha_cutoff, &m.normal_scale})
                *v = in.read_f32().value();
        }
        const auto parts = in.read_u32().value();
        if (!parts || parts > max_entries)
            return {};
        model.scene.submeshes.resize(parts);
        for (auto &s : model.scene.submeshes) {
            s.name = in.read_string().value();
            s.material_index = in.read_i32().value();
            const auto nv = in.read_u32().value(), ni = in.read_u32().value();
            if (!nv || !ni || nv > in.remaining() / sizeof(Vertex3D))
                return {};
            const auto vertices = in.read_bytes(nv * sizeof(Vertex3D)).value();
            if (ni > in.remaining() / sizeof(u32))
                return {};
            const auto indices = in.read_bytes(ni * sizeof(u32)).value();
            s.mesh.vertices.resize(nv);
            s.mesh.indices.resize(ni);
            std::memcpy(s.mesh.vertices.data(), vertices.data(), vertices.size());
            std::memcpy(s.mesh.indices.data(), indices.data(), indices.size());
            for (u32 idx : s.mesh.indices)
                if (idx >= nv)
                    return {};
            s.mesh.recompute_bounds();
            model.scene.bounds.expand(s.mesh.bounds.min);
            model.scene.bounds.expand(s.mesh.bounds.max);
        }
        if (in.remaining())
            return {};
        return model;
    } catch (const std::bad_expected_access<Error> &) {
        return {};
    }
}

template <typename T>
void write_pod_vec(io::ByteWriter& out, const std::vector<T>& vec) {
    out.write_u32(static_cast<u32>(vec.size()));
    if (!vec.empty()) {
        out.write_bytes(std::as_bytes(std::span{vec}));
    }
}

template <typename T>
bool read_pod_vec(io::ByteReader& in, std::vector<T>& vec, usize max_count) {
    const auto count = in.read_u32().value();
    if (count > max_count || count > in.remaining() / sizeof(T)) {
        return false;
    }
    vec.resize(count);
    if (count > 0) {
        const auto raw = in.read_bytes(static_cast<usize>(count) * sizeof(T)).value();
        std::memcpy(vec.data(), raw.data(), raw.size());
    }
    return true;
}

std::vector<byte> encode_skinned_asset(const SkeletonAsset& asset, u64 source_hash) {
    io::ByteWriter out{io::Endian::Little};
    usize est = 128 + asset.vertices.size() * sizeof(SkinnedVertex3D) + asset.indices.size() * sizeof(u32);
    for (const auto& img : asset.images) {
        if (img.is_valid()) est += img.rgba8.size() + 16;
    }
    for (const auto& mt : asset.morph_targets) {
        est += mt.name.size() + 16 + mt.deltas.size() * sizeof(MorphDelta);
    }
    out.reserve(est);
    out.write_u32(skin_cache_magic);
    out.write_u32(skin_cache_version);
    out.write_u64(source_hash);

    for (f32 v : {asset.bounds.min.x, asset.bounds.min.y, asset.bounds.min.z,
                  asset.bounds.max.x, asset.bounds.max.y, asset.bounds.max.z}) {
        out.write_f32(v);
    }
    out.write_u32(static_cast<u32>(asset.default_clip_index));

    write_pod_vec(out, asset.vertices);
    write_pod_vec(out, asset.indices);

    // 骨架
    out.write_u32(static_cast<u32>(asset.skeleton.joints.size()));
    for (const auto& j : asset.skeleton.joints) {
        out.write_string(j.name);
        out.write_i32(j.parent_index);
        out.write_bytes(std::as_bytes(std::span{&j.pre_transform, 1}));
        for (f32 v : {j.rest_local.position.x, j.rest_local.position.y, j.rest_local.position.z,
                      j.rest_local.rotation.x, j.rest_local.rotation.y, j.rest_local.rotation.z, j.rest_local.rotation.w,
                      j.rest_local.scale.x, j.rest_local.scale.y, j.rest_local.scale.z}) {
            out.write_f32(v);
        }
        out.write_bytes(std::as_bytes(std::span{&j.inverse_bind_matrix, 1}));
    }

    // 动画片段与关键帧事件
    out.write_u32(static_cast<u32>(asset.clips.size()));
    for (const auto& clip : asset.clips) {
        out.write_string(clip.name);
        out.write_f32(clip.duration);
        out.write_u32(static_cast<u32>(clip.channels.size()));
        for (const auto& ch : clip.channels) {
            out.write_u32(ch.joint_index);
            write_pod_vec(out, ch.pos_times);
            write_pod_vec(out, ch.positions);
            write_pod_vec(out, ch.rot_times);
            write_pod_vec(out, ch.rotations);
            write_pod_vec(out, ch.scale_times);
            write_pod_vec(out, ch.scales);
        }
        out.write_u32(static_cast<u32>(clip.events.size()));
        for (const auto& ev : clip.events) {
            out.write_f32(ev.time_sec);
            out.write_string(ev.name);
        }
    }

    // 子网格与材质元数据
    out.write_u32(static_cast<u32>(asset.submeshes.size()));
    for (const auto& sub : asset.submeshes) {
        write_pod_vec(out, sub.palette);
        out.write_u32(sub.index_offset);
        out.write_u32(sub.index_count);
        for (f32 v : {sub.base_color.r, sub.base_color.g, sub.base_color.b, sub.base_color.a,
                      sub.metallic, sub.roughness, sub.emissive_strength, sub.normal_scale}) {
            out.write_f32(v);
        }
        out.write_u8(static_cast<u8>(sub.alpha_mode));
        out.write_f32(sub.alpha_cutoff);
        out.write_bool(sub.double_sided);
        out.write_bool(sub.layered);
        out.write_u8(static_cast<u8>(sub.shading_model));
        out.write_i32(sub.albedo_image);
        out.write_i32(sub.normal_image);
        out.write_i32(sub.mr_image);
        out.write_i32(sub.emissive_image);
    }

    // 图像像素（已解码 RGBA8）
    out.write_u32(static_cast<u32>(asset.images.size()));
    for (const auto& img : asset.images) {
        if (img.is_valid()) {
            out.write_u32(img.width);
            out.write_u32(img.height);
            out.write_bytes(std::as_bytes(std::span{img.rgba8}));
        } else {
            out.write_u32(0);
            out.write_u32(0);
        }
    }

    // 动态面部 Morph Target 通道
    out.write_u32(static_cast<u32>(asset.morph_targets.size()));
    for (const auto& mt : asset.morph_targets) {
        out.write_string(mt.name);
        out.write_f32(mt.default_weight);
        write_pod_vec(out, mt.deltas);
    }

    out.write_u64(fingerprint(out.bytes()));
    return out.take();
}

std::optional<SkeletonAsset> decode_skinned_asset(std::span<const byte> bytes, u64 source_hash) {
    if (bytes.size() < 32) {
        return {};
    }
    io::ByteReader in{bytes.first(bytes.size() - 8), io::Endian::Little};
    io::ByteReader check{bytes.last(8), io::Endian::Little};
    try {
        if (in.read_u32().value() != skin_cache_magic ||
            in.read_u32().value() != skin_cache_version ||
            in.read_u64().value() != source_hash ||
            check.read_u64().value() != fingerprint(bytes.first(bytes.size() - 8))) {
            return {};
        }

        SkeletonAsset asset{};
        asset.bounds.min.x = in.read_f32().value();
        asset.bounds.min.y = in.read_f32().value();
        asset.bounds.min.z = in.read_f32().value();
        asset.bounds.max.x = in.read_f32().value();
        asset.bounds.max.y = in.read_f32().value();
        asset.bounds.max.z = in.read_f32().value();
        asset.default_clip_index = in.read_u32().value();

        if (!read_pod_vec(in, asset.vertices, max_skin_verts) ||
            !read_pod_vec(in, asset.indices, max_skin_indices)) {
            return {};
        }
        const auto nv = static_cast<u32>(asset.vertices.size());
        for (u32 idx : asset.indices) {
            if (idx >= nv) return {};
        }

        const auto joint_count = in.read_u32().value();
        if (joint_count > max_entries) return {};
        asset.skeleton.joints.resize(joint_count);
        for (auto& j : asset.skeleton.joints) {
            j.name = in.read_string().value();
            j.parent_index = in.read_i32().value();
            if (in.remaining() < sizeof(math::Mat4)) return {};
            const auto pre = in.read_bytes(sizeof(math::Mat4)).value();
            std::memcpy(&j.pre_transform, pre.data(), sizeof(math::Mat4));
            j.rest_local.position.x = in.read_f32().value();
            j.rest_local.position.y = in.read_f32().value();
            j.rest_local.position.z = in.read_f32().value();
            j.rest_local.rotation.x = in.read_f32().value();
            j.rest_local.rotation.y = in.read_f32().value();
            j.rest_local.rotation.z = in.read_f32().value();
            j.rest_local.rotation.w = in.read_f32().value();
            j.rest_local.scale.x = in.read_f32().value();
            j.rest_local.scale.y = in.read_f32().value();
            j.rest_local.scale.z = in.read_f32().value();
            if (in.remaining() < sizeof(math::Mat4)) return {};
            const auto ibm = in.read_bytes(sizeof(math::Mat4)).value();
            std::memcpy(&j.inverse_bind_matrix, ibm.data(), sizeof(math::Mat4));
        }

        const auto clip_count = in.read_u32().value();
        if (clip_count > max_entries) return {};
        asset.clips.resize(clip_count);
        for (auto& clip : asset.clips) {
            clip.name = in.read_string().value();
            clip.duration = in.read_f32().value();
            const auto ch_count = in.read_u32().value();
            if (ch_count > max_entries) return {};
            clip.channels.resize(ch_count);
            for (auto& ch : clip.channels) {
                ch.joint_index = in.read_u32().value();
                if (!read_pod_vec(in, ch.pos_times, max_skin_keyframes) ||
                    !read_pod_vec(in, ch.positions, max_skin_keyframes) ||
                    !read_pod_vec(in, ch.rot_times, max_skin_keyframes) ||
                    !read_pod_vec(in, ch.rotations, max_skin_keyframes) ||
                    !read_pod_vec(in, ch.scale_times, max_skin_keyframes) ||
                    !read_pod_vec(in, ch.scales, max_skin_keyframes)) {
                    return {};
                }
            }
            const auto ev_count = in.read_u32().value();
            if (ev_count > max_entries) return {};
            clip.events.resize(ev_count);
            for (auto& ev : clip.events) {
                ev.time_sec = in.read_f32().value();
                ev.name = in.read_string().value();
            }
        }
        if (asset.clips.empty()) {
            asset.default_clip_index = 0;
        } else if (asset.default_clip_index >= asset.clips.size()) {
            asset.default_clip_index = 0;
        }

        const auto sub_count = in.read_u32().value();
        if (sub_count > max_entries) return {};
        asset.submeshes.resize(sub_count);
        for (auto& sub : asset.submeshes) {
            if (!read_pod_vec(in, sub.palette, kMaxSkinJoints * 4)) return {};
            sub.index_offset = in.read_u32().value();
            sub.index_count = in.read_u32().value();
            if (static_cast<usize>(sub.index_offset) + static_cast<usize>(sub.index_count) > asset.indices.size()) {
                return {};
            }
            for (f32* v : {&sub.base_color.r, &sub.base_color.g, &sub.base_color.b, &sub.base_color.a,
                           &sub.metallic, &sub.roughness, &sub.emissive_strength, &sub.normal_scale}) {
                *v = in.read_f32().value();
            }
            const u8 amode = in.read_u8().value();
            sub.alpha_mode = (amode <= static_cast<u8>(AlphaMode::Blend))
                ? static_cast<AlphaMode>(amode)
                : AlphaMode::Opaque;
            sub.alpha_cutoff = in.read_f32().value();
            sub.double_sided = in.read_bool().value();
            sub.layered = in.read_bool().value();
            const u8 smodel = in.read_u8().value();
            sub.shading_model = (smodel <= static_cast<u8>(SurfaceShadingModel::Cloth))
                ? static_cast<SurfaceShadingModel>(smodel)
                : SurfaceShadingModel::Standard;
            sub.albedo_image = in.read_i32().value();
            sub.normal_image = in.read_i32().value();
            sub.mr_image = in.read_i32().value();
            sub.emissive_image = in.read_i32().value();
        }

        const auto img_count = in.read_u32().value();
        if (img_count > max_entries) return {};
        asset.images.resize(img_count);
        for (auto& img : asset.images) {
            const u32 w = in.read_u32().value();
            const u32 h = in.read_u32().value();
            if (w == 0 || h == 0) {
                continue;
            }
            if (w > 16384 || h > 16384) return {};
            const usize byte_count = static_cast<usize>(w) * static_cast<usize>(h) * 4u;
            if (byte_count > in.remaining()) return {};
            const auto raw = in.read_bytes(byte_count).value();
            img.width = w;
            img.height = h;
            img.rgba8.resize(byte_count);
            std::memcpy(img.rgba8.data(), raw.data(), byte_count);
        }

        const auto mt_count = in.read_u32().value();
        if (mt_count > max_entries) return {};
        asset.morph_targets.resize(mt_count);
        for (auto& mt : asset.morph_targets) {
            mt.name = in.read_string().value();
            mt.default_weight = in.read_f32().value();
            if (!read_pod_vec(in, mt.deltas, max_skin_verts)) return {};
            for (const auto& d : mt.deltas) {
                if (d.vertex_index >= nv) return {};
            }
        }

        if (in.remaining()) {
            return {};
        }
        return asset;
    } catch (const std::bad_expected_access<Error> &) {
        return {};
    }
}

Result<SkinnedLoadResult> load_skinned_cached_impl(
    const io::VirtualFileSystem& vfs,
    io::VirtualFileSystem* writable_vfs,
    std::string_view virtual_path,
    std::string_view cache_dir) {
    const auto start = std::chrono::steady_clock::now();
    const auto elapsed = [&] {
        return std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - start).count();
    };

    auto source = vfs.read_bytes(virtual_path);
    if (!source) {
        return std::unexpected(source.error());
    }

    std::string suffix{virtual_path.substr(virtual_path.size() > 4 ? virtual_path.size() - 4 : 0)};
    for (char& c : suffix) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const bool fbx = suffix == ".fbx";
    const bool enabled = !cache_dir.empty() && std::endian::native == std::endian::little &&
                         (fbx || is_glb_bytes(*source));
    const std::string cache_path = enabled
        ? std::format("{}/{:016x}.vxskin", cache_dir, fnv1a_64(virtual_path))
        : std::string{};
    const u64 source_hash = enabled ? fingerprint(*source) : 0;

    if (enabled && vfs.exists(cache_path)) {
        if (auto data = vfs.read_bytes(cache_path)) {
            if (auto decoded = decode_skinned_asset(*data, source_hash)) {
                return SkinnedLoadResult{
                    .asset = std::move(*decoded),
                    .load_ms = elapsed(),
                    .cache_bytes = data->size(),
                    .disk_hit = true,
                };
            }
        }
    }

    bool external = false;
    auto loaded = fbx ? decode_fbx_character(vfs, virtual_path, *source, external)
                      : load_gltf_skinned_asset(vfs, virtual_path);
    if (!loaded) {
        return std::unexpected(loaded.error());
    }

    SkinnedLoadResult result{
        .asset = std::move(*loaded),
        .load_ms = 0.0,
        .cache_bytes = 0,
        .disk_hit = false,
    };

    if (enabled && !external && writable_vfs != nullptr) {
        auto encoded = encode_skinned_asset(result.asset, source_hash);
        if (writable_vfs->write_bytes(cache_path, encoded)) {
            result.cache_bytes = encoded.size();
        } else {
            log::warn("[角色] 蒙皮缓存写入失败，仍可使用当前模型 {}", cache_path);
        }
    }
    result.load_ms = elapsed();
    return result;
}
} // namespace

Result<SkinnedLoadResult> load_gltf_skinned_asset_cached(
    io::VirtualFileSystem& vfs,
    std::string_view virtual_path,
    std::string_view cache_dir) {
    return load_skinned_cached_impl(vfs, &vfs, virtual_path, cache_dir);
}

Result<SkinnedLoadResult> load_gltf_skinned_asset_cached_readonly(
    const io::VirtualFileSystem& vfs,
    std::string_view virtual_path,
    std::string_view cache_dir) {
    return load_skinned_cached_impl(vfs, nullptr, virtual_path, cache_dir);
}

Result<LoadedGltfScene> AssetManager::load_gltf_scene(std::string_view virtual_path) {
    const auto start = std::chrono::steady_clock::now();
    const auto elapsed = [&] {
        return std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    const std::string cache_key{virtual_path};
    if (auto it = gltf_scene_cache_.find(cache_key); it != gltf_scene_cache_.end()) {
        auto loaded = it->second;
        loaded.memory_hit = true;
        loaded.disk_hit = false;
        loaded.load_ms = elapsed();
        return loaded;
    }
    LoadedGltfScene loaded{};
    auto source = vfs_->read_bytes(virtual_path);
    if (!source)
        return std::unexpected(source.error());
    // 缓存路径按源路径固定，避免每次编辑模型后留下旧版本。
    const bool enabled = !model_cache_dir_.empty() && std::endian::native == std::endian::little;
    const auto path = std::format("{}/{:016x}.vxmodel", model_cache_dir_, fnv1a_64(virtual_path));
    const auto hash = enabled ? fingerprint(*source) : 0;
    std::optional<PreparedModel> prepared;
    if (enabled && vfs_->exists(path)) {
        if (auto data = vfs_->read_bytes(path)) {
            prepared = decode_model(*data, hash);
            if (prepared) {
                loaded.disk_hit = true;
                loaded.cache_bytes = data->size();
                prepared->backing = std::move(*data);
            }
        }
    }
    if (!prepared) {
        auto scene = parse_gltf_scene(*vfs_, virtual_path, *source);
        if (!scene)
            return std::unexpected(scene.error());
        // 外链贴图和二进制缓冲可能独立变化，不能只按主文件判断有效性。
        const bool cacheable = enabled && scene->self_contained && scene->images.size() <= max_entries &&
                               scene->materials.size() <= max_entries && scene->submeshes.size() <= max_entries;
        prepared = prepare(std::move(*scene));
        if (cacheable) {
            auto data = encode_model(*prepared, hash);
            if (vfs_->write_bytes(path, data))
                loaded.cache_bytes = data.size();
            else
                log::warn("[glTF] 缓存写入失败，仍可使用当前模型 {}", path);
        }
    }
    const auto &sd = prepared->scene;
    loaded.bounds = sd.bounds;
    const auto count = prepared->maps.size();
    std::vector<TextureAssetHandle> base_tex_handles(count, TextureAssetHandle::invalid());
    std::vector<TextureAssetHandle> norm_tex_handles(count, TextureAssetHandle::invalid());
    std::vector<std::string> base_tex_keys(count), norm_tex_keys(count);
    for (usize i = 0; i < count; ++i) {
        const auto &map = prepared->maps[i];
        for (bool normal : {false, true}) {
            const std::span<const byte> pixels = loaded.disk_hit
                ? (normal ? map.cached_normal : map.cached_color)
                : std::span<const byte>{normal ? map.normal : map.color};
            if (pixels.empty())
                continue;
            auto &name = normal ? norm_tex_keys[i] : base_tex_keys[i];
            auto &handle = normal ? norm_tex_handles[i] : base_tex_handles[i];
            name = std::format("{}#img{}{}", virtual_path, i, normal ? "_n" : "");
            handle = find_texture(name);
            if (!handle.is_valid()) {
                auto tex = upload_texture(name, map.w, map.h, pixels,
                                          normal ? rhi::Format::R8G8B8A8_Unorm : rhi::Format::R8G8B8A8_Srgb,
                                          std::bit_width(std::max(map.w, map.h)));
                if (!tex)
                    return std::unexpected(tex.error());
                handle = *tex;
            }
            loaded.texture_bytes += pixels.size();
            ++loaded.texture_count;
        }
    }
    // 2. 上传每个子网格（按 <path>#sub<i> 缓存）
    loaded.parts.reserve(sd.submeshes.size());
    for (usize i = 0; i < sd.submeshes.size(); ++i) {
        const auto &sub = sd.submeshes[i];
        const std::string mkey = std::format("{}#sub{}", virtual_path, i);
        auto mh = get_or_create_mesh(mkey, sub.mesh);
        if (!mh) {
            return std::unexpected(mh.error());
        }

        LoadedGltfPart part{};
        part.name = sub.name;
        part.mesh = *mh;
        part.mesh_key = mkey;
        part.bounds = sub.mesh.bounds;

        if (sub.material_index >= 0 && static_cast<usize>(sub.material_index) < sd.materials.size()) {
            const auto &mat = sd.materials[static_cast<usize>(sub.material_index)];
            if (auto *mesh = meshes_.get(*mh)) {
                mesh->double_sided = mat.double_sided;
                mesh->alpha_mask = mat.alpha_mode == "MASK";
                mesh->alpha_cutoff = mat.alpha_cutoff;
                mesh->alpha_blend = mat.alpha_mode == "BLEND";
            }
            part.normal_scale = mat.normal_scale;
            part.base_color = mat.base_color_factor;
            part.metallic = mat.metallic_factor;
            part.roughness = mat.roughness_factor;
            part.emissive_strength = std::max({mat.emissive_factor.x, mat.emissive_factor.y, mat.emissive_factor.z});
            part.shading_model = mat.shading_model;
            if (mat.base_color_image >= 0 && static_cast<usize>(mat.base_color_image) < base_tex_handles.size()) {
                part.albedo_texture = base_tex_handles[static_cast<usize>(mat.base_color_image)];
                part.albedo_key = base_tex_keys[static_cast<usize>(mat.base_color_image)];
                if (auto *mesh = meshes_.get(*mh); mesh && mesh->double_sided && mesh->alpha_blend &&
                                                   prepared->maps[static_cast<usize>(mat.base_color_image)].layered)
                    mesh->layered_albedo = part.albedo_texture;
            }
            if (mat.normal_image >= 0 && static_cast<usize>(mat.normal_image) < norm_tex_handles.size()) {
                part.normal_texture = norm_tex_handles[static_cast<usize>(mat.normal_image)];
                part.normal_key = norm_tex_keys[static_cast<usize>(mat.normal_image)];
            }
        }

        loaded.total_vertices += static_cast<u32>(sub.mesh.vertices.size());
        loaded.total_triangles += static_cast<u32>(sub.mesh.indices.size() / 3u);
        loaded.parts.push_back(std::move(part));
    }

    loaded.mesh_bytes = static_cast<usize>(loaded.total_vertices) * sizeof(Vertex3D) +
                        static_cast<usize>(loaded.total_triangles) * 3 * sizeof(u32);
    loaded.load_ms = elapsed();
    gltf_scene_cache_.insert_or_assign(cache_key, loaded);
    return loaded;
}

} // namespace vx::engine
