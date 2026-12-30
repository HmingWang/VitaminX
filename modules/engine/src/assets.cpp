module vx.engine;

import std;
import vx.core;
import vx.containers;
import vx.text;
import vx.math;
import vx.io;
import vx.rhi;

namespace vx::engine {

namespace {

math::Color shade_color(math::Color base, f32 factor) noexcept {
    return {
        math::saturate(base.r * factor),
        math::saturate(base.g * factor),
        math::saturate(base.b * factor),
        base.a,
    };
}

void push_face(
    MeshData& mesh,
    const math::Vec3& p0,
    const math::Vec3& p1,
    const math::Vec3& p2,
    const math::Vec3& p3,
    const math::Vec3& normal,
    const math::Color& color) {
    const auto base = static_cast<u32>(mesh.vertices.size());
    mesh.vertices.push_back({p0, normal, color, {0.0f, 1.0f}});
    mesh.vertices.push_back({p1, normal, color, {1.0f, 1.0f}});
    mesh.vertices.push_back({p2, normal, color, {1.0f, 0.0f}});
    mesh.vertices.push_back({p3, normal, color, {0.0f, 0.0f}});
    mesh.indices.push_back(base + 0);
    mesh.indices.push_back(base + 1);
    mesh.indices.push_back(base + 2);
    mesh.indices.push_back(base + 0);
    mesh.indices.push_back(base + 2);
    mesh.indices.push_back(base + 3);
}

void push_tri(
    MeshData& mesh,
    const math::Vec3& p0,
    const math::Vec3& p1,
    const math::Vec3& p2,
    const math::Color& color) {
    const math::Vec3 normal = math::normalize_safe(
        math::cross(p1 - p0, p2 - p0), math::Vec3::up());
    const auto base = static_cast<u32>(mesh.vertices.size());
    mesh.vertices.push_back({p0, normal, color, {0.0f, 1.0f}});
    mesh.vertices.push_back({p1, normal, color, {1.0f, 1.0f}});
    mesh.vertices.push_back({p2, normal, color, {0.5f, 0.0f}});
    mesh.indices.push_back(base + 0);
    mesh.indices.push_back(base + 1);
    mesh.indices.push_back(base + 2);
}

} // namespace

void MeshData::recompute_bounds() noexcept {
    bounds = math::Aabb::empty();
    for (const auto& v : vertices) {
        bounds.expand(v.position);
    }
}

MeshData make_quad(f32 width, f32 height, math::Color color) {
    const f32 hw = width * 0.5f;
    const f32 hh = height * 0.5f;
    MeshData mesh{};
    mesh.vertices.reserve(4);
    mesh.indices.reserve(6);
    // 位于 XZ 平面、朝上（+Y）的 CCW 四边形
    push_face(
        mesh,
        {-hw, 0.0f,  hh},
        { hw, 0.0f,  hh},
        { hw, 0.0f, -hh},
        {-hw, 0.0f, -hh},
        math::Vec3::up(),
        color);
    mesh.recompute_bounds();
    return mesh;
}

MeshData make_water_grid(f32 width, f32 depth, u32 seg_x, u32 seg_z, math::Color color) {
    const u32 sx = std::max<u32>(1u, seg_x);
    const u32 sz = std::max<u32>(1u, seg_z);
    const f32 hw = width * 0.5f;
    const f32 hd = depth * 0.5f;
    const u32 stride = sx + 1u;

    MeshData mesh{};
    mesh.vertices.reserve(static_cast<usize>(stride) * static_cast<usize>(sz + 1u));
    mesh.indices.reserve(static_cast<usize>(sx) * static_cast<usize>(sz) * 6u);

    for (u32 gz = 0; gz <= sz; ++gz) {
        const f32 v = static_cast<f32>(gz) / static_cast<f32>(sz);
        const f32 z = -hd + v * depth;
        for (u32 gx = 0; gx <= sx; ++gx) {
            const f32 u = static_cast<f32>(gx) / static_cast<f32>(sx);
            const f32 x = -hw + u * width;
            mesh.vertices.push_back(Vertex3D{
                .position = {x, 0.0f, z},
                .normal = math::Vec3::up(),
                .color = color,
                .uv = {u, v},
            });
        }
    }

    for (u32 gz = 0; gz < sz; ++gz) {
        for (u32 gx = 0; gx < sx; ++gx) {
            const u32 i00 = gz * stride + gx;
            const u32 i10 = i00 + 1u;
            const u32 i01 = i00 + stride;
            const u32 i11 = i01 + 1u;
            // CCW 正面法线朝 +Y
            mesh.indices.push_back(i00);
            mesh.indices.push_back(i01);
            mesh.indices.push_back(i10);
            mesh.indices.push_back(i10);
            mesh.indices.push_back(i01);
            mesh.indices.push_back(i11);
        }
    }

    mesh.recompute_bounds();
    return mesh;
}

MeshData make_cube(f32 size, math::Color color) {
    const f32 h = size * 0.5f;
    MeshData mesh{};
    mesh.vertices.reserve(24);
    mesh.indices.reserve(36);

    push_face(mesh, {-h, -h,  h}, { h, -h,  h}, { h,  h,  h}, {-h,  h,  h}, { 0,  0,  1}, shade_color(color, 1.00f));
    push_face(mesh, { h, -h, -h}, {-h, -h, -h}, {-h,  h, -h}, { h,  h, -h}, { 0,  0, -1}, shade_color(color, 0.78f));
    push_face(mesh, { h, -h,  h}, { h, -h, -h}, { h,  h, -h}, { h,  h,  h}, { 1,  0,  0}, shade_color(color, 0.90f));
    push_face(mesh, {-h, -h, -h}, {-h, -h,  h}, {-h,  h,  h}, {-h,  h, -h}, {-1,  0,  0}, shade_color(color, 0.72f));
    push_face(mesh, {-h,  h,  h}, { h,  h,  h}, { h,  h, -h}, {-h,  h, -h}, { 0,  1,  0}, shade_color(color, 1.00f));
    push_face(mesh, {-h, -h, -h}, { h, -h, -h}, { h, -h,  h}, {-h, -h,  h}, { 0, -1,  0}, shade_color(color, 0.60f));

    mesh.recompute_bounds();
    return mesh;
}

MeshData make_pyramid(f32 base_size, f32 height, math::Color color) {
    const f32 h = base_size * 0.5f;
    const math::Vec3 apex{0.0f, height, 0.0f};
    const math::Vec3 fl{-h, 0.0f,  h};
    const math::Vec3 fr{ h, 0.0f,  h};
    const math::Vec3 br{ h, 0.0f, -h};
    const math::Vec3 bl{-h, 0.0f, -h};

    MeshData mesh{};
    mesh.vertices.reserve(16);
    mesh.indices.reserve(18);

    push_tri(mesh, fl, fr, apex, shade_color(color, 1.00f));
    push_tri(mesh, fr, br, apex, shade_color(color, 0.88f));
    push_tri(mesh, br, bl, apex, shade_color(color, 0.75f));
    push_tri(mesh, bl, fl, apex, shade_color(color, 0.82f));
    push_face(mesh, bl, br, fr, fl, math::Vec3::down(), shade_color(color, 0.55f));

    mesh.recompute_bounds();
    return mesh;
}

MeshData make_uv_sphere(f32 radius, u32 segments, u32 rings, math::Color color) {
    const u32 seg = std::max<u32>(segments, 3u);
    const u32 rng = std::max<u32>(rings, 2u);

    MeshData mesh{};
    mesh.vertices.reserve(static_cast<usize>(rng + 1) * static_cast<usize>(seg + 1));
    mesh.indices.reserve(static_cast<usize>(rng) * static_cast<usize>(seg) * 6u);

    for (u32 r = 0; r <= rng; ++r) {
        const f32 v = static_cast<f32>(r) / static_cast<f32>(rng);
        const f32 phi = v * math::kPi;
        const f32 sin_phi = std::sin(phi);
        const f32 cos_phi = std::cos(phi);

        for (u32 s = 0; s <= seg; ++s) {
            const f32 u = static_cast<f32>(s) / static_cast<f32>(seg);
            const f32 theta = u * math::kTwoPi;
            const math::Vec3 normal{
                sin_phi * std::cos(theta),
                cos_phi,
                sin_phi * std::sin(theta),
            };
            const f32 shade = 0.65f + 0.35f * (normal.y * 0.5f + 0.5f);
            mesh.vertices.push_back({normal * radius, normal, shade_color(color, shade), {u, v}});
        }
    }

    const u32 stride = seg + 1;
    for (u32 r = 0; r < rng; ++r) {
        for (u32 s = 0; s < seg; ++s) {
            const u32 i0 = r * stride + s;
            const u32 i1 = i0 + 1;
            const u32 i2 = i0 + stride;
            const u32 i3 = i2 + 1;

            mesh.indices.push_back(i0);
            mesh.indices.push_back(i1);
            mesh.indices.push_back(i2);

            mesh.indices.push_back(i1);
            mesh.indices.push_back(i3);
            mesh.indices.push_back(i2);
        }
    }

    mesh.recompute_bounds();
    return mesh;
}

AssetManager::AssetManager(rhi::IDevice& device, io::VirtualFileSystem& vfs) noexcept
    : device_(&device), vfs_(&vfs) {}

AssetManager::~AssetManager() {
    clear();
}

Result<MeshHandle> AssetManager::create_mesh(std::string name, const MeshData& data, bool grass_instances) {
    if (data.vertices.empty() || data.indices.empty()) {
        return err(ErrorCode::InvalidArgument, "网格顶点或索引数组不能为空");
    }

    const auto vb_bytes = std::as_bytes(std::span{data.vertices});
    const auto ib_bytes = std::as_bytes(std::span{data.indices});

    auto vb = device_->create_buffer({
        .size = vb_bytes.size(),
        .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Vertex},
        .memory = rhi::MemoryUsage::CpuToGpu,
        .debug_name = name + "_vb",
    });
    if (!vb) {
        return std::unexpected(vb.error());
    }
    if (auto st = device_->write_buffer(*vb, vb_bytes, 0); !st) {
        device_->destroy_buffer(*vb);
        return std::unexpected(st.error());
    }

