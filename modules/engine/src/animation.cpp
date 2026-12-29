module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.rhi;

namespace vx::engine {

namespace {

math::Vec3 sample_vec3(
    std::span<const f32> times,
    std::span<const math::Vec3> vals,
    f32 t,
    math::Vec3 fallback) noexcept {
    if (times.empty() || vals.empty()) {
        return fallback;
    }
    const usize n = std::min(times.size(), vals.size());
    if (n == 1 || t <= times[0]) {
        return vals[0];
    }
    if (t >= times[n - 1]) {
        return vals[n - 1];
    }
    for (usize i = 0; i + 1 < n; ++i) {
        if (t >= times[i] && t <= times[i + 1]) {
            const f32 span = std::max(1e-6f, times[i + 1] - times[i]);
            const f32 alpha = math::saturate((t - times[i]) / span);
            return math::lerp(vals[i], vals[i + 1], alpha);
        }
    }
    return vals[n - 1];
}

math::Quat sample_quat(
    std::span<const f32> times,
    std::span<const math::Quat> vals,
    f32 t,
    math::Quat fallback) noexcept {
    if (times.empty() || vals.empty()) {
        return fallback;
    }
    const usize n = std::min(times.size(), vals.size());
    if (n == 1 || t <= times[0]) {
        return vals[0];
    }
    if (t >= times[n - 1]) {
        return vals[n - 1];
    }
    for (usize i = 0; i + 1 < n; ++i) {
        if (t >= times[i] && t <= times[i + 1]) {
            const f32 span = std::max(1e-6f, times[i + 1] - times[i]);
            const f32 alpha = math::saturate((t - times[i]) / span);
            return math::slerp(vals[i], vals[i + 1], alpha);
        }
    }
    return vals[n - 1];
}

void push_cylinder_segment(
    std::vector<SkinnedVertex3D>& verts,
    std::vector<u32>& indices,
    f32 y0,
    f32 y1,
    f32 r0,
    f32 r1,
    f32 j0,
    f32 j1,
    math::Color c0,
    math::Color c1,
    u32 segs = 12) {
    const auto base = static_cast<u32>(verts.size());
    for (u32 ring = 0; ring <= 1; ++ring) {
        const f32 y = ring == 0 ? y0 : y1;
        const f32 r = ring == 0 ? r0 : r1;
        const f32 v = ring == 0 ? 0.0f : 1.0f;
        const math::Color col = ring == 0 ? c0 : c1;
        const f32 w1 = ring == 0 ? 0.0f : 1.0f;
        const f32 w0 = 1.0f - w1;
        for (u32 s = 0; s <= segs; ++s) {
            const f32 u = static_cast<f32>(s) / static_cast<f32>(segs);
            const f32 ang = u * math::kTwoPi;
            const f32 cx = std::cos(ang);
            const f32 sz = std::sin(ang);
            verts.push_back(SkinnedVertex3D{
                .position = {cx * r, y, sz * r},
                .normal = {cx, 0.12f, sz},
                .color = col,
                .uv = {u, v},
                .joint_indices = {j0, j1, 0.0f, 0.0f},
                .joint_weights = {w0, w1, 0.0f, 0.0f},
            });
        }
    }
    const u32 stride = segs + 1u;
    for (u32 s = 0; s < segs; ++s) {
        const u32 i0 = base + s;
        const u32 i1 = i0 + 1u;
        const u32 i2 = i0 + stride;
        const u32 i3 = i2 + 1u;
        indices.push_back(i0);
        indices.push_back(i2);
        indices.push_back(i1);
        indices.push_back(i1);
        indices.push_back(i2);
        indices.push_back(i3);
    }
}

} // namespace

void evaluate_animation(
    const Skeleton& skeleton,
    const AnimationClip& clip,
    f32 time_sec,
    std::array<math::Mat4, kMaxSkinJoints>& out_palette) {
    out_palette.fill(math::Mat4::identity());
    const usize joint_count = std::min(skeleton.joints.size(), kMaxSkinJoints);
    if (joint_count == 0) {
        return;
    }

    const f32 t = clip.duration > 1e-5f ? std::fmod(std::max(0.0f, time_sec), clip.duration) : 0.0f;
    std::vector<math::Transform> locals(joint_count);
    for (usize i = 0; i < joint_count; ++i) {
        locals[i] = skeleton.joints[i].rest_local;
    }
    for (const auto& ch : clip.channels) {
        if (ch.joint_index >= joint_count) {
            continue;
        }
        auto& dst = locals[ch.joint_index];
        dst.position = sample_vec3(ch.pos_times, ch.positions, t, dst.position);
        dst.rotation = sample_quat(ch.rot_times, ch.rotations, t, dst.rotation);
        dst.scale = sample_vec3(ch.scale_times, ch.scales, t, dst.scale);
    }

    std::vector<math::Mat4> globals(joint_count, math::Mat4::identity());
    for (usize i = 0; i < joint_count; ++i) {
        const math::Mat4 lm = locals[i].to_mat4();
        const i32 p = skeleton.joints[i].parent_index;
        if (p >= 0 && static_cast<usize>(p) < i) {
            globals[i] = globals[static_cast<usize>(p)] * lm;
        } else {
            globals[i] = lm;
        }
        out_palette[i] = globals[i] * skeleton.joints[i].inverse_bind_matrix;
    }
}

Result<GpuSkinnedMesh> create_gpu_skinned_mesh(rhi::IDevice& device, const SkeletonAsset& asset) {
    if (asset.vertices.empty() || asset.indices.empty()) {
        return err(ErrorCode::InvalidArgument, "蒙皮网格顶点或索引为空");
    }
    auto vb_res = device.create_buffer({
        .size = asset.vertices.size() * sizeof(SkinnedVertex3D),
        .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Vertex},
        .memory = rhi::MemoryUsage::CpuToGpu,
        .debug_name = "skinned_vb",
    });
    if (!vb_res) {
        return std::unexpected(vb_res.error());
    }
    if (auto st = device.write_buffer(*vb_res, std::as_bytes(std::span{asset.vertices})); !st) {
        device.destroy_buffer(*vb_res);
        return std::unexpected(st.error());
    }
    auto ib_res = device.create_buffer({
        .size = asset.indices.size() * sizeof(u32),
        .usage = Flags<rhi::BufferUsage>{rhi::BufferUsage::Index},
        .memory = rhi::MemoryUsage::CpuToGpu,
        .debug_name = "skinned_ib",
    });
    if (!ib_res) {
        device.destroy_buffer(*vb_res);
        return std::unexpected(ib_res.error());
    }
    if (auto st = device.write_buffer(*ib_res, std::as_bytes(std::span{asset.indices})); !st) {
        device.destroy_buffer(*ib_res);
        device.destroy_buffer(*vb_res);
        return std::unexpected(st.error());
    }

