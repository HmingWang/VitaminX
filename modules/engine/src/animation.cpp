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

void sample_clip_locals(
    const Skeleton& skeleton,
    const AnimationClip& clip,
    f32 time_sec,
    std::vector<math::Transform>& out_locals) {
    const usize joint_count = std::min(skeleton.joints.size(), kMaxSkinJoints);
    out_locals.resize(joint_count);
    for (usize i = 0; i < joint_count; ++i) {
        out_locals[i] = skeleton.joints[i].rest_local;
    }
    const f32 t = clip.duration > 1e-5f ? std::fmod(std::max(0.0f, time_sec), clip.duration) : 0.0f;
    for (const auto& ch : clip.channels) {
        if (ch.joint_index >= joint_count) continue;
        auto& dst = out_locals[ch.joint_index];
        dst.position = sample_vec3(ch.pos_times, ch.positions, t, dst.position);
        dst.rotation = sample_quat(ch.rot_times, ch.rotations, t, dst.rotation);
        dst.scale = sample_vec3(ch.scale_times, ch.scales, t, dst.scale);
    }
}

void finalize_palette(
    const Skeleton& skeleton,
    const std::vector<math::Transform>& locals,
    std::array<math::Mat4, kMaxSkinJoints>& out_palette,
    std::array<math::Mat4, kMaxSkinJoints>* out_global_poses) {
    out_palette.fill(math::Mat4::identity());
    if (out_global_poses) {
        out_global_poses->fill(math::Mat4::identity());
    }
    const usize joint_count = std::min(locals.size(), kMaxSkinJoints);
    std::array<math::Mat4, kMaxSkinJoints> globals{};
    globals.fill(math::Mat4::identity());

    for (usize i = 0; i < joint_count; ++i) {
        const math::Mat4 lm = locals[i].to_mat4();
        const i32 p = skeleton.joints[i].parent_index;
        if (p >= 0 && static_cast<usize>(p) < i) {
            globals[i] = globals[static_cast<usize>(p)] * lm;
        } else {
            globals[i] = lm;
        }
        out_palette[i] = globals[i] * skeleton.joints[i].inverse_bind_matrix;
        if (out_global_poses) {
            (*out_global_poses)[i] = globals[i];
        }
    }
}