    auto ib = device_->create_buffer({
        .size = ib_bytes.size(),
        .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Index},
        .memory = rhi::MemoryUsage::CpuToGpu,
        .debug_name = name + "_ib",
    });
    if (!ib) {
        device_->destroy_buffer(*vb);
        return std::unexpected(ib.error());
    }
    if (auto st = device_->write_buffer(*ib, ib_bytes, 0); !st) {
        device_->destroy_buffer(*ib);
        device_->destroy_buffer(*vb);
        return std::unexpected(st.error());
    }

    math::Aabb bounds = data.bounds;
    if (!bounds.is_valid()) {
        bounds = math::Aabb::empty();
        for (const auto& v : data.vertices) {
            bounds.expand(v.position);
        }
    }

    GpuMesh gpu{};
    gpu.name = name;
    gpu.vertex_buffer = *vb;
    gpu.index_buffer = *ib;
    gpu.vertex_count = static_cast<u32>(data.vertices.size());
    gpu.index_count = static_cast<u32>(data.indices.size());
    gpu.bounds = bounds;
    gpu.grass_instances = grass_instances;

    const MeshHandle handle = meshes_.emplace(std::move(gpu));
    if (!name.empty()) {
        mesh_names_.insert_or_assign(std::move(name), handle);
    }
    return handle;
}