    return GpuSkinnedMesh{
        .vertex_buffer = *vb_res,
        .index_buffer = *ib_res,
        .index_count = static_cast<u32>(asset.indices.size()),
        .bounds = asset.bounds,
    };
}

void destroy_gpu_skinned_mesh(rhi::IDevice& device, GpuSkinnedMesh& mesh) {
    if (mesh.index_buffer.is_valid()) {
        device.destroy_buffer(mesh.index_buffer);
        mesh.index_buffer = rhi::BufferHandle::invalid();
    }
    if (mesh.vertex_buffer.is_valid()) {
        device.destroy_buffer(mesh.vertex_buffer);
        mesh.vertex_buffer = rhi::BufferHandle::invalid();
    }
    mesh.index_count = 0;
}

SkeletonAsset make_demo_skinned_beacon() {
    SkeletonAsset asset{};
    // 3 节垂直骨骼链（底座 -> 中段 -> 顶部信标）
    Joint j0{};
    j0.name = "Root";
    j0.parent_index = -1;
    j0.rest_local.position = {0.0f, 0.0f, 0.0f};
    j0.inverse_bind_matrix = math::Mat4::identity();

    Joint j1{};
    j1.name = "Spine";
    j1.parent_index = 0;
    j1.rest_local.position = {0.0f, 0.9f, 0.0f};
    j1.inverse_bind_matrix = math::Mat4::translation({0.0f, -0.9f, 0.0f});

    Joint j2{};
    j2.name = "Crown";
    j2.parent_index = 1;
    j2.rest_local.position = {0.0f, 0.9f, 0.0f};
    j2.inverse_bind_matrix = math::Mat4::translation({0.0f, -1.8f, 0.0f});

    asset.skeleton.joints = {j0, j1, j2};

    push_cylinder_segment(
        asset.vertices, asset.indices, 0.0f, 0.9f, 0.34f, 0.24f, 0.0f, 1.0f,
        {0.24f, 0.42f, 0.72f, 1.0f}, {0.30f, 0.68f, 0.95f, 1.0f});
    push_cylinder_segment(
        asset.vertices, asset.indices, 0.9f, 1.8f, 0.24f, 0.16f, 1.0f, 2.0f,
        {0.30f, 0.68f, 0.95f, 1.0f}, {0.55f, 0.95f, 0.85f, 1.0f});
    push_cylinder_segment(
        asset.vertices, asset.indices, 1.8f, 2.5f, 0.16f, 0.04f, 2.0f, 2.0f,
        {0.55f, 0.95f, 0.85f, 1.0f}, {1.0f, 0.92f, 0.48f, 1.0f});

    asset.bounds = math::Aabb::empty();
    for (auto& v : asset.vertices) {
        v.normal = math::normalize_safe(v.normal, math::Vec3::up());
        asset.bounds.expand(v.position);
    }

    // 生成优雅的循环摆动动画片段
    AnimationClip sway{};
    sway.name = "Sway";
    sway.duration = 2.4f;
    AnimationChannel ch1{};
    ch1.joint_index = 1;
    ch1.rot_times = {0.0f, 0.6f, 1.2f, 1.8f, 2.4f};
    ch1.rotations = {
        math::Quat::from_euler_xyz({0.0f, 0.0f, 0.0f}),
        math::Quat::from_euler_xyz({0.0f, 0.0f, 0.32f}),
        math::Quat::from_euler_xyz({0.0f, 0.0f, 0.0f}),
        math::Quat::from_euler_xyz({0.0f, 0.0f, -0.32f}),
        math::Quat::from_euler_xyz({0.0f, 0.0f, 0.0f}),
    };
    AnimationChannel ch2{};
    ch2.joint_index = 2;
    ch2.rot_times = {0.0f, 0.6f, 1.2f, 1.8f, 2.4f};
    ch2.rotations = {
        math::Quat::from_euler_xyz({0.18f, 0.0f, 0.0f}),
        math::Quat::from_euler_xyz({0.0f, 0.4f, 0.42f}),
        math::Quat::from_euler_xyz({-0.18f, 0.8f, 0.0f}),
        math::Quat::from_euler_xyz({0.0f, 0.4f, -0.42f}),
        math::Quat::from_euler_xyz({0.18f, 0.0f, 0.0f}),
    };
    sway.channels = {ch1, ch2};
    asset.clips = {sway};
    return asset;
}