void collect_crossed_events(
    const AnimationClip& clip,
    f32 prev_t,
    f32 new_t,
    bool wrapped,
    std::vector<std::string>& out_events) {
    if (clip.events.empty()) return;
    for (const auto& ev : clip.events) {
        if (!wrapped) {
            if (ev.time_sec > prev_t && ev.time_sec <= new_t) {
                out_events.push_back(ev.name);
            }
        } else {
            if (ev.time_sec > prev_t || ev.time_sec <= new_t) {
                out_events.push_back(ev.name);
            }
        }
    }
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

void AnimationStateMachine::add_state(AnimationState state) {
    states.push_back(std::move(state));
    active = !states.empty();
}

void AnimationStateMachine::add_transition(AnimationTransition transition) {
    transitions.push_back(std::move(transition));
}

void AnimationStateMachine::set_bool(std::string_view name, bool value) {
    bool_params.insert_or_assign(std::string{name}, value);
}

bool AnimationStateMachine::get_bool(std::string_view name) const noexcept {
    if (auto it = bool_params.find(std::string{name}); it != bool_params.end()) {
        return it->second;
    }
    return false;
}

void AnimationStateMachine::fire_trigger(std::string_view name) {
    triggers.emplace(name);
}

const AnimationState* AnimationStateMachine::find_state(std::string_view name) const noexcept {
    for (const auto& s : states) {
        if (s.name == name) return &s;
    }
    return nullptr;
}

std::string_view AnimationStateMachine::current_state_name() const noexcept {
    if (states.empty() || current_state >= states.size()) return {};
    return states[current_state].name;
}

void AnimatorComponent::crossfade_to(usize target_clip, f32 duration_sec) {
    if (!asset || asset->clips.empty()) return;
    const usize clamped = std::min(target_clip, asset->clips.size() - 1u);
    if (clamped == clip_index && !blending) {
        return;
    }
    if (duration_sec <= 1e-4f) {
        clip_index = clamped;
        time_sec = 0.0f;
        blending = false;
        blend_elapsed = 0.0f;
        return;
    }
    prev_clip_index = clip_index;
    prev_time_sec = time_sec;
    clip_index = clamped;
    time_sec = 0.0f;
    blend_duration = duration_sec;
    blend_elapsed = 0.0f;
    blending = true;
}

std::optional<math::Mat4> AnimatorComponent::find_bone_pose(std::string_view bone_name) const noexcept {
    if (!asset) return std::nullopt;
    const usize count = std::min(asset->skeleton.joints.size(), kMaxSkinJoints);
    for (usize i = 0; i < count; ++i) {
        if (asset->skeleton.joints[i].name == bone_name) {
            return global_bone_poses[i];
        }
    }
    return std::nullopt;
}

void evaluate_animation(
    const Skeleton& skeleton,
    const AnimationClip& clip,
    f32 time_sec,
    std::array<math::Mat4, kMaxSkinJoints>& out_palette) {
    evaluate_animation_ex(skeleton, clip, time_sec, out_palette, nullptr);
}

void evaluate_animation_ex(
    const Skeleton& skeleton,
    const AnimationClip& clip,
    f32 time_sec,
    std::array<math::Mat4, kMaxSkinJoints>& out_palette,
    std::array<math::Mat4, kMaxSkinJoints>* out_global_poses) {
    const usize joint_count = std::min(skeleton.joints.size(), kMaxSkinJoints);
    if (joint_count == 0) {
        out_palette.fill(math::Mat4::identity());
        if (out_global_poses) out_global_poses->fill(math::Mat4::identity());
        return;
    }
    std::vector<math::Transform> locals;
    sample_clip_locals(skeleton, clip, time_sec, locals);
    finalize_palette(skeleton, locals, out_palette, out_global_poses);
}

void evaluate_blended_animation(
    const Skeleton& skeleton,
    const AnimationClip& clip_a,
    f32 time_a,
    const AnimationClip& clip_b,
    f32 time_b,
    f32 blend_weight,
    std::array<math::Mat4, kMaxSkinJoints>& out_palette,
    std::array<math::Mat4, kMaxSkinJoints>* out_global_poses) {
    const usize joint_count = std::min(skeleton.joints.size(), kMaxSkinJoints);
    if (joint_count == 0) {
        out_palette.fill(math::Mat4::identity());
        if (out_global_poses) out_global_poses->fill(math::Mat4::identity());
        return;
    }
    const f32 w = math::saturate(blend_weight);
    std::vector<math::Transform> locals_a, locals_b, blended(joint_count);
    sample_clip_locals(skeleton, clip_a, time_a, locals_a);
    sample_clip_locals(skeleton, clip_b, time_b, locals_b);
    for (usize i = 0; i < joint_count; ++i) {
        blended[i].position = math::lerp(locals_a[i].position, locals_b[i].position, w);
        blended[i].rotation = math::slerp(locals_a[i].rotation, locals_b[i].rotation, w);
        blended[i].scale = math::lerp(locals_a[i].scale, locals_b[i].scale, w);
    }
    finalize_palette(skeleton, blended, out_palette, out_global_poses);
}

void advance_animator(AnimatorComponent& anim, f32 dt) {
    anim.fired_events.clear();
    if (!anim.asset || anim.asset->clips.empty()) return;

    const auto& clips = anim.asset->clips;
    // 1. 驱动动画状态机转移
    if (anim.state_machine.active && !anim.state_machine.states.empty()) {
        auto& sm = anim.state_machine;
        sm.current_state = std::min(sm.current_state, sm.states.size() - 1u);
        const std::string_view cur_name = sm.states[sm.current_state].name;
        for (const auto& tr : sm.transitions) {
            if (!tr.from_state.empty() && tr.from_state != "*" && tr.from_state != cur_name) {
                continue;
            }
            bool matched = false;
            if (tr.is_trigger) {
                if (auto it = sm.triggers.find(tr.condition_param); it != sm.triggers.end()) {
                    matched = true;
                    sm.triggers.erase(it);
                }
            } else {
                if (auto it = sm.bool_params.find(tr.condition_param); it != sm.bool_params.end()) {
                    matched = (it->second == tr.expected_value);
                }
            }
            if (matched) {
                for (usize si = 0; si < sm.states.size(); ++si) {
                    if (sm.states[si].name == tr.to_state && si != sm.current_state) {
                        sm.current_state = si;
                        const auto& target = sm.states[si];
                        anim.speed = target.speed;
                        anim.looping = target.looping;
                        anim.crossfade_to(target.clip_index, tr.blend_duration);
                        break;
                    }
                }
                break;
            }
        }
    }

    anim.clip_index = std::min(anim.clip_index, clips.size() - 1u);
    const auto& clip = clips[anim.clip_index];
    const f32 prev_t = anim.time_sec;
    bool wrapped = false;

    if (anim.playing && dt > 0.0f) {
        anim.time_sec += dt * anim.speed;
        const f32 dur = std::max(clip.duration, 1e-4f);
        if (anim.looping && anim.time_sec >= dur) {
            anim.time_sec = std::fmod(anim.time_sec, dur);
            wrapped = true;
        } else if (!anim.looping && anim.time_sec > dur) {
            anim.time_sec = dur;
        }
        collect_crossed_events(clip, prev_t, anim.time_sec, wrapped, anim.fired_events);
        if (!anim.fired_events.empty()) {
            anim.last_event_name = anim.fired_events.back();
            anim.event_count += static_cast<u64>(anim.fired_events.size());
        }
    }

    // 2. 更新交叉淡入淡出混合
    if (anim.blending && anim.prev_clip_index < clips.size()) {
        const auto& prev_clip = clips[anim.prev_clip_index];
        if (anim.playing && dt > 0.0f && prev_clip.duration > 1e-4f) {
            anim.prev_time_sec = std::fmod(anim.prev_time_sec + dt * anim.speed, prev_clip.duration);
        }
        anim.blend_elapsed += std::max(dt, 0.0f);
        const f32 alpha = anim.blend_duration > 1e-4f
                              ? math::saturate(anim.blend_elapsed / anim.blend_duration)
                              : 1.0f;
        evaluate_blended_animation(
            anim.asset->skeleton,
            prev_clip, anim.prev_time_sec,
            clip, anim.time_sec,
            alpha,
            anim.bone_palette,
            &anim.global_bone_poses);
        if (alpha >= 1.0f) {
            anim.blending = false;
        }
    } else {
        evaluate_animation_ex(
            anim.asset->skeleton,
            clip, anim.time_sec,
            anim.bone_palette,
            &anim.global_bone_poses);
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
    if (!vb_res) return std::unexpected(vb_res.error());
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

    // 动作 0：优雅循环摆动 "Sway"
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
    sway.events = {{0.6f, "sway_apex"}, {1.8f, "sway_trough"}};

    // 动作 1：警戒快速摇摆 "AlertWave"
    AnimationClip alert{};
    alert.name = "AlertWave";
    alert.duration = 0.9f;
    AnimationChannel ach1{};
    ach1.joint_index = 1;
    ach1.rot_times = {0.0f, 0.225f, 0.45f, 0.675f, 0.9f};
    ach1.rotations = {
        math::Quat::from_euler_xyz({0.25f, 0.0f, 0.0f}),
        math::Quat::from_euler_xyz({0.0f, 0.0f, 0.58f}),
        math::Quat::from_euler_xyz({-0.25f, 0.0f, 0.0f}),
        math::Quat::from_euler_xyz({0.0f, 0.0f, -0.58f}),
        math::Quat::from_euler_xyz({0.25f, 0.0f, 0.0f}),
    };
    AnimationChannel ach2{};
    ach2.joint_index = 2;
    ach2.rot_times = {0.0f, 0.45f, 0.9f};
    ach2.rotations = {
        math::Quat::from_euler_xyz({0.45f, 0.0f, 0.0f}),
        math::Quat::from_euler_xyz({-0.45f, 1.57f, 0.35f}),
        math::Quat::from_euler_xyz({0.45f, 0.0f, 0.0f}),
    };
    alert.channels = {ach1, ach2};
    alert.events = {{0.45f, "alert_peak"}};

    asset.clips = {sway, alert};
    return asset;
}

Result<SkeletonAsset> load_gltf_skinned_asset(
    const io::VirtualFileSystem& vfs,
    std::string_view virtual_path) {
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