Result<MeshHandle> AssetManager::get_or_create_mesh(std::string name, const MeshData& data) {
    if (const MeshHandle existing = find_mesh(name); existing.is_valid()) {
        return existing;
    }
    return create_mesh(std::move(name), data);
}

Result<MeshHandle> AssetManager::load_gltf_mesh(std::string_view virtual_path) {
    if (const MeshHandle existing = find_mesh(virtual_path); existing.is_valid()) {
        return existing;
    }
    auto data_res = vx::engine::load_gltf_mesh(*vfs_, virtual_path);
    if (!data_res) {
        return std::unexpected(data_res.error());
    }
    return create_mesh(std::string{virtual_path}, *data_res);
}

Result<LoadedGltfScene> AssetManager::load_gltf_scene(std::string_view virtual_path) {
    const std::string cache_key{virtual_path};
    if (auto it = gltf_scene_cache_.find(cache_key); it != gltf_scene_cache_.end()) {
        return it->second;
    }

    auto scene_data_res = vx::engine::load_gltf_scene(*vfs_, virtual_path);
    if (!scene_data_res) {
        return std::unexpected(scene_data_res.error());
    }
    const auto& sd = *scene_data_res;

    LoadedGltfScene loaded{};
    loaded.bounds = sd.bounds;

    // 1. 按索引上传已解码的内嵌/外链贴图（按 <path>#img<i> 缓存，复用同一 GPU 纹理）
    std::vector<TextureAssetHandle> base_tex_handles(sd.images.size(), TextureAssetHandle::invalid());
    std::vector<std::string> base_tex_keys(sd.images.size());
    std::vector<TextureAssetHandle> norm_tex_handles(sd.images.size(), TextureAssetHandle::invalid());
    std::vector<std::string> norm_tex_keys(sd.images.size());

    std::unordered_set<i32> albedo_img_set;
    std::unordered_set<i32> normal_img_set;
    for (const auto& mat : sd.materials) {
        if (mat.base_color_image >= 0) albedo_img_set.insert(mat.base_color_image);
        if (mat.normal_image >= 0) normal_img_set.insert(mat.normal_image);
    }

    for (usize i = 0; i < sd.images.size(); ++i) {
        if (!sd.images[i].is_valid()) {
            continue;
        }
        const i32 ii = static_cast<i32>(i);
        if (albedo_img_set.contains(ii)) {
            const std::string tkey = std::format("{}#img{}", virtual_path, i);
            auto th = get_or_create_texture(
                tkey, sd.images[i].width, sd.images[i].height, sd.images[i].as_bytes(),
                rhi::Format::R8G8B8A8_Srgb);
            if (th) {
                base_tex_handles[i] = *th;
                base_tex_keys[i] = tkey;
                ++loaded.texture_count;
            }
        }
        if (normal_img_set.contains(ii)) {
            const std::string nkey = std::format("{}#img{}_n", virtual_path, i);
            auto nh = get_or_create_texture(
                nkey, sd.images[i].width, sd.images[i].height, sd.images[i].as_bytes(),
                rhi::Format::R8G8B8A8_Unorm);
            if (nh) {
                norm_tex_handles[i] = *nh;
                norm_tex_keys[i] = nkey;
                ++loaded.texture_count;
            }
        }
    }

    // 2. 上传每个子网格（按 <path>#sub<i> 缓存）
    loaded.parts.reserve(sd.submeshes.size());
    for (usize i = 0; i < sd.submeshes.size(); ++i) {
        const auto& sub = sd.submeshes[i];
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
            const auto& mat = sd.materials[static_cast<usize>(sub.material_index)];
            part.base_color = mat.base_color_factor;
            part.metallic = mat.metallic_factor;
            part.roughness = mat.roughness_factor;
            part.emissive_strength = std::max({mat.emissive_factor.x, mat.emissive_factor.y, mat.emissive_factor.z});
            if (mat.base_color_image >= 0 && static_cast<usize>(mat.base_color_image) < base_tex_handles.size()) {
                part.albedo_texture = base_tex_handles[static_cast<usize>(mat.base_color_image)];
                part.albedo_key = base_tex_keys[static_cast<usize>(mat.base_color_image)];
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

    gltf_scene_cache_.insert_or_assign(cache_key, loaded);
    return loaded;
}

Result<MeshHandle> AssetManager::reload_gltf_mesh(std::string_view virtual_path) {
    const MeshHandle existing = find_mesh(virtual_path);
    if (!existing.is_valid()) {
        return load_gltf_mesh(virtual_path);
    }
    GpuMesh* gpu = meshes_.get(existing);
    if (!gpu) {
        return load_gltf_mesh(virtual_path);
    }

    auto data_res = vx::engine::load_gltf_mesh(*vfs_, virtual_path);
    if (!data_res) {
        return std::unexpected(data_res.error());
    }
    if (data_res->vertices.empty() || data_res->indices.empty()) {
        return err(ErrorCode::InvalidArgument, "重载 glTF 网格的顶点或索引数组不能为空");
    }

    const auto vb_bytes = std::as_bytes(std::span{data_res->vertices});
    const auto ib_bytes = std::as_bytes(std::span{data_res->indices});
    const std::string name_str{virtual_path};

    auto vb = device_->create_buffer({
        .size = vb_bytes.size(),
        .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Vertex},
        .memory = rhi::MemoryUsage::CpuToGpu,
        .debug_name = name_str + "_vb",
    });
    if (!vb) {
        return std::unexpected(vb.error());
    }
    if (auto st = device_->write_buffer(*vb, vb_bytes, 0); !st) {
        device_->destroy_buffer(*vb);
        return std::unexpected(st.error());
    }

    auto ib = device_->create_buffer({
        .size = ib_bytes.size(),
        .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Index},
        .memory = rhi::MemoryUsage::CpuToGpu,
        .debug_name = name_str + "_ib",
    });
    if (!ib) {
        device_->destroy_buffer(*vb);
        return std::unexpected(ib.error());
    }
    if (auto st = device_->write_buffer(*ib, ib_bytes, 0); !st) {
        device_->destroy_buffer(*ib);
        device_->destroy_buffer(*vb);
        return std::unexpected(st.error());
    }

    math::Aabb bounds = data_res->bounds;
    if (!bounds.is_valid()) {
        bounds = math::Aabb::empty();
        for (const auto& v : data_res->vertices) {
            bounds.expand(v.position);
        }
    }

    device_->wait_idle();
    if (gpu->index_buffer.is_valid()) {
        device_->destroy_buffer(gpu->index_buffer);
    }
    if (gpu->vertex_buffer.is_valid()) {
        device_->destroy_buffer(gpu->vertex_buffer);
    }
    gpu->vertex_buffer = *vb;
    gpu->index_buffer = *ib;
    gpu->vertex_count = static_cast<u32>(data_res->vertices.size());
    gpu->index_count = static_cast<u32>(data_res->indices.size());
    gpu->bounds = bounds;
    return existing;
}