Result<SkeletonAsset> load_gltf_skinned_asset(
    const io::VirtualFileSystem& vfs,
    std::string_view virtual_path) {
    // 复用纯 C++ glTF 静态网格加载器，构建单根骨骼占位以便未来完整 glTF 蒙皮文件无缝升级
    auto mesh_res = load_gltf_mesh(vfs, virtual_path);
    if (!mesh_res) {
        return std::unexpected(mesh_res.error());
    }
    SkeletonAsset asset{};
    asset.vertices.reserve(mesh_res->vertices.size());
    for (const auto& v : mesh_res->vertices) {
        asset.vertices.push_back(SkinnedVertex3D{
            .position = v.position,
            .normal = v.normal,
            .color = v.color,
            .uv = v.uv,
            .joint_indices = {0.0f, 0.0f, 0.0f, 0.0f},
            .joint_weights = {1.0f, 0.0f, 0.0f, 0.0f},
        });
    }
    asset.indices = mesh_res->indices;
    asset.bounds = mesh_res->bounds;
    Joint root{};
    root.name = "Root";
    asset.skeleton.joints.push_back(root);
    AnimationClip bind{};
    bind.name = "Bind";
    bind.duration = 1.0f;
    asset.clips.push_back(bind);
    return asset;
}

} // namespace vx::engine
