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
    const auto it = std::upper_bound(times.begin(), times.begin() + static_cast<std::ptrdiff_t>(n), t);
    const usize idx1 = static_cast<usize>(it - times.begin());
    const usize idx0 = idx1 > 0 ? idx1 - 1u : 0u;
    const f32 span = std::max(1e-6f, times[idx1] - times[idx0]);
    const f32 alpha = math::saturate((t - times[idx0]) / span);
    return math::lerp(vals[idx0], vals[idx1], alpha);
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
        return vals[0].normalize();
    }
    if (t >= times[n - 1]) {
        return vals[n - 1].normalize();
    }
    const auto it = std::upper_bound(times.begin(), times.begin() + static_cast<std::ptrdiff_t>(n), t);
    const usize idx1 = static_cast<usize>(it - times.begin());
    const usize idx0 = idx1 > 0 ? idx1 - 1u : 0u;
    const f32 span = std::max(1e-6f, times[idx1] - times[idx0]);
    const f32 alpha = math::saturate((t - times[idx0]) / span);
    return math::slerp(vals[idx0], vals[idx1], alpha).normalize();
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
    std::vector<math::Mat4> globals(joint_count);
    std::array<u8, kMaxSkinJoints> state{}; // 0=未计算, 1=计算中(防环), 2=已完成

    auto eval_global = [&](auto&& self, usize idx) -> const math::Mat4& {
        if (state[idx] == 2u) {
            return globals[idx];
        }
        if (state[idx] == 1u) {
            globals[idx] = math::Mat4::identity();
            return globals[idx];
        }
        state[idx] = 1u;
        const math::Mat4 local = skeleton.joints[idx].pre_transform * locals[idx].to_mat4();
        const i32 p = skeleton.joints[idx].parent_index;
        if (p >= 0 && static_cast<usize>(p) < joint_count) {
            globals[idx] = self(self, static_cast<usize>(p)) * local;
        } else {
            globals[idx] = local;
        }
        state[idx] = 2u;
        return globals[idx];
    };

    for (usize i = 0; i < joint_count; ++i) {
        const math::Mat4& g = eval_global(eval_global, i);
        out_palette[i] = g * skeleton.joints[i].inverse_bind_matrix;
        if (out_global_poses) {
            (*out_global_poses)[i] = g;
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

void AnimationStateMachine::set_float(std::string_view name, f32 value) {
    float_params.insert_or_assign(std::string{name}, value);
}

f32 AnimationStateMachine::get_float(std::string_view name) const noexcept {
    if (auto it = float_params.find(std::string{name}); it != float_params.end()) {
        return it->second;
    }
    return 0.0f;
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
            // 跳过通配符导致的自转移，防止误消费 trigger 或阻断后续转移
            if (tr.to_state == cur_name) {
                continue;
            }
            bool matched = false;
            switch (tr.compare) {
            case TransitionCompare::BoolOrTrigger:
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
                break;
            case TransitionCompare::FloatGreater:
                matched = (sm.get_float(tr.condition_param) > tr.threshold);
                break;
            case TransitionCompare::FloatLess:
                matched = (sm.get_float(tr.condition_param) < tr.threshold);
                break;
            case TransitionCompare::FloatGreaterEqual:
                matched = (sm.get_float(tr.condition_param) >= tr.threshold);
                break;
            case TransitionCompare::FloatLessEqual:
                matched = (sm.get_float(tr.condition_param) <= tr.threshold);
                break;
            case TransitionCompare::OnClipFinished:
                if (!anim.looping && anim.clip_index < clips.size()) {
                    const f32 dur = std::max(clips[anim.clip_index].duration, 1e-4f);
                    matched = (anim.time_sec >= dur - 1e-4f);
                }
                break;
            }
            if (matched) {
                bool switched = false;
                for (usize si = 0; si < sm.states.size(); ++si) {
                    if (sm.states[si].name == tr.to_state && si != sm.current_state) {
                        sm.current_state = si;
                        const auto& target = sm.states[si];
                        anim.speed = target.speed;
                        anim.looping = target.looping;
                        anim.crossfade_to(target.clip_index, tr.blend_duration);
                        switched = true;
                        break;
                    }
                }
                if (switched) {
                    break;
                }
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

    // 只对美术标记为物理的末梢骨骼施加惯性，限制偏移，防止大步长拉长蒙皮。
    const auto& joints = anim.asset->skeleton.joints;
    const auto location = [&](usize i) {
        const auto& p = anim.global_bone_poses[i][3];
        return math::Vec3{p.x,p.y,p.z};
    };
    if (anim.spring_source != anim.asset.get()) {
        anim.spring_source = anim.asset.get();
        anim.springs.clear();
        for (usize i=0; i<std::min(joints.size(),kMaxSkinJoints); ++i) {
            if (joints[i].name.ends_with("_Phy"))
                anim.springs.push_back({i,location(i),{}});
        }
    }
    for (auto& spring : anim.springs) {
        const auto i = spring.index;
        const auto goal = location(i);
        if (!anim.playing || dt<=0 || dt>0.15f || math::length_sq(goal-spring.position)>0.16f) {
            spring.position = goal;
            spring.velocity = {};
            continue;
        }
        const int steps = std::clamp(static_cast<int>(std::ceil(dt*120.0f)),1,18);
        const auto h = dt/static_cast<f32>(steps);
        for (int n=0; n<steps; ++n) {
            spring.velocity += ((goal-spring.position)*320.0f - spring.velocity*24.0f)*h;
            spring.position += spring.velocity*h;
        }
        const auto delta = spring.position-goal;
        if (math::length_sq(delta)>0.0016f) spring.position = goal+math::normalize_safe(delta,math::Vec3::up())*0.04f;
        auto& pose = anim.global_bone_poses[i];
        pose[3] = {spring.position.x,spring.position.y,spring.position.z,1};
        anim.bone_palette[i] = pose * joints[i].inverse_bind_matrix;
    }
}

Result<GpuSkinnedMesh> create_gpu_skinned_mesh(
    rhi::IDevice& device,
    const SkeletonAsset& asset,
    AssetManager* assets,
    std::string_view asset_key) {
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

    GpuSkinnedMesh out{
        .vertex_buffer = *vb_res,
        .index_buffer = *ib_res,
        .index_count = static_cast<u32>(asset.indices.size()),
        .bounds = asset.bounds,
        .submeshes = {},
    };

    if (!asset.submeshes.empty()) {
        std::vector<TextureAssetHandle> albedo_tex(asset.images.size(), TextureAssetHandle::invalid());
        std::vector<TextureAssetHandle> normal_tex(asset.images.size(), TextureAssetHandle::invalid());
        if (assets != nullptr && !asset_key.empty()) {
            for (const auto& sm : asset.submeshes) {
                if (sm.albedo_image >= 0 && static_cast<usize>(sm.albedo_image) < asset.images.size()) {
                    const usize idx = static_cast<usize>(sm.albedo_image);
                    if (!albedo_tex[idx].is_valid() && asset.images[idx].is_valid()) {
                        const std::string tkey = std::format("{}#skimg{}", asset_key, idx);
                        if (auto th = assets->get_or_create_texture(
                                tkey, asset.images[idx].width, asset.images[idx].height,
                                asset.images[idx].as_bytes(), rhi::Format::R8G8B8A8_Srgb)) {
                            albedo_tex[idx] = *th;
                        }
                    }
                }
                if (sm.normal_image >= 0 && static_cast<usize>(sm.normal_image) < asset.images.size()) {
                    const usize idx = static_cast<usize>(sm.normal_image);
                    if (!normal_tex[idx].is_valid() && asset.images[idx].is_valid()) {
                        const std::string nkey = std::format("{}#skimg{}_n", asset_key, idx);
                        if (auto nh = assets->get_or_create_texture(
                                nkey, asset.images[idx].width, asset.images[idx].height,
                                asset.images[idx].as_bytes(), rhi::Format::R8G8B8A8_Unorm)) {
                            normal_tex[idx] = *nh;
                        }
                    }
                }
            }
        }
        out.submeshes.reserve(asset.submeshes.size());
        for (const auto& sm : asset.submeshes) {
            GpuSkinnedSubMesh gsm{};
            if (sm.palette.size()>kDrawSkinJoints ||
                std::ranges::any_of(sm.palette,[](u32 j){return j>=kMaxSkinJoints;})) {
                destroy_gpu_skinned_mesh(device,out);
                return err(ErrorCode::InvalidArgument,"子网格调色板无效");
            }
            gsm.palette = sm.palette;
            gsm.index_offset = sm.index_offset;
            gsm.index_count = sm.index_count;
            gsm.base_color = sm.base_color;
            gsm.metallic = sm.metallic;
            gsm.roughness = sm.roughness;
            gsm.emissive_strength = sm.emissive_strength;
            if (sm.albedo_image >= 0 && static_cast<usize>(sm.albedo_image) < albedo_tex.size()) {
                gsm.albedo_texture = albedo_tex[static_cast<usize>(sm.albedo_image)];
            }
            if (sm.normal_image >= 0 && static_cast<usize>(sm.normal_image) < normal_tex.size()) {
                gsm.normal_texture = normal_tex[static_cast<usize>(sm.normal_image)];
            }
            out.submeshes.push_back(gsm);
        }
    }

    return out;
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

namespace {

void sk_skip_ws(std::string_view s, usize& pos) noexcept {
    while (pos < s.size()) {
        const char c = s[pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++pos;
        } else {
            break;
        }
    }
}

bool sk_skip_string(std::string_view s, usize& pos, std::string_view* out_raw = nullptr) noexcept {
    if (pos >= s.size() || s[pos] != '"') return false;
    const usize start = pos + 1u;
    ++pos;
    while (pos < s.size()) {
        const char c = s[pos++];
        if (c == '\\') {
            if (pos >= s.size()) return false;
            ++pos;
        } else if (c == '"') {
            if (out_raw) *out_raw = s.substr(start, (pos - 1u) - start);
            return true;
        }
    }
    return false;
}

bool sk_skip_value(std::string_view s, usize& pos) noexcept {
    sk_skip_ws(s, pos);
    if (pos >= s.size()) return false;
    const char first = s[pos];
    if (first == '"') return sk_skip_string(s, pos);
    if (first == '{' || first == '[') {
        int depth = 0;
        while (pos < s.size()) {
            const char c = s[pos];
            if (c == '"') {
                if (!sk_skip_string(s, pos)) return false;
                continue;
            }
            if (c == '{' || c == '[') {
                ++depth;
            } else if (c == '}' || c == ']') {
                --depth;
                ++pos;
                if (depth == 0) return true;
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

bool sk_parse_i64(std::string_view sv, i64& out) noexcept {
    auto res = std::from_chars(sv.data(), sv.data() + sv.size(), out);
    return res.ec == std::errc{};
}

Result<std::unordered_map<std::string, std::string_view>> sk_extract_top_slices(std::string_view json) {
    std::unordered_map<std::string, std::string_view> out;
    usize pos = 0;
    sk_skip_ws(json, pos);
    if (pos >= json.size() || json[pos] != '{') {
        return err(ErrorCode::InvalidArgument, "glTF 根节点不是对象");
    }
    ++pos;
    while (pos < json.size()) {
        sk_skip_ws(json, pos);
        if (pos >= json.size()) break;
        if (json[pos] == '}') return out;
        std::string_view key;
        if (!sk_skip_string(json, pos, &key)) {
            return err(ErrorCode::InvalidArgument, "glTF 顶层键解析失败");
        }
        sk_skip_ws(json, pos);
        if (pos >= json.size() || json[pos] != ':') {
            return err(ErrorCode::InvalidArgument, "glTF 顶层缺少冒号");
        }
        ++pos;
        sk_skip_ws(json, pos);
        const usize vstart = pos;
        if (!sk_skip_value(json, pos)) {
            return err(ErrorCode::InvalidArgument, "glTF 顶层值解析失败");
        }
        out.emplace(std::string{key}, json.substr(vstart, pos - vstart));
        sk_skip_ws(json, pos);
        if (pos < json.size() && json[pos] == ',') ++pos;
    }
    return out;
}

struct SkRawBufferView {
    i32 buffer{-1};
    usize byte_offset{0};
    usize byte_length{0};
    usize byte_stride{0};
};

struct SkRawAccessor {
    i32 buffer_view{-1};
    usize byte_offset{0};
    i32 component_type{0};
    usize count{0};
    u8 component_count{0};
    bool normalized{false};
};

struct SkAccessorView {
    const byte* base_ptr{nullptr};
    usize stride{0};
    usize count{0};
    i32 component_type{0};
    u8 component_count{0};
    bool normalized{false};
};

usize sk_comp_size(i32 ct) noexcept {
    switch (ct) {
    case 5120:
    case 5121: return 1;
    case 5122:
    case 5123: return 2;
    case 5125:
    case 5126: return 4;
    default: return 0;
    }
}

u8 sk_type_count(std::string_view type) noexcept {
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    if (type == "MAT2") return 4;
    if (type == "MAT3") return 9;
    if (type == "MAT4") return 16;
    return 0;
}

std::vector<SkRawBufferView> sk_parse_buffer_views(std::string_view arr_slice) {
    std::vector<SkRawBufferView> out;
    usize pos = 0;
    sk_skip_ws(arr_slice, pos);
    if (pos >= arr_slice.size() || arr_slice[pos] != '[') return out;
    ++pos;
    while (pos < arr_slice.size()) {
        sk_skip_ws(arr_slice, pos);
        if (pos >= arr_slice.size() || arr_slice[pos] == ']') break;
        if (arr_slice[pos] != '{') {
            if (!sk_skip_value(arr_slice, pos)) break;
        } else {
            ++pos;
            SkRawBufferView bv{};
            while (pos < arr_slice.size()) {
                sk_skip_ws(arr_slice, pos);
                if (pos >= arr_slice.size() || arr_slice[pos] == '}') {
                    if (pos < arr_slice.size()) ++pos;
                    break;
                }
                std::string_view key;
                if (!sk_skip_string(arr_slice, pos, &key)) break;
                sk_skip_ws(arr_slice, pos);
                if (pos >= arr_slice.size() || arr_slice[pos] != ':') break;
                ++pos;
                sk_skip_ws(arr_slice, pos);
                const usize vs = pos;
                if (!sk_skip_value(arr_slice, pos)) break;
                const std::string_view val = arr_slice.substr(vs, pos - vs);
                i64 num = 0;
                if (key == "buffer" && sk_parse_i64(val, num)) bv.buffer = static_cast<i32>(num);
                else if (key == "byteOffset" && sk_parse_i64(val, num) && num >= 0) bv.byte_offset = static_cast<usize>(num);
                else if (key == "byteLength" && sk_parse_i64(val, num) && num >= 0) bv.byte_length = static_cast<usize>(num);
                else if (key == "byteStride" && sk_parse_i64(val, num) && num > 0) bv.byte_stride = static_cast<usize>(num);
                sk_skip_ws(arr_slice, pos);
                if (pos < arr_slice.size() && arr_slice[pos] == ',') ++pos;
            }
            out.push_back(bv);
        }
        sk_skip_ws(arr_slice, pos);
        if (pos < arr_slice.size() && arr_slice[pos] == ',') ++pos;
    }
    return out;
}

std::vector<SkRawAccessor> sk_parse_accessors(std::string_view arr_slice) {
    std::vector<SkRawAccessor> out;
    usize pos = 0;
    sk_skip_ws(arr_slice, pos);
    if (pos >= arr_slice.size() || arr_slice[pos] != '[') return out;
    ++pos;
    while (pos < arr_slice.size()) {
        sk_skip_ws(arr_slice, pos);
        if (pos >= arr_slice.size() || arr_slice[pos] == ']') break;
        if (arr_slice[pos] != '{') {
            if (!sk_skip_value(arr_slice, pos)) break;
        } else {
            ++pos;
            SkRawAccessor acc{};
            while (pos < arr_slice.size()) {
                sk_skip_ws(arr_slice, pos);
                if (pos >= arr_slice.size() || arr_slice[pos] == '}') {
                    if (pos < arr_slice.size()) ++pos;
                    break;
                }
                std::string_view key;
                if (!sk_skip_string(arr_slice, pos, &key)) break;
                sk_skip_ws(arr_slice, pos);
                if (pos >= arr_slice.size() || arr_slice[pos] != ':') break;
                ++pos;
                sk_skip_ws(arr_slice, pos);
                const usize vs = pos;
                if (!sk_skip_value(arr_slice, pos)) break;
                const std::string_view val = arr_slice.substr(vs, pos - vs);
                i64 num = 0;
                if (key == "bufferView" && sk_parse_i64(val, num)) acc.buffer_view = static_cast<i32>(num);
                else if (key == "byteOffset" && sk_parse_i64(val, num) && num >= 0) acc.byte_offset = static_cast<usize>(num);
                else if (key == "componentType" && sk_parse_i64(val, num)) acc.component_type = static_cast<i32>(num);
                else if (key == "count" && sk_parse_i64(val, num) && num >= 0) acc.count = static_cast<usize>(num);
                else if (key == "normalized") acc.normalized = (val == "true");
                else if (key == "type" && val.size() >= 2 && val.front() == '"' && val.back() == '"') {
                    acc.component_count = sk_type_count(val.substr(1, val.size() - 2));
                }
                sk_skip_ws(arr_slice, pos);
                if (pos < arr_slice.size() && arr_slice[pos] == ',') ++pos;
            }
            out.push_back(acc);
        }
        sk_skip_ws(arr_slice, pos);
        if (pos < arr_slice.size() && arr_slice[pos] == ',') ++pos;
    }
    return out;
}

std::optional<SkAccessorView> sk_resolve_accessor(
    const std::vector<SkRawAccessor>& accessors,
    const std::vector<SkRawBufferView>& views,
    const std::vector<std::vector<byte>>& buffers,
    usize idx) noexcept {
    if (idx >= accessors.size()) return std::nullopt;
    const auto& acc = accessors[idx];
    if (acc.buffer_view < 0 || static_cast<usize>(acc.buffer_view) >= views.size()) return std::nullopt;
    const auto& view = views[static_cast<usize>(acc.buffer_view)];
    if (view.buffer < 0 || static_cast<usize>(view.buffer) >= buffers.size()) return std::nullopt;
    const usize elem_size = sk_comp_size(acc.component_type) * static_cast<usize>(acc.component_count);
    if (elem_size == 0) return std::nullopt;
    const usize stride = view.byte_stride > 0 ? view.byte_stride : elem_size;
    const auto& buf = buffers[static_cast<usize>(view.buffer)];
    const usize start = view.byte_offset + acc.byte_offset;
    if (acc.count > 0) {
        const usize needed = start + (acc.count - 1u) * stride + elem_size;
        if (start > buf.size() || needed > buf.size()) return std::nullopt;
    }
    return SkAccessorView{
        .base_ptr = buf.data() + start,
        .stride = stride,
        .count = acc.count,
        .component_type = acc.component_type,
        .component_count = acc.component_count,
        .normalized = acc.normalized,
    };
}

f32 sk_read_f32(const byte* p) noexcept {
    u32 bits = 0;
    std::memcpy(&bits, p, sizeof(u32));
    return std::bit_cast<f32>(bits);
}

u16 sk_read_u16(const byte* p) noexcept {
    u16 v = 0;
    std::memcpy(&v, p, sizeof(u16));
    return v;
}

u32 sk_read_u32(const byte* p) noexcept {
    u32 v = 0;
    std::memcpy(&v, p, sizeof(u32));
    return v;
}

f32 sk_read_scalar(const byte* p, i32 ct, bool norm) noexcept {
    switch (ct) {
    case 5126: return sk_read_f32(p);
    case 5121: return norm ? (static_cast<f32>(static_cast<u8>(*p)) / 255.0f) : static_cast<f32>(static_cast<u8>(*p));
    case 5123: return norm ? (static_cast<f32>(sk_read_u16(p)) / 65535.0f) : static_cast<f32>(sk_read_u16(p));
    default: return 0.0f;
    }
}

math::Transform sk_read_node_trs(const io::JsonValue& node) {
    math::Transform tf = math::Transform::identity();
    if (const auto* tv = node.find("translation"); tv && tv->is_array() && tv->as_array()->size() == 3) {
        const auto& a = *tv->as_array();
        tf.position = {
            static_cast<f32>(a[0].as_f64().value_or(0.0)),
            static_cast<f32>(a[1].as_f64().value_or(0.0)),
            static_cast<f32>(a[2].as_f64().value_or(0.0)),
        };
    }
    if (const auto* rv = node.find("rotation"); rv && rv->is_array() && rv->as_array()->size() == 4) {
        const auto& a = *rv->as_array();
        tf.rotation = math::Quat{
            static_cast<f32>(a[0].as_f64().value_or(0.0)),
            static_cast<f32>(a[1].as_f64().value_or(0.0)),
            static_cast<f32>(a[2].as_f64().value_or(0.0)),
            static_cast<f32>(a[3].as_f64().value_or(1.0)),
        }.normalize();
    }
    if (const auto* sv = node.find("scale"); sv && sv->is_array() && sv->as_array()->size() == 3) {
        const auto& a = *sv->as_array();
        tf.scale = {
            static_cast<f32>(a[0].as_f64().value_or(1.0)),
            static_cast<f32>(a[1].as_f64().value_or(1.0)),
            static_cast<f32>(a[2].as_f64().value_or(1.0)),
        };
    }
    return tf;
}

math::Mat4 sk_read_node_local_matrix(const io::JsonValue& node) {
    if (const auto* mv = node.find("matrix"); mv && mv->is_array() && mv->as_array()->size() == 16) {
        const auto& a = *mv->as_array();
        math::Mat4 m{};
        for (usize col = 0; col < 4; ++col) {
            for (usize row = 0; row < 4; ++row) {
                m.cols[col][row] = static_cast<f32>(a[col * 4u + row].as_f64().value_or(col == row ? 1.0 : 0.0));
            }
        }
        return m;
    }
    return sk_read_node_trs(node).to_mat4();
}

std::string sk_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) {
        out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
    }
    return out;
}

std::string sk_parent_dir(std::string_view path) {
    const usize slash = path.find_last_of('/');
    if (slash == std::string_view::npos || slash == 0) return "/";
    return std::string{path.substr(0, slash)};
}

std::string sk_join_path(std::string_view dir, std::string_view rel) {
    if (!rel.empty() && rel.front() == '/') return std::string{rel};
    if (dir.empty() || dir == "/") return std::string{"/"} + std::string{rel};
    return std::string{dir} + "/" + std::string{rel};
}

Result<std::vector<byte>> sk_decode_base64(std::string_view input) {
    auto char_val = [](char c) -> int {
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
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') continue;
        const int d = char_val(c);
        if (d == -1) break;
        if (d == -2) return err(ErrorCode::InvalidArgument, "Base64 非法字符");
        val = (val << 6) + d;
        bits += 6;
        if (bits >= 0) {
            out.push_back(static_cast<byte>((val >> bits) & 0xFF));
            bits -= 8;
        }
    }
    return out;
}

Result<ImageData> sk_decode_image_auto(std::span<const byte> bytes, std::string_view hint) {
    if (bytes.size() >= 8) {
        const auto* u = reinterpret_cast<const u8*>(bytes.data());
        if (u[0] == 137 && u[1] == 80 && u[2] == 78 && u[3] == 71) return decode_png(bytes);
        if (u[0] == 'B' && u[1] == 'M') return decode_bmp(bytes);
    }
    if (hint.find("png") != std::string_view::npos) return decode_png(bytes);
    if (hint.find("bmp") != std::string_view::npos) return decode_bmp(bytes);
    return decode_tga(bytes);
}

i32 sk_tex_to_img(const io::JsonValue* ti, const io::JsonValue* textures_doc) {
    if (!ti || !ti->is_object() || !textures_doc || !textures_doc->is_array()) return -1;
    const auto* iv = ti->find("index");
    if (!iv) return -1;
    auto tex_idx = iv->as_i64();
    const auto& arr = *textures_doc->as_array();
    if (!tex_idx || *tex_idx < 0 || static_cast<usize>(*tex_idx) >= arr.size()) return -1;
    const auto* sv = arr[static_cast<usize>(*tex_idx)].find("source");
    if (!sv) return -1;
    auto ii = sv->as_i64();
    return (ii && *ii >= 0) ? static_cast<i32>(*ii) : -1;
}

struct SkRawSampler {
    i32 input{-1};
    i32 output{-1};
};

struct SkRawChannel {
    i32 sampler{-1};
    i32 node{-1};
    u8 path{0}; // 1=translation, 2=rotation, 3=scale
};

// 高速扁平流式解析 glTF animations 数组（支持数百段动画零 DOM 开销）
void sk_parse_animations(
    std::string_view anim_slice,
    const std::unordered_map<i32, u32>& node_to_joint,
    const std::vector<SkRawAccessor>& accessors,
    const std::vector<SkRawBufferView>& views,
    const std::vector<std::vector<byte>>& buffers,
    std::vector<AnimationClip>& out_clips) {
    usize pos = 0;
    sk_skip_ws(anim_slice, pos);
    if (pos >= anim_slice.size() || anim_slice[pos] != '[') return;
    ++pos;

    while (pos < anim_slice.size()) {
        sk_skip_ws(anim_slice, pos);
        if (pos >= anim_slice.size() || anim_slice[pos] == ']') break;
        if (anim_slice[pos] != '{') {
            if (!sk_skip_value(anim_slice, pos)) break;
            sk_skip_ws(anim_slice, pos);
            if (pos < anim_slice.size() && anim_slice[pos] == ',') ++pos;
            continue;
        }
        ++pos;
        std::string clip_name;
        std::vector<SkRawSampler> samplers;
        std::vector<SkRawChannel> channels;

        while (pos < anim_slice.size()) {
            sk_skip_ws(anim_slice, pos);
            if (pos >= anim_slice.size() || anim_slice[pos] == '}') {
                if (pos < anim_slice.size()) ++pos;
                break;
            }
            std::string_view key;
            if (!sk_skip_string(anim_slice, pos, &key)) break;
            sk_skip_ws(anim_slice, pos);
            if (pos >= anim_slice.size() || anim_slice[pos] != ':') break;
            ++pos;
            sk_skip_ws(anim_slice, pos);
            const usize vs = pos;
            if (!sk_skip_value(anim_slice, pos)) break;
            const std::string_view val = anim_slice.substr(vs, pos - vs);

            if (key == "name" && val.size() >= 2 && val.front() == '"' && val.back() == '"') {
                clip_name = std::string{val.substr(1, val.size() - 2)};
            } else if (key == "samplers") {
                usize sp = 0;
                sk_skip_ws(val, sp);
                if (sp < val.size() && val[sp] == '[') {
                    ++sp;
                    while (sp < val.size()) {
                        sk_skip_ws(val, sp);
                        if (sp >= val.size() || val[sp] == ']') break;
                        if (val[sp] == '{') {
                            ++sp;
                            SkRawSampler sm{};
                            while (sp < val.size()) {
                                sk_skip_ws(val, sp);
                                if (sp >= val.size() || val[sp] == '}') {
                                    if (sp < val.size()) ++sp;
                                    break;
                                }
                                std::string_view sk;
                                if (!sk_skip_string(val, sp, &sk)) break;
                                sk_skip_ws(val, sp);
                                if (sp >= val.size() || val[sp] != ':') break;
                                ++sp;
                                sk_skip_ws(val, sp);
                                const usize svs = sp;
                                if (!sk_skip_value(val, sp)) break;
                                const std::string_view sv = val.substr(svs, sp - svs);
                                i64 num = 0;
                                if (sk == "input" && sk_parse_i64(sv, num)) sm.input = static_cast<i32>(num);
                                else if (sk == "output" && sk_parse_i64(sv, num)) sm.output = static_cast<i32>(num);
                                sk_skip_ws(val, sp);
                                if (sp < val.size() && val[sp] == ',') ++sp;
                            }
                            samplers.push_back(sm);
                        } else if (!sk_skip_value(val, sp)) {
                            break;
                        }
                        sk_skip_ws(val, sp);
                        if (sp < val.size() && val[sp] == ',') ++sp;
                    }
                }
            } else if (key == "channels") {
                usize cp = 0;
                sk_skip_ws(val, cp);
                if (cp < val.size() && val[cp] == '[') {
                    ++cp;
                    while (cp < val.size()) {
                        sk_skip_ws(val, cp);
                        if (cp >= val.size() || val[cp] == ']') break;
                        if (val[cp] == '{') {
                            ++cp;
                            SkRawChannel ch{};
                            while (cp < val.size()) {
                                sk_skip_ws(val, cp);
                                if (cp >= val.size() || val[cp] == '}') {
                                    if (cp < val.size()) ++cp;
                                    break;
                                }
                                std::string_view ck;
                                if (!sk_skip_string(val, cp, &ck)) break;
                                sk_skip_ws(val, cp);
                                if (cp >= val.size() || val[cp] != ':') break;
                                ++cp;
                                sk_skip_ws(val, cp);
                                const usize cvs = cp;
                                if (!sk_skip_value(val, cp)) break;
                                const std::string_view cv = val.substr(cvs, cp - cvs);
                                i64 num = 0;
                                if (ck == "sampler" && sk_parse_i64(cv, num)) {
                                    ch.sampler = static_cast<i32>(num);
                                } else if (ck == "target") {
                                    usize tp = 0;
                                    sk_skip_ws(cv, tp);
                                    if (tp < cv.size() && cv[tp] == '{') {
                                        ++tp;
                                        while (tp < cv.size()) {
                                            sk_skip_ws(cv, tp);
                                            if (tp >= cv.size() || cv[tp] == '}') break;
                                            std::string_view tk;
                                            if (!sk_skip_string(cv, tp, &tk)) break;
                                            sk_skip_ws(cv, tp);
                                            if (tp >= cv.size() || cv[tp] != ':') break;
                                            ++tp;
                                            sk_skip_ws(cv, tp);
                                            const usize tvs = tp;
                                            if (!sk_skip_value(cv, tp)) break;
                                            const std::string_view tv = cv.substr(tvs, tp - tvs);
                                            i64 tn = 0;
                                            if (tk == "node" && sk_parse_i64(tv, tn)) {
                                                ch.node = static_cast<i32>(tn);
                                            } else if (tk == "path" && tv.size() >= 2 && tv.front() == '"' && tv.back() == '"') {
                                                const std::string_view pv = tv.substr(1, tv.size() - 2);
                                                if (pv == "translation") ch.path = 1;
                                                else if (pv == "rotation") ch.path = 2;
                                                else if (pv == "scale") ch.path = 3;
                                            }
                                            sk_skip_ws(cv, tp);
                                            if (tp < cv.size() && cv[tp] == ',') ++tp;
                                        }
                                    }
                                }
                                sk_skip_ws(val, cp);
                                if (cp < val.size() && val[cp] == ',') ++cp;
                            }
                            if (ch.sampler >= 0 && ch.node >= 0 && ch.path != 0) {
                                channels.push_back(ch);
                            }
                        } else if (!sk_skip_value(val, cp)) {
                            break;
                        }
                        sk_skip_ws(val, cp);
                        if (cp < val.size() && val[cp] == ',') ++cp;
                    }
                }
            }
            sk_skip_ws(anim_slice, pos);
            if (pos < anim_slice.size() && anim_slice[pos] == ',') ++pos;
        }

        AnimationClip clip{};
        clip.name = clip_name.empty() ? std::format("Anim_{}", out_clips.size()) : std::move(clip_name);
        clip.duration = 0.0f;
        std::unordered_map<u32, usize> joint_to_chan;

        for (const auto& rc : channels) {
            const auto jit = node_to_joint.find(rc.node);
            if (jit == node_to_joint.end()) continue;
            if (static_cast<usize>(rc.sampler) >= samplers.size()) continue;
            const auto& sm = samplers[static_cast<usize>(rc.sampler)];
            if (sm.input < 0 || sm.output < 0) continue;

            auto t_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(sm.input));
            auto v_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(sm.output));
            if (!t_view || !v_view || t_view->component_type != 5126 || t_view->component_count != 1) continue;
            const usize cnt = std::min(t_view->count, v_view->count);
            if (cnt == 0) continue;

            auto [cit, inserted] = joint_to_chan.emplace(jit->second, clip.channels.size());
            if (inserted) {
                AnimationChannel new_ch{};
                new_ch.joint_index = jit->second;
                clip.channels.push_back(std::move(new_ch));
            }
            auto& dst = clip.channels[cit->second];

            if (rc.path == 1 && v_view->component_type == 5126 && v_view->component_count == 3) {
                dst.pos_times.resize(cnt);
                dst.positions.resize(cnt);
                for (usize i = 0; i < cnt; ++i) {
                    const f32 ts = sk_read_f32(t_view->base_ptr + i * t_view->stride);
                    const byte* vp = v_view->base_ptr + i * v_view->stride;
                    dst.pos_times[i] = ts;
                    dst.positions[i] = {sk_read_f32(vp), sk_read_f32(vp + 4), sk_read_f32(vp + 8)};
                    clip.duration = std::max(clip.duration, ts);
                }
            } else if (rc.path == 2 && v_view->component_count == 4) {
                const usize csz = sk_comp_size(v_view->component_type);
                dst.rot_times.resize(cnt);
                dst.rotations.resize(cnt);
                for (usize i = 0; i < cnt; ++i) {
                    const f32 ts = sk_read_f32(t_view->base_ptr + i * t_view->stride);
                    const byte* vp = v_view->base_ptr + i * v_view->stride;
                    dst.rot_times[i] = ts;
                    dst.rotations[i] = math::Quat{
                        sk_read_scalar(vp, v_view->component_type, v_view->normalized),
                        sk_read_scalar(vp + csz, v_view->component_type, v_view->normalized),
                        sk_read_scalar(vp + csz * 2u, v_view->component_type, v_view->normalized),
                        sk_read_scalar(vp + csz * 3u, v_view->component_type, v_view->normalized),
                    }.normalize();
                    clip.duration = std::max(clip.duration, ts);
                }
            } else if (rc.path == 3 && v_view->component_type == 5126 && v_view->component_count == 3) {
                dst.scale_times.resize(cnt);
                dst.scales.resize(cnt);
                for (usize i = 0; i < cnt; ++i) {
                    const f32 ts = sk_read_f32(t_view->base_ptr + i * t_view->stride);
                    const byte* vp = v_view->base_ptr + i * v_view->stride;
                    dst.scale_times[i] = ts;
                    dst.scales[i] = {sk_read_f32(vp), sk_read_f32(vp + 4), sk_read_f32(vp + 8)};
                    clip.duration = std::max(clip.duration, ts);
                }
            }
        }

        if (clip.duration <= 1e-5f) {
            clip.duration = 1.0f;
        }
        if (!clip.channels.empty()) {
            out_clips.push_back(std::move(clip));
        }

        sk_skip_ws(anim_slice, pos);
        if (pos < anim_slice.size() && anim_slice[pos] == ',') ++pos;
    }
}

Result<std::pair<std::string_view, std::vector<byte>>> sk_extract_gltf_json_and_bin(
    std::span<const byte> file_bytes) {
    if (file_bytes.empty()) {
        return err(ErrorCode::InvalidArgument, "glTF 文件为空");
    }
    std::string_view json_slice{};
    std::vector<byte> embedded_bin;
    bool is_glb = false;
    if (file_bytes.size() >= 12) {
        io::ByteReader hdr{file_bytes, io::Endian::Little};
        const u32 magic = *hdr.read_u32();
        if (magic == 0x46546C67u) {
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
                if (!chunk_data) return std::unexpected(chunk_data.error());
                if (chunk_type == 0x4E4F534Au) {
                    json_slice = std::string_view{
                        reinterpret_cast<const char*>(chunk_data->data()), chunk_data->size()};
                } else if (chunk_type == 0x004E4942u) {
                    embedded_bin.assign(chunk_data->begin(), chunk_data->end());
                }
            }
        }
    }
    if (!is_glb) {
        json_slice = std::string_view{
            reinterpret_cast<const char*>(file_bytes.data()), file_bytes.size()};
    }
    return std::pair{json_slice, std::move(embedded_bin)};
}

} // namespace

bool has_gltf_skin(const io::VirtualFileSystem& vfs, std::string_view virtual_path) {
    auto bytes_res = vfs.read_bytes(virtual_path);
    if (!bytes_res) return false;
    auto jb_res = sk_extract_gltf_json_and_bin(*bytes_res);
    if (!jb_res) return false;
    auto slices_res = sk_extract_top_slices(jb_res->first);
    if (!slices_res) return false;
    const auto it = slices_res->find("skins");
    return it != slices_res->end() && it->second.find('{') != std::string_view::npos;
}

Result<SkeletonAsset> load_gltf_skinned_asset(
    const io::VirtualFileSystem& vfs,
    std::string_view virtual_path) {
    auto file_bytes_res = vfs.read_bytes(virtual_path);
    if (!file_bytes_res) {
        return std::unexpected(file_bytes_res.error());
    }
    auto jb_res = sk_extract_gltf_json_and_bin(*file_bytes_res);
    if (!jb_res) {
        return std::unexpected(jb_res.error());
    }
    auto slices_res = sk_extract_top_slices(jb_res->first);
    if (!slices_res) {
        return std::unexpected(slices_res.error());
    }
    const auto& slices = *slices_res;

    const auto skin_it = slices.find("skins");
    if (skin_it == slices.end() || skin_it->second.find('{') == std::string_view::npos) {
        // 无 skins 时回退为单根静态蒙皮封装，保持向后兼容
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

    auto parse_slice = [&](std::string_view key) -> std::optional<io::JsonValue> {
        const auto it = slices.find(std::string{key});
        if (it == slices.end()) return std::nullopt;
        auto doc = io::parse_json(it->second);
        return doc ? std::optional<io::JsonValue>{std::move(*doc)} : std::nullopt;
    };

    const auto views = slices.contains("bufferViews")
                           ? sk_parse_buffer_views(slices.at("bufferViews"))
                           : std::vector<SkRawBufferView>{};
    const auto accessors = slices.contains("accessors")
                               ? sk_parse_accessors(slices.at("accessors"))
                               : std::vector<SkRawAccessor>{};

    const auto buffers_opt = parse_slice("buffers");
    const auto skins_opt = parse_slice("skins");
    const auto nodes_opt = parse_slice("nodes");
    const auto meshes_opt = parse_slice("meshes");
    const auto materials_opt = parse_slice("materials");
    const auto textures_opt = parse_slice("textures");
    const auto images_opt = parse_slice("images");

    if (!skins_opt || !skins_opt->is_array() || skins_opt->as_array()->empty() ||
        !nodes_opt || !nodes_opt->is_array() ||
        !meshes_opt || !meshes_opt->is_array()) {
        return err(ErrorCode::InvalidArgument, "glTF 蒙皮文件缺少 skins/nodes/meshes");
    }

    // 1. 加载 buffers
    std::vector<std::vector<byte>> buffers;
    const std::string base_dir = sk_parent_dir(virtual_path);
    if (buffers_opt && buffers_opt->is_array()) {
        const auto& ba = *buffers_opt->as_array();
        buffers.reserve(ba.size());
        for (usize i = 0; i < ba.size(); ++i) {
            const auto* uv = ba[i].find("uri");
            if (!uv) {
                if (i == 0 && !jb_res->second.empty()) {
                    buffers.push_back(std::move(jb_res->second));
                } else {
                    return err(ErrorCode::InvalidArgument, "glTF buffer 缺少 uri 且无内嵌 BIN 块");
                }
            } else if (auto us = uv->as_string()) {
                if (us->starts_with("data:")) {
                    const usize comma = us->find(',');
                    if (comma == std::string_view::npos) return err(ErrorCode::InvalidArgument, "非法 data URI");
                    auto dec = sk_decode_base64(us->substr(comma + 1));
                    if (!dec) return std::unexpected(dec.error());
                    buffers.push_back(std::move(*dec));
                } else {
                    auto br = vfs.read_bytes(sk_join_path(base_dir, *us));
                    if (!br) return std::unexpected(br.error());
                    buffers.push_back(std::move(*br));
                }
            }
        }
    }

    // 2. 构建骨架（含中间非骨骼 Pivot 父链累积 pre_transform）
    const auto& nodes_arr = *nodes_opt->as_array();
    std::vector<i32> parent_of(nodes_arr.size(), -1);
    for (usize ni = 0; ni < nodes_arr.size(); ++ni) {
        if (const auto* ch = nodes_arr[ni].find("children"); ch && ch->is_array()) {
            for (const auto& c : *ch->as_array()) {
                if (auto ci = c.as_i64(); ci && *ci >= 0 && static_cast<usize>(*ci) < nodes_arr.size()) {
                    parent_of[static_cast<usize>(*ci)] = static_cast<i32>(ni);
                }
            }
        }
    }

    const auto& skin0 = (*skins_opt->as_array())[0];
    const auto* joints_val = skin0.find("joints");
    if (!joints_val || !joints_val->is_array() || joints_val->as_array()->empty()) {
        return err(ErrorCode::InvalidArgument, "glTF skin 缺少 joints");
    }
    const auto& joints_arr = *joints_val->as_array();
    if (joints_arr.size()>kMaxSkinJoints) return err(ErrorCode::InvalidArgument,"骨架超过 1024 个节点");
    const usize joint_count = joints_arr.size();

    std::unordered_map<i32, u32> node_to_joint;
    node_to_joint.reserve(joint_count);
    std::vector<i32> joint_nodes(joint_count, -1);
    for (usize ji = 0; ji < joint_count; ++ji) {
        const i32 ni = static_cast<i32>(joints_arr[ji].as_i64().value_or(-1));
        joint_nodes[ji] = ni;
        if (ni >= 0) node_to_joint.emplace(ni, static_cast<u32>(ji));
    }

    std::optional<SkAccessorView> ibm_view;
    if (const auto* ibm_val = skin0.find("inverseBindMatrices")) {
        if (auto idx = ibm_val->as_i64(); idx && *idx >= 0) {
            auto r = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*idx));
            if (r && r->component_type == 5126 && r->component_count == 16) {
                ibm_view = *r;
            }
        }
    }

    SkeletonAsset asset{};
    asset.skeleton.joints.resize(joint_count);
    for (usize ji = 0; ji < joint_count; ++ji) {
        const i32 ni = joint_nodes[ji];
        Joint j{};
        if (ni >= 0 && static_cast<usize>(ni) < nodes_arr.size()) {
            const auto& jnode = nodes_arr[static_cast<usize>(ni)];
            if (const auto* nv = jnode.find("name")) {
                if (auto s = nv->as_string()) j.name = std::string{*s};
            }
            j.rest_local = sk_read_node_trs(jnode);

            // 沿父链向上寻找最近的骨骼祖先，并将中间所有非骨骼 Pivot 节点变换累乘进 pre_transform
            std::vector<i32> pivots;
            i32 cur_p = parent_of[static_cast<usize>(ni)];
            u32 guard = 0;
            while (cur_p >= 0 && guard++ < 256u) {
                if (const auto pit = node_to_joint.find(cur_p); pit != node_to_joint.end()) {
                    j.parent_index = static_cast<i32>(pit->second);
                    break;
                }
                pivots.push_back(cur_p);
                cur_p = parent_of[static_cast<usize>(cur_p)];
            }
            math::Mat4 pre = math::Mat4::identity();
            for (auto it = pivots.rbegin(); it != pivots.rend(); ++it) {
                pre = pre * sk_read_node_local_matrix(nodes_arr[static_cast<usize>(*it)]);
            }
            j.pre_transform = pre;
        }
        if (ibm_view && ji < ibm_view->count) {
            const byte* mp = ibm_view->base_ptr + ji * ibm_view->stride;
            for (usize col = 0; col < 4; ++col) {
                for (usize row = 0; row < 4; ++row) {
                    j.inverse_bind_matrix.cols[col][row] = sk_read_f32(mp + (col * 4u + row) * 4u);
                }
            }
        }
        asset.skeleton.joints[ji] = std::move(j);
    }

    // 3. 解析材质元数据
    struct SkMatMeta {
        math::Color base_color{math::Color::white()};
        f32 metallic{0.0f};
        f32 roughness{0.65f};
        f32 emissive_strength{0.0f};
        i32 albedo_image{-1};
        i32 normal_image{-1};
    };
    std::vector<SkMatMeta> mats;
    const io::JsonValue* tex_ptr = (textures_opt && textures_opt->is_array()) ? &(*textures_opt) : nullptr;
    if (materials_opt && materials_opt->is_array()) {
        const auto& ma = *materials_opt->as_array();
        mats.reserve(ma.size());
        for (const auto& mv : ma) {
            SkMatMeta mm{};
            if (const auto* pbr = mv.find("pbrMetallicRoughness"); pbr && pbr->is_object()) {
                if (const auto* bc = pbr->find("baseColorFactor"); bc && bc->is_array() && bc->as_array()->size() == 4) {
                    const auto& a = *bc->as_array();
                    mm.base_color = {
                        static_cast<f32>(a[0].as_f64().value_or(1.0)),
                        static_cast<f32>(a[1].as_f64().value_or(1.0)),
                        static_cast<f32>(a[2].as_f64().value_or(1.0)),
                        static_cast<f32>(a[3].as_f64().value_or(1.0)),
                    };
                }
                if (const auto* mf = pbr->find("metallicFactor")) {
                    mm.metallic = static_cast<f32>(mf->as_f64().value_or(0.0));
                }
                if (const auto* rf = pbr->find("roughnessFactor")) {
                    mm.roughness = static_cast<f32>(rf->as_f64().value_or(0.65));
                }
                mm.albedo_image = sk_tex_to_img(pbr->find("baseColorTexture"), tex_ptr);
            }
            if (const auto* ef = mv.find("emissiveFactor"); ef && ef->is_array() && ef->as_array()->size() == 3) {
                const auto& a = *ef->as_array();
                mm.emissive_strength = std::max({
                    static_cast<f32>(a[0].as_f64().value_or(0.0)),
                    static_cast<f32>(a[1].as_f64().value_or(0.0)),
                    static_cast<f32>(a[2].as_f64().value_or(0.0)),
                });
            }
            mm.normal_image = sk_tex_to_img(mv.find("normalTexture"), tex_ptr);
            mats.push_back(mm);
        }
    }

    // 4. 收集绑定 skin 0 的所有网格并按 material 分组合并
    const auto& meshes_arr = *meshes_opt->as_array();
    std::vector<i32> mat_order;
    std::unordered_map<i32, std::vector<u32>> indices_by_mat;
    std::unordered_set<i32> used_images;
    asset.bounds = math::Aabb::empty();

    for (const auto& node : nodes_arr) {
        const auto* mesh_val = node.find("mesh");
        if (!mesh_val) continue;
        if (const auto* sk_val = node.find("skin")) {
            if (sk_val->as_i64().value_or(-1) != 0) continue;
        }
        auto mi_opt = mesh_val->as_i64();
        if (!mi_opt || *mi_opt < 0 || static_cast<usize>(*mi_opt) >= meshes_arr.size()) continue;
        const auto& mesh_obj = meshes_arr[static_cast<usize>(*mi_opt)];
        const auto* prims_val = mesh_obj.find("primitives");
        if (!prims_val || !prims_val->is_array()) continue;

        for (const auto& prim : *prims_val->as_array()) {
            if (const auto* mode_val = prim.find("mode")) {
                if (auto mode = mode_val->as_i64(); mode && *mode != 4) continue;
            }
            const auto* attrs = prim.find("attributes");
            if (!attrs || !attrs->is_object()) continue;
            const auto* pos_val = attrs->find("POSITION");
            if (!pos_val) continue;
            auto pos_idx = pos_val->as_i64();
            if (!pos_idx || *pos_idx < 0) continue;
            auto pos_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*pos_idx));
            if (!pos_view || pos_view->component_count != 3 || pos_view->component_type != 5126) continue;

            std::optional<SkAccessorView> norm_view, uv_view, col_view, jnt_view, wgt_view;
            if (const auto* v = attrs->find("NORMAL")) {
                if (auto i = v->as_i64(); i && *i >= 0) norm_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*i));
            }
            if (const auto* v = attrs->find("TEXCOORD_0")) {
                if (auto i = v->as_i64(); i && *i >= 0) uv_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*i));
            }
            if (const auto* v = attrs->find("COLOR_0")) {
                if (auto i = v->as_i64(); i && *i >= 0) col_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*i));
            }
            if (const auto* v = attrs->find("JOINTS_0")) {
                if (auto i = v->as_i64(); i && *i >= 0) jnt_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*i));
            }
            if (const auto* v = attrs->find("WEIGHTS_0")) {
                if (auto i = v->as_i64(); i && *i >= 0) wgt_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*i));
            }

            const i32 mat_idx = prim.find("material")
                                    ? static_cast<i32>(prim.find("material")->as_i64().value_or(-1))
                                    : -1;
            if (!indices_by_mat.contains(mat_idx)) {
                mat_order.push_back(mat_idx);
            }
            auto& mat_indices = indices_by_mat[mat_idx];
            if (mat_idx >= 0 && static_cast<usize>(mat_idx) < mats.size()) {
                if (mats[static_cast<usize>(mat_idx)].albedo_image >= 0) {
                    used_images.insert(mats[static_cast<usize>(mat_idx)].albedo_image);
                }
                if (mats[static_cast<usize>(mat_idx)].normal_image >= 0) {
                    used_images.insert(mats[static_cast<usize>(mat_idx)].normal_image);
                }
            }

            auto second = [&](std::string_view key) -> std::optional<SkAccessorView> {
                const auto* val = attrs->find(key);
                if (!val) return {};
                const auto index = val->as_i64().value_or(-1);
                if (index < 0) return {};
                auto view = sk_resolve_accessor(accessors,views,buffers,static_cast<usize>(index));
                if (!view || view->component_count != 4 || view->count != pos_view->count) return {};
                return *view;
            };
            const auto extra_joints = second("JOINTS_1");
            const auto extra_weights = second("WEIGHTS_1");
            auto read_sk_vert = [&](usize vi) -> SkinnedVertex3D {
                SkinnedVertex3D v{};
                const byte* pp = pos_view->base_ptr + vi * pos_view->stride;
                v.position = {sk_read_f32(pp), sk_read_f32(pp + 4), sk_read_f32(pp + 8)};
                if (norm_view && vi < norm_view->count && norm_view->component_count == 3 && norm_view->component_type == 5126) {
                    const byte* np = norm_view->base_ptr + vi * norm_view->stride;
                    v.normal = math::normalize_safe({sk_read_f32(np), sk_read_f32(np + 4), sk_read_f32(np + 8)}, math::Vec3::up());
                }
                if (uv_view && vi < uv_view->count && uv_view->component_count == 2) {
                    const byte* tp = uv_view->base_ptr + vi * uv_view->stride;
                    const usize csz = sk_comp_size(uv_view->component_type);
                    v.uv = {
                        sk_read_scalar(tp, uv_view->component_type, uv_view->normalized),
                        sk_read_scalar(tp + csz, uv_view->component_type, uv_view->normalized),
                    };
                }
                if (col_view && vi < col_view->count && (col_view->component_count == 3 || col_view->component_count == 4)) {
                    const byte* cp = col_view->base_ptr + vi * col_view->stride;
                    const usize csz = sk_comp_size(col_view->component_type);
                    v.color = {
                        sk_read_scalar(cp, col_view->component_type, col_view->normalized),
                        sk_read_scalar(cp + csz, col_view->component_type, col_view->normalized),
                        sk_read_scalar(cp + csz * 2u, col_view->component_type, col_view->normalized),
                        col_view->component_count == 4 ? sk_read_scalar(cp + csz * 3u, col_view->component_type, col_view->normalized) : 1.0f,
                    };
                }
                if (jnt_view && vi < jnt_view->count && jnt_view->component_count == 4) {
                    const byte* jp = jnt_view->base_ptr + vi * jnt_view->stride;
                    const usize csz = sk_comp_size(jnt_view->component_type);
                    const f32 max_j = static_cast<f32>(joint_count > 0 ? joint_count - 1u : 0u);
                    v.joint_indices = {
                        std::clamp(sk_read_scalar(jp, jnt_view->component_type, false), 0.0f, max_j),
                        std::clamp(sk_read_scalar(jp + csz, jnt_view->component_type, false), 0.0f, max_j),
                        std::clamp(sk_read_scalar(jp + csz * 2u, jnt_view->component_type, false), 0.0f, max_j),
                        std::clamp(sk_read_scalar(jp + csz * 3u, jnt_view->component_type, false), 0.0f, max_j),
                    };
                }
                if (wgt_view && vi < wgt_view->count && wgt_view->component_count == 4) {
                    const byte* wp = wgt_view->base_ptr + vi * wgt_view->stride;
                    const usize csz = sk_comp_size(wgt_view->component_type);
                    math::Vec4 w{
                        sk_read_scalar(wp, wgt_view->component_type, wgt_view->normalized),
                        sk_read_scalar(wp + csz, wgt_view->component_type, wgt_view->normalized),
                        sk_read_scalar(wp + csz * 2u, wgt_view->component_type, wgt_view->normalized),
                        sk_read_scalar(wp + csz * 3u, wgt_view->component_type, wgt_view->normalized),
                    };
                    f32 sum = w.x + w.y + w.z + w.w;
                    if (extra_joints && extra_weights) {
                        for (usize k=0;k<4;++k) {
                            const auto read = [&](const SkAccessorView& view) {
                                return sk_read_scalar(view.base_ptr + vi*view.stride + k*sk_comp_size(view.component_type),
                                                      view.component_type, view.normalized);
                            };
                            v.extra_indices[k] = std::clamp(read(*extra_joints),0.0f,static_cast<f32>(joint_count-1));
                            v.extra_weights[k] = read(*extra_weights);
                            sum += v.extra_weights[k];
                        }
                        if (sum>1e-5f) v.extra_weights = v.extra_weights / sum;
                    }
                    if (sum > 1e-5f) {
                        w = w / sum;
                    } else {
                        w = {1.0f, 0.0f, 0.0f, 0.0f};
                    }
                    v.joint_weights = w;
                }
                asset.bounds.expand(v.position);
                return v;
            };

            if (const auto* idx_val = prim.find("indices")) {
                auto iidx = idx_val->as_i64();
                if (!iidx || *iidx < 0) continue;
                auto iv = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*iidx));
                if (!iv) continue;
                constexpr u32 kUnmapped = std::numeric_limits<u32>::max();
                std::vector<u32> remap(pos_view->count, kUnmapped);
                mat_indices.reserve(mat_indices.size() + iv->count);
                for (usize i = 0; i < iv->count; ++i) {
                    const byte* ip = iv->base_ptr + i * iv->stride;
                    u32 src_vi = 0;
                    if (iv->component_type == 5121) src_vi = static_cast<u32>(*ip);
                    else if (iv->component_type == 5123) src_vi = static_cast<u32>(sk_read_u16(ip));
                    else if (iv->component_type == 5125) src_vi = sk_read_u32(ip);
                    else continue;
                    if (src_vi >= pos_view->count) continue;
                    if (remap[src_vi] == kUnmapped) {
                        remap[src_vi] = static_cast<u32>(asset.vertices.size());
                        asset.vertices.push_back(read_sk_vert(src_vi));
                    }
                    mat_indices.push_back(remap[src_vi]);
                }
            } else {
                const auto base_v = static_cast<u32>(asset.vertices.size());
                asset.vertices.reserve(asset.vertices.size() + pos_view->count);
                mat_indices.reserve(mat_indices.size() + pos_view->count);
                for (usize i = 0; i < pos_view->count; ++i) {
                    asset.vertices.push_back(read_sk_vert(i));
                    mat_indices.push_back(base_v + static_cast<u32>(i));
                }
            }
        }
    }

    if (asset.vertices.empty()) {
        return err(ErrorCode::NotFound, "glTF 蒙皮模型中未找到有效顶点");
    }

    // 拼接材质分组索引缓冲区并生成 SkinnedSubMesh
    std::vector<bool> mapped(asset.vertices.size());
    for (i32 mat_idx : mat_order) {
        const auto& grp = indices_by_mat[mat_idx];
        if (grp.empty()) continue;
        SkinnedSubMesh sm{};
        sm.index_offset = static_cast<u32>(asset.indices.size());
        sm.index_count = static_cast<u32>(grp.size());
        if (mat_idx >= 0 && static_cast<usize>(mat_idx) < mats.size()) {
            const auto& m = mats[static_cast<usize>(mat_idx)];
            sm.base_color = m.base_color;
            sm.metallic = m.metallic;
            sm.roughness = m.roughness;
            sm.emissive_strength = m.emissive_strength;
            sm.albedo_image = m.albedo_image;
            sm.normal_image = m.normal_image;
        }
        if (joint_count>kDrawSkinJoints) {
            // 同一图元的顶点只写入本材质，每个顶点仅重映射一次。
            std::unordered_map<u32,u32> local;
            for (const auto index : grp) {
                if (mapped[index]) continue;
                mapped[index] = true;
                auto& v = asset.vertices[index];
                for (usize k=0;k<8;++k) {
                    auto& j = k<4 ? v.joint_indices[k] : v.extra_indices[k-4];
                    const auto weight = k<4 ? v.joint_weights[k] : v.extra_weights[k-4];
                    if (!(weight>0)) { j=0; continue; }
                    if (!(j>=0 && j<static_cast<f32>(joint_count)))
                        return err(ErrorCode::InvalidArgument,"蒙皮索引无效");
                    const auto id = static_cast<u32>(j);
                    auto [it,added] = local.emplace(id,static_cast<u32>(sm.palette.size()));
                    if (added) sm.palette.push_back(id);
                    j = static_cast<f32>(it->second);
                }
            }
            if (sm.palette.size()>kDrawSkinJoints)
                return err(ErrorCode::InvalidArgument,"同材质骨骼超过 256 个，请拆分材质");
        }
        asset.indices.insert(asset.indices.end(), grp.begin(), grp.end());
        asset.submeshes.push_back(sm);
    }

    // 5. 按需解码引用的内嵌/外链贴图
    if (images_opt && images_opt->is_array()) {
        const auto& imgs = *images_opt->as_array();
        asset.images.resize(imgs.size());
        for (i32 img_idx : used_images) {
            if (img_idx < 0 || static_cast<usize>(img_idx) >= imgs.size()) continue;
            const auto& img_obj = imgs[static_cast<usize>(img_idx)];
            std::string mime;
            if (const auto* mv = img_obj.find("mimeType")) {
                if (auto s = mv->as_string()) mime = std::string{*s};
            }
            if (const auto* bvv = img_obj.find("bufferView")) {
                if (auto bvi = bvv->as_i64(); bvi && *bvi >= 0 && static_cast<usize>(*bvi) < views.size()) {
                    const auto& bv = views[static_cast<usize>(*bvi)];
                    if (bv.buffer >= 0 && static_cast<usize>(bv.buffer) < buffers.size()) {
                        const auto& buf = buffers[static_cast<usize>(bv.buffer)];
                        if (bv.byte_offset <= buf.size() && bv.byte_length <= (buf.size() - bv.byte_offset)) {
                            if (auto dec = sk_decode_image_auto({buf.data() + bv.byte_offset, bv.byte_length}, mime)) {
                                asset.images[static_cast<usize>(img_idx)] = std::move(*dec);
                            }
                        }
                    }
                }
            } else if (const auto* uv = img_obj.find("uri")) {
                if (auto us = uv->as_string()) {
                    if (us->starts_with("data:")) {
                        if (const usize comma = us->find(','); comma != std::string_view::npos) {
                            if (auto raw = sk_decode_base64(us->substr(comma + 1))) {
                                if (auto dec = sk_decode_image_auto(*raw, mime)) {
                                    asset.images[static_cast<usize>(img_idx)] = std::move(*dec);
                                }
                            }
                        }
                    } else if (auto raw = vfs.read_bytes(sk_join_path(base_dir, *us))) {
                        if (auto dec = sk_decode_image_auto(*raw, *us)) {
                            asset.images[static_cast<usize>(img_idx)] = std::move(*dec);
                        }
                    }
                }
            }
        }
    }

    // 6. 高速扁平解析全部动画片段
    if (const auto ait = slices.find("animations"); ait != slices.end()) {
        sk_parse_animations(ait->second, node_to_joint, accessors, views, buffers, asset.clips);
    }
    if (asset.clips.empty()) {
        AnimationClip bind{};
        bind.name = "Bind";
        bind.duration = 1.0f;
        asset.clips.push_back(std::move(bind));
    }

    // 默认优先选择 Stand / Idle 动作作为起始播放动作
    asset.default_clip_index = 0;
    for (usize i = 0; i < asset.clips.size(); ++i) {
        const std::string lower = sk_lower_ascii(asset.clips[i].name);
        if (lower.starts_with("stand") || lower.starts_with("idle")) {
            asset.default_clip_index = i;
            break;
        }
    }

    return asset;
}

} // namespace vx::engine