const GpuMesh* AssetManager::get_mesh(MeshHandle handle) const noexcept {
    return meshes_.get(handle);
}

MeshHandle AssetManager::find_mesh(std::string_view name) const noexcept {
    if (const auto it = mesh_names_.find(std::string{name}); it != mesh_names_.end()) {
        return it->second;
    }
    return MeshHandle::invalid();
}

bool AssetManager::destroy_mesh(MeshHandle handle) {
    const GpuMesh* mesh = meshes_.get(handle);
    if (!mesh) {
        return false;
    }
    if (!mesh->name.empty()) {
        if (auto it = mesh_names_.find(mesh->name); it != mesh_names_.end() && it->second == handle) {
            mesh_names_.erase(it);
        }
    }
    if (mesh->index_buffer.is_valid()) {
        device_->destroy_buffer(mesh->index_buffer);
    }
    if (mesh->vertex_buffer.is_valid()) {
        device_->destroy_buffer(mesh->vertex_buffer);
    }
    return meshes_.erase(handle);
}

Result<TextureAssetHandle> AssetManager::create_texture(
    std::string name,
    u32 width,
    u32 height,
    std::span<const byte> rgba_pixels,
    rhi::Format format) {
    auto tex_res = device_->create_texture({
        .width = width,
        .height = height,
        .mip_levels = 1,
        .format = format,
        .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::Sampled},
        .debug_name = name,
    });
    if (!tex_res) {
        return std::unexpected(tex_res.error());
    }
    if (auto st = device_->write_texture(*tex_res, rgba_pixels); !st) {
        device_->destroy_texture(*tex_res);
        return std::unexpected(st.error());
    }

    GpuTexture gpu{};
    gpu.name = name;
    gpu.texture = *tex_res;
    gpu.width = width;
    gpu.height = height;

    const TextureAssetHandle handle = textures_.emplace(std::move(gpu));
    if (!name.empty()) {
        texture_names_.insert_or_assign(std::move(name), handle);
    }
    return handle;
}

