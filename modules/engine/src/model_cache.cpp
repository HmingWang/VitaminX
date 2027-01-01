module vx.engine;

import std;
import vx.core;
import vx.containers;
import vx.math;
import vx.io;
import vx.rhi;

namespace vx::engine {
namespace {
// 本机派生缓存，只包含当前渲染路径使用的材质字段与贴图。布局或滤波算法变化时升级版本。
constexpr u32 cache_version = 3;
constexpr u32 cache_magic = 0x444d5856;
constexpr usize max_entries = 65536;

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
            m.shading_model = (smodel <= static_cast<u8>(SurfaceShadingModel::Eye))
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
} // namespace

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