Result<TextureAssetHandle> AssetManager::get_or_create_texture(
    std::string name,
    u32 width,
    u32 height,
    std::span<const byte> rgba_pixels,
    rhi::Format format) {
    if (const TextureAssetHandle existing = find_texture(name); existing.is_valid()) {
        return existing;
    }
    return create_texture(std::move(name), width, height, rgba_pixels, format);
}

Result<TextureAssetHandle> AssetManager::load_texture(std::string_view virtual_path) {
    if (const TextureAssetHandle existing = find_texture(virtual_path); existing.is_valid()) {
        return existing;
    }
    auto bytes_res = vfs_->read_bytes(virtual_path);
    if (!bytes_res) {
        return std::unexpected(bytes_res.error());
    }

    const std::string lower = text::to_lower_ascii(virtual_path);
    Result<ImageData> img_res = err(ErrorCode::Unsupported, "不支持的纹理格式");
    if (lower.ends_with(".tga")) {
        img_res = decode_tga(*bytes_res);
    } else if (lower.ends_with(".bmp")) {
        img_res = decode_bmp(*bytes_res);
    } else if (lower.ends_with(".png")) {
        img_res = decode_png(*bytes_res);
    } else {
        return err(ErrorCode::Unsupported,
                   std::format("暂不支持该纹理扩展名（当前支持 .tga / .bmp / .png）: {}", virtual_path));
    }
    if (!img_res) {
        return std::unexpected(img_res.error());
    }
    return create_texture(
        std::string{virtual_path},
        img_res->width,
        img_res->height,
        img_res->as_bytes(),
        rhi::Format::R8G8B8A8_Srgb);
}

Result<TextureAssetHandle> AssetManager::reload_texture(std::string_view virtual_path) {
    const TextureAssetHandle existing = find_texture(virtual_path);
    if (!existing.is_valid()) {
        return load_texture(virtual_path);
    }
    GpuTexture* gpu = textures_.get(existing);
    if (!gpu) {
        return load_texture(virtual_path);
    }

    auto bytes_res = vfs_->read_bytes(virtual_path);
    if (!bytes_res) {
        return std::unexpected(bytes_res.error());
    }
    const std::string lower = text::to_lower_ascii(virtual_path);
    Result<ImageData> img_res = err(ErrorCode::Unsupported, "不支持的纹理格式");
    if (lower.ends_with(".tga")) {
        img_res = decode_tga(*bytes_res);
    } else if (lower.ends_with(".bmp")) {
        img_res = decode_bmp(*bytes_res);
    } else if (lower.ends_with(".png")) {
        img_res = decode_png(*bytes_res);
    } else {
        return err(ErrorCode::Unsupported,
                   std::format("暂不支持该纹理扩展名（当前支持 .tga / .bmp / .png）: {}", virtual_path));
    }
    if (!img_res) {
        return std::unexpected(img_res.error());
    }

    device_->wait_idle();
    if (gpu->width == img_res->width && gpu->height == img_res->height && gpu->texture.is_valid()) {
        if (auto st = device_->write_texture(gpu->texture, img_res->as_bytes()); !st) {
            return std::unexpected(st.error());
        }
        return existing;
    }

    auto new_tex = device_->create_texture({
        .width = img_res->width,
        .height = img_res->height,
        .mip_levels = 1,
        .format = rhi::Format::R8G8B8A8_Srgb,
        .usage = Flags<rhi::TextureUsage>{rhi::TextureUsage::Sampled},
        .debug_name = std::string{virtual_path},
    });
    if (!new_tex) {
        return std::unexpected(new_tex.error());
    }
    if (auto st = device_->write_texture(*new_tex, img_res->as_bytes()); !st) {
        device_->destroy_texture(*new_tex);
        return std::unexpected(st.error());
    }
    if (gpu->texture.is_valid()) {
        device_->destroy_texture(gpu->texture);
    }
    gpu->texture = *new_tex;
    gpu->width = img_res->width;
    gpu->height = img_res->height;
    return existing;
}

const GpuTexture* AssetManager::get_texture(TextureAssetHandle handle) const noexcept {
    return textures_.get(handle);
}

TextureAssetHandle AssetManager::find_texture(std::string_view name) const noexcept {
    if (const auto it = texture_names_.find(std::string{name}); it != texture_names_.end()) {
        return it->second;
    }
    return TextureAssetHandle::invalid();
}

bool AssetManager::destroy_texture(TextureAssetHandle handle) {
    const GpuTexture* tex = textures_.get(handle);
    if (!tex) {
        return false;
    }
    if (!tex->name.empty()) {
        if (auto it = texture_names_.find(tex->name); it != texture_names_.end() && it->second == handle) {
            texture_names_.erase(it);
        }
    }
    if (tex->texture.is_valid()) {
        device_->destroy_texture(tex->texture);
    }
    if (white_texture_ == handle) {
        white_texture_ = TextureAssetHandle::invalid();
    }
    if (flat_normal_texture_ == handle) {
        flat_normal_texture_ = TextureAssetHandle::invalid();
    }
    return textures_.erase(handle);
}

Result<rhi::SamplerHandle> AssetManager::default_sampler() {
    if (default_sampler_.is_valid()) {
        return default_sampler_;
    }
    auto res = device_->create_sampler({
        .min_filter = rhi::FilterMode::Linear,
        .mag_filter = rhi::FilterMode::Linear,
        .address_u = rhi::AddressMode::Repeat,
        .address_v = rhi::AddressMode::Repeat,
        .address_w = rhi::AddressMode::Repeat,
        .debug_name = "engine_default_sampler",
    });
    if (!res) {
        return std::unexpected(res.error());
    }
    default_sampler_ = *res;
    return default_sampler_;
}

Result<rhi::SamplerHandle> AssetManager::nearest_sampler() {
    if (nearest_sampler_.is_valid()) {
        return nearest_sampler_;
    }
    auto res = device_->create_sampler({
        .min_filter = rhi::FilterMode::Nearest,
        .mag_filter = rhi::FilterMode::Nearest,
        .address_u = rhi::AddressMode::ClampToEdge,
        .address_v = rhi::AddressMode::ClampToEdge,
        .address_w = rhi::AddressMode::ClampToEdge,
        .debug_name = "engine_nearest_sampler",
    });
    if (!res) {
        return std::unexpected(res.error());
    }
    nearest_sampler_ = *res;
    return nearest_sampler_;
}

Result<TextureAssetHandle> AssetManager::white_texture() {
    if (white_texture_.is_valid() && textures_.contains(white_texture_)) {
        return white_texture_;
    }
    const auto img = make_solid_image(1, 1, math::Color::white());
    auto res = create_texture("__engine_white_1x1__", img.width, img.height, img.as_bytes());
    if (!res) {
        return std::unexpected(res.error());
    }
    white_texture_ = *res;
    return white_texture_;
}

Result<TextureAssetHandle> AssetManager::flat_normal_texture() {
    if (flat_normal_texture_.is_valid() && textures_.contains(flat_normal_texture_)) {
        return flat_normal_texture_;
    }
    const auto img = make_flat_normal_image(1, 1);
    auto res = create_texture(
        "__engine_flat_normal_1x1__",
        img.width,
        img.height,
        img.as_bytes(),
        rhi::Format::R8G8B8A8_Unorm);
    if (!res) {
        return std::unexpected(res.error());
    }
    flat_normal_texture_ = *res;
    return flat_normal_texture_;
}

Result<std::vector<u32>> AssetManager::load_spirv_words(std::string_view virtual_path) const {
    auto bytes_res = vfs_->read_bytes(virtual_path);
    if (!bytes_res) {
        return std::unexpected(bytes_res.error());
    }
    const auto& bytes = *bytes_res;
    if (bytes.empty() || (bytes.size() % sizeof(u32)) != 0) {
        return err(ErrorCode::InvalidArgument,
                   std::format("SPIR-V 字节长度无效（必须为 4 的倍数且非空）: {}", virtual_path));
    }
    std::vector<u32> words(bytes.size() / sizeof(u32));
    std::memcpy(words.data(), bytes.data(), bytes.size());
    return words;
}

Result<rhi::ShaderHandle> AssetManager::load_shader(
    std::string_view virtual_path,
    rhi::ShaderStage stage,
    std::string_view entry_point) {
    const std::string key = std::format("{}|{}|{}", virtual_path, static_cast<u32>(stage), entry_point);
    if (const auto it = shader_cache_.find(key); it != shader_cache_.end()) {
        return it->second;
    }

    auto words_res = load_spirv_words(virtual_path);
    if (!words_res) {
        return std::unexpected(words_res.error());
    }
    auto handle_res = device_->create_shader({
        .stage = stage,
        .spirv_code = *words_res,
        .entry_point = std::string{entry_point},
        .debug_name = std::string{virtual_path},
    });
    if (!handle_res) {
        return std::unexpected(handle_res.error());
    }
    shader_cache_.emplace(key, *handle_res);
    return *handle_res;
}

void AssetManager::clear() {
    if (!device_) {
        return;
    }
    meshes_.for_each([this](MeshHandle, GpuMesh& mesh) {
        if (mesh.index_buffer.is_valid()) {
            device_->destroy_buffer(mesh.index_buffer);
        }
        if (mesh.vertex_buffer.is_valid()) {
            device_->destroy_buffer(mesh.vertex_buffer);
        }
    });
    meshes_.clear();
    mesh_names_.clear();
    gltf_scene_cache_.clear();

    textures_.for_each([this](TextureAssetHandle, GpuTexture& tex) {
        if (tex.texture.is_valid()) {
            device_->destroy_texture(tex.texture);
        }
    });
    textures_.clear();
    texture_names_.clear();
    white_texture_ = TextureAssetHandle::invalid();
    flat_normal_texture_ = TextureAssetHandle::invalid();

    if (default_sampler_.is_valid()) {
        device_->destroy_sampler(default_sampler_);
        default_sampler_ = rhi::SamplerHandle::invalid();
    }
    if (nearest_sampler_.is_valid()) {
        device_->destroy_sampler(nearest_sampler_);
        nearest_sampler_ = rhi::SamplerHandle::invalid();
    }

    for (const auto& [key, shader] : shader_cache_) {
        (void)key;
        if (shader.is_valid()) {
            device_->destroy_shader(shader);
        }
    }
    shader_cache_.clear();
}

} // namespace vx::engine
