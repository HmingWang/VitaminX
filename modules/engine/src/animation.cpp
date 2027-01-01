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

f32 normalize_clip_sample_time(f32 time_sec, f32 duration, bool looping) noexcept {
    if (duration <= 1e-5f) {
        return 0.0f;
    }
    if (looping) {
        f32 t = std::fmod(time_sec, duration);
        if (t < 0.0f) t += duration;
        return t;
    }
    return std::clamp(time_sec, 0.0f, duration);
}

bool equals_ignore_case_ascii_anim(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (usize i = 0; i < a.size(); ++i) {
        const auto ca = static_cast<unsigned char>(a[i]);
        const auto cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb)) return false;
    }
    return true;
}

std::string trim_ascii_whitespace(std::string_view raw) {
    usize begin = 0;
    usize end = raw.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(raw[begin]))) ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(raw[end - 1u]))) --end;
    return std::string{raw.substr(begin, end - begin)};
}

void sample_clip_locals(
    const Skeleton& skeleton,
    const AnimationClip& clip,
    f32 time_sec,
    std::vector<math::Transform>& out_locals,
    bool looping = false) {
    const usize joint_count = std::min(skeleton.joints.size(), kMaxSkinJoints);
    out_locals.resize(joint_count);
    for (usize i = 0; i < joint_count; ++i) {
        out_locals[i] = skeleton.joints[i].rest_local;
    }
    const f32 t = normalize_clip_sample_time(time_sec, clip.duration, looping);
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

bool AnimationStateMachine::remove_state(usize state_index) {
    if (state_index >= states.size()) return false;
    const std::string removed_name = states[state_index].name;
    states.erase(states.begin() + static_cast<std::ptrdiff_t>(state_index));
    std::erase_if(transitions, [&](const AnimationTransition& tr) {
        return tr.from_state == removed_name || tr.to_state == removed_name;
    });
    if (states.empty()) {
        current_state = 0;
        active = false;
    } else if (current_state > state_index) {
        --current_state;
    } else if (current_state >= states.size()) {
        current_state = states.size() - 1u;
    }
    return true;
}

bool AnimationStateMachine::rename_state(usize state_index, std::string_view new_name) {
    if (state_index >= states.size()) return false;
    const std::string trimmed = trim_ascii_whitespace(new_name);
    if (trimmed.empty()) return false;
    for (usize i = 0; i < states.size(); ++i) {
        if (i != state_index && states[i].name == trimmed) return false;
    }
    const std::string old_name = states[state_index].name;
    if (old_name == trimmed) return true;
    states[state_index].name = trimmed;
    for (auto& tr : transitions) {
        if (tr.from_state == old_name) tr.from_state = trimmed;
        if (tr.to_state == old_name) tr.to_state = trimmed;
    }
    return true;
}

void AnimationStateMachine::auto_layout_editor_nodes() {
    if (states.empty()) return;
    const usize cols = std::max<usize>(3u, static_cast<usize>(std::ceil(std::sqrt(static_cast<f32>(states.size())))));
    constexpr f32 kStepX = 210.0f;
    constexpr f32 kStepY = 115.0f;
    for (usize i = 0; i < states.size(); ++i) {
        const usize r = i / cols;
        const usize c = i % cols;
        states[i].editor_pos = {40.0f + static_cast<f32>(c) * kStepX, 40.0f + static_cast<f32>(r) * kStepY};
        states[i].has_editor_pos = true;
    }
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
    prev_looping = looping;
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

AnimationLayer* AnimatorComponent::find_layer(std::string_view name) noexcept {
    for (auto& layer : layers) {
        if (layer.name == name) return &layer;
    }
    return nullptr;
}

const AnimationLayer* AnimatorComponent::find_layer(std::string_view name) const noexcept {
    for (const auto& layer : layers) {
        if (layer.name == name) return &layer;
    }
    return nullptr;
}

AnimationLayer& AnimatorComponent::ensure_layer(std::string_view name, BoneMaskPreset preset) {
    if (auto* existing = find_layer(name)) {
        return *existing;
    }
    AnimationLayer layer{};
    layer.name = std::string{name};
    layer.mask.name = std::string{name};
    layer.mask.preset = preset;
    layer.mask.exclude_physics_bones = true;
    layers.push_back(std::move(layer));
    return layers.back();
}

bool AnimatorComponent::play_layer_clip(
    std::string_view layer_name,
    usize clip_idx,
    f32 target_w,
    f32 fade_in_sec,
    bool is_looping,
    bool auto_fade) {
    if (!asset || asset->clips.empty()) return false;
    auto* layer = find_layer(layer_name);
    if (!layer) return false;
    const usize clamped = std::min(clip_idx, asset->clips.size() - 1u);
    if (layer->weight > 1e-3f && fade_in_sec > 1e-4f && layer->clip_index != clamped) {
        layer->prev_clip_index = layer->clip_index;
        layer->prev_time_sec = layer->time_sec;
        layer->prev_looping = layer->looping;
        layer->blending = true;
        layer->blend_elapsed = 0.0f;
        layer->blend_duration = fade_in_sec;
    } else {
        layer->blending = false;
        layer->blend_elapsed = 0.0f;
    }
    layer->enabled = true;
    layer->clip_index = clamped;
    layer->clip_id = std::string{clip_stable_id(asset->clips[clamped])};
    layer->time_sec = 0.0f;
    layer->playing = true;
    layer->looping = is_looping;
    layer->auto_fade_out = auto_fade;
    layer->target_weight = math::saturate(target_w);
    if (fade_in_sec > 1e-4f) {
        layer->weight_blend_speed = std::max(0.01f, std::abs(layer->target_weight - layer->weight) / fade_in_sec);
    } else {
        layer->weight = layer->target_weight;
        layer->weight_blend_speed = 0.0f;
    }
    return true;
}

std::vector<f32> resolve_bone_mask_weights(
    const Skeleton& skeleton,
    const BoneMask& mask,
    const std::unordered_map<std::string, std::string>& humanoid_overrides) {
    const usize joint_count = std::min(skeleton.joints.size(), kMaxSkinJoints);
    std::vector<f32> weights(joint_count, 0.0f);
    if (joint_count == 0) return weights;

    auto lower_ascii = [](std::string_view sv) {
        std::string out;
        out.reserve(sv.size());
        for (char c : sv) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        return out;
    };
    auto norm_name = [&](std::string_view raw) {
        std::string out = lower_ascii(raw);
        if (const auto pos = out.find_last_of(':'); pos != std::string::npos) out.erase(0, pos + 1u);
        std::erase_if(out, [](char c) { return c == '_' || c == '.' || c == '-' || c == ' '; });
        for (std::string_view prefix : {"mixamorig", "bip001", "bip01", "jbip", "def"}) {
            if (out.starts_with(prefix)) out.erase(0, prefix.size());
        }
        return out;
    };
    std::vector<std::vector<usize>> children(joint_count);
    for (usize i = 0; i < joint_count; ++i) {
        const i32 p = skeleton.joints[i].parent_index;
        if (p >= 0 && static_cast<usize>(p) < joint_count) {
            children[static_cast<usize>(p)].push_back(i);
        }
    }
    auto fill_subtree = [&](usize root_idx, f32 val) {
        if (root_idx >= joint_count) return;
        std::vector<usize> stack{root_idx};
        std::vector<u8> visited(joint_count, 0u);
        while (!stack.empty()) {
            const usize cur = stack.back();
            stack.pop_back();
            if (visited[cur]) continue;
            visited[cur] = 1u;
            weights[cur] = val;
            for (usize c : children[cur]) stack.push_back(c);
        }
    };
    auto find_joint_exact_or_norm = [&](std::string_view name) -> std::optional<usize> {
        for (usize i = 0; i < joint_count; ++i) {
            if (skeleton.joints[i].name == name) return i;
        }
        const std::string target_norm = norm_name(name);
        if (target_norm.empty()) return std::nullopt;
        for (usize i = 0; i < joint_count; ++i) {
            if (norm_name(skeleton.joints[i].name) == target_norm) return i;
        }
        return std::nullopt;
    };
    auto find_slot = [&](std::string_view slot_key, std::initializer_list<const char*> aliases) -> std::optional<usize> {
        if (auto it = humanoid_overrides.find(std::string{slot_key}); it != humanoid_overrides.end() && !it->second.empty()) {
            if (auto idx = find_joint_exact_or_norm(it->second)) return idx;
        }
        for (const char* a : aliases) {
            for (usize i = 0; i < joint_count; ++i) {
                if (norm_name(skeleton.joints[i].name) == a) return i;
            }
        }
        return std::nullopt;
    };

    switch (mask.preset) {
    case BoneMaskPreset::FullBody:
        std::fill(weights.begin(), weights.end(), 1.0f);
        break;
    case BoneMaskPreset::UpperBody: {
        auto root = find_slot("Spine", {"spine", "spine01", "spine1", "cspine"});
        if (!root) root = find_slot("Chest", {"chest", "upperchest", "spine2", "spine02", "cchest"});
        if (!root) root = find_slot("Neck", {"neck", "cneck"});
        if (!root) root = find_slot("Head", {"head", "chead"});
        if (root) {
            fill_subtree(*root, 1.0f);
        } else {
            for (usize i = 0; i < joint_count; ++i) weights[i] = 1.0f;
        }
        break;
    }
    case BoneMaskPreset::LowerBody: {
        std::fill(weights.begin(), weights.end(), 1.0f);
        auto upper = find_slot("Spine", {"spine", "spine01", "spine1", "cspine"});
        if (!upper) upper = find_slot("Chest", {"chest", "upperchest", "spine2", "spine02", "cchest"});
        if (upper) fill_subtree(*upper, 0.0f);
        break;
    }
    case BoneMaskPreset::HeadOnly: {
        if (auto neck = find_slot("Neck", {"neck", "cneck"})) fill_subtree(*neck, 1.0f);
        else if (auto head = find_slot("Head", {"head", "chead"})) fill_subtree(*head, 1.0f);
        break;
    }
    case BoneMaskPreset::LeftArm: {
        auto lroot = find_slot("LeftShoulder", {"leftshoulder", "lclavicle", "shoulderl", "claviclel"});
        if (!lroot) lroot = find_slot("LeftUpperArm", {"leftarm", "leftupperarm", "lupperarm", "upperarml"});
        if (lroot) fill_subtree(*lroot, 1.0f);
        break;
    }
    case BoneMaskPreset::RightArm: {
        auto rroot = find_slot("RightShoulder", {"rightshoulder", "rclavicle", "shoulderr", "clavicler"});
        if (!rroot) rroot = find_slot("RightUpperArm", {"rightarm", "rightupperarm", "rupperarm", "upperarmr"});
        if (rroot) fill_subtree(*rroot, 1.0f);
        break;
    }
    case BoneMaskPreset::Custom:
        break;
    }

    // 自定义包含/排除子树
    for (const auto& inc : mask.include_roots) {
        if (auto idx = find_joint_exact_or_norm(inc)) fill_subtree(*idx, 1.0f);
    }
    for (const auto& exc : mask.exclude_roots) {
        if (auto idx = find_joint_exact_or_norm(exc)) fill_subtree(*idx, 0.0f);
    }
    // 单骨骼权重覆写
    for (const auto& [bname, w] : mask.bone_weights) {
        if (auto idx = find_joint_exact_or_norm(bname)) {
            weights[*idx] = math::saturate(w);
        }
    }
    // 默认保护 _Phy 物理骨及其后代，防止头发/裙装模拟被覆盖
    if (mask.exclude_physics_bones) {
        for (usize i = 0; i < joint_count; ++i) {
            const std::string lname = lower_ascii(skeleton.joints[i].name);
            if (lname.find("_phy") != std::string::npos) {
                fill_subtree(i, 0.0f);
            }
        }
    }
    return weights;
}

void evaluate_animation(
    const Skeleton& skeleton,
    const AnimationClip& clip,
    f32 time_sec,
    std::array<math::Mat4, kMaxSkinJoints>& out_palette,
    bool looping) {
    evaluate_animation_ex(skeleton, clip, time_sec, out_palette, nullptr, looping);
}

void evaluate_animation_ex(
    const Skeleton& skeleton,
    const AnimationClip& clip,
    f32 time_sec,
    std::array<math::Mat4, kMaxSkinJoints>& out_palette,
    std::array<math::Mat4, kMaxSkinJoints>* out_global_poses,
    bool looping) {
    const usize joint_count = std::min(skeleton.joints.size(), kMaxSkinJoints);
    if (joint_count == 0) {
        out_palette.fill(math::Mat4::identity());
        if (out_global_poses) out_global_poses->fill(math::Mat4::identity());
        return;
    }
    std::vector<math::Transform> locals;
    sample_clip_locals(skeleton, clip, time_sec, locals, looping);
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
    std::array<math::Mat4, kMaxSkinJoints>* out_global_poses,
    bool looping_a,
    bool looping_b) {
    const usize joint_count = std::min(skeleton.joints.size(), kMaxSkinJoints);
    if (joint_count == 0) {
        out_palette.fill(math::Mat4::identity());
        if (out_global_poses) out_global_poses->fill(math::Mat4::identity());
        return;
    }
    const f32 w = math::saturate(blend_weight);
    std::vector<math::Transform> locals_a, locals_b, blended(joint_count);
    sample_clip_locals(skeleton, clip_a, time_a, locals_a, looping_a);
    sample_clip_locals(skeleton, clip_b, time_b, locals_b, looping_b);
    for (usize i = 0; i < joint_count; ++i) {
        blended[i].position = math::lerp(locals_a[i].position, locals_b[i].position, w);
        blended[i].rotation = math::slerp(locals_a[i].rotation, locals_b[i].rotation, w);
        blended[i].scale = math::lerp(locals_a[i].scale, locals_b[i].scale, w);
    }
    finalize_palette(skeleton, blended, out_palette, out_global_poses);
}

namespace {

void sample_multi_blended_locals(
    const Skeleton& skeleton,
    std::span<const AnimationClip* const> clips,
    std::span<const f32> times,
    std::span<const f32> weights,
    std::vector<math::Transform>& out_locals,
    bool looping) {
    const usize joint_count = std::min(skeleton.joints.size(), kMaxSkinJoints);
    out_locals.resize(joint_count);
    const usize n = std::min({clips.size(), times.size(), weights.size()});
    if (n == 0 || joint_count == 0) {
        for (usize i = 0; i < joint_count; ++i) out_locals[i] = skeleton.joints[i].rest_local;
        return;
    }

    f32 w_sum = 0.0f;
    for (usize k = 0; k < n; ++k) {
        if (clips[k] && weights[k] > 1e-6f) w_sum += weights[k];
    }
    if (w_sum <= 1e-6f) {
        for (usize i = 0; i < joint_count; ++i) out_locals[i] = skeleton.joints[i].rest_local;
        return;
    }

    std::vector<math::Transform> sample_locals;
    std::vector<math::Quat> ref_rots(joint_count, math::Quat::identity());
    std::vector<math::Vec4> accum_rots(joint_count, {0.0f, 0.0f, 0.0f, 0.0f});
    bool has_ref = false;

    for (usize i = 0; i < joint_count; ++i) {
        out_locals[i].position = math::Vec3::zero();
        out_locals[i].scale = math::Vec3::zero();
        out_locals[i].rotation = math::Quat::identity();
    }

    for (usize k = 0; k < n; ++k) {
        if (!clips[k] || weights[k] <= 1e-6f) continue;
        const f32 wk = weights[k] / w_sum;
        sample_clip_locals(skeleton, *clips[k], times[k], sample_locals, looping);
        for (usize i = 0; i < joint_count; ++i) {
            out_locals[i].position += sample_locals[i].position * wk;
            out_locals[i].scale += sample_locals[i].scale * wk;
            math::Quat q = sample_locals[i].rotation.normalize();
            if (!has_ref) {
                ref_rots[i] = q;
            } else {
                const f32 dot = ref_rots[i].x * q.x + ref_rots[i].y * q.y +
                                ref_rots[i].z * q.z + ref_rots[i].w * q.w;
                if (dot < 0.0f) {
                    q = {-q.x, -q.y, -q.z, -q.w};
                }
            }
            accum_rots[i].x += q.x * wk;
            accum_rots[i].y += q.y * wk;
            accum_rots[i].z += q.z * wk;
            accum_rots[i].w += q.w * wk;
        }
        has_ref = true;
    }

    for (usize i = 0; i < joint_count; ++i) {
        const auto& a = accum_rots[i];
        out_locals[i].rotation = math::Quat{a.x, a.y, a.z, a.w}.normalize();
    }
}

void advance_blend_space_locals(
    AnimatorComponent& anim,
    const BlendSpace& space,
    math::Vec2 input,
    f32 dt,
    std::vector<math::Transform>& out_locals) {
    const auto& sk = anim.asset->skeleton;
    const auto& clips = anim.asset->clips;
    anim.last_blend_weights = compute_blend_space_weights(*anim.asset, space, input);
    if (anim.last_blend_weights.empty()) {
        sample_clip_locals(sk, clips[std::min(anim.clip_index, clips.size() - 1u)], anim.time_sec, out_locals, false);
        return;
    }

    const f32 prev_phase = anim.blend_phase;
    const f32 prev_unsynced = anim.blend_unsynced_time;
    bool phase_wrapped = false;
    bool unsynced_wrapped = false;

    const auto& dominant = anim.last_blend_weights.front();
    const auto& dom_clip = clips[dominant.clip_index];
    const f32 dom_dur = std::max(dom_clip.duration, 1e-4f);
    const f32 dom_speed_scale = std::max(0.05f, dominant.speed_scale);

    // 计算参与相位同步项的加权有效周期，确保不同步速/周期的动作步态对齐
    f32 sync_w_sum = 0.0f;
    f32 eff_dur_sum = 0.0f;
    if (space.phase_sync) {
        for (const auto& bw : anim.last_blend_weights) {
            if (!bw.sync_phase) continue;
            const f32 d = clips[bw.clip_index].duration;
            if (d <= 1e-4f) continue;
            const f32 s = std::max(0.05f, bw.speed_scale);
            sync_w_sum += bw.weight;
            eff_dur_sum += bw.weight * (d / s);
        }
    }
    const f32 eff_dur = (sync_w_sum > 1e-5f) ? std::max(1e-4f, eff_dur_sum / sync_w_sum) : (dom_dur / dom_speed_scale);

    if (anim.playing && dt > 0.0f) {
        const f32 adv = dt * anim.speed;
        anim.blend_unsynced_time += adv;
        if (space.phase_sync && sync_w_sum > 1e-5f) {
            f32 next_phase = anim.blend_phase + adv / eff_dur;
            if (next_phase >= 1.0f || next_phase < 0.0f) {
                phase_wrapped = true;
                next_phase = std::fmod(next_phase, 1.0f);
                if (next_phase < 0.0f) next_phase += 1.0f;
            }
            anim.blend_phase = next_phase;
        }
        const f32 prev_u_t = std::fmod(std::max(0.0f, prev_unsynced * dom_speed_scale), dom_dur);
        const f32 next_u_t = std::fmod(std::max(0.0f, anim.blend_unsynced_time * dom_speed_scale), dom_dur);
        unsynced_wrapped = (next_u_t < prev_u_t);

        const bool use_phase_for_dom = space.phase_sync && dominant.sync_phase && sync_w_sum > 1e-5f;
        const f32 ev_prev = use_phase_for_dom ? (prev_phase * dom_dur) : prev_u_t;
        const f32 ev_next = use_phase_for_dom ? (anim.blend_phase * dom_dur) : next_u_t;
        const bool ev_wrap = use_phase_for_dom ? phase_wrapped : unsynced_wrapped;
        collect_crossed_events(dom_clip, ev_prev, ev_next, ev_wrap, anim.fired_events);
        if (!anim.fired_events.empty()) {
            anim.last_event_name = anim.fired_events.back();
            anim.event_count += static_cast<u64>(anim.fired_events.size());
        }
    }

    std::vector<const AnimationClip*> bs_clips;
    std::vector<f32> bs_times;
    std::vector<f32> bs_weights;
    bs_clips.reserve(anim.last_blend_weights.size());
    bs_times.reserve(anim.last_blend_weights.size());
    bs_weights.reserve(anim.last_blend_weights.size());
    for (const auto& bw : anim.last_blend_weights) {
        const auto& c = clips[bw.clip_index];
        const f32 dur = std::max(c.duration, 1e-4f);
        const f32 sp = std::max(0.05f, bw.speed_scale);
        const bool use_phase = space.phase_sync && bw.sync_phase && sync_w_sum > 1e-5f;
        f32 t = use_phase
                    ? (anim.blend_phase * dur)
                    : std::fmod(std::max(0.0f, anim.blend_unsynced_time * sp), dur);
        if (t < 0.0f) t += dur;
        bs_clips.push_back(&c);
        bs_times.push_back(t);
        bs_weights.push_back(bw.weight);
    }

    sample_multi_blended_locals(sk, bs_clips, bs_times, bs_weights, out_locals, true);
    anim.clip_index = dominant.clip_index;
    anim.time_sec = bs_times.front();
}

} // namespace

std::vector<BlendSpaceWeight> compute_blend_space_weights(
    const SkeletonAsset& asset,
    const BlendSpace& space,
    math::Vec2 input) {
    struct ResolvedSample {
        usize sample_index{};
        usize clip_index{};
        math::Vec2 pos{};
        f32 speed_scale{1.0f};
        bool sync_phase{true};
    };

    std::vector<ResolvedSample> resolved;
    resolved.reserve(space.samples.size());
    for (usize i = 0; i < space.samples.size(); ++i) {
        const auto& s = space.samples[i];
        const auto idx = find_clip_index(asset, s.clip_id);
        if (!idx || *idx >= asset.clips.size()) continue;
        resolved.push_back(ResolvedSample{
            .sample_index = i,
            .clip_index = *idx,
            .pos = s.position,
            .speed_scale = s.speed_scale,
            .sync_phase = s.sync_phase,
        });
    }

    std::vector<BlendSpaceWeight> out;
    if (resolved.empty()) return out;
    if (resolved.size() == 1u) {
        out.push_back({resolved[0].sample_index, resolved[0].clip_index, 1.0f,
                       resolved[0].sync_phase, resolved[0].speed_scale});
        return out;
    }

    if (space.type == BlendSpaceType::Blend1D) {
        std::sort(resolved.begin(), resolved.end(),
                  [](const ResolvedSample& a, const ResolvedSample& b) { return a.pos.x < b.pos.x; });
        const f32 x = input.x;
        if (x <= resolved.front().pos.x) {
            out.push_back({resolved.front().sample_index, resolved.front().clip_index, 1.0f,
                           resolved.front().sync_phase, resolved.front().speed_scale});
            return out;
        }
        if (x >= resolved.back().pos.x) {
            out.push_back({resolved.back().sample_index, resolved.back().clip_index, 1.0f,
                           resolved.back().sync_phase, resolved.back().speed_scale});
            return out;
        }
        for (usize i = 0; i + 1u < resolved.size(); ++i) {
            const auto& a = resolved[i];
            const auto& b = resolved[i + 1u];
            if (x >= a.pos.x && x <= b.pos.x) {
                const f32 span = b.pos.x - a.pos.x;
                const f32 t = (span > 1e-6f) ? math::saturate((x - a.pos.x) / span) : 0.0f;
                const f32 wa = 1.0f - t;
                const f32 wb = t;
                if (wa > 1e-5f) out.push_back({a.sample_index, a.clip_index, wa, a.sync_phase, a.speed_scale});
                if (wb > 1e-5f) out.push_back({b.sample_index, b.clip_index, wb, b.sync_phase, b.speed_scale});
                std::sort(out.begin(), out.end(),
                          [](const BlendSpaceWeight& l, const BlendSpaceWeight& r) { return l.weight > r.weight; });
                return out;
            }
        }
        return out;
    }

    // 2D Gradient Band Interpolation（Johansen 2009）
    const usize n = resolved.size();
    std::vector<f32> raw_w(n, 0.0f);
    f32 sum_w = 0.0f;
    for (usize i = 0; i < n; ++i) {
        f32 min_h = 1.0f;
        const math::Vec2 pi = resolved[i].pos;
        const math::Vec2 v_ip = input - pi;
        for (usize j = 0; j < n; ++j) {
            if (i == j) continue;
            const math::Vec2 v_ij = resolved[j].pos - pi;
            const f32 len_sq = v_ij.x * v_ij.x + v_ij.y * v_ij.y;
            if (len_sq <= 1e-8f) continue;
            const f32 proj = (v_ip.x * v_ij.x + v_ip.y * v_ij.y) / len_sq;
            const f32 h = std::clamp(1.0f - proj, 0.0f, 1.0f);
            min_h = std::min(min_h, h);
        }
        raw_w[i] = min_h;
        sum_w += min_h;
    }

    if (sum_w <= 1e-6f) {
        usize nearest = 0;
        f32 best_sq = std::numeric_limits<f32>::max();
        for (usize i = 0; i < n; ++i) {
            const math::Vec2 d = input - resolved[i].pos;
            const f32 d_sq = d.x * d.x + d.y * d.y;
            if (d_sq < best_sq) {
                best_sq = d_sq;
                nearest = i;
            }
        }
        out.push_back({resolved[nearest].sample_index, resolved[nearest].clip_index, 1.0f,
                       resolved[nearest].sync_phase, resolved[nearest].speed_scale});
        return out;
    }

    for (usize i = 0; i < n; ++i) {
        const f32 w = raw_w[i] / sum_w;
        if (w > 1e-4f) {
            out.push_back({resolved[i].sample_index, resolved[i].clip_index, w,
                           resolved[i].sync_phase, resolved[i].speed_scale});
        }
    }
    std::sort(out.begin(), out.end(),
              [](const BlendSpaceWeight& a, const BlendSpaceWeight& b) { return a.weight > b.weight; });
    if (out.size() > 4u) out.resize(4u);

    f32 norm_sum = 0.0f;
    for (const auto& bw : out) norm_sum += bw.weight;
    if (norm_sum > 1e-6f) {
        for (auto& bw : out) bw.weight /= norm_sum;
    }
    return out;
}

void evaluate_multi_blended_animation(
    const Skeleton& skeleton,
    std::span<const AnimationClip* const> clips,
    std::span<const f32> times,
    std::span<const f32> weights,
    std::array<math::Mat4, kMaxSkinJoints>& out_palette,
    std::array<math::Mat4, kMaxSkinJoints>* out_global_poses,
    bool looping) {
    const usize joint_count = std::min(skeleton.joints.size(), kMaxSkinJoints);
    if (joint_count == 0) {
        out_palette.fill(math::Mat4::identity());
        if (out_global_poses) out_global_poses->fill(math::Mat4::identity());
        return;
    }
    std::vector<math::Transform> locals;
    sample_multi_blended_locals(skeleton, clips, times, weights, locals, looping);
    finalize_palette(skeleton, locals, out_palette, out_global_poses);
}

void evaluate_blend_space_step(
    AnimatorComponent& anim,
    const BlendSpace& space,
    math::Vec2 input,
    f32 dt) {
    anim.fired_events.clear();
    if (!anim.asset || anim.asset->clips.empty()) {
        anim.last_blend_weights.clear();
        return;
    }
    std::vector<math::Transform> bs_locals;
    advance_blend_space_locals(anim, space, input, dt, bs_locals);
    finalize_palette(anim.asset->skeleton, bs_locals, anim.bone_palette, &anim.global_bone_poses);
}

void set_facial_preset(
    FacialExpressionState& facial,
    FacialPreset preset,
    f32 hold_sec,
    f32 blend_speed) noexcept {
    facial.active_preset = preset;
    facial.use_preset_smoothing = true;
    facial.preset_blend_speed = std::max(0.5f, blend_speed);
    facial.expression_hold_timer = std::max(0.0f, hold_sec);

    facial.target_smile = 0.0f;
    facial.target_jaw_open = 0.0f;
    facial.target_brow_up = 0.0f;
    facial.target_brow_down = 0.0f;
    facial.target_squint = 0.0f;

    switch (preset) {
    case FacialPreset::Neutral:
        break;
    case FacialPreset::Happy:
        facial.target_smile = 0.85f;
        facial.target_squint = 0.30f;
        break;
    case FacialPreset::Angry:
        facial.target_brow_down = 0.85f;
        facial.target_squint = 0.35f;
        facial.target_jaw_open = 0.15f;
        break;
    case FacialPreset::Surprised:
        facial.target_brow_up = 0.90f;
        facial.target_jaw_open = 0.65f;
        break;
    case FacialPreset::Pain:
        facial.target_brow_down = 0.75f;
        facial.target_squint = 0.85f;
        facial.target_jaw_open = 0.45f;
        break;
    case FacialPreset::Focused:
        facial.target_brow_down = 0.45f;
        facial.target_squint = 0.25f;
        break;
    case FacialPreset::Exhausted:
        facial.target_brow_up = 0.25f;
        facial.target_jaw_open = 0.30f;
        facial.target_squint = 0.40f;
        break;
    }
}

void trigger_animator_hit_flash(
    AnimatorComponent& anim,
    math::Color color,
    f32 intensity) noexcept {
    anim.hit_flash_color = color;
    anim.hit_flash_intensity = std::max(anim.hit_flash_intensity, math::saturate(intensity));
}

void update_facial_morphs(AnimatorComponent& anim, f32 dt) {
    if (!anim.asset || anim.asset->geometry().morph_targets.empty()) {
        return;
    }
    const auto& targets = anim.asset->geometry().morph_targets;
    const usize tcount = targets.size();
    auto& facial = anim.facial;

    // 0. 驱动表情预设平滑融合与自动回归平静
    if (facial.expression_hold_timer > 0.0f && dt > 0.0f) {
        facial.expression_hold_timer -= dt;
        if (facial.expression_hold_timer <= 0.0f) {
            facial.expression_hold_timer = 0.0f;
            set_facial_preset(facial, FacialPreset::Neutral, 0.0f, facial.preset_blend_speed);
        }
    }
    if (facial.use_preset_smoothing && dt > 0.0f) {
        const f32 alpha = 1.0f - std::exp(-std::max(0.5f, facial.preset_blend_speed) * dt);
        facial.smile = math::lerp(facial.smile, facial.target_smile, alpha);
        facial.jaw_open = math::lerp(facial.jaw_open, facial.target_jaw_open, alpha);
        facial.brow_up = math::lerp(facial.brow_up, facial.target_brow_up, alpha);
        facial.brow_down = math::lerp(facial.brow_down, facial.target_brow_down, alpha);
        facial.squint = math::lerp(facial.squint, facial.target_squint, alpha);
        auto snap = [](f32& v, f32 tgt) {
            if (std::abs(v - tgt) < 1e-3f) v = tgt;
        };
        snap(facial.smile, facial.target_smile);
        snap(facial.jaw_open, facial.target_jaw_open);
        snap(facial.brow_up, facial.target_brow_up);
        snap(facial.brow_down, facial.target_brow_down);
        snap(facial.squint, facial.target_squint);
    }

    // 1. 驱动自动眨眼状态机（快速闭合 + 柔和睁开）
    if (anim.playing && facial.auto_blink && dt > 0.0f) {
        const f32 dur = std::max(0.08f, facial.blink_duration);
        if (facial.blink_phase < 0.0f) {
            facial.blink_timer -= dt;
            if (facial.blink_timer <= 0.0f) {
                facial.blink_phase = 0.0f;
                const f32 seed_val = std::abs(std::sin(
                    (anim.time_sec + 1.37f) * 12.9898f +
                    static_cast<f32>(anim.event_count) * 78.233f) * 43758.5453f);
                const f32 frac = seed_val - std::floor(seed_val);
                const f32 lo = std::max(0.5f, std::min(facial.blink_interval_min, facial.blink_interval_max));
                const f32 hi = std::max(lo, facial.blink_interval_max);
                facial.blink_timer = lo + (hi - lo) * frac;
            }
            facial.current_blink_weight = 0.0f;
        } else {
            facial.blink_phase += dt;
            if (facial.blink_phase >= dur) {
                facial.blink_phase = -1.0f;
                facial.current_blink_weight = 0.0f;
            } else {
                const f32 u = facial.blink_phase / dur;
                constexpr f32 kCloseFrac = 0.42f;
                if (u <= kCloseFrac) {
                    const f32 s = u / kCloseFrac;
                    facial.current_blink_weight = s * s * (3.0f - 2.0f * s);
                } else {
                    const f32 s = 1.0f - (u - kCloseFrac) / (1.0f - kCloseFrac);
                    facial.current_blink_weight = s * s * (3.0f - 2.0f * s);
                }
            }
        }
    } else if (!facial.auto_blink) {
        facial.blink_phase = -1.0f;
        facial.current_blink_weight = 0.0f;
    }

    // 2. 首次初始化时以各通道默认权重作为基线（与顶点缓冲初始静态烘焙状态对齐）
    if (facial.applied_weights.size() != tcount) {
        facial.applied_weights.resize(tcount);
        for (usize i = 0; i < tcount; ++i) {
            facial.applied_weights[i] = targets[i].default_weight;
        }
        facial.morphed_vertices.clear();
        facial.dirty_vertex_begin = 0;
        facial.dirty_vertex_end = 0;
        facial.gpu_dirty = false;
    }

    auto to_lower = [](std::string_view sv) {
        std::string out;
        out.reserve(sv.size());
        for (char c : sv) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        return out;
    };

    // 3. 计算各通道目标权重并与已应用权重求差
    bool any_changed = false;
    std::vector<f32> diffs(tcount, 0.0f);
    std::vector<f32> desired(tcount, 0.0f);
    for (usize i = 0; i < tcount; ++i) {
        const auto& ch = targets[i];
        f32 w = ch.default_weight;
        if (auto it = facial.custom_weights.find(ch.name); it != facial.custom_weights.end()) {
            w = it->second;
        } else {
            const std::string low = to_lower(ch.name);
            const bool is_combo = (low.find("cbs_") != std::string::npos);
            if (!is_combo) {
                if (low.find("blink") != std::string::npos ||
                    low.find("eyelidcloseupper") != std::string::npos) {
                    w += facial.current_blink_weight;
                }
                if (low.find("mouthsmile") != std::string::npos ||
                    low.find("smile") != std::string::npos) {
                    w += facial.smile;
                }
                if (low.find("jawopen") != std::string::npos &&
                    low.find("jawopenwide") == std::string::npos) {
                    w += facial.jaw_open;
                }
                if (low.find("browinnerup") != std::string::npos ||
                    low.find("browouterup") != std::string::npos ||
                    low.find("browup") != std::string::npos) {
                    w += facial.brow_up;
                }
                if (low.find("browdown") != std::string::npos) {
                    w += facial.brow_down;
                }
                if (low.find("eyesquint") != std::string::npos ||
                    low.find("cheeksquint") != std::string::npos ||
                    low.find("squint") != std::string::npos) {
                    w += facial.squint;
                }
            }
        }
        w = std::clamp(w, 0.0f, 1.0f);
        desired[i] = w;
        const f32 d = w - facial.applied_weights[i];
        if (std::abs(d) >= 1e-4f) {
            diffs[i] = d;
            any_changed = true;
        }
    }
    if (!any_changed) {
        return;
    }

    // 4. 延迟克隆顶点缓冲并增量累加受影响顶点与法线，记录最小脏区间
    const usize vcount = anim.asset->geometry().vertices.size();
    if (facial.morphed_vertices.size() != vcount) {
        facial.morphed_vertices = anim.asset->geometry().vertices;
    }
    u32 min_vi = static_cast<u32>(vcount);
    u32 max_vi = 0;
    std::vector<u32> touched_verts;
    for (usize i = 0; i < tcount; ++i) {
        const f32 d = diffs[i];
        if (d == 0.0f) continue;
        for (const auto& md : targets[i].deltas) {
            if (md.vertex_index >= vcount) continue;
            auto& v = facial.morphed_vertices[md.vertex_index];
            v.position += md.position_delta * d;
            if (math::length_sq(md.normal_delta) > 1e-12f) {
                v.normal += md.normal_delta * d;
                touched_verts.push_back(md.vertex_index);
            }
            min_vi = std::min(min_vi, md.vertex_index);
            max_vi = std::max(max_vi, md.vertex_index);
        }
        facial.applied_weights[i] = desired[i];
    }
    for (const u32 vi : touched_verts) {
        auto& v = facial.morphed_vertices[vi];
        v.normal = math::normalize_safe(v.normal, anim.asset->geometry().vertices[vi].normal);
    }
    if (min_vi <= max_vi && min_vi < vcount) {
        const u32 new_begin = min_vi;
        const u32 new_end = std::min<u32>(max_vi + 1u, static_cast<u32>(vcount));
        if (facial.gpu_dirty && facial.dirty_vertex_begin < facial.dirty_vertex_end) {
            facial.dirty_vertex_begin = std::min(facial.dirty_vertex_begin, new_begin);
            facial.dirty_vertex_end = std::max(facial.dirty_vertex_end, new_end);
        } else {
            facial.dirty_vertex_begin = new_begin;
            facial.dirty_vertex_end = new_end;
        }
        facial.gpu_dirty = true;
    }
}

std::string_view clip_stable_id(const AnimationClip& clip) noexcept {
    return !clip.source_id.empty() ? std::string_view{clip.source_id} : std::string_view{clip.name};
}

void ensure_clip_ids(std::vector<AnimationClip>& clips) {
    std::unordered_set<std::string> used;
    used.reserve(clips.size());
    for (const auto& clip : clips) {
        if (!clip.source_id.empty()) {
            used.insert(clip.source_id);
        }
    }
    for (auto& clip : clips) {
        if (!clip.source_id.empty()) continue;
        const std::string base = clip.name.empty() ? std::string{"clip"} : clip.name;
        std::string candidate = base;
        usize suffix = 2;
        while (used.contains(candidate)) {
            candidate = std::format("{}#{}", base, suffix++);
        }
        clip.source_id = candidate;
        used.insert(std::move(candidate));
    }
}

std::shared_ptr<SkeletonAsset> clone_animation_asset(const std::shared_ptr<SkeletonAsset>& source) {
    if (!source) return {};
    auto copy = std::make_shared<SkeletonAsset>();
    copy->geometry_owner = source->geometry_owner ? source->geometry_owner : source;
    copy->bounds = source->bounds;
    copy->skeleton = source->skeleton;
    copy->clips = source->clips;
    copy->default_clip_index = source->default_clip_index;
    return copy;
}

std::optional<usize> find_clip_by_id(const SkeletonAsset& asset, std::string_view stable_id) noexcept {
    if (stable_id.empty()) return std::nullopt;
    const auto& clips = asset.clips;
    for (usize i = 0; i < clips.size(); ++i) {
        if (clip_stable_id(clips[i]) == stable_id) return i;
    }
    for (usize i = 0; i < clips.size(); ++i) {
        if (equals_ignore_case_ascii_anim(clip_stable_id(clips[i]), stable_id)) return i;
    }
    return std::nullopt;
}

std::optional<usize> find_clip_by_display_name(const SkeletonAsset& asset, std::string_view display_name) noexcept {
    if (display_name.empty()) return std::nullopt;
    const auto& clips = asset.clips;
    for (usize i = 0; i < clips.size(); ++i) {
        if (clips[i].name == display_name) return i;
    }
    for (usize i = 0; i < clips.size(); ++i) {
        if (equals_ignore_case_ascii_anim(clips[i].name, display_name)) return i;
    }
    return std::nullopt;
}

std::optional<usize> find_clip_index(const SkeletonAsset& asset, std::string_view name_or_id) noexcept {
    if (name_or_id.empty()) return std::nullopt;
    if (auto index = find_clip_by_id(asset, name_or_id)) return index;
    return find_clip_by_display_name(asset, name_or_id);
}

void sort_animation_events(std::vector<AnimationEvent>& events) {
    std::stable_sort(events.begin(), events.end(),
        [](const AnimationEvent& a, const AnimationEvent& b) {
            return a.time_sec < b.time_sec;
        });
}

namespace {

void capture_state_machine_clip_ids(AnimationStateMachine& sm, const std::vector<AnimationClip>& clips) {
    for (auto& st : sm.states) {
        if (st.clip_id.empty() && st.clip_index < clips.size()) {
            st.clip_id = std::string{clip_stable_id(clips[st.clip_index])};
        }
    }
}

void capture_animator_clip_ids(AnimatorComponent& anim) {
    if (!anim.asset) return;
    const auto& clips = anim.asset->clips;
    capture_state_machine_clip_ids(anim.state_machine, clips);
    for (auto& layer : anim.layers) {
        if (layer.clip_id.empty() && layer.clip_index < clips.size()) {
            layer.clip_id = std::string{clip_stable_id(clips[layer.clip_index])};
        }
        capture_state_machine_clip_ids(layer.state_machine, clips);
    }
}

void rebind_state_machine_clips(AnimationStateMachine& sm, const SkeletonAsset& asset, usize fallback_idx) {
    const auto& clips = asset.clips;
    for (auto& st : sm.states) {
        if (clips.empty()) {
            st.clip_index = 0;
            continue;
        }
        if (!st.clip_id.empty()) {
            if (auto resolved = find_clip_index(asset, st.clip_id)) {
                st.clip_index = *resolved;
                st.clip_id = std::string{clip_stable_id(clips[*resolved])};
            } else {
                // 保留原 clip_id，便于后续恢复被删除剪辑时自动重新连接
                st.clip_index = fallback_idx;
            }
        } else {
            st.clip_index = std::min(st.clip_index, clips.size() - 1u);
            st.clip_id = std::string{clip_stable_id(clips[st.clip_index])};
        }
    }
}

void rebind_animator_clip_refs(AnimatorComponent& anim, bool reset_layer_blend = false) {
    if (!anim.asset) return;
    const auto& clips = anim.asset->clips;
    const usize fallback_idx = clips.empty()
                                   ? 0u
                                   : std::min(anim.asset->default_clip_index, clips.size() - 1u);
    rebind_state_machine_clips(anim.state_machine, *anim.asset, fallback_idx);
    for (auto& layer : anim.layers) {
        if (clips.empty()) {
            layer.clip_index = 0;
            layer.time_sec = 0.0f;
            layer.blending = false;
        } else if (!layer.clip_id.empty()) {
            if (auto resolved = find_clip_index(*anim.asset, layer.clip_id)) {
                layer.clip_index = *resolved;
                layer.clip_id = std::string{clip_stable_id(clips[*resolved])};
            } else {
                layer.clip_index = fallback_idx;
                layer.time_sec = 0.0f;
                layer.blending = false;
            }
        } else {
            layer.clip_index = std::min(layer.clip_index, clips.size() - 1u);
            layer.clip_id = std::string{clip_stable_id(clips[layer.clip_index])};
        }
        if (reset_layer_blend) {
            layer.blending = false;
        }
        rebind_state_machine_clips(layer.state_machine, *anim.asset, fallback_idx);
    }
}

} // namespace

usize resolve_state_clip_index(const SkeletonAsset& asset, const AnimationState& state) noexcept {
    if (asset.clips.empty()) return 0;
    if (!state.clip_id.empty()) {
        if (auto resolved = find_clip_index(asset, state.clip_id)) {
            return *resolved;
        }
    }
    return std::min(state.clip_index, asset.clips.size() - 1u);
}

void sync_animator_clip_references(AnimatorComponent& anim) {
    if (!anim.asset) return;
    capture_animator_clip_ids(anim);
    rebind_animator_clip_refs(anim, false);
}

void apply_animator_clip_overrides(AnimatorComponent& anim) {
    if (!anim.asset) return;
    bool needs_mutation = false;
    for (const auto& clip : anim.asset->clips) {
        const std::string_view id = clip_stable_id(clip);
        if (clip.source_id.empty()) {
            needs_mutation = true;
            break;
        }
        if (anim.deleted_clip_ids.contains(std::string{id})) {
            needs_mutation = true;
            break;
        }
        if (anim.clip_renames.contains(std::string{id})) {
            needs_mutation = true;
            break;
        }
        if (anim.clip_event_overrides.contains(std::string{id}) ||
            anim.clip_event_overrides.contains(clip.name)) {
            needs_mutation = true;
            break;
        }
    }
    if (!needs_mutation) return;

    if (anim.asset.use_count() > 1) {
        anim.asset = clone_animation_asset(anim.asset);
    }
    auto& clips = anim.asset->clips;
    ensure_clip_ids(clips);
    capture_animator_clip_ids(anim);

    const std::string active_id = anim.clip_index < clips.size()
                                      ? std::string{clip_stable_id(clips[anim.clip_index])}
                                      : std::string{};
    const usize old_clip_index = anim.clip_index;
    const auto default_index = anim.asset->default_clip_index;
    const std::string default_id = default_index < clips.size()
                                       ? std::string{clip_stable_id(clips[default_index])}
                                       : std::string{};

    usize erased_count = 0;
    if (!anim.deleted_clip_ids.empty()) {
        erased_count = std::erase_if(clips, [&](const AnimationClip& clip) {
            return anim.deleted_clip_ids.contains(std::string{clip_stable_id(clip)});
        });
        anim.asset->default_clip_index = find_clip_by_id(*anim.asset, default_id).value_or(0);
    }

    for (auto& clip : clips) {
        const std::string id{clip_stable_id(clip)};
        if (const auto rit = anim.clip_renames.find(id); rit != anim.clip_renames.end() && !rit->second.empty()) {
            clip.name = rit->second;
        }
        const auto eit = anim.clip_event_overrides.find(id);
        const auto fallback_it = (eit == anim.clip_event_overrides.end())
                                     ? anim.clip_event_overrides.find(clip.name)
                                     : anim.clip_event_overrides.end();
        const auto chosen = (eit != anim.clip_event_overrides.end()) ? eit : fallback_it;
        if (chosen != anim.clip_event_overrides.end()) {
            clip.events = chosen->second;
            const f32 max_t = std::max(clip.duration, 0.0f);
            for (auto& ev : clip.events) {
                ev.time_sec = std::clamp(ev.time_sec, 0.0f, max_t);
            }
            sort_animation_events(clip.events);
        }
    }

    if (clips.empty()) {
        anim.clip_index = 0;
        anim.time_sec = 0.0f;
        anim.blending = false;
        anim.has_prev_root_pos_ = false;
        anim.prev_root_clip_ = std::numeric_limits<usize>::max();
    } else if (erased_count > 0) {
        if (auto resolved = find_clip_by_id(*anim.asset, active_id)) {
            anim.clip_index = *resolved;
        } else {
            anim.clip_index = std::min(old_clip_index, clips.size() - 1u);
        }
        anim.time_sec = 0.0f;
        anim.blending = false;
        anim.has_prev_root_pos_ = false;
        anim.prev_root_clip_ = std::numeric_limits<usize>::max();
    } else if (anim.clip_index >= clips.size()) {
        anim.clip_index = clips.size() - 1u;
        anim.time_sec = 0.0f;
        anim.blending = false;
    }

    rebind_animator_clip_refs(anim, erased_count > 0);
}

bool rename_animator_clip(AnimatorComponent& anim, usize clip_index, std::string_view new_name) {
    if (!anim.asset || clip_index >= anim.asset->clips.size()) return false;
    const std::string clean = trim_ascii_whitespace(new_name);
    if (clean.empty()) return false;
    if (clean == anim.asset->clips[clip_index].name) return false;
    for (usize i = 0; i < anim.asset->clips.size(); ++i) {
        const auto& other = anim.asset->clips[i];
        if (i != clip_index && (equals_ignore_case_ascii_anim(other.name, clean) ||
            equals_ignore_case_ascii_anim(clip_stable_id(other), clean))) return false;
    }
    for (const auto& hidden : anim.deleted_clip_ids) {
        if (equals_ignore_case_ascii_anim(hidden, clean)) return false;
    }

    if (anim.asset.use_count() > 1) {
        anim.asset = clone_animation_asset(anim.asset);
    }
    ensure_clip_ids(anim.asset->clips);
    auto& clip = anim.asset->clips[clip_index];
    const std::string id{clip_stable_id(clip)};
    const std::string old_name = clip.name;
    if (clean == old_name) return false;

    clip.name = clean;
    if (clean == id) {
        anim.clip_renames.erase(id);
    } else {
        anim.clip_renames[id] = clean;
    }
    if (old_name != id) {
        if (auto it = anim.clip_event_overrides.find(old_name); it != anim.clip_event_overrides.end()) {
            if (!anim.clip_event_overrides.contains(id)) {
                anim.clip_event_overrides[id] = std::move(it->second);
            }
            anim.clip_event_overrides.erase(old_name);
        }
    }
    return true;
}

bool delete_animator_clip(AnimatorComponent& anim, usize clip_index) {
    if (!anim.asset || clip_index >= anim.asset->clips.size() || anim.asset->clips.size() <= 1u) {
        return false;
    }
    if (anim.asset.use_count() > 1) {
        anim.asset = clone_animation_asset(anim.asset);
    }
    ensure_clip_ids(anim.asset->clips);
    capture_animator_clip_ids(anim);
    const std::string active_id = anim.clip_index < anim.asset->clips.size()
                                      ? std::string{clip_stable_id(anim.asset->clips[anim.clip_index])}
                                      : std::string{};
    const std::string default_id = anim.asset->default_clip_index < anim.asset->clips.size()
                                       ? std::string{clip_stable_id(anim.asset->clips[anim.asset->default_clip_index])}
                                       : std::string{};
    const std::string id{clip_stable_id(anim.asset->clips[clip_index])};
    const std::string old_name = anim.asset->clips[clip_index].name;
    anim.deleted_clip_ids.insert(id);
    anim.clip_renames.erase(id);
    anim.clip_event_overrides.erase(id);
    anim.clip_event_overrides.erase(old_name);
    anim.asset->clips.erase(anim.asset->clips.begin() + static_cast<std::ptrdiff_t>(clip_index));
    const auto adjust = [&](usize index) {
        return std::min(index > clip_index ? index - 1 : index, anim.asset->clips.size() - 1u);
    };
    anim.clip_index = find_clip_by_id(*anim.asset, active_id).value_or(adjust(anim.clip_index));
    anim.asset->default_clip_index = find_clip_by_id(*anim.asset, default_id).value_or(adjust(anim.asset->default_clip_index));
    anim.time_sec = 0.0f;
    anim.blending = false;
    anim.has_prev_root_pos_ = false;
    anim.prev_root_clip_ = std::numeric_limits<usize>::max();
    rebind_animator_clip_refs(anim, true);
    return true;
}

void sync_animator_clip_events(AnimatorComponent& anim) {
    apply_animator_clip_overrides(anim);
}

math::Transform sample_channel_local_transform(
    const Joint& joint,
    const AnimationChannel& channel,
    f32 time_sec) noexcept {
    math::Transform out = joint.rest_local;
    const f32 t = std::max(0.0f, time_sec);
    out.position = sample_vec3(channel.pos_times, channel.positions, t, out.position);
    out.rotation = sample_quat(channel.rot_times, channel.rotations, t, out.rotation);
    out.scale = sample_vec3(channel.scale_times, channel.scales, t, out.scale);
    return out;
}

usize find_root_motion_joint(const Skeleton& skeleton) noexcept {
    if (skeleton.joints.empty()) return 0;
    auto norm = [](std::string_view raw) {
        std::string out;
        out.reserve(raw.size());
        for (char c : raw) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        if (const auto pos = out.find_last_of(':'); pos != std::string::npos) {
            out.erase(0, pos + 1u);
        }
        std::erase_if(out, [](char c) { return c == '_' || c == '.' || c == '-' || c == ' '; });
        for (std::string_view prefix : {"mixamorig", "bip001", "bip01", "jbip", "def"}) {
            if (out.starts_with(prefix)) out.erase(0, prefix.size());
        }
        return out;
    };
    const usize count = std::min(skeleton.joints.size(), kMaxSkinJoints);
    for (const std::string_view key : {"root", "hips", "hip", "pelvis", "cpelvis"}) {
        for (usize i = 0; i < count; ++i) {
            if (norm(skeleton.joints[i].name) == key) {
                return i;
            }
        }
    }
    return 0;
}

AnimationLodDecision evaluate_animation_lod(
    AnimatorComponent& anim,
    f32 distance_to_camera,
    f32 dt,
    bool always_full_rate) noexcept {
    AnimationLodDecision dec{};
    if (!anim.lod.enabled || always_full_rate || distance_to_camera <= anim.lod.full_rate_distance) {
        dec.tier = 0u;
        dec.should_evaluate = true;
        dec.run_spring_physics = true;
        dec.run_ik = true;
        dec.eval_dt = dt + std::exchange(anim.lod_accumulated_dt, 0.0f);
    } else if (distance_to_camera <= anim.lod.half_rate_distance) {
        dec.tier = 1u;
        dec.run_spring_physics = true;
        dec.run_ik = false;
        anim.lod_accumulated_dt += dt;
        constexpr f32 kHalfRateInterval = 1.0f / 30.0f;
        if (anim.lod_accumulated_dt >= kHalfRateInterval) {
            dec.should_evaluate = true;
            dec.eval_dt = std::exchange(anim.lod_accumulated_dt, 0.0f);
        } else {
            dec.should_evaluate = false;
            dec.eval_dt = 0.0f;
        }
    } else if (distance_to_camera <= anim.lod.quarter_rate_distance) {
        dec.tier = 2u;
        dec.run_spring_physics = false;
        dec.run_ik = false;
        anim.lod_accumulated_dt += dt;
        constexpr f32 kQuarterRateInterval = 1.0f / 15.0f;
        if (anim.lod_accumulated_dt >= kQuarterRateInterval) {
            dec.should_evaluate = true;
            dec.eval_dt = std::exchange(anim.lod_accumulated_dt, 0.0f);
        } else {
            dec.should_evaluate = false;
            dec.eval_dt = 0.0f;
        }
    } else {
        dec.tier = 3u;
        dec.should_evaluate = false;
        dec.run_spring_physics = false;
        dec.run_ik = false;
        dec.eval_dt = 0.0f;
        anim.lod_accumulated_dt = std::min(anim.lod_accumulated_dt + dt, 0.25f);
    }
    anim.current_lod_tier = dec.tier;
    anim.lod_evaluated_last_frame = dec.should_evaluate;
    return dec;
}

void advance_animator(AnimatorComponent& anim, f32 dt) {
    anim.fired_events.clear();
    anim.root_motion_delta = math::Vec3::zero();
    if (anim.hit_flash_intensity > 0.0f && dt > 0.0f) {
        anim.hit_flash_intensity *= std::exp(-9.0f * dt);
        if (anim.hit_flash_intensity < 1e-3f) anim.hit_flash_intensity = 0.0f;
    }
    if (!anim.asset || anim.asset->clips.empty()) return;

    const auto& clips = anim.asset->clips;
    // 1. 驱动动画状态机转移（支持优先级排序、退出时间门控、打断保护与多条件 AND）
    if (anim.state_machine.active && !anim.state_machine.states.empty()) {
        auto& sm = anim.state_machine;
        sm.current_state = std::min(sm.current_state, sm.states.size() - 1u);
        const auto& cur_state = sm.states[sm.current_state];
        const std::string_view cur_name = cur_state.name;
        const bool cur_is_bs = (cur_state.blend_space_index >= 0 &&
                                static_cast<usize>(cur_state.blend_space_index) < anim.blend_spaces.size());
        const f32 cur_dur = (anim.clip_index < clips.size())
                                ? std::max(clips[anim.clip_index].duration, 1e-4f)
                                : 1.0f;
        const f32 norm_time = cur_is_bs ? anim.blend_phase : math::saturate(anim.time_sec / cur_dur);

        std::vector<usize> order(sm.transitions.size());
        std::iota(order.begin(), order.end(), 0u);
        std::stable_sort(order.begin(), order.end(), [&](usize a, usize b) {
            return sm.transitions[a].priority > sm.transitions[b].priority;
        });

        auto check_cond = [&](std::string_view param, TransitionCompare cmp,
                              bool expected, bool is_trig, f32 threshold,
                              std::vector<std::string>& matched_triggers) -> bool {
            switch (cmp) {
            case TransitionCompare::BoolOrTrigger:
                if (is_trig) {
                    if (sm.triggers.find(std::string{param}) != sm.triggers.end()) {
                        matched_triggers.emplace_back(param);
                        return true;
                    }
                    return false;
                }
                if (auto it = sm.bool_params.find(std::string{param}); it != sm.bool_params.end()) {
                    return it->second == expected;
                }
                return false;
            case TransitionCompare::FloatGreater:
                return sm.get_float(param) > threshold;
            case TransitionCompare::FloatLess:
                return sm.get_float(param) < threshold;
            case TransitionCompare::FloatGreaterEqual:
                return sm.get_float(param) >= threshold;
            case TransitionCompare::FloatLessEqual:
                return sm.get_float(param) <= threshold;
            case TransitionCompare::OnClipFinished:
                return !anim.looping && anim.clip_index < clips.size() && (anim.time_sec >= cur_dur - 1e-4f);
            }
            return false;
        };

        for (const usize ti : order) {
            const auto& tr = sm.transitions[ti];
            if (!tr.from_state.empty() && tr.from_state != "*" && tr.from_state != cur_name) {
                continue;
            }
            if (tr.to_state == cur_name) {
                continue;
            }
            if (anim.blending && !tr.can_interrupt) {
                continue;
            }
            if (tr.has_exit_time) {
                const f32 req = std::clamp(tr.exit_time_normalized, 0.0f, 1.0f);
                if (norm_time < req - 1e-4f) {
                    continue;
                }
            }

            // 两阶段判定：先只读校验主条件与全部额外 AND 条件，避免失败时误消费 trigger
            std::vector<std::string> matched_triggers;
            const bool pure_exit_time = tr.has_exit_time && tr.condition_param.empty() &&
                                        tr.compare == TransitionCompare::BoolOrTrigger &&
                                        tr.extra_conditions.empty();
            bool matched = pure_exit_time ||
                           check_cond(tr.condition_param, tr.compare, tr.expected_value,
                                      tr.is_trigger, tr.threshold, matched_triggers);
            if (matched) {
                for (const auto& ec : tr.extra_conditions) {
                    if (!check_cond(ec.param, ec.compare, ec.expected_value,
                                    ec.is_trigger, ec.threshold, matched_triggers)) {
                        matched = false;
                        break;
                    }
                }
            }
            if (!matched) {
                continue;
            }

            bool switched = false;
            for (usize si = 0; si < sm.states.size(); ++si) {
                if (sm.states[si].name == tr.to_state && si != sm.current_state) {
                    for (const auto& tk : matched_triggers) {
                        sm.triggers.erase(tk);
                    }
                    sm.current_state = si;
                    const auto& target = sm.states[si];
                    const bool old_looping = anim.looping;
                    anim.speed = target.speed;
                    anim.looping = target.looping;
                    anim.root_motion_enabled = target.root_motion;
                    anim.has_prev_root_pos_ = false;
                    const usize target_clip = resolve_state_clip_index(*anim.asset, target);
                    sm.states[si].clip_index = target_clip;
                    anim.crossfade_to(target_clip, tr.blend_duration);
                    anim.prev_looping = old_looping;
                    switched = true;
                    break;
                }
            }
            if (switched) {
                break;
            }
        }
    }

    // 判定当前是否由 Blend Space 驱动连续多剪辑混合
    const BlendSpace* active_bs = nullptr;
    if (anim.state_machine.active && !anim.state_machine.states.empty()) {
        const auto& st = anim.state_machine.states[std::min(anim.state_machine.current_state,
                                                            anim.state_machine.states.size() - 1u)];
        anim.root_motion_enabled = st.root_motion;
        if (st.blend_space_index >= 0 && static_cast<usize>(st.blend_space_index) < anim.blend_spaces.size()) {
            active_bs = &anim.blend_spaces[static_cast<usize>(st.blend_space_index)];
        }
    } else if (!anim.state_machine.active && anim.active_blend_space >= 0 &&
               static_cast<usize>(anim.active_blend_space) < anim.blend_spaces.size()) {
        active_bs = &anim.blend_spaces[static_cast<usize>(anim.active_blend_space)];
    }

    std::vector<math::Transform> base_locals;
    bool base_wrapped = false;

    if (active_bs != nullptr) {
        const f32 px = anim.state_machine.get_float(active_bs->param_x);
        const f32 py = (active_bs->type == BlendSpaceType::Blend2D)
                           ? anim.state_machine.get_float(active_bs->param_y)
                           : 0.0f;
        advance_blend_space_locals(anim, *active_bs, {px, py}, dt, base_locals);

        if (anim.blending && anim.prev_clip_index < clips.size()) {
            const auto& prev_clip = clips[anim.prev_clip_index];
            if (anim.playing && dt > 0.0f && prev_clip.duration > 1e-4f) {
                if (anim.prev_looping) {
                    anim.prev_time_sec = std::fmod(anim.prev_time_sec + dt * anim.speed, prev_clip.duration);
                } else {
                    anim.prev_time_sec = std::min(anim.prev_time_sec + dt * anim.speed, prev_clip.duration);
                }
            }
            anim.blend_elapsed += std::max(dt, 0.0f);
            const f32 alpha = anim.blend_duration > 1e-4f
                                  ? math::saturate(anim.blend_elapsed / anim.blend_duration)
                                  : 1.0f;
            std::vector<math::Transform> prev_locals;
            sample_clip_locals(anim.asset->skeleton, prev_clip, anim.prev_time_sec, prev_locals, false);
            const usize jc = std::min(base_locals.size(), prev_locals.size());
            for (usize i = 0; i < jc; ++i) {
                base_locals[i].position = math::lerp(prev_locals[i].position, base_locals[i].position, alpha);
                base_locals[i].rotation = math::slerp(prev_locals[i].rotation, base_locals[i].rotation, alpha);
                base_locals[i].scale = math::lerp(prev_locals[i].scale, base_locals[i].scale, alpha);
            }
            if (alpha >= 1.0f) {
                anim.blending = false;
            }
        }
    } else {
        anim.last_blend_weights.clear();
        anim.clip_index = std::min(anim.clip_index, clips.size() - 1u);
        const auto& clip = clips[anim.clip_index];
        const f32 prev_t = anim.time_sec;

        if (anim.playing && dt > 0.0f) {
            anim.time_sec += dt * anim.speed;
            const f32 dur = std::max(clip.duration, 1e-4f);
            if (anim.looping && anim.time_sec >= dur) {
                anim.time_sec = std::fmod(anim.time_sec, dur);
                base_wrapped = true;
            } else if (!anim.looping && anim.time_sec > dur) {
                anim.time_sec = dur;
            }
            collect_crossed_events(clip, prev_t, anim.time_sec, base_wrapped, anim.fired_events);
            if (!anim.fired_events.empty()) {
                anim.last_event_name = anim.fired_events.back();
                anim.event_count += static_cast<u64>(anim.fired_events.size());
            }
        }

        // 2. 更新交叉淡入淡出混合
        sample_clip_locals(anim.asset->skeleton, clip, anim.time_sec, base_locals, false);
        if (anim.blending && anim.prev_clip_index < clips.size()) {
            const auto& prev_clip = clips[anim.prev_clip_index];
            if (anim.playing && dt > 0.0f && prev_clip.duration > 1e-4f) {
                if (anim.prev_looping) {
                    anim.prev_time_sec = std::fmod(anim.prev_time_sec + dt * anim.speed, prev_clip.duration);
                } else {
                    anim.prev_time_sec = std::min(anim.prev_time_sec + dt * anim.speed, prev_clip.duration);
                }
            }
            anim.blend_elapsed += std::max(dt, 0.0f);
            const f32 alpha = anim.blend_duration > 1e-4f
                                  ? math::saturate(anim.blend_elapsed / anim.blend_duration)
                                  : 1.0f;
            std::vector<math::Transform> prev_locals;
            sample_clip_locals(anim.asset->skeleton, prev_clip, anim.prev_time_sec, prev_locals, false);
            const usize jc = std::min(base_locals.size(), prev_locals.size());
            for (usize i = 0; i < jc; ++i) {
                base_locals[i].position = math::lerp(prev_locals[i].position, base_locals[i].position, alpha);
                base_locals[i].rotation = math::slerp(prev_locals[i].rotation, base_locals[i].rotation, alpha);
                base_locals[i].scale = math::lerp(prev_locals[i].scale, base_locals[i].scale, alpha);
            }
            if (alpha >= 1.0f) {
                anim.blending = false;
            }
        }
    }

    // 3. Root Motion 提取（仅提取水平增量并归零根骨骼局部水平位移，保留垂直起伏）
    if (anim.root_motion_enabled && !base_locals.empty() && anim.clip_index < clips.size()) {
        const usize root_j = find_root_motion_joint(anim.asset->skeleton);
        if (root_j < base_locals.size()) {
            const math::Vec3 cur_pos = base_locals[root_j].position;
            if (anim.has_prev_root_pos_ && anim.prev_root_clip_ == anim.clip_index) {
                math::Vec3 delta = cur_pos - anim.prev_root_pos_;
                if (active_bs == nullptr && (base_wrapped || anim.time_sec < anim.prev_root_time_)) {
                    const auto& c = clips[anim.clip_index];
                    std::vector<math::Transform> start_locals, end_locals;
                    sample_clip_locals(anim.asset->skeleton, c, 0.0f, start_locals, false);
                    sample_clip_locals(anim.asset->skeleton, c, c.duration, end_locals, false);
                    if (root_j < start_locals.size() && root_j < end_locals.size()) {
                        delta = (end_locals[root_j].position - anim.prev_root_pos_) +
                                (cur_pos - start_locals[root_j].position);
                    }
                }
                anim.root_motion_delta = {delta.x, 0.0f, delta.z};
            }
            anim.prev_root_pos_ = cur_pos;
            anim.has_prev_root_pos_ = true;
            anim.prev_root_clip_ = anim.clip_index;
            anim.prev_root_time_ = anim.time_sec;
            const math::Vec3 rest_pos = anim.asset->skeleton.joints[root_j].rest_local.position;
            base_locals[root_j].position.x = rest_pos.x;
            base_locals[root_j].position.z = rest_pos.z;
        }
    } else {
        anim.has_prev_root_pos_ = false;
    }

    // 4. 动画分层与骨骼遮罩混合（Base Layer + Root Motion 之后、弹簧物理之前）
    for (auto& layer : anim.layers) {
        if (!layer.enabled) continue;

        if (layer.weight_blend_speed > 0.0f && dt > 0.0f) {
            const f32 diff = layer.target_weight - layer.weight;
            const f32 step = layer.weight_blend_speed * dt;
            if (std::abs(diff) <= step) {
                layer.weight = layer.target_weight;
                layer.weight_blend_speed = 0.0f;
            } else {
                layer.weight += (diff > 0.0f ? step : -step);
            }
            layer.weight = math::saturate(layer.weight);
        }

        if (!layer.clip_id.empty()) {
            if (auto resolved = find_clip_index(*anim.asset, layer.clip_id); resolved && *resolved < clips.size()) {
                layer.clip_index = *resolved;
            }
        }

        if (layer.state_machine.active && !layer.state_machine.states.empty()) {
            auto& lsm = layer.state_machine;
            lsm.current_state = std::min(lsm.current_state, lsm.states.size() - 1u);
            const std::string_view lcur = lsm.states[lsm.current_state].name;
            for (const auto& tr : lsm.transitions) {
                if (!tr.from_state.empty() && tr.from_state != "*" && tr.from_state != lcur) continue;
                if (tr.to_state == lcur) continue;
                bool matched = false;
                if (tr.compare == TransitionCompare::BoolOrTrigger) {
                    if (tr.is_trigger) {
                        if (auto it = lsm.triggers.find(tr.condition_param); it != lsm.triggers.end()) {
                            matched = true;
                            lsm.triggers.erase(it);
                        }
                    } else if (auto it = lsm.bool_params.find(tr.condition_param); it != lsm.bool_params.end()) {
                        matched = (it->second == tr.expected_value);
                    }
                } else if (tr.compare == TransitionCompare::OnClipFinished) {
                    const f32 ldur = std::max(clips[std::min(layer.clip_index, clips.size() - 1u)].duration, 1e-4f);
                    matched = (!layer.looping && layer.time_sec >= ldur - 1e-4f);
                }
                if (matched) {
                    for (usize si = 0; si < lsm.states.size(); ++si) {
                        if (lsm.states[si].name == tr.to_state && si != lsm.current_state) {
                            lsm.current_state = si;
                            const auto& st = lsm.states[si];
                            layer.prev_clip_index = layer.clip_index;
                            layer.prev_time_sec = layer.time_sec;
                            layer.prev_looping = layer.looping;
                            const usize target_clip = resolve_state_clip_index(*anim.asset, st);
                            lsm.states[si].clip_index = target_clip;
                            layer.clip_index = target_clip;
                            layer.clip_id = std::string{clip_stable_id(clips[target_clip])};
                            layer.time_sec = 0.0f;
                            layer.speed = st.speed;
                            layer.looping = st.looping;
                            layer.blending = (tr.blend_duration > 1e-4f);
                            layer.blend_elapsed = 0.0f;
                            layer.blend_duration = tr.blend_duration;
                            break;
                        }
                    }
                    break;
                }
            }
        }

        layer.clip_index = std::min(layer.clip_index, clips.size() - 1u);
        const auto& lclip = clips[layer.clip_index];
        const f32 lprev_t = layer.time_sec;
        bool lwrapped = false;
        const f32 ldur = std::max(lclip.duration, 1e-4f);

        if (layer.playing && dt > 0.0f && layer.weight > 1e-4f) {
            layer.time_sec += dt * layer.speed;
            if (layer.looping && layer.time_sec >= ldur) {
                layer.time_sec = std::fmod(layer.time_sec, ldur);
                lwrapped = true;
            } else if (!layer.looping && layer.time_sec >= ldur) {
                layer.time_sec = ldur;
                if (layer.auto_fade_out && layer.target_weight > 0.0f) {
                    layer.target_weight = 0.0f;
                    layer.weight_blend_speed = 1.0f / std::max(layer.fade_out_duration, 0.01f);
                }
            }
            const usize ev_before = anim.fired_events.size();
            collect_crossed_events(lclip, lprev_t, layer.time_sec, lwrapped, anim.fired_events);
            if (anim.fired_events.size() > ev_before) {
                anim.last_event_name = anim.fired_events.back();
                anim.event_count += static_cast<u64>(anim.fired_events.size() - ev_before);
            }
        }

        if (layer.weight <= 1e-4f) continue;

        std::vector<math::Transform> layer_locals;
        sample_clip_locals(anim.asset->skeleton, lclip, layer.time_sec, layer_locals, false);
        if (layer.blending && layer.prev_clip_index < clips.size()) {
            const auto& lpclip = clips[layer.prev_clip_index];
            if (layer.playing && dt > 0.0f && lpclip.duration > 1e-4f) {
                if (layer.prev_looping) {
                    layer.prev_time_sec = std::fmod(layer.prev_time_sec + dt * layer.speed, lpclip.duration);
                } else {
                    layer.prev_time_sec = std::min(layer.prev_time_sec + dt * layer.speed, lpclip.duration);
                }
            }
            layer.blend_elapsed += std::max(dt, 0.0f);
            const f32 alpha = layer.blend_duration > 1e-4f
                                  ? math::saturate(layer.blend_elapsed / layer.blend_duration)
                                  : 1.0f;
            std::vector<math::Transform> prev_ll;
            sample_clip_locals(anim.asset->skeleton, lpclip, layer.prev_time_sec, prev_ll, false);
            const usize jc = std::min(layer_locals.size(), prev_ll.size());
            for (usize i = 0; i < jc; ++i) {
                layer_locals[i].position = math::lerp(prev_ll[i].position, layer_locals[i].position, alpha);
                layer_locals[i].rotation = math::slerp(prev_ll[i].rotation, layer_locals[i].rotation, alpha);
                layer_locals[i].scale = math::lerp(prev_ll[i].scale, layer_locals[i].scale, alpha);
            }
            if (alpha >= 1.0f) layer.blending = false;
        }

        const auto mask_w = resolve_bone_mask_weights(anim.asset->skeleton, layer.mask, anim.humanoid_bone_overrides);
        const usize jc = std::min({base_locals.size(), layer_locals.size(), mask_w.size()});
        for (usize i = 0; i < jc; ++i) {
            const f32 w = math::saturate(layer.weight * mask_w[i]);
            if (w <= 1e-5f) continue;
            if (layer.blend_mode == LayerBlendMode::Additive) {
                const auto& rest = anim.asset->skeleton.joints[i].rest_local;
                const math::Vec3 dpos = layer_locals[i].position - rest.position;
                const math::Vec3 dscl = layer_locals[i].scale - rest.scale;
                const math::Quat drot = (layer_locals[i].rotation * rest.rotation.conjugate()).normalize();
                base_locals[i].position += dpos * w;
                base_locals[i].scale += dscl * w;
                const math::Quat step_rot = math::slerp(math::Quat::identity(), drot, w);
                base_locals[i].rotation = (step_rot * base_locals[i].rotation).normalize();
            } else {
                base_locals[i].position = math::lerp(base_locals[i].position, layer_locals[i].position, w);
                base_locals[i].rotation = math::slerp(base_locals[i].rotation, layer_locals[i].rotation, w);
                base_locals[i].scale = math::lerp(base_locals[i].scale, layer_locals[i].scale, w);
            }
        }
    }

    finalize_palette(anim.asset->skeleton, base_locals, anim.bone_palette, &anim.global_bone_poses);

    // 物理骨骼（_Phy）：孤立节点保留轻量质点惯性；链式节点启用定长阻尼摆 + 自动人体胶囊防穿模碰撞。
    const auto& joints = anim.asset->skeleton.joints;
    const usize joint_count = std::min(joints.size(), kMaxSkinJoints);
    auto sp_lower_ascii = [](std::string_view sv) {
        std::string out;
        out.reserve(sv.size());
        for (char c : sv) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        return out;
    };
    auto sp_norm_name = [&](std::string_view raw) {
        std::string name = sp_lower_ascii(raw);
        if (const auto pos = name.find_last_of(':'); pos != std::string::npos) {
            name.erase(0, pos + 1u);
        }
        std::erase_if(name, [](char c) { return c == '_' || c == '.' || c == '-' || c == ' '; });
        for (std::string_view prefix : {"mixamorig", "bip001", "bip01", "jbip", "def"}) {
            if (name.starts_with(prefix)) name.erase(0, prefix.size());
        }
        return name;
    };
    auto sp_closest_on_segment = [](math::Vec3 p, math::Vec3 a, math::Vec3 b) noexcept {
        const math::Vec3 ab = b - a;
        const f32 ab_len_sq = math::length_sq(ab);
        if (ab_len_sq <= 1e-8f) {
            return a;
        }
        const f32 t = std::clamp(math::dot(p - a, ab) / ab_len_sq, 0.0f, 1.0f);
        return a + ab * t;
    };
    auto sp_shortest_arc = [](math::Vec3 from, math::Vec3 to) noexcept {
        const math::Vec3 f = math::normalize_safe(from, math::Vec3::down());
        const math::Vec3 t = math::normalize_safe(to, math::Vec3::down());
        const f32 d = std::clamp(math::dot(f, t), -1.0f, 1.0f);
        const math::Vec3 axis = math::cross(f, t);
        if (math::length_sq(axis) < 1e-8f) {
            if (d < 0.0f) {
                const math::Vec3 ortho = (std::abs(f.x) < 0.9f) ? math::Vec3{1.0f, 0.0f, 0.0f} : math::Vec3{0.0f, 0.0f, 1.0f};
                return math::Quat::from_axis_angle(math::normalize_safe(math::cross(f, ortho), math::Vec3::right()), math::kPi);
            }
            return math::Quat::identity();
        }
        return math::Quat{axis.x, axis.y, axis.z, 1.0f + d}.normalize();
    };
    auto sp_location = [&](usize i) noexcept {
        const auto& p = anim.global_bone_poses[i][3];
        return math::Vec3{p.x, p.y, p.z};
    };

    if (anim.spring_source != anim.asset.get()) {
        anim.spring_source = anim.asset.get();
        anim.springs.clear();
        anim.spring_colliders.clear();

        // 收集 _Phy 骨骼及其父子关系
        std::vector<u8> is_phy(joint_count, 0u);
        std::vector<std::vector<usize>> phy_children(joint_count);
        bool any_phy = false;
        for (usize i = 0; i < joint_count; ++i) {
            if (joints[i].name.ends_with("_Phy")) {
                is_phy[i] = 1u;
                any_phy = true;
            }
        }
        if (any_phy) {
            for (usize i = 0; i < joint_count; ++i) {
                if (!is_phy[i]) continue;
                const i32 p = joints[i].parent_index;
                if (p >= 0 && static_cast<usize>(p) < joint_count) {
                    phy_children[static_cast<usize>(p)].push_back(i);
                }
            }

            // 静息全局矩阵用于构建精确碰撞体偏移、骨长与静息贴合缩放
            std::vector<math::Transform> rest_locals(joint_count);
            for (usize i = 0; i < joint_count; ++i) {
                rest_locals[i] = joints[i].rest_local;
            }
            std::vector<math::Mat4> rest_globals(joint_count, math::Mat4::identity());
            std::vector<u8> visited(joint_count, 0u);
            auto eval_rest = [&](auto&& self, usize idx) -> const math::Mat4& {
                if (visited[idx] == 2u) return rest_globals[idx];
                if (visited[idx] == 1u) {
                    rest_globals[idx] = math::Mat4::identity();
                    return rest_globals[idx];
                }
                visited[idx] = 1u;
                const math::Mat4 local = joints[idx].pre_transform * rest_locals[idx].to_mat4();
                const i32 p = joints[idx].parent_index;
                if (p >= 0 && static_cast<usize>(p) < joint_count) {
                    rest_globals[idx] = self(self, static_cast<usize>(p)) * local;
                } else {
                    rest_globals[idx] = local;
                }
                visited[idx] = 2u;
                return rest_globals[idx];
            };
            for (usize i = 0; i < joint_count; ++i) {
                (void)eval_rest(eval_rest, i);
            }

            // 构建自动人体胶囊碰撞体（group 1: 下肢碰撞布料，group 2: 头/躯干碰撞头发）
            std::unordered_map<std::string, usize> name_map;
            for (usize i = 0; i < joint_count; ++i) {
                const std::string nm = sp_norm_name(joints[i].name);
                if (!name_map.emplace(nm, i).second) {
                    name_map[nm] = joint_count;
                }
            }
            auto find_bone = [&](std::initializer_list<const char*> aliases) -> usize {
                for (const char* a : aliases) {
                    if (auto it = name_map.find(a); it != name_map.end() && it->second < joint_count) {
                        return it->second;
                    }
                }
                return joint_count;
            };
            auto find_bone_excl = [&](std::initializer_list<const char*> aliases, usize excl) -> usize {
                for (const char* a : aliases) {
                    if (auto it = name_map.find(a); it != name_map.end() && it->second < joint_count && it->second != excl) {
                        return it->second;
                    }
                }
                return joint_count;
            };
            auto rest_pos = [&](usize i) { return rest_globals[i].cols[3].xyz(); };
            auto to_joint_local = [&](usize j, math::Vec3 world_pt) {
                if (auto inv = rest_globals[j].inverse()) {
                    return inv->transform_point(world_pt);
                }
                return math::Vec3::zero();
            };

            const usize j_spine = find_bone({"spine", "spine01", "cspine"});
            usize j_hips = joint_count;
            for (const char* a : {"hips", "hip", "pelvis", "cpelvis"}) {
                const usize cand = find_bone({a});
                if (cand == joint_count) continue;
                if (j_hips == joint_count) j_hips = cand;
                if (j_spine < joint_count) {
                    i32 cur = joints[j_spine].parent_index;
                    u32 guard = 0;
                    while (cur >= 0 && static_cast<usize>(cur) < joint_count && guard++ < joint_count) {
                        if (static_cast<usize>(cur) == cand) {
                            j_hips = cand;
                            cur = -2;
                            break;
                        }
                        cur = joints[static_cast<usize>(cur)].parent_index;
                    }
                    if (cur == -2) break;
                }
            }
            const usize j_chest = find_bone({"chest", "upperchest", "spine2", "spine02", "cchest"});
            const usize j_upper_chest = find_bone({"chest1", "upperchest", "spine2", "spine02", "chest", "cchest"});
            const usize j_neck = find_bone({"neck", "neck1", "cneck"});
            const usize j_head = find_bone({"head", "chead"});
            const usize j_clav_l = find_bone({"claviclel", "lclavicle", "leftshoulder", "shoulderl", "lshoulder"});
            const usize j_clav_r = find_bone({"clavicler", "rclavicle", "rightshoulder", "shoulderr", "rshoulder"});
            const usize j_ua_l = find_bone({"leftupperarm", "leftarm", "upperarml", "lupperarm", "larm"});
            const usize j_ua_r = find_bone({"rightupperarm", "rightarm", "upperarmr", "rupperarm", "rarm"});
            const usize j_fa_l = find_bone({"leftforearm", "leftlowerarm", "forearml", "lowerarml", "lforearm", "llowerarm"});
            const usize j_fa_r = find_bone({"rightforearm", "rightlowerarm", "forearmr", "lowerarmr", "rforearm", "rlowerarm"});
            const usize j_thigh_l = find_bone({"leftupleg", "leftupperleg", "thighl", "lthigh", "lupperleg", "leftleg"});
            const usize j_thigh_r = find_bone({"rightupleg", "rightupperleg", "thighr", "rthigh", "rupperleg", "rightleg"});
            const usize j_shin_l = find_bone_excl(
                {"leftlowerleg", "leftshin", "leftcalf", "shinl", "lowerlegl", "calfl", "lshin", "llowerleg", "lcalf", "leftleg", "lleg", "legl"},
                j_thigh_l);
            const usize j_shin_r = find_bone_excl(
                {"rightlowerleg", "rightshin", "rightcalf", "shinr", "lowerlegr", "calfr", "rshin", "rlowerleg", "rcalf", "rightleg", "rleg", "legr"},
                j_thigh_r);
            const usize j_foot_l = find_bone({"leftfoot", "footl", "lfoot", "leftankle", "anklel"});
            const usize j_foot_r = find_bone({"rightfoot", "footr", "rfoot", "rightankle", "ankler"});

            // 推断角色静息朝向与人体肩宽基准尺度 sw
            const math::Vec3 up_axis = math::Vec3::up();
            math::Vec3 right_axis = math::Vec3::right();
            if (j_thigh_l < joint_count && j_thigh_r < joint_count) {
                right_axis = math::normalize_safe(
                    (rest_pos(j_thigh_r) - rest_pos(j_thigh_l)) * math::Vec3{1.0f, 0.0f, 1.0f},
                    math::Vec3::right());
            } else if (j_ua_l < joint_count && j_ua_r < joint_count) {
                right_axis = math::normalize_safe(
                    (rest_pos(j_ua_r) - rest_pos(j_ua_l)) * math::Vec3{1.0f, 0.0f, 1.0f},
                    math::Vec3::right());
            }
            const math::Vec3 back_axis = math::cross(right_axis, up_axis);
            const math::Vec3 fwd_axis = -back_axis;

            f32 sw = 0.25f;
            if (j_ua_l < joint_count && j_ua_r < joint_count) {
                const f32 d = math::length(rest_pos(j_ua_r) - rest_pos(j_ua_l));
                if (d > 0.08f) sw = d;
            } else if (j_thigh_l < joint_count && j_thigh_r < joint_count) {
                const f32 d = math::length(rest_pos(j_thigh_r) - rest_pos(j_thigh_l));
                if (d > 0.05f) sw = 1.65f * d;
            }

            // 1. 下肢防穿模胶囊组（group 1：含相邻裙骨链之间的圆弧弦切余量）
            auto add_leg_colliders = [&](usize j_thigh, usize j_shin, usize j_foot) {
                if (j_thigh < joint_count && j_shin < joint_count) {
                    const math::Vec3 p_th = rest_pos(j_thigh);
                    const math::Vec3 p_sh = rest_pos(j_shin);
                    const f32 thigh_len = math::length(p_sh - p_th);
                    if (thigh_len > 0.05f) {
                        const math::Vec3 leg_dir = (p_sh - p_th) / thigh_len;
                        const math::Vec3 p_top = p_th - leg_dir * (0.04f * thigh_len);
                        const math::Vec3 p_mid_hi = math::lerp(p_th, p_sh, 0.50f);
                        const math::Vec3 p_mid_lo = math::lerp(p_th, p_sh, 0.35f);
                        anim.spring_colliders.push_back(AnimatorComponent::SpringCollider{
                            .joint_a = j_thigh,
                            .joint_b = j_thigh,
                            .offset_a = to_joint_local(j_thigh, p_top),
                            .offset_b = to_joint_local(j_thigh, p_mid_hi),
                            .radius = 0.32f * thigh_len,
                            .group = 1u,
                        });
                        anim.spring_colliders.push_back(AnimatorComponent::SpringCollider{
                            .joint_a = j_thigh,
                            .joint_b = j_shin,
                            .offset_a = to_joint_local(j_thigh, p_mid_lo),
                            .offset_b = math::Vec3::zero(),
                            .radius = 0.28f * thigh_len,
                            .group = 1u,
                        });
                    }
                }
                if (j_shin < joint_count && j_foot < joint_count) {
                    const f32 shin_len = math::length(rest_pos(j_foot) - rest_pos(j_shin));
                    if (shin_len > 0.05f) {
                        anim.spring_colliders.push_back(AnimatorComponent::SpringCollider{
                            .joint_a = j_shin,
                            .joint_b = j_foot,
                            .offset_a = math::Vec3::zero(),
                            .offset_b = math::Vec3::zero(),
                            .radius = 0.16f * shin_len,
                            .group = 1u,
                        });
                    }
                }
            };
            add_leg_colliders(j_thigh_l, j_shin_l, j_foot_l);
            add_leg_colliders(j_thigh_r, j_shin_r, j_foot_r);

            // 2. 骨盆与后臀横向胶囊（group 1 | 2：同时防止后裙摆与垂至腰臀的长马尾穿臀）
            if (j_hips < joint_count) {
                const math::Vec3 p_hip = rest_pos(j_hips) - fwd_axis * (0.08f * sw);
                anim.spring_colliders.push_back(AnimatorComponent::SpringCollider{
                    .joint_a = j_hips,
                    .joint_b = j_hips,
                    .offset_a = to_joint_local(j_hips, p_hip - right_axis * (0.22f * sw)),
                    .offset_b = to_joint_local(j_hips, p_hip + right_axis * (0.22f * sw)),
                    .radius = 0.46f * sw,
                    .group = 3u,
                });
            }

            // 3. 完整上半身与头部胶囊组（group 2：全面防止长发、胸前垂发、披肩发穿模）
            const usize torso_upper = (j_upper_chest < joint_count)
                ? j_upper_chest
                : ((j_chest < joint_count) ? j_chest : j_spine);
            const usize neck_or_head = (j_neck < joint_count) ? j_neck : j_head;
            if (j_hips < joint_count && torso_upper < joint_count) {
                // 中腰腹胶囊
                anim.spring_colliders.push_back(AnimatorComponent::SpringCollider{
                    .joint_a = j_hips,
                    .joint_b = torso_upper,
                    .offset_a = math::Vec3::zero(),
                    .offset_b = math::Vec3::zero(),
                    .radius = 0.42f * sw,
                    .group = 2u,
                });
            }
            if (torso_upper < joint_count) {
                const math::Vec3 p_low = (j_hips < joint_count) ? rest_pos(j_hips) : (rest_pos(torso_upper) - up_axis * (0.9f * sw));
                const math::Vec3 p_top = (neck_or_head < joint_count) ? rest_pos(neck_or_head) : (rest_pos(torso_upper) + up_axis * (0.5f * sw));
                // 上胸腔与后背肩胛横向胶囊
                const math::Vec3 p_rib = math::lerp(p_low, p_top, 0.72f);
                anim.spring_colliders.push_back(AnimatorComponent::SpringCollider{
                    .joint_a = torso_upper,
                    .joint_b = torso_upper,
                    .offset_a = to_joint_local(torso_upper, p_rib - right_axis * (0.24f * sw)),
                    .offset_b = to_joint_local(torso_upper, p_rib + right_axis * (0.24f * sw)),
                    .radius = 0.46f * sw,
                    .group = 2u,
                });
                // 胸前 Bust 横向胶囊（阻挡胸前刘海/两侧垂发刺入胸部）
                const math::Vec3 p_bust = math::lerp(p_low, p_top, 0.68f) + fwd_axis * (0.20f * sw);
                anim.spring_colliders.push_back(AnimatorComponent::SpringCollider{
                    .joint_a = torso_upper,
                    .joint_b = torso_upper,
                    .offset_a = to_joint_local(torso_upper, p_bust - right_axis * (0.22f * sw)),
                    .offset_b = to_joint_local(torso_upper, p_bust + right_axis * (0.22f * sw)),
                    .radius = 0.42f * sw,
                    .group = 2u,
                });
                // 锁骨与斜方肌横向胶囊（填补脖颈到双肩之间的斜坡空隙）
                const math::Vec3 p_clav_bar = math::lerp(p_rib, p_top, 0.65f);
                anim.spring_colliders.push_back(AnimatorComponent::SpringCollider{
                    .joint_a = torso_upper,
                    .joint_b = torso_upper,
                    .offset_a = to_joint_local(torso_upper, p_clav_bar - right_axis * (0.34f * sw)),
                    .offset_b = to_joint_local(torso_upper, p_clav_bar + right_axis * (0.34f * sw)),
                    .radius = 0.32f * sw,
                    .group = 2u,
                });
            }
            // 颈部胶囊
            const usize neck_base = (j_neck < joint_count) ? j_neck : torso_upper;
            if (neck_base < joint_count && j_head < joint_count && neck_base != j_head) {
                anim.spring_colliders.push_back(AnimatorComponent::SpringCollider{
                    .joint_a = neck_base,
                    .joint_b = j_head,
                    .offset_a = math::Vec3::zero(),
                    .offset_b = math::Vec3::zero(),
                    .radius = 0.30f * sw,
                    .group = 2u,
                });
            }
            // 头部竖向胶囊（完整包裹头颅与面颊）
            if (j_head < joint_count) {
                const math::Vec3 p_hd = rest_pos(j_head);
                const math::Vec3 off_lo = to_joint_local(j_head, p_hd + up_axis * (0.12f * sw) + fwd_axis * (0.04f * sw));
                const math::Vec3 off_hi = to_joint_local(j_head, p_hd + up_axis * (0.34f * sw) + fwd_axis * (0.04f * sw));
                anim.spring_colliders.push_back(AnimatorComponent::SpringCollider{
                    .joint_a = j_head,
                    .joint_b = j_head,
                    .offset_a = off_lo,
                    .offset_b = off_hi,
                    .radius = 0.42f * sw,
                    .group = 2u,
                });
            }
            // 左右肩锁与上臂胶囊（阻挡披肩发在摆臂时穿肩、穿臂）
            auto add_arm_colliders = [&](usize j_clav, usize j_ua, usize j_fa, f32 side_sign) {
                if (j_ua < joint_count) {
                    if (j_clav < joint_count) {
                        anim.spring_colliders.push_back(AnimatorComponent::SpringCollider{
                            .joint_a = j_clav,
                            .joint_b = j_ua,
                            .offset_a = math::Vec3::zero(),
                            .offset_b = math::Vec3::zero(),
                            .radius = 0.28f * sw,
                            .group = 2u,
                        });
                    } else {
                        const math::Vec3 p_ua = rest_pos(j_ua);
                        const math::Vec3 p_in = p_ua - right_axis * (side_sign * 0.35f * sw);
                        anim.spring_colliders.push_back(AnimatorComponent::SpringCollider{
                            .joint_a = j_ua,
                            .joint_b = j_ua,
                            .offset_a = to_joint_local(j_ua, p_in),
                            .offset_b = math::Vec3::zero(),
                            .radius = 0.28f * sw,
                            .group = 2u,
                        });
                    }
                }
                if (j_ua < joint_count && j_fa < joint_count) {
                    anim.spring_colliders.push_back(AnimatorComponent::SpringCollider{
                        .joint_a = j_ua,
                        .joint_b = j_fa,
                        .offset_a = math::Vec3::zero(),
                        .offset_b = math::Vec3::zero(),
                        .radius = 0.23f * sw,
                        .group = 2u,
                    });
                }
            };
            add_arm_colliders(j_clav_l, j_ua_l, j_fa_l, -1.0f);
            add_arm_colliders(j_clav_r, j_ua_r, j_fa_r,  1.0f);

            // 识别孤立 _Phy 节点与链式 _Phy 节点
            std::vector<u8> is_chain(joint_count, 0u);
            std::vector<u32> chain_depth(joint_count, 0u);
            for (usize i = 0; i < joint_count; ++i) {
                if (!is_phy[i]) continue;
                const i32 p = joints[i].parent_index;
                const bool has_phy_child = !phy_children[i].empty();
                bool parent_is_phy_or_spo = false;
                if (p >= 0 && static_cast<usize>(p) < joint_count) {
                    const auto& pname = joints[static_cast<usize>(p)].name;
                    parent_is_phy_or_spo = is_phy[static_cast<usize>(p)] != 0u || pname.ends_with("_Spo");
                }
                if (has_phy_child || parent_is_phy_or_spo) {
                    is_chain[i] = 1u;
                }
            }
            for (usize i = 0; i < joint_count; ++i) {
                if (!is_chain[i]) continue;
                u32 depth = 0;
                i32 cur = joints[i].parent_index;
                u32 guard = 0;
                while (cur >= 0 && static_cast<usize>(cur) < joint_count && is_chain[static_cast<usize>(cur)] && guard++ < joint_count) {
                    ++depth;
                    cur = joints[static_cast<usize>(cur)].parent_index;
                }
                chain_depth[i] = depth;
            }

            std::vector<usize> ordered;
            ordered.reserve(joint_count);
            for (usize i = 0; i < joint_count; ++i) {
                if (is_phy[i]) ordered.push_back(i);
            }
            std::sort(ordered.begin(), ordered.end(), [&](usize a, usize b) {
                if (is_chain[a] != is_chain[b]) return is_chain[a] < is_chain[b];
                if (chain_depth[a] != chain_depth[b]) return chain_depth[a] < chain_depth[b];
                return a < b;
            });

            // 预计算静息空间各碰撞胶囊的世界端点
            std::vector<std::pair<math::Vec3, math::Vec3>> rest_colliders;
            rest_colliders.reserve(anim.spring_colliders.size());
            for (const auto& c : anim.spring_colliders) {
                rest_colliders.emplace_back(
                    rest_globals[c.joint_a].transform_point(c.offset_a),
                    rest_globals[c.joint_b].transform_point(c.offset_b));
            }

            for (const usize i : ordered) {
                AnimatorComponent::Spring sp{};
                sp.index = i;
                sp.parent_index = joints[i].parent_index;
                if (!is_chain[i]) {
                    sp.position = sp_location(i);
                    sp.bone_length = 0.0f;
                    anim.springs.push_back(std::move(sp));
                    continue;
                }

                const math::Vec3 head_rest = rest_pos(i);
                math::Vec3 tail_rest = head_rest + math::Vec3{0.0f, -0.05f, 0.0f};
                if (!phy_children[i].empty()) {
                    math::Vec3 sum = math::Vec3::zero();
                    for (const usize ch : phy_children[i]) {
                        sum += rest_pos(ch);
                    }
                    tail_rest = sum / static_cast<f32>(phy_children[i].size());
                } else if (sp.parent_index >= 0 && static_cast<usize>(sp.parent_index) < joint_count) {
                    const math::Vec3 p_rest = rest_pos(static_cast<usize>(sp.parent_index));
                    const math::Vec3 diff = head_rest - p_rest;
                    const f32 parent_len = math::length(diff);
                    if (parent_len > 1e-4f) {
                        const f32 ext_len = std::clamp(0.75f * parent_len, 0.04f, 0.12f);
                        tail_rest = head_rest + (diff / parent_len) * ext_len;
                    }
                }
                const f32 bone_len = math::length(tail_rest - head_rest);
                if (bone_len <= 1e-4f) {
                    sp.position = sp_location(i);
                    sp.bone_length = 0.0f;
                    anim.springs.push_back(std::move(sp));
                    continue;
                }

                sp.bone_length = bone_len;
                sp.rest_tail_local = to_joint_local(i, tail_rest);
                sp.gravity = 0.0f; // 静息姿态本身已处于重力平衡位置，避免额外常驻下坠刺入胸背

                const f32 depth_f = static_cast<f32>(chain_depth[i]);
                const std::string lower = sp_lower_ascii(joints[i].name);
                auto has_tok = [&](std::initializer_list<std::string_view> toks) {
                    for (const auto tok : toks) {
                        if (lower.find(tok) != std::string::npos) return true;
                    }
                    return false;
                };
                if (has_tok({"skirt", "belt", "cloth", "cape", "coat", "dress", "ribbon", "sash", "scarf", "sleeve", "collar"})) {
                    sp.stiffness = std::max(125.0f, 185.0f - 14.0f * depth_f);
                    sp.damping = 1.85f * std::sqrt(sp.stiffness);
                    sp.follow = 0.22f;
                    sp.max_angle_rad = math::to_radians(42.0f);
                    sp.collider_mask = 1u;
                    sp.category = SpringCategory::Cloth;
                    sp.wind_sensitivity = 1.15f;
                } else if (has_tok({"hair", "ponytail", "bang", "braid"})) {
                    // 头发采用根部高跟随 + 临界微过阻尼，消除多节骨链鞭梢共振放大与乱甩
                    sp.stiffness = std::max(220.0f, 420.0f - 22.0f * depth_f);
                    sp.damping = 2.05f * std::sqrt(sp.stiffness);
                    sp.follow = std::clamp(0.80f - 0.035f * depth_f, 0.48f, 0.80f);
                    sp.max_angle_rad = math::to_radians(std::clamp(6.0f + 1.2f * depth_f, 6.0f, 15.0f));
                    sp.collider_mask = 2u;
                    sp.category = SpringCategory::Hair;
                    sp.wind_sensitivity = 0.90f;
                } else if (has_tok({"earring", "pendant", "tassel", "charm", "chain", "tail", "ornament"})) {
                    sp.stiffness = 210.0f;
                    sp.damping = 1.9f * std::sqrt(sp.stiffness);
                    sp.follow = 0.35f;
                    sp.max_angle_rad = math::to_radians(30.0f);
                    sp.collider_mask = 0u;
                    sp.category = SpringCategory::Accessory;
                    sp.wind_sensitivity = 0.50f;
                } else {
                    sp.stiffness = 240.0f;
                    sp.damping = 2.0f * std::sqrt(sp.stiffness);
                    sp.follow = 0.45f;
                    sp.max_angle_rad = math::to_radians(24.0f);
                    sp.collider_mask = 0u;
                    sp.category = SpringCategory::Generic;
                    sp.wind_sensitivity = 0.70f;
                }
                sp.phase_offset = head_rest.x * 7.3f + head_rest.z * 5.1f + static_cast<f32>(i) * 0.43f;
                sp.floor_clamp_eligible = (tail_rest.y >= anim.spring_config.floor_height_local - 0.02f);

                // 精确记录该链节尾部与骨段中点到每个碰撞胶囊的静息距离基线
                const math::Vec3 mid_rest = 0.5f * (head_rest + tail_rest);
                sp.rest_collider_dists.resize(anim.spring_colliders.size(), 999.0f);
                sp.rest_mid_collider_dists.resize(anim.spring_colliders.size(), 999.0f);
                for (usize ci = 0; ci < anim.spring_colliders.size(); ++ci) {
                    if ((anim.spring_colliders[ci].group & sp.collider_mask) == 0u) continue;
                    const auto& [ca, cb] = rest_colliders[ci];
                    sp.rest_collider_dists[ci] = math::length(tail_rest - sp_closest_on_segment(tail_rest, ca, cb));
                    sp.rest_mid_collider_dists[ci] = math::length(mid_rest - sp_closest_on_segment(mid_rest, ca, cb));
                }

                sp.position = anim.global_bone_poses[i].transform_point(sp.rest_tail_local);
                sp.prev_target = sp.position;
                anim.springs.push_back(std::move(sp));
            }
        }
    }

    if (anim.springs.empty()) {
        update_facial_morphs(anim, dt);
        return;
    }

    // 读取运行时弹簧物理全局调节倍率与外力状态
    auto& sp_cfg = anim.spring_config;
    const f32 stiff_scale = std::clamp(sp_cfg.stiffness_scale, 0.05f, 4.0f);
    const f32 damp_scale = std::clamp(sp_cfg.damping_scale, 0.1f, 4.0f);
    const f32 follow_scale = std::clamp(sp_cfg.follow_scale, 0.0f, 2.0f);
    const f32 ang_scale = std::clamp(sp_cfg.max_angle_scale, 0.1f, 2.5f);
    const f32 col_scale = std::clamp(sp_cfg.collider_radius_scale, 0.25f, 2.5f);
    if (dt > 0.0f) {
        sp_cfg.sim_time += dt;
    }
    const math::Vec3 local_wind_base = sp_cfg.has_runtime_local_wind ? sp_cfg.runtime_local_wind : sp_cfg.wind_world;
    const f32 wind_turb = std::clamp(sp_cfg.wind_turbulence, 0.0f, 2.0f);
    const f32 wind_freq = std::clamp(sp_cfg.wind_frequency, 0.1f, 10.0f);
    const math::Vec3 impulse_acc = sp_cfg.runtime_impulse_local;
    const bool floor_enabled = sp_cfg.enable_floor_collision;
    const f32 floor_y = sp_cfg.floor_height_local;
    const bool underwater = sp_cfg.underwater_mode;
    const f32 uw_buoyancy = sp_cfg.underwater_buoyancy;
    const f32 uw_drag = std::clamp(sp_cfg.underwater_drag_scale, 1.0f, 5.0f);

    if (!anim.spring_config.enabled) {
        for (auto& spring : anim.springs) {
            const auto i = spring.index;
            if (i >= joint_count) continue;
            const math::Vec3 rest_pos = (spring.bone_length > 0.0f)
                ? anim.global_bone_poses[i].transform_point(spring.rest_tail_local)
                : sp_location(i);
            spring.position = rest_pos;
            spring.prev_target = rest_pos;
            spring.velocity = math::Vec3::zero();
        }
        update_facial_morphs(anim, dt);
        return;
    }

    // 备份纯动画求值姿态，供链节继承父级弹簧旋转并计算相对胶囊逼近量
    bool has_chain_spring = false;
    for (const auto& sp : anim.springs) {
        if (sp.bone_length > 0.0f) {
            has_chain_spring = true;
            break;
        }
    }
    std::vector<math::Mat4> base_globals;
    std::vector<std::pair<math::Vec3, math::Vec3>> world_colliders;
    if (has_chain_spring) {
        base_globals.assign(anim.global_bone_poses.begin(),
                            anim.global_bone_poses.begin() + static_cast<std::ptrdiff_t>(joint_count));
        world_colliders.reserve(anim.spring_colliders.size());
        for (const auto& c : anim.spring_colliders) {
            if (c.joint_a >= joint_count || c.joint_b >= joint_count) {
                world_colliders.emplace_back(math::Vec3::zero(), math::Vec3::zero());
                continue;
            }
            world_colliders.emplace_back(
                anim.global_bone_poses[c.joint_a].transform_point(c.offset_a),
                anim.global_bone_poses[c.joint_b].transform_point(c.offset_b));
        }
    }

    // 根据静息距离基线与当前纯动画逼近量动态计算有效防穿模半径：
    // - 静息站立时 d_raw == d_rest => r_eff = d_rest - 1mm（零鼓包）
    // - 惯性晃动时 dist >= d_rest - 1mm（零向内穿透）
    // - 大腿/胸肩主动逼近时平滑膨胀至完整含弦切余量半径 r_full（圆润托起相邻骨链）
    auto compute_effective_radius = [](f32 r_full, f32 d_rest, f32 d_raw_target) noexcept {
        if (d_rest >= r_full) {
            return r_full;
        }
        const f32 base_clear = std::max(0.01f, d_rest - 0.001f);
        const f32 approach = math::saturate((d_rest - d_raw_target) / 0.018f);
        return math::lerp(base_clear, r_full, approach);
    };

    auto resolve_colliders = [&](const AnimatorComponent::Spring& sp,
                                 math::Vec3 head,
                                 math::Vec3 raw_head,
                                 math::Vec3 raw_tail,
                                 math::Vec3& pos,
                                 math::Vec3& vel,
                                 math::Vec3 fallback_dir) {
        if (sp.collider_mask == 0u) return;
        const math::Vec3 raw_mid = 0.5f * (raw_head + raw_tail);
        for (usize ci = 0; ci < anim.spring_colliders.size(); ++ci) {
            const auto& c = anim.spring_colliders[ci];
            if ((c.group & sp.collider_mask) == 0u) continue;
            const auto& [ca, cb] = world_colliders[ci];
            const f32 d_rest = (ci < sp.rest_collider_dists.size()) ? sp.rest_collider_dists[ci] : 999.0f;
            const f32 d_rest_mid = (ci < sp.rest_mid_collider_dists.size()) ? sp.rest_mid_collider_dists[ci] : 999.0f;

            // 1. 骨段中点防切入推离（防止骨头首尾在外但中段切入大腿/膝盖/胸口）
            const math::Vec3 mid = 0.5f * (head + pos);
            const math::Vec3 closest_mid = sp_closest_on_segment(mid, ca, cb);
            const f32 d_raw_mid = math::length(raw_mid - sp_closest_on_segment(raw_mid, ca, cb));
            const f32 r_eff_mid = compute_effective_radius(c.radius * col_scale * 0.96f, d_rest_mid, d_raw_mid);
            const math::Vec3 diff_mid = mid - closest_mid;
            const f32 dist_mid_sq = math::length_sq(diff_mid);
            if (dist_mid_sq < r_eff_mid * r_eff_mid) {
                const f32 dist_mid = std::sqrt(std::max(0.0f, dist_mid_sq));
                const math::Vec3 n_mid = (dist_mid > 1e-5f)
                    ? (diff_mid / dist_mid)
                    : math::normalize_safe(head - sp_closest_on_segment(head, ca, cb), fallback_dir);
                const f32 pen_mid = r_eff_mid - dist_mid;
                pos += n_mid * (1.5f * pen_mid);
                const f32 vn = math::dot(vel, n_mid);
                if (vn < 0.0f) vel -= n_mid * vn;
            }

            // 2. 骨段尾部精确表面推离
            const math::Vec3 closest = sp_closest_on_segment(pos, ca, cb);
            const f32 d_raw_tail = math::length(raw_tail - sp_closest_on_segment(raw_tail, ca, cb));
            const f32 r_eff = compute_effective_radius(c.radius * col_scale, d_rest, d_raw_tail);
            const math::Vec3 diff = pos - closest;
            const f32 dist_sq = math::length_sq(diff);
            if (dist_sq < r_eff * r_eff) {
                const math::Vec3 normal = (dist_sq > 1e-8f)
                    ? (diff / std::sqrt(dist_sq))
                    : math::normalize_safe(head - sp_closest_on_segment(head, ca, cb), fallback_dir);
                pos = closest + normal * r_eff;
                const f32 vn = math::dot(vel, normal);
                if (vn < 0.0f) {
                    vel -= normal * vn;
                }
            }
        }
    };

    auto clamp_cone_dir = [](math::Vec3 target_dir, math::Vec3 dir, f32 max_rad) noexcept {
        const f32 cos_ang = std::clamp(math::dot(target_dir, dir), -1.0f, 1.0f);
        const f32 ang = std::acos(cos_ang);
        if (ang > max_rad && ang > 1e-4f) {
            const math::Vec3 ortho = dir - target_dir * cos_ang;
            const f32 ortho_len = math::length(ortho);
            if (ortho_len > 1e-5f) {
                return math::normalize_safe(
                    target_dir * std::cos(max_rad) + (ortho / ortho_len) * std::sin(max_rad),
                    target_dir);
            }
        }
        return dir;
    };

    for (auto& spring : anim.springs) {
        const auto i = spring.index;
        if (i >= joint_count) continue;

        if (spring.bone_length <= 0.0f) {
            // 孤立质点惯性模式（兼容既有行为与测试）
            const auto goal = sp_location(i);
            if (!anim.playing || dt <= 0.0f || dt > 0.15f || math::length_sq(goal - spring.position) > 0.16f) {
                spring.position = goal;
                spring.velocity = {};
                continue;
            }
            const int steps = std::clamp(static_cast<int>(std::ceil(dt * 120.0f)), 1, 18);
            const auto h = dt / static_cast<f32>(steps);
            for (int n = 0; n < steps; ++n) {
                spring.velocity += ((goal - spring.position) * (320.0f * stiff_scale) - spring.velocity * (24.0f * damp_scale)) * h;
                spring.position += spring.velocity * h;
            }
            const auto delta = spring.position - goal;
            if (math::length_sq(delta) > 0.0016f) {
                spring.position = goal + math::normalize_safe(delta, math::Vec3::up()) * 0.04f;
            }
            auto& pose = anim.global_bone_poses[i];
            pose[3] = {spring.position.x, spring.position.y, spring.position.z, 1.0f};
            anim.bone_palette[i] = pose * joints[i].inverse_bind_matrix;
            continue;
        }

        // 纯动画未偏转头尾（用于计算碰撞体相对原位的真实逼近量）
        const math::Vec3 raw_head = base_globals[i].cols[3].xyz();
        const math::Vec3 raw_tail = base_globals[i].transform_point(spring.rest_tail_local);

        // 链式柔体模式：继承父级弹簧摆动后的参考姿态
        math::Mat4 anim_pose = base_globals[i];
        if (spring.parent_index >= 0 && static_cast<usize>(spring.parent_index) < joint_count) {
            const usize p = static_cast<usize>(spring.parent_index);
            if (auto inv_base_p = base_globals[p].inverse()) {
                anim_pose = anim.global_bone_poses[p] * ((*inv_base_p) * base_globals[i]);
            }
        }
        const math::Vec3 head = anim_pose.cols[3].xyz();
        const math::Vec3 target_tail = anim_pose.transform_point(spring.rest_tail_local);
        const math::Vec3 target_vec = target_tail - head;
        const f32 len = std::max(1e-4f, math::length(target_vec));
        const math::Vec3 target_dir = target_vec / len;

        const f32 k_stiff = spring.stiffness * stiff_scale;
        const f32 k_damp = spring.damping * damp_scale * (underwater ? uw_drag : 1.0f);
        const f32 k_follow = std::clamp(spring.follow * follow_scale, 0.0f, 0.98f);
        const f32 k_max_ang = std::clamp(spring.max_angle_rad * ang_scale, 0.02f, math::kHalfPi);

        // 计算分类风场湍流、迎风惯性、水下浮力与冲击脉冲外力加速度
        const f32 cat_wind = (spring.category == SpringCategory::Hair)
                                 ? sp_cfg.hair_wind_scale
                                 : ((spring.category == SpringCategory::Cloth)
                                        ? sp_cfg.cloth_wind_scale
                                        : ((spring.category == SpringCategory::Accessory) ? 0.55f : 0.75f));
        const f32 gust = 1.0f + wind_turb *
                                    (0.65f * std::sin(sp_cfg.sim_time * wind_freq * math::kTwoPi + spring.phase_offset) +
                                     0.35f * std::cos(sp_cfg.sim_time * wind_freq * 3.3f + spring.phase_offset * 1.7f));
        math::Vec3 ext_acc = local_wind_base * (gust * spring.wind_sensitivity * cat_wind * 2.2f);
        if (underwater) {
            const f32 sway_a = sp_cfg.sim_time * 1.6f + spring.phase_offset;
            const f32 radial = std::max(1.2f, uw_buoyancy * 0.55f);
            ext_acc.y += uw_buoyancy;
            ext_acc.x += std::cos(sway_a) * radial;
            ext_acc.z += std::sin(sway_a * 0.85f + 0.7f) * radial;
        }
        ext_acc += impulse_acc;
        const f32 ext_len_sq = math::length_sq(ext_acc);
        if (ext_len_sq > 45.0f * 45.0f) {
            ext_acc = ext_acc * (45.0f / std::sqrt(ext_len_sq));
        }
        const bool clamp_floor_now = floor_enabled && spring.floor_clamp_eligible && head.y > floor_y;

        if (!anim.playing || dt <= 0.0f || dt > 0.15f || math::length_sq(target_tail - spring.position) > 0.64f) {
            spring.position = target_tail;
            spring.prev_target = target_tail;
            spring.velocity = math::Vec3::zero();
        } else {
            // 按跟随率预先补偿部分父级位移，抑制多节骨链级联放大
            if (k_follow > 0.0f) {
                spring.position += (target_tail - spring.prev_target) * k_follow;
            }
            spring.prev_target = target_tail;

            const int steps = std::clamp(static_cast<int>(std::ceil(dt * 120.0f)), 1, 12);
            const f32 h = dt / static_cast<f32>(steps);
            for (int n = 0; n < steps; ++n) {
                const math::Vec3 acc =
                    (target_tail - spring.position) * k_stiff -
                    spring.velocity * k_damp +
                    math::Vec3{0.0f, -spring.gravity, 0.0f} +
                    ext_acc;
                spring.velocity += acc * h;
                spring.position += spring.velocity * h;
                spring.position = head + math::normalize_safe(spring.position - head, target_dir) * len;
                resolve_colliders(spring, head, raw_head, raw_tail, spring.position, spring.velocity, target_dir);
                if (clamp_floor_now && spring.position.y < floor_y) {
                    spring.position.y = floor_y;
                    if (spring.velocity.y < 0.0f) spring.velocity.y = 0.0f;
                }
                spring.position = head + math::normalize_safe(spring.position - head, target_dir) * len;
            }
        }

        // 1. 先限制自由惯性摆角，并在触碰角限幅时同步衰减残余切向速度防止反弹
        const math::Vec3 pre_clamp_dir = math::normalize_safe(spring.position - head, target_dir);
        math::Vec3 dir = clamp_cone_dir(target_dir, pre_clamp_dir, k_max_ang);
        if (math::dot(pre_clamp_dir, dir) < 0.9999f) {
            spring.velocity *= 0.5f;
        }
        spring.position = head + dir * len;

        // 2. 再执行 4 次「胶囊推离 <-> 球面定长」PBD 交替投影，确保防穿模拥有最高优先级且不因定长回缩再次刺入
        if (spring.collider_mask != 0u || clamp_floor_now) {
            for (int iter = 0; iter < 4; ++iter) {
                if (spring.collider_mask != 0u) {
                    resolve_colliders(spring, head, raw_head, raw_tail, spring.position, spring.velocity, target_dir);
                }
                if (clamp_floor_now && spring.position.y < floor_y) {
                    spring.position.y = floor_y;
                    if (spring.velocity.y < 0.0f) spring.velocity.y = 0.0f;
                }
                spring.position = head + math::normalize_safe(spring.position - head, target_dir) * len;
            }
            dir = clamp_cone_dir(
                target_dir,
                math::normalize_safe(spring.position - head, target_dir),
                math::to_radians(85.0f));
            spring.position = head + dir * len;
        }

        // 绕根位置 head 旋转对齐至新骨骼方向 dir
        const math::Quat dq = sp_shortest_arc(target_dir, dir);
        math::Mat4 new_pose = dq.to_mat4() * anim_pose;
        new_pose.cols[3] = {head.x, head.y, head.z, 1.0f};
        anim.global_bone_poses[i] = new_pose;
        anim.bone_palette[i] = new_pose * joints[i].inverse_bind_matrix;
    }

    // 衰减一次性冲击脉冲并清除当帧注入的局部风场缓存
    if (dt > 0.0f) {
        sp_cfg.runtime_impulse_local *= std::exp(-12.0f * dt);
        if (math::length_sq(sp_cfg.runtime_impulse_local) < 1e-4f) {
            sp_cfg.runtime_impulse_local = math::Vec3::zero();
        }
    }
    sp_cfg.has_runtime_local_wind = false;

    // 3. 推进动态面部 Morph Targets 与自动眨眼
    update_facial_morphs(anim, dt);
}

void apply_spring_material_preset(SpringPhysicsConfig& cfg, SpringMaterialPreset preset) noexcept {
    cfg.stiffness_scale = 1.0f;
    cfg.damping_scale = 1.0f;
    cfg.follow_scale = 1.0f;
    cfg.max_angle_scale = 1.0f;
    cfg.collider_radius_scale = 1.0f;
    cfg.wind_turbulence = 0.35f;
    cfg.wind_frequency = 1.8f;
    cfg.hair_wind_scale = 1.0f;
    cfg.cloth_wind_scale = 1.25f;
    cfg.motion_inertia_scale = 0.65f;
    cfg.underwater_mode = false;
    cfg.underwater_buoyancy = 2.6f;
    cfg.underwater_drag_scale = 2.4f;

    switch (preset) {
    case SpringMaterialPreset::Balanced:
        break;
    case SpringMaterialPreset::SilkyHair:
        cfg.stiffness_scale = 0.72f;
        cfg.damping_scale = 0.88f;
        cfg.follow_scale = 0.75f;
        cfg.max_angle_scale = 1.35f;
        cfg.hair_wind_scale = 1.45f;
        cfg.motion_inertia_scale = 0.95f;
        break;
    case SpringMaterialPreset::HeavyCloth:
        cfg.stiffness_scale = 1.35f;
        cfg.damping_scale = 1.30f;
        cfg.follow_scale = 0.90f;
        cfg.max_angle_scale = 0.85f;
        cfg.cloth_wind_scale = 0.75f;
        cfg.motion_inertia_scale = 0.50f;
        break;
    case SpringMaterialPreset::LightRibbon:
        cfg.stiffness_scale = 0.55f;
        cfg.damping_scale = 0.75f;
        cfg.follow_scale = 0.55f;
        cfg.max_angle_scale = 1.60f;
        cfg.hair_wind_scale = 1.40f;
        cfg.cloth_wind_scale = 1.80f;
        cfg.wind_turbulence = 0.65f;
        cfg.motion_inertia_scale = 1.15f;
        break;
    case SpringMaterialPreset::Underwater:
        cfg.underwater_mode = true;
        cfg.underwater_buoyancy = 3.2f;
        cfg.underwater_drag_scale = 2.8f;
        cfg.stiffness_scale = 0.65f;
        cfg.damping_scale = 1.20f;
        break;
    }
}

void inject_spring_motion_and_wind(
    AnimatorComponent& anim,
    const math::Mat4& world_matrix,
    math::Vec3 world_velocity,
    bool underwater,
    f32 /*dt*/) noexcept {
    auto& cfg = anim.spring_config;
    const math::Vec3 eff_world = cfg.wind_world - world_velocity * cfg.motion_inertia_scale;
    if (auto inv = world_matrix.inverse()) {
        cfg.runtime_local_wind = inv->transform_vector(eff_world);
    } else {
        cfg.runtime_local_wind = eff_world;
    }
    cfg.has_runtime_local_wind = true;
    cfg.underwater_mode = underwater;
}

void add_spring_impulse(
    AnimatorComponent& anim,
    const math::Mat4& world_matrix,
    math::Vec3 world_impulse) noexcept {
    auto& cfg = anim.spring_config;
    math::Vec3 local_imp = world_impulse;
    if (auto inv = world_matrix.inverse()) {
        local_imp = inv->transform_vector(world_impulse);
    }
    cfg.runtime_impulse_local += local_imp;
    const f32 len_sq = math::length_sq(cfg.runtime_impulse_local);
    if (len_sq > 40.0f * 40.0f) {
        cfg.runtime_impulse_local = cfg.runtime_impulse_local * (40.0f / std::sqrt(len_sq));
    }
}

void draw_animator_spring_debug(
    const AnimatorComponent& anim,
    const math::Mat4& world_matrix,
    DebugDraw& dbg,
    bool force_springs,
    bool force_colliders) {
    if (!anim.asset) return;
    const bool draw_sp = force_springs || anim.spring_config.debug_draw_springs;
    const bool draw_col = force_colliders || anim.spring_config.debug_draw_colliders;
    if (!draw_sp && !draw_col) return;

    const usize joint_count = std::min(anim.asset->skeleton.joints.size(), kMaxSkinJoints);
    const f32 sx = math::length(world_matrix.cols[0].xyz());
    const f32 sy = math::length(world_matrix.cols[1].xyz());
    const f32 sz = math::length(world_matrix.cols[2].xyz());
    const f32 world_scale = std::max(1e-4f, (sx + sy + sz) / 3.0f);
    const f32 col_scale = std::clamp(anim.spring_config.collider_radius_scale, 0.25f, 2.5f);

    if (draw_col) {
        for (const auto& c : anim.spring_colliders) {
            if (c.joint_a >= joint_count || c.joint_b >= joint_count) continue;
            const math::Vec3 a = world_matrix.transform_point(anim.global_bone_poses[c.joint_a].transform_point(c.offset_a));
            const math::Vec3 b = world_matrix.transform_point(anim.global_bone_poses[c.joint_b].transform_point(c.offset_b));
            const f32 radius = c.radius * col_scale * world_scale;
            math::Color color{0.96f, 0.90f, 0.35f, 0.85f};
            if (c.group == 1u) {
                color = {0.18f, 0.95f, 0.72f, 0.85f}; // 下肢/骨盆（青绿）
            } else if (c.group == 2u) {
                color = {0.35f, 0.74f, 1.0f, 0.85f};  // 头/躯干/手臂（浅蓝）
            }
            dbg.capsule(a, b, radius, color, 14);
        }
    }

    if (draw_sp) {
        for (const auto& sp : anim.springs) {
            if (sp.index >= joint_count) continue;
            math::Color color{1.0f, 0.90f, 0.22f, 0.95f};
            if (sp.collider_mask == 1u) {
                color = {0.98f, 0.30f, 0.76f, 0.95f}; // 裙摆/布料（洋红）
            } else if (sp.collider_mask == 2u) {
                color = {1.0f, 0.56f, 0.14f, 0.95f};  // 头发（亮橙）
            }
            if (sp.bone_length <= 0.0f) {
                const math::Vec3 p = world_matrix.transform_point(sp.position);
                dbg.sphere(p, 0.015f * world_scale, color, 8);
                continue;
            }
            const math::Vec3 head_w = world_matrix.transform_point(anim.global_bone_poses[sp.index].cols[3].xyz());
            const math::Vec3 tail_w = world_matrix.transform_point(sp.position);
            dbg.line(head_w, tail_w, color);
            dbg.sphere(tail_w, 0.008f * world_scale, color, 8);
        }
    }
}

Result<GpuSkinnedMesh> create_gpu_skinned_mesh(
    rhi::IDevice& device,
    const SkeletonAsset& source,
    AssetManager* assets,
    std::string_view asset_key) {
    const auto& asset = source.geometry();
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
        std::vector<TextureAssetHandle> coverage_tex(asset.images.size(), TextureAssetHandle::invalid());
        std::vector<TextureAssetHandle> normal_tex(asset.images.size(), TextureAssetHandle::invalid());
        std::vector<TextureAssetHandle> mr_tex(asset.images.size(), TextureAssetHandle::invalid());
        std::vector<TextureAssetHandle> emissive_tex(asset.images.size(), TextureAssetHandle::invalid());
        if (assets != nullptr && !asset_key.empty()) {
            for (const auto& sm : asset.submeshes) {
                const bool use_cov = (sm.alpha_mode == AlphaMode::Mask || sm.layered);
                if (sm.albedo_image >= 0 && static_cast<usize>(sm.albedo_image) < asset.images.size()) {
                    const usize idx = static_cast<usize>(sm.albedo_image);
                    if (asset.images[idx].is_valid()) {
                        if (use_cov) {
                            if (!coverage_tex[idx].is_valid()) {
                                const std::string ckey = std::format("{}#skimg{}_cov", asset_key, idx);
                                if (auto th = assets->get_or_create_coverage_texture(
                                        ckey, asset.images[idx].width, asset.images[idx].height,
                                        asset.images[idx].as_bytes())) {
                                    coverage_tex[idx] = *th;
                                }
                            }
                        } else if (!albedo_tex[idx].is_valid()) {
                            const std::string tkey = std::format("{}#skimg{}", asset_key, idx);
                            if (auto th = assets->get_or_create_texture(
                                    tkey, asset.images[idx].width, asset.images[idx].height,
                                    asset.images[idx].as_bytes(), rhi::Format::R8G8B8A8_Srgb)) {
                                albedo_tex[idx] = *th;
                            }
                        }
                    }
                }
                if (sm.normal_image >= 0 && static_cast<usize>(sm.normal_image) < asset.images.size()) {
                    const usize idx = static_cast<usize>(sm.normal_image);
                    if (!normal_tex[idx].is_valid() && asset.images[idx].is_valid()) {
                        const std::string nkey = std::format("{}#skimg{}_n", asset_key, idx);
                        if (auto nh = assets->get_or_create_normal(
                                nkey, asset.images[idx].width, asset.images[idx].height,
                                asset.images[idx].as_bytes())) {
                            normal_tex[idx] = *nh;
                        }
                    }
                }
                if (sm.mr_image >= 0 && static_cast<usize>(sm.mr_image) < asset.images.size()) {
                    const usize idx = static_cast<usize>(sm.mr_image);
                    if (!mr_tex[idx].is_valid() && asset.images[idx].is_valid()) {
                        const std::string mkey = std::format("{}#skimg{}_mr", asset_key, idx);
                        if (auto mh = assets->get_or_create_texture(
                                mkey, asset.images[idx].width, asset.images[idx].height,
                                asset.images[idx].as_bytes(), rhi::Format::R8G8B8A8_Unorm)) {
                            mr_tex[idx] = *mh;
                        }
                    }
                }
                if (sm.emissive_image >= 0 && static_cast<usize>(sm.emissive_image) < asset.images.size()) {
                    const usize idx = static_cast<usize>(sm.emissive_image);
                    if (!emissive_tex[idx].is_valid() && asset.images[idx].is_valid()) {
                        const std::string ekey = std::format("{}#skimg{}_em", asset_key, idx);
                        if (auto eh = assets->get_or_create_texture(
                                ekey, asset.images[idx].width, asset.images[idx].height,
                                asset.images[idx].as_bytes(), rhi::Format::R8G8B8A8_Srgb)) {
                            emissive_tex[idx] = *eh;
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
            gsm.normal_scale = sm.normal_scale;
            gsm.alpha_mode = sm.alpha_mode;
            gsm.alpha_cutoff = sm.alpha_cutoff;
            gsm.double_sided = sm.double_sided;
            gsm.layered = sm.layered;
            gsm.shading_model = sm.shading_model;
            const bool use_cov = (sm.alpha_mode == AlphaMode::Mask || sm.layered);
            if (sm.albedo_image >= 0 && static_cast<usize>(sm.albedo_image) < albedo_tex.size()) {
                gsm.albedo_texture = use_cov
                                         ? coverage_tex[static_cast<usize>(sm.albedo_image)]
                                         : albedo_tex[static_cast<usize>(sm.albedo_image)];
            }
            if (sm.normal_image >= 0 && static_cast<usize>(sm.normal_image) < normal_tex.size()) {
                gsm.normal_texture = normal_tex[static_cast<usize>(sm.normal_image)];
            }
            if (sm.mr_image >= 0 && static_cast<usize>(sm.mr_image) < mr_tex.size()) {
                gsm.mr_texture = mr_tex[static_cast<usize>(sm.mr_image)];
            }
            if (sm.emissive_image >= 0 && static_cast<usize>(sm.emissive_image) < emissive_tex.size()) {
                gsm.emissive_texture = emissive_tex[static_cast<usize>(sm.emissive_image)];
            }
            out.submeshes.push_back(std::move(gsm));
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

struct SkRawSparse {
    usize count{0};
    i32 indices_buffer_view{-1};
    usize indices_byte_offset{0};
    i32 indices_component_type{0};
    i32 values_buffer_view{-1};
    usize values_byte_offset{0};
};

struct SkRawAccessor {
    i32 buffer_view{-1};
    usize byte_offset{0};
    i32 component_type{0};
    usize count{0};
    u8 component_count{0};
    bool normalized{false};
    std::optional<SkRawSparse> sparse{};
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
                } else if (key == "sparse" && val.size() >= 2 && val.front() == '{') {
                    SkRawSparse sp{};
                    usize spos = 1;
                    while (spos < val.size()) {
                        sk_skip_ws(val, spos);
                        if (spos >= val.size() || val[spos] == '}') break;
                        std::string_view skey;
                        if (!sk_skip_string(val, spos, &skey)) break;
                        sk_skip_ws(val, spos);
                        if (spos >= val.size() || val[spos] != ':') break;
                        ++spos;
                        sk_skip_ws(val, spos);
                        const usize svs = spos;
                        if (!sk_skip_value(val, spos)) break;
                        const std::string_view sval = val.substr(svs, spos - svs);
                        i64 snum = 0;
                        if (skey == "count" && sk_parse_i64(sval, snum) && snum >= 0) {
                            sp.count = static_cast<usize>(snum);
                        } else if ((skey == "indices" || skey == "values") && sval.size() >= 2 && sval.front() == '{') {
                            const bool is_idx = (skey == "indices");
                            usize ipos = 1;
                            while (ipos < sval.size()) {
                                sk_skip_ws(sval, ipos);
                                if (ipos >= sval.size() || sval[ipos] == '}') break;
                                std::string_view ikey;
                                if (!sk_skip_string(sval, ipos, &ikey)) break;
                                sk_skip_ws(sval, ipos);
                                if (ipos >= sval.size() || sval[ipos] != ':') break;
                                ++ipos;
                                sk_skip_ws(sval, ipos);
                                const usize ivs = ipos;
                                if (!sk_skip_value(sval, ipos)) break;
                                const std::string_view ival = sval.substr(ivs, ipos - ivs);
                                i64 inum = 0;
                                if (sk_parse_i64(ival, inum)) {
                                    if (is_idx) {
                                        if (ikey == "bufferView") sp.indices_buffer_view = static_cast<i32>(inum);
                                        else if (ikey == "byteOffset" && inum >= 0) sp.indices_byte_offset = static_cast<usize>(inum);
                                        else if (ikey == "componentType") sp.indices_component_type = static_cast<i32>(inum);
                                    } else {
                                        if (ikey == "bufferView") sp.values_buffer_view = static_cast<i32>(inum);
                                        else if (ikey == "byteOffset" && inum >= 0) sp.values_byte_offset = static_cast<usize>(inum);
                                    }
                                }
                                sk_skip_ws(sval, ipos);
                                if (ipos < sval.size() && sval[ipos] == ',') ++ipos;
                            }
                        }
                        sk_skip_ws(val, spos);
                        if (spos < val.size() && val[spos] == ',') ++spos;
                    }
                    acc.sparse = sp;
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

bool sk_resolve_sparse(
    const SkRawSparse& sp,
    const std::vector<SkRawBufferView>& views,
    const std::vector<std::vector<byte>>& buffers,
    const byte*& out_ip,
    usize& out_is,
    const byte*& out_vp,
    usize& out_vs) noexcept {
    if (sp.count == 0) return false;
    if (sp.indices_buffer_view < 0 || static_cast<usize>(sp.indices_buffer_view) >= views.size()) return false;
    if (sp.values_buffer_view < 0 || static_cast<usize>(sp.values_buffer_view) >= views.size()) return false;
    const usize ie = sk_comp_size(sp.indices_component_type);
    if (ie != 1 && ie != 2 && ie != 4) return false;
    const auto& iv = views[static_cast<usize>(sp.indices_buffer_view)];
    const auto& vv = views[static_cast<usize>(sp.values_buffer_view)];
    if (iv.buffer < 0 || static_cast<usize>(iv.buffer) >= buffers.size()) return false;
    if (vv.buffer < 0 || static_cast<usize>(vv.buffer) >= buffers.size()) return false;
    const auto& ibuf = buffers[static_cast<usize>(iv.buffer)];
    const auto& vbuf = buffers[static_cast<usize>(vv.buffer)];
    const usize is = iv.byte_stride > 0 ? iv.byte_stride : ie;
    const usize ve = 12u;
    const usize vs = vv.byte_stride > 0 ? vv.byte_stride : ve;
    const usize i0 = iv.byte_offset + sp.indices_byte_offset;
    const usize v0 = vv.byte_offset + sp.values_byte_offset;
    if (i0 > ibuf.size() || (sp.count - 1u) * is + ie > ibuf.size() - i0) return false;
    if (v0 > vbuf.size() || (sp.count - 1u) * vs + ve > vbuf.size() - v0) return false;
    out_ip = ibuf.data() + i0;
    out_is = is;
    out_vp = vbuf.data() + v0;
    out_vs = vs;
    return true;
}

u32 sk_read_sparse_idx(const byte* p, i32 ct) noexcept {
    switch (ct) {
    case 5121: return static_cast<u32>(*p);
    case 5123: return static_cast<u32>(sk_read_u16(p));
    case 5125: return sk_read_u32(p);
    default: return std::numeric_limits<u32>::max();
    }
}

bool sk_materialize_vec3(
    const std::vector<SkRawAccessor>& accessors,
    const std::vector<SkRawBufferView>& views,
    const std::vector<std::vector<byte>>& buffers,
    usize idx,
    std::vector<math::Vec3>& out) {
    if (idx >= accessors.size()) return false;
    const auto& acc = accessors[idx];
    if (acc.component_type != 5126 || acc.component_count != 3) return false;
    out.assign(acc.count, math::Vec3::zero());
    if (acc.buffer_view >= 0) {
        auto v = sk_resolve_accessor(accessors, views, buffers, idx);
        if (!v) return false;
        for (usize i = 0; i < v->count; ++i) {
            const byte* p = v->base_ptr + i * v->stride;
            out[i] = {sk_read_f32(p), sk_read_f32(p + 4), sk_read_f32(p + 8)};
        }
    }
    if (acc.sparse && acc.sparse->count > 0) {
        const byte* ip = nullptr;
        const byte* vp = nullptr;
        usize is = 0, vs = 0;
        if (!sk_resolve_sparse(*acc.sparse, views, buffers, ip, is, vp, vs)) return false;
        for (usize k = 0; k < acc.sparse->count; ++k) {
            const u32 vi = sk_read_sparse_idx(ip + k * is, acc.sparse->indices_component_type);
            if (vi >= out.size()) continue;
            const byte* p = vp + k * vs;
            out[vi] = {sk_read_f32(p), sk_read_f32(p + 4), sk_read_f32(p + 8)};
        }
    }
    return true;
}

void sk_accumulate_morph_vec3(
    const std::vector<SkRawAccessor>& accessors,
    const std::vector<SkRawBufferView>& views,
    const std::vector<std::vector<byte>>& buffers,
    usize idx,
    f32 weight,
    std::vector<math::Vec3>& dst) {
    if (idx >= accessors.size() || std::abs(weight) <= 1e-6f) return;
    const auto& acc = accessors[idx];
    if (acc.component_type != 5126 || acc.component_count != 3) return;
    if (acc.sparse && acc.sparse->count > 0 && acc.buffer_view < 0) {
        const byte* ip = nullptr;
        const byte* vp = nullptr;
        usize is = 0, vs = 0;
        if (!sk_resolve_sparse(*acc.sparse, views, buffers, ip, is, vp, vs)) return;
        for (usize k = 0; k < acc.sparse->count; ++k) {
            const u32 vi = sk_read_sparse_idx(ip + k * is, acc.sparse->indices_component_type);
            if (vi >= dst.size()) continue;
            const byte* p = vp + k * vs;
            dst[vi].x += weight * sk_read_f32(p);
            dst[vi].y += weight * sk_read_f32(p + 4);
            dst[vi].z += weight * sk_read_f32(p + 8);
        }
        return;
    }
    if (acc.sparse && acc.sparse->count > 0) {
        std::vector<math::Vec3> tmp;
        if (!sk_materialize_vec3(accessors, views, buffers, idx, tmp)) return;
        const usize n = std::min(tmp.size(), dst.size());
        for (usize i = 0; i < n; ++i) dst[i] += tmp[i] * weight;
        return;
    }
    if (auto v = sk_resolve_accessor(accessors, views, buffers, idx)) {
        const usize n = std::min(v->count, dst.size());
        for (usize i = 0; i < n; ++i) {
            const byte* p = v->base_ptr + i * v->stride;
            dst[i].x += weight * sk_read_f32(p);
            dst[i].y += weight * sk_read_f32(p + 4);
            dst[i].z += weight * sk_read_f32(p + 8);
        }
    }
}

bool sk_is_layered_image(const ImageData& image) noexcept {
    usize solid = 0, clear = 0;
    for (usize a = 3; a < image.rgba8.size(); a += 4) {
        solid += image.rgba8[a] >= 230;
        clear += image.rgba8[a] <= 25;
    }
    const usize minimum = std::max<usize>(1, image.rgba8.size() / 400);
    return solid >= minimum && clear >= minimum;
}

bool sk_should_keep_dynamic_morph(std::string_view name, f32 default_weight, usize total_target_count) {
    std::string low;
    low.reserve(name.size());
    for (char c : name) {
        low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (total_target_count <= 16u) {
        if (default_weight >= 0.99f &&
            (low == "key 1" || low.find("breasts") != std::string::npos ||
             low.find("belly") != std::string::npos || low.find("clavicle") != std::string::npos)) {
            return false;
        }
        return true;
    }
    if (low.find("cbs_") != std::string::npos) {
        return false;
    }
    for (std::string_view kw : {
             "blink", "eyelidclose", "mouthsmile", "jawopen",
             "browinnerup", "browouterup", "browdown",
             "eyesquint", "cheeksquint", "eyelook"}) {
        if (low.find(kw) != std::string::npos) {
            return true;
        }
    }
    return false;
}

// 高效提取单个形态键 accessor 的稀疏或稠密 Vec3 非零增量（键为 primitive 局部顶点索引）
void sk_extract_morph_vec3(
    const std::vector<SkRawAccessor>& accessors,
    const std::vector<SkRawBufferView>& views,
    const std::vector<std::vector<byte>>& buffers,
    usize acc_idx,
    std::vector<std::pair<u32, math::Vec3>>& out_entries) {
    out_entries.clear();
    if (acc_idx >= accessors.size()) return;
    const auto& acc = accessors[acc_idx];
    if (acc.component_type != 5126 || acc.component_count != 3) return;
    if (acc.sparse && acc.buffer_view < 0) {
        const byte* ip = nullptr;
        const byte* vp = nullptr;
        usize is = 0;
        usize vs = 0;
        if (!sk_resolve_sparse(*acc.sparse, views, buffers, ip, is, vp, vs)) {
            return;
        }
        out_entries.reserve(acc.sparse->count);
        for (usize i = 0; i < acc.sparse->count; ++i) {
            const u32 vi = sk_read_sparse_idx(ip + i * is, acc.sparse->indices_component_type);
            if (vi >= acc.count) continue;
            const byte* p = vp + i * vs;
            const math::Vec3 d{sk_read_f32(p), sk_read_f32(p + 4), sk_read_f32(p + 8)};
            if (math::length_sq(d) > 1e-10f) {
                out_entries.emplace_back(vi, d);
            }
        }
        return;
    }
    if (acc.sparse) {
        std::vector<math::Vec3> tmp;
        if (!sk_materialize_vec3(accessors, views, buffers, acc_idx, tmp)) return;
        for (usize i = 0; i < tmp.size(); ++i) {
            if (math::length_sq(tmp[i]) > 1e-10f) {
                out_entries.emplace_back(static_cast<u32>(i), tmp[i]);
            }
        }
        return;
    }
    if (auto v = sk_resolve_accessor(accessors, views, buffers, acc_idx)) {
        for (usize i = 0; i < v->count; ++i) {
            const byte* p = v->base_ptr + i * v->stride;
            const math::Vec3 d{sk_read_f32(p), sk_read_f32(p + 4), sk_read_f32(p + 8)};
            if (math::length_sq(d) > 1e-10f) {
                out_entries.emplace_back(static_cast<u32>(i), d);
            }
        }
    }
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

std::string sk_norm_joint_name(std::string_view raw) {
    std::string name = sk_lower_ascii(raw);
    if (const auto colon = name.find_last_of(':'); colon != std::string::npos) name.erase(0, colon + 1);
    std::erase_if(name, [](char c) { return c == '_' || c == '.' || c == '-' || c == ' '; });
    for (std::string_view prefix : {"mixamorig", "bip001", "bip01", "jbip", "def"}) {
        if (name.starts_with(prefix)) name.erase(0, prefix.size());
    }
    return name;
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

// 高速扁平流式解析 glTF animations 数组（支持数百段动画零 DOM 开销，支持同节点多骨架广播）
void sk_parse_animations(
    std::string_view anim_slice,
    const std::unordered_map<i32, std::vector<u32>>& node_to_joints,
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
            const auto jit = node_to_joints.find(rc.node);
            if (jit == node_to_joints.end() || jit->second.empty()) continue;
            if (static_cast<usize>(rc.sampler) >= samplers.size()) continue;
            const auto& sm = samplers[static_cast<usize>(rc.sampler)];
            if (sm.input < 0 || sm.output < 0) continue;

            auto t_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(sm.input));
            auto v_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(sm.output));
            if (!t_view || !v_view || t_view->component_type != 5126 || t_view->component_count != 1) continue;
            const usize cnt = std::min(t_view->count, v_view->count);
            if (cnt == 0) continue;

            for (const u32 joint_id : jit->second) {
                auto [cit, inserted] = joint_to_chan.emplace(joint_id, clip.channels.size());
                if (inserted) {
                    AnimationChannel new_ch{};
                    new_ch.joint_index = joint_id;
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
    const auto scenes_opt = parse_slice("scenes");
    const auto scene_idx_opt = parse_slice("scene");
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

    // 2. 合并全部骨架（支持多 skin、矩阵节点与中间非骨骼 Pivot 父链累积 pre_transform）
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

    const auto& skins_arr = *skins_opt->as_array();
    std::vector<u32> skin_joint_offsets(skins_arr.size(), 0);
    std::vector<u32> skin_joint_counts(skins_arr.size(), 0);
    std::vector<std::string> skin_names(skins_arr.size());
    std::vector<std::unordered_map<i32, u32>> skin_node_to_joint(skins_arr.size());
    std::unordered_map<i32, std::vector<u32>> node_to_joints;
    std::vector<i32> joint_nodes;
    std::vector<i32> joint_skin_owner;
    std::vector<math::Mat4> joint_ibms;

    usize total_joints = 0;
    for (usize si = 0; si < skins_arr.size(); ++si) {
        const auto& sk = skins_arr[si];
        if (const auto* nv = sk.find("name")) {
            if (auto s = nv->as_string()) skin_names[si] = std::string{*s};
        }
        const auto* joints_val = sk.find("joints");
        if (!joints_val || !joints_val->is_array() || joints_val->as_array()->empty()) {
            continue;
        }
        const auto& joints_arr = *joints_val->as_array();
        if (total_joints + joints_arr.size() > kMaxSkinJoints) {
            return err(ErrorCode::InvalidArgument, "合并后骨架超过 1024 个节点");
        }
        skin_joint_offsets[si] = static_cast<u32>(total_joints);
        skin_joint_counts[si] = static_cast<u32>(joints_arr.size());

        std::optional<SkAccessorView> ibm_view;
        if (const auto* ibm_val = sk.find("inverseBindMatrices")) {
            if (auto idx = ibm_val->as_i64(); idx && *idx >= 0) {
                auto r = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*idx));
                if (r && r->component_type == 5126 && r->component_count == 16) {
                    ibm_view = *r;
                }
            }
        }

        for (usize ji = 0; ji < joints_arr.size(); ++ji) {
            const i32 ni = static_cast<i32>(joints_arr[ji].as_i64().value_or(-1));
            const u32 global_j = static_cast<u32>(total_joints + ji);
            joint_nodes.push_back(ni);
            joint_skin_owner.push_back(static_cast<i32>(si));
            if (ni >= 0) {
                skin_node_to_joint[si].emplace(ni, global_j);
                node_to_joints[ni].push_back(global_j);
            }
            math::Mat4 ibm = math::Mat4::identity();
            if (ibm_view && ji < ibm_view->count) {
                const byte* mp = ibm_view->base_ptr + ji * ibm_view->stride;
                for (usize col = 0; col < 4; ++col) {
                    for (usize row = 0; row < 4; ++row) {
                        ibm.cols[col][row] = sk_read_f32(mp + (col * 4u + row) * 4u);
                    }
                }
            }
            joint_ibms.push_back(ibm);
        }
        total_joints += joints_arr.size();
    }

    if (total_joints == 0) {
        return err(ErrorCode::InvalidArgument, "glTF skins 缺少有效 joints");
    }

    SkeletonAsset asset{};
    asset.skeleton.joints.resize(total_joints);
    for (usize gi = 0; gi < total_joints; ++gi) {
        const i32 ni = joint_nodes[gi];
        const usize si = static_cast<usize>(joint_skin_owner[gi]);
        Joint j{};
        if (ni >= 0 && static_cast<usize>(ni) < nodes_arr.size()) {
            const auto& jnode = nodes_arr[static_cast<usize>(ni)];
            if (const auto* nv = jnode.find("name")) {
                if (auto s = nv->as_string()) j.name = std::string{*s};
            }
            math::Mat4 node_pre = math::Mat4::identity();
            if (jnode.find("matrix") != nullptr) {
                node_pre = sk_read_node_local_matrix(jnode);
                j.rest_local = math::Transform::identity();
            } else {
                j.rest_local = sk_read_node_trs(jnode);
            }

            // 沿父链向上寻找最近骨骼祖先（优先同 skin，其次其他 skin），并将中间 Pivot 变换累乘进 pre_transform
            std::vector<i32> pivots;
            i32 cur_p = parent_of[static_cast<usize>(ni)];
            u32 guard = 0;
            while (cur_p >= 0 && static_cast<usize>(cur_p) < nodes_arr.size() && guard++ < 256u) {
                if (const auto pit = skin_node_to_joint[si].find(cur_p); pit != skin_node_to_joint[si].end()) {
                    j.parent_index = static_cast<i32>(pit->second);
                    break;
                }
                if (const auto git = node_to_joints.find(cur_p); git != node_to_joints.end() && !git->second.empty()) {
                    j.parent_index = static_cast<i32>(git->second.front());
                    break;
                }
                pivots.push_back(cur_p);
                cur_p = parent_of[static_cast<usize>(cur_p)];
            }
            math::Mat4 pre = math::Mat4::identity();
            for (auto it = pivots.rbegin(); it != pivots.rend(); ++it) {
                pre = pre * sk_read_node_local_matrix(nodes_arr[static_cast<usize>(*it)]);
            }
            j.pre_transform = pre * node_pre;
        }
        j.inverse_bind_matrix = joint_ibms[gi];
        asset.skeleton.joints[gi] = std::move(j);
    }

    // 3. 解析完整 PBR 材质元数据
    struct SkMatMeta {
        std::string name{};
        math::Color base_color{math::Color::white()};
        f32 metallic{0.0f};
        f32 roughness{0.65f};
        f32 emissive_strength{0.0f};
        f32 normal_scale{1.0f};
        AlphaMode alpha_mode{AlphaMode::Opaque};
        f32 alpha_cutoff{0.5f};
        bool double_sided{false};
        SurfaceShadingModel shading_model{SurfaceShadingModel::Standard};
        i32 albedo_image{-1};
        i32 normal_image{-1};
        i32 mr_image{-1};
        i32 emissive_image{-1};
    };
    std::vector<SkMatMeta> mats;
    const io::JsonValue* tex_ptr = (textures_opt && textures_opt->is_array()) ? &(*textures_opt) : nullptr;
    if (materials_opt && materials_opt->is_array()) {
        const auto& ma = *materials_opt->as_array();
        mats.reserve(ma.size());
        for (const auto& mv : ma) {
            SkMatMeta mm{};
            if (const auto* nv = mv.find("name")) {
                if (auto s = nv->as_string()) mm.name = std::string{*s};
            }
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
                mm.albedo_image = sk_tex_to_img(pbr->find("baseColorTexture"), tex_ptr);
                mm.mr_image = sk_tex_to_img(pbr->find("metallicRoughnessTexture"), tex_ptr);
                const bool has_mr = (mm.mr_image >= 0);
                if (const auto* mf = pbr->find("metallicFactor")) {
                    mm.metallic = static_cast<f32>(mf->as_f64().value_or(has_mr ? 1.0 : 0.0));
                } else if (has_mr) {
                    mm.metallic = 1.0f;
                }
                if (const auto* rf = pbr->find("roughnessFactor")) {
                    mm.roughness = static_cast<f32>(rf->as_f64().value_or(has_mr ? 1.0 : 0.65));
                } else if (has_mr) {
                    mm.roughness = 1.0f;
                }
            }
            if (const auto* ef = mv.find("emissiveFactor"); ef && ef->is_array() && ef->as_array()->size() == 3) {
                const auto& a = *ef->as_array();
                mm.emissive_strength = std::max({
                    static_cast<f32>(a[0].as_f64().value_or(0.0)),
                    static_cast<f32>(a[1].as_f64().value_or(0.0)),
                    static_cast<f32>(a[2].as_f64().value_or(0.0)),
                });
            }
            mm.emissive_image = sk_tex_to_img(mv.find("emissiveTexture"), tex_ptr);
            if (const auto* norm_info = mv.find("normalTexture"); norm_info && norm_info->is_object()) {
                mm.normal_image = sk_tex_to_img(norm_info, tex_ptr);
                if (const auto* sc = norm_info->find("scale")) {
                    mm.normal_scale = static_cast<f32>(sc->as_f64().value_or(1.0));
                }
            }
            if (const auto* am = mv.find("alphaMode")) {
                if (auto s = am->as_string()) {
                    if (*s == "MASK") mm.alpha_mode = AlphaMode::Mask;
                    else if (*s == "BLEND") mm.alpha_mode = AlphaMode::Blend;
                }
            }
            if (const auto* ac = mv.find("alphaCutoff")) {
                mm.alpha_cutoff = static_cast<f32>(ac->as_f64().value_or(0.5));
            }
            if (const auto* ds = mv.find("doubleSided")) {
                mm.double_sided = ds->as_bool().value_or(false);
            }
            mm.shading_model = classify_character_shading_model(mm.name, mm.metallic);
            mats.push_back(std::move(mm));
        }
    }

    // 4. 遍历活动场景节点（跳过未挂入场景的隐藏节点）并按 material 分组合并
    struct SkMeshDrawRef {
        usize node_index{0};
        usize mesh_index{0};
        i32 skin_index{-1};
        math::Mat4 world_matrix{math::Mat4::identity()};
        std::vector<f32> node_weights{};
    };
    const auto& meshes_arr = *meshes_opt->as_array();
    std::vector<SkMeshDrawRef> draw_refs;
    {
        std::vector<math::Mat4> node_worlds(nodes_arr.size(), math::Mat4::identity());
        auto visit = [&](auto&& self, usize ni, const math::Mat4& parent_world, u32 depth) -> void {
            if (ni >= nodes_arr.size() || depth > 256u) return;
            const auto& node = nodes_arr[ni];
            const math::Mat4 world = parent_world * sk_read_node_local_matrix(node);
            node_worlds[ni] = world;
            if (const auto* mesh_val = node.find("mesh")) {
                if (auto mi = mesh_val->as_i64(); mi && *mi >= 0 && static_cast<usize>(*mi) < meshes_arr.size()) {
                    i32 sk_idx = -1;
                    if (const auto* skv = node.find("skin")) {
                        if (auto s = skv->as_i64(); s && *s >= 0 && static_cast<usize>(*s) < skins_arr.size()) {
                            sk_idx = static_cast<i32>(*s);
                        }
                    }
                    std::vector<f32> nweights;
                    if (const auto* wv = node.find("weights"); wv && wv->is_array()) {
                        nweights.reserve(wv->as_array()->size());
                        for (const auto& item : *wv->as_array()) {
                            nweights.push_back(static_cast<f32>(item.as_f64().value_or(0.0)));
                        }
                    }
                    draw_refs.push_back(SkMeshDrawRef{
                        .node_index = ni,
                        .mesh_index = static_cast<usize>(*mi),
                        .skin_index = sk_idx,
                        .world_matrix = world,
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

        if (scenes_opt && scenes_opt->is_array() && !scenes_opt->as_array()->empty()) {
            usize active_scene = 0;
            if (scene_idx_opt) {
                if (auto si = scene_idx_opt->as_i64(); si && *si >= 0 &&
                    static_cast<usize>(*si) < scenes_opt->as_array()->size()) {
                    active_scene = static_cast<usize>(*si);
                }
            }
            const auto& sc = (*scenes_opt->as_array())[active_scene];
            if (const auto* roots = sc.find("nodes"); roots && roots->is_array()) {
                for (const auto& rn : *roots->as_array()) {
                    if (auto ni = rn.as_i64(); ni && *ni >= 0) {
                        visit(visit, static_cast<usize>(*ni), math::Mat4::identity(), 0u);
                    }
                }
            }
        } else {
            for (usize ni = 0; ni < nodes_arr.size(); ++ni) {
                if (parent_of[ni] < 0) {
                    visit(visit, ni, math::Mat4::identity(), 0u);
                }
            }
        }
    }

    i32 rigid_root_joint = -1;
    auto get_or_add_rigid_root = [&]() -> i32 {
        if (rigid_root_joint >= 0) return rigid_root_joint;
        if (asset.skeleton.joints.size() >= kMaxSkinJoints) return -1;
        Joint r{};
        r.name = "__RigidRoot";
        r.parent_index = -1;
        r.pre_transform = math::Mat4::identity();
        r.rest_local = math::Transform::identity();
        r.inverse_bind_matrix = math::Mat4::identity();
        rigid_root_joint = static_cast<i32>(asset.skeleton.joints.size());
        asset.skeleton.joints.push_back(std::move(r));
        return rigid_root_joint;
    };

    // 预计算静息姿态全局矩阵（供静态子网格挂载到骨骼祖先使用）
    std::vector<math::Mat4> rest_globals(asset.skeleton.joints.size(), math::Mat4::identity());
    std::vector<u8> rest_state(asset.skeleton.joints.size(), 0);
    auto eval_rest_global = [&](auto&& self, usize idx) -> const math::Mat4& {
        if (rest_state[idx] == 2u) return rest_globals[idx];
        if (rest_state[idx] == 1u) return rest_globals[idx];
        rest_state[idx] = 1u;
        const auto& jt = asset.skeleton.joints[idx];
        const math::Mat4 local = jt.pre_transform * jt.rest_local.to_mat4();
        if (jt.parent_index >= 0 && static_cast<usize>(jt.parent_index) < rest_globals.size()) {
            rest_globals[idx] = self(self, static_cast<usize>(jt.parent_index)) * local;
        } else {
            rest_globals[idx] = local;
        }
        rest_state[idx] = 2u;
        return rest_globals[idx];
    };

    std::vector<i32> mat_order;
    std::unordered_map<i32, std::vector<u32>> indices_by_mat;
    std::unordered_set<i32> used_images;
    std::unordered_map<std::string, usize> morph_channel_map;
    std::vector<std::pair<u32, math::Vec3>> tmp_pos_deltas;
    std::vector<std::pair<u32, math::Vec3>> tmp_nrm_deltas;
    asset.bounds = math::Aabb::empty();

    for (const auto& ref : draw_refs) {
        if (ref.skin_index >= 0 && skin_joint_counts[static_cast<usize>(ref.skin_index)] == 0) continue;

        // 静态网格节点（无 skin）查找最近的骨骼祖先并计算相对变换，否则绑定至 __RigidRoot
        i32 rigid_joint = -1;
        math::Mat4 rigid_pos_mat = math::Mat4::identity();
        math::Mat4 rigid_nrm_mat = math::Mat4::identity();
        if (ref.skin_index < 0) {
            i32 cur = parent_of[ref.node_index];
            std::vector<i32> rel_chain;
            u32 guard = 0;
            while (cur >= 0 && static_cast<usize>(cur) < nodes_arr.size() && guard++ < 256u) {
                if (const auto git = node_to_joints.find(cur); git != node_to_joints.end() && !git->second.empty()) {
                    rigid_joint = static_cast<i32>(git->second.front());
                    break;
                }
                rel_chain.push_back(cur);
                cur = parent_of[static_cast<usize>(cur)];
            }
            if (rigid_joint >= 0) {
                math::Mat4 rel = math::Mat4::identity();
                for (auto it = rel_chain.rbegin(); it != rel_chain.rend(); ++it) {
                    rel = rel * sk_read_node_local_matrix(nodes_arr[static_cast<usize>(*it)]);
                }
                rel = rel * sk_read_node_local_matrix(nodes_arr[ref.node_index]);
                rigid_pos_mat = eval_rest_global(eval_rest_global, static_cast<usize>(rigid_joint)) * rel;
            } else {
                rigid_joint = get_or_add_rigid_root();
                if (rigid_joint < 0) continue;
                rigid_pos_mat = ref.world_matrix;
            }
            rigid_nrm_mat = rigid_pos_mat.inverse().value_or(rigid_pos_mat).transpose();
        }

        const auto& mesh_obj = meshes_arr[ref.mesh_index];
        const auto* prims_val = mesh_obj.find("primitives");
        if (!prims_val || !prims_val->is_array()) continue;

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

        std::vector<std::string> mesh_target_names;
        if (const auto* extras = mesh_obj.find("extras"); extras && extras->is_object()) {
            if (const auto* tnames = extras->find("targetNames"); tnames && tnames->is_array()) {
                mesh_target_names.reserve(tnames->as_array()->size());
                for (const auto& tn : *tnames->as_array()) {
                    mesh_target_names.push_back(std::string{tn.as_string().value_or("")});
                }
            }
        }

        const u32 joint_offset = ref.skin_index >= 0 ? skin_joint_offsets[static_cast<usize>(ref.skin_index)] : 0u;
        const u32 skin_jcount = ref.skin_index >= 0 ? skin_joint_counts[static_cast<usize>(ref.skin_index)] : 0u;

        for (const auto& prim : *prims_val->as_array()) {
            if (const auto* mode_val = prim.find("mode")) {
                if (auto mode = mode_val->as_i64(); mode && *mode != 4) continue;
            }
            const auto* attrs = prim.find("attributes");
            if (!attrs || !attrs->is_object()) continue;
            const auto* pos_val = attrs->find("POSITION");
            if (!pos_val) continue;
            auto pos_idx = pos_val->as_i64();
            if (!pos_idx || *pos_idx < 0 || static_cast<usize>(*pos_idx) >= accessors.size()) continue;
            const auto& pos_acc = accessors[static_cast<usize>(*pos_idx)];
            if (pos_acc.component_count != 3 || pos_acc.component_type != 5126) continue;
            const usize vertex_count = pos_acc.count;

            std::optional<SkAccessorView> pos_view;
            std::vector<math::Vec3> morphed_pos;
            if (pos_acc.sparse || pos_acc.buffer_view < 0) {
                if (!sk_materialize_vec3(accessors, views, buffers, static_cast<usize>(*pos_idx), morphed_pos)) continue;
            } else {
                pos_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*pos_idx));
                if (!pos_view) continue;
            }

            std::optional<SkAccessorView> norm_view, tan_view, uv_view, col_view, jnt_view, wgt_view;
            std::vector<math::Vec3> morphed_norm;
            std::vector<math::Vec4> morphed_tan;
            bool has_norm = false;
            bool has_tan = false;
            if (const auto* v = attrs->find("NORMAL")) {
                if (auto i = v->as_i64(); i && *i >= 0 && static_cast<usize>(*i) < accessors.size()) {
                    const auto& nacc = accessors[static_cast<usize>(*i)];
                    if (nacc.component_count == 3 && nacc.component_type == 5126) {
                        if (nacc.sparse || nacc.buffer_view < 0) {
                            has_norm = sk_materialize_vec3(accessors, views, buffers, static_cast<usize>(*i), morphed_norm);
                        } else if (auto r = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*i))) {
                            norm_view = *r;
                            has_norm = true;
                        }
                    }
                }
            }
            if (const auto* v = attrs->find("TANGENT")) {
                if (auto i = v->as_i64(); i && *i >= 0 && static_cast<usize>(*i) < accessors.size()) {
                    const auto& tacc = accessors[static_cast<usize>(*i)];
                    if (tacc.component_count == 4 && tacc.component_type == 5126 && !tacc.sparse && tacc.buffer_view >= 0) {
                        if (auto r = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*i))) {
                            tan_view = *r;
                            has_tan = true;
                        }
                    }
                }
            }

            // 应用非零权重的 Morph Target（POSITION / NORMAL / TANGENT）
            if (weights_ptr) {
                if (const auto* targets_val = prim.find("targets"); targets_val && targets_val->is_array()) {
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
                                const byte* pp = pos_view->base_ptr + vi * pos_view->stride;
                                morphed_pos[vi] = {sk_read_f32(pp), sk_read_f32(pp + 4), sk_read_f32(pp + 8)};
                            }
                        }
                        if (has_norm && morphed_norm.empty() && norm_view) {
                            morphed_norm.resize(norm_view->count);
                            for (usize vi = 0; vi < norm_view->count; ++vi) {
                                const byte* np = norm_view->base_ptr + vi * norm_view->stride;
                                morphed_norm[vi] = {sk_read_f32(np), sk_read_f32(np + 4), sk_read_f32(np + 8)};
                            }
                        }
                        if (has_tan && morphed_tan.empty() && tan_view) {
                            morphed_tan.resize(tan_view->count);
                            for (usize vi = 0; vi < tan_view->count; ++vi) {
                                const byte* tp = tan_view->base_ptr + vi * tan_view->stride;
                                morphed_tan[vi] = {
                                    sk_read_f32(tp), sk_read_f32(tp + 4),
                                    sk_read_f32(tp + 8), sk_read_f32(tp + 12),
                                };
                            }
                        }
                        for (usize ti = 0; ti < tcount; ++ti) {
                            const f32 w = (*weights_ptr)[ti];
                            if (std::abs(w) <= 1e-6f || !targets_arr[ti].is_object()) continue;
                            if (const auto* tp = targets_arr[ti].find("POSITION")) {
                                if (auto ai = tp->as_i64(); ai && *ai >= 0) {
                                    sk_accumulate_morph_vec3(accessors, views, buffers, static_cast<usize>(*ai), w, morphed_pos);
                                }
                            }
                            if (has_norm) {
                                if (const auto* tn = targets_arr[ti].find("NORMAL")) {
                                    if (auto ai = tn->as_i64(); ai && *ai >= 0) {
                                        sk_accumulate_morph_vec3(accessors, views, buffers, static_cast<usize>(*ai), w, morphed_norm);
                                    }
                                }
                            }
                            if (has_tan && !morphed_tan.empty()) {
                                if (const auto* tt = targets_arr[ti].find("TANGENT")) {
                                    if (auto ai = tt->as_i64(); ai && *ai >= 0) {
                                        std::vector<math::Vec3> tan_deltas(morphed_tan.size(), math::Vec3::zero());
                                        sk_accumulate_morph_vec3(accessors, views, buffers, static_cast<usize>(*ai), w, tan_deltas);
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

            if (const auto* v = attrs->find("TEXCOORD_0")) {
                if (auto i = v->as_i64(); i && *i >= 0) uv_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*i));
            }
            if (const auto* v = attrs->find("COLOR_0")) {
                if (auto i = v->as_i64(); i && *i >= 0) col_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*i));
            }
            if (ref.skin_index >= 0) {
                if (const auto* v = attrs->find("JOINTS_0")) {
                    if (auto i = v->as_i64(); i && *i >= 0) jnt_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*i));
                }
                if (const auto* v = attrs->find("WEIGHTS_0")) {
                    if (auto i = v->as_i64(); i && *i >= 0) wgt_view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*i));
                }
            }

            const i32 mat_idx = prim.find("material")
                                    ? static_cast<i32>(prim.find("material")->as_i64().value_or(-1))
                                    : -1;
            if (!indices_by_mat.contains(mat_idx)) {
                mat_order.push_back(mat_idx);
            }
            auto& mat_indices = indices_by_mat[mat_idx];
            if (mat_idx >= 0 && static_cast<usize>(mat_idx) < mats.size()) {
                const auto& mm = mats[static_cast<usize>(mat_idx)];
                if (mm.albedo_image >= 0) used_images.insert(mm.albedo_image);
                if (mm.normal_image >= 0) used_images.insert(mm.normal_image);
                if (mm.mr_image >= 0) used_images.insert(mm.mr_image);
                if (mm.emissive_image >= 0) used_images.insert(mm.emissive_image);
            }

            auto second = [&](std::string_view key) -> std::optional<SkAccessorView> {
                if (ref.skin_index < 0) return {};
                const auto* val = attrs->find(key);
                if (!val) return {};
                const auto index = val->as_i64().value_or(-1);
                if (index < 0) return {};
                auto view = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(index));
                if (!view || view->component_count != 4 || view->count != vertex_count) return {};
                return *view;
            };
            const auto extra_joints = second("JOINTS_1");
            const auto extra_weights = second("WEIGHTS_1");
            auto read_sk_vert = [&](usize vi) -> SkinnedVertex3D {
                SkinnedVertex3D v{};
                math::Vec3 raw_pos{};
                if (!morphed_pos.empty()) {
                    raw_pos = morphed_pos[vi];
                } else {
                    const byte* pp = pos_view->base_ptr + vi * pos_view->stride;
                    raw_pos = {sk_read_f32(pp), sk_read_f32(pp + 4), sk_read_f32(pp + 8)};
                }
                v.position = ref.skin_index >= 0 ? raw_pos : rigid_pos_mat.transform_point(raw_pos);
                if (!morphed_norm.empty() && vi < morphed_norm.size()) {
                    const math::Vec3 raw_n = morphed_norm[vi];
                    v.normal = math::normalize_safe(
                        ref.skin_index >= 0 ? raw_n : rigid_nrm_mat.transform_vector(raw_n),
                        math::Vec3::up());
                } else if (norm_view && vi < norm_view->count) {
                    const byte* np = norm_view->base_ptr + vi * norm_view->stride;
                    const math::Vec3 raw_n{sk_read_f32(np), sk_read_f32(np + 4), sk_read_f32(np + 8)};
                    v.normal = math::normalize_safe(
                        ref.skin_index >= 0 ? raw_n : rigid_nrm_mat.transform_vector(raw_n),
                        math::Vec3::up());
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
                if (has_tan) {
                    math::Vec4 raw_t{1.0f, 0.0f, 0.0f, 1.0f};
                    if (!morphed_tan.empty() && vi < morphed_tan.size()) {
                        raw_t = morphed_tan[vi];
                    } else if (tan_view && vi < tan_view->count) {
                        const byte* tp = tan_view->base_ptr + vi * tan_view->stride;
                        raw_t = {sk_read_f32(tp), sk_read_f32(tp + 4), sk_read_f32(tp + 8), sk_read_f32(tp + 12)};
                    }
                    f32 h_sign = 1.0f;
                    math::Vec3 tw = raw_t.xyz();
                    if (ref.skin_index < 0) {
                        tw = rigid_pos_mat.transform_vector(tw);
                        const f32 det3 = math::dot(
                            math::cross(rigid_pos_mat.cols[0].xyz(), rigid_pos_mat.cols[1].xyz()),
                            rigid_pos_mat.cols[2].xyz());
                        if (det3 < 0.0f) h_sign = -1.0f;
                    }
                    const math::Vec3 ref_axis = (std::abs(v.normal.y) < 0.9f) ? math::Vec3::up() : math::Vec3::right();
                    const math::Vec3 fallback_t = math::normalize_safe(math::cross(ref_axis, v.normal), math::Vec3::forward());
                    const math::Vec3 ortho_t = math::normalize_safe(tw - v.normal * math::dot(v.normal, tw), fallback_t);
                    v.tangent = {ortho_t.x, ortho_t.y, ortho_t.z, ((raw_t.w < 0.0f) ? -1.0f : 1.0f) * h_sign};
                }
                if (ref.skin_index < 0) {
                    v.joint_indices = {static_cast<f32>(rigid_joint), 0.0f, 0.0f, 0.0f};
                    v.joint_weights = {1.0f, 0.0f, 0.0f, 0.0f};
                } else {
                    const f32 max_local_j = static_cast<f32>(skin_jcount > 0 ? skin_jcount - 1u : 0u);
                    const f32 off_j = static_cast<f32>(joint_offset);
                    if (jnt_view && vi < jnt_view->count && jnt_view->component_count == 4) {
                        const byte* jp = jnt_view->base_ptr + vi * jnt_view->stride;
                        const usize csz = sk_comp_size(jnt_view->component_type);
                        v.joint_indices = {
                            std::clamp(sk_read_scalar(jp, jnt_view->component_type, false), 0.0f, max_local_j) + off_j,
                            std::clamp(sk_read_scalar(jp + csz, jnt_view->component_type, false), 0.0f, max_local_j) + off_j,
                            std::clamp(sk_read_scalar(jp + csz * 2u, jnt_view->component_type, false), 0.0f, max_local_j) + off_j,
                            std::clamp(sk_read_scalar(jp + csz * 3u, jnt_view->component_type, false), 0.0f, max_local_j) + off_j,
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
                            for (usize k = 0; k < 4; ++k) {
                                const auto read = [&](const SkAccessorView& view) {
                                    return sk_read_scalar(view.base_ptr + vi * view.stride + k * sk_comp_size(view.component_type),
                                                          view.component_type, view.normalized);
                                };
                                v.extra_indices[k] = std::clamp(read(*extra_joints), 0.0f, max_local_j) + off_j;
                                v.extra_weights[k] = read(*extra_weights);
                                sum += v.extra_weights[k];
                            }
                            if (sum > 1e-5f) v.extra_weights = v.extra_weights / sum;
                        }
                        if (sum > 1e-5f) {
                            w = w / sum;
                        } else {
                            w = {1.0f, 0.0f, 0.0f, 0.0f};
                        }
                        v.joint_weights = w;
                    }
                }
                asset.bounds.expand(v.position);
                return v;
            };

            const usize prim_vert_begin = asset.vertices.size();
            const usize prim_idx_begin = mat_indices.size();
            constexpr u32 kUnmapped = std::numeric_limits<u32>::max();
            std::vector<u32> local_to_global;
            if (const auto* idx_val = prim.find("indices")) {
                auto iidx = idx_val->as_i64();
                if (!iidx || *iidx < 0) continue;
                auto iv = sk_resolve_accessor(accessors, views, buffers, static_cast<usize>(*iidx));
                if (!iv) continue;
                local_to_global.assign(vertex_count, kUnmapped);
                mat_indices.reserve(mat_indices.size() + iv->count);
                for (usize i = 0; i < iv->count; ++i) {
                    const byte* ip = iv->base_ptr + i * iv->stride;
                    u32 src_vi = 0;
                    if (iv->component_type == 5121) src_vi = static_cast<u32>(*ip);
                    else if (iv->component_type == 5123) src_vi = static_cast<u32>(sk_read_u16(ip));
                    else if (iv->component_type == 5125) src_vi = sk_read_u32(ip);
                    else continue;
                    if (src_vi >= vertex_count) continue;
                    if (local_to_global[src_vi] == kUnmapped) {
                        local_to_global[src_vi] = static_cast<u32>(asset.vertices.size());
                        asset.vertices.push_back(read_sk_vert(src_vi));
                    }
                    mat_indices.push_back(local_to_global[src_vi]);
                }
            } else {
                const auto base_v = static_cast<u32>(asset.vertices.size());
                local_to_global.resize(vertex_count);
                asset.vertices.reserve(asset.vertices.size() + vertex_count);
                mat_indices.reserve(mat_indices.size() + vertex_count);
                for (usize i = 0; i < vertex_count; ++i) {
                    local_to_global[i] = base_v + static_cast<u32>(i);
                    asset.vertices.push_back(read_sk_vert(i));
                    mat_indices.push_back(base_v + static_cast<u32>(i));
                }
            }

            // 提取运行时动态面部 Morph Targets（稀疏存储并跨 Mesh 同名合并）
            if (const auto* targets_val = prim.find("targets"); targets_val && targets_val->is_array()) {
                const auto& targets_arr = *targets_val->as_array();
                const usize tcount = targets_arr.size();
                for (usize ti = 0; ti < tcount; ++ti) {
                    if (!targets_arr[ti].is_object()) continue;
                    const std::string tname =
                        (ti < mesh_target_names.size() && !mesh_target_names[ti].empty())
                            ? mesh_target_names[ti]
                            : std::format("target_{}", ti);
                    const f32 def_w = (weights_ptr && ti < weights_ptr->size()) ? (*weights_ptr)[ti] : 0.0f;
                    if (!sk_should_keep_dynamic_morph(tname, def_w, tcount)) continue;

                    tmp_pos_deltas.clear();
                    tmp_nrm_deltas.clear();
                    if (const auto* tp = targets_arr[ti].find("POSITION")) {
                        if (auto ai = tp->as_i64(); ai && *ai >= 0) {
                            sk_extract_morph_vec3(accessors, views, buffers, static_cast<usize>(*ai), tmp_pos_deltas);
                        }
                    }
                    if (tmp_pos_deltas.empty()) continue;
                    if (has_norm) {
                        if (const auto* tn = targets_arr[ti].find("NORMAL")) {
                            if (auto ai = tn->as_i64(); ai && *ai >= 0) {
                                sk_extract_morph_vec3(accessors, views, buffers, static_cast<usize>(*ai), tmp_nrm_deltas);
                            }
                        }
                    }
                    std::unordered_map<u32, math::Vec3> nrm_lookup;
                    if (!tmp_nrm_deltas.empty()) {
                        nrm_lookup.reserve(tmp_nrm_deltas.size());
                        for (const auto& [lvi, nd] : tmp_nrm_deltas) {
                            nrm_lookup.emplace(lvi, nd);
                        }
                    }

                    usize ch_idx = 0;
                    if (auto it = morph_channel_map.find(tname); it != morph_channel_map.end()) {
                        ch_idx = it->second;
                    } else {
                        ch_idx = asset.morph_targets.size();
                        morph_channel_map.emplace(tname, ch_idx);
                        asset.morph_targets.push_back(MorphTargetChannel{
                            .name = tname,
                            .default_weight = std::clamp(def_w, 0.0f, 1.0f),
                            .deltas = {},
                        });
                    }
                    auto& ch = asset.morph_targets[ch_idx];
                    ch.deltas.reserve(ch.deltas.size() + tmp_pos_deltas.size());
                    for (const auto& [lvi, pd] : tmp_pos_deltas) {
                        if (lvi >= local_to_global.size() || local_to_global[lvi] == kUnmapped) continue;
                        const math::Vec3 world_pd = (ref.skin_index >= 0) ? pd : rigid_pos_mat.transform_vector(pd);
                        math::Vec3 world_nd = math::Vec3::zero();
                        if (auto nit = nrm_lookup.find(lvi); nit != nrm_lookup.end()) {
                            world_nd = (ref.skin_index >= 0) ? nit->second : rigid_nrm_mat.transform_vector(nit->second);
                        }
                        ch.deltas.push_back(MorphDelta{
                            .vertex_index = local_to_global[lvi],
                            .position_delta = world_pd,
                            .normal_delta = world_nd,
                        });
                    }
                }
            }

            const usize prim_vert_end = asset.vertices.size();
            const usize prim_idx_end = mat_indices.size();
            if (!has_norm && prim_vert_end > prim_vert_begin) {
                for (usize vi = prim_vert_begin; vi < prim_vert_end; ++vi) {
                    asset.vertices[vi].normal = math::Vec3::zero();
                }
                for (usize i = prim_idx_begin; i + 2 < prim_idx_end; i += 3) {
                    auto& v0 = asset.vertices[mat_indices[i + 0]];
                    auto& v1 = asset.vertices[mat_indices[i + 1]];
                    auto& v2 = asset.vertices[mat_indices[i + 2]];
                    const math::Vec3 fn = math::cross(v1.position - v0.position, v2.position - v0.position);
                    v0.normal += fn; v1.normal += fn; v2.normal += fn;
                }
                for (usize vi = prim_vert_begin; vi < prim_vert_end; ++vi) {
                    asset.vertices[vi].normal = math::normalize_safe(asset.vertices[vi].normal, math::Vec3::up());
                }
            }
            // 若蒙皮图元未提供显式 TANGENT 且有有效 UV，按三角形面积与 UV 梯度自动生成蒙皮前局部切线与手性
            if (!has_tan && uv_view && prim_vert_end > prim_vert_begin) {
                const usize nv = prim_vert_end - prim_vert_begin;
                std::vector<math::Vec3> tan1(nv, math::Vec3::zero());
                std::vector<math::Vec3> tan2(nv, math::Vec3::zero());
                for (usize i = prim_idx_begin; i + 2 < prim_idx_end; i += 3) {
                    const u32 g0 = mat_indices[i + 0];
                    const u32 g1 = mat_indices[i + 1];
                    const u32 g2 = mat_indices[i + 2];
                    const auto& v0 = asset.vertices[g0];
                    const auto& v1 = asset.vertices[g1];
                    const auto& v2 = asset.vertices[g2];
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
                    const usize l0 = g0 - prim_vert_begin;
                    const usize l1 = g1 - prim_vert_begin;
                    const usize l2 = g2 - prim_vert_begin;
                    tan1[l0] += sdir; tan1[l1] += sdir; tan1[l2] += sdir;
                    tan2[l0] += tdir; tan2[l1] += tdir; tan2[l2] += tdir;
                }
                for (usize li = 0; li < nv; ++li) {
                    auto& v = asset.vertices[prim_vert_begin + li];
                    const math::Vec3 n = v.normal;
                    const math::Vec3 ref_axis = (std::abs(n.y) < 0.9f) ? math::Vec3::up() : math::Vec3::right();
                    const math::Vec3 fallback_t = math::normalize_safe(math::cross(ref_axis, n), math::Vec3::forward());
                    const math::Vec3 t = math::normalize_safe(tan1[li] - n * math::dot(n, tan1[li]), fallback_t);
                    const f32 w = (math::dot(math::cross(n, t), tan2[li]) < 0.0f) ? -1.0f : 1.0f;
                    v.tangent = {t.x, t.y, t.z, w};
                }
            }
        }
    }

    if (asset.vertices.empty()) {
        return err(ErrorCode::NotFound, "glTF 蒙皮模型中未找到有效顶点");
    }

    // 5. 按需并发解码引用的内嵌/外链贴图（主线程先读取 VFS 外链字节，提前解码以便检测双面 BLEND 分层发片）
    if (images_opt && images_opt->is_array()) {
        const auto& imgs = *images_opt->as_array();
        asset.images.resize(imgs.size());
        struct SkImageDecodeJob {
            i32 img_idx{-1};
            std::span<const byte> view{};
            std::vector<byte> owned{};
            std::string hint{};
        };
        std::vector<SkImageDecodeJob> jobs;
        jobs.reserve(used_images.size());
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
                            jobs.push_back(SkImageDecodeJob{
                                .img_idx = img_idx,
                                .view = {buf.data() + bv.byte_offset, bv.byte_length},
                                .hint = std::move(mime),
                            });
                        }
                    }
                }
            } else if (const auto* uv = img_obj.find("uri")) {
                if (auto us = uv->as_string()) {
                    if (us->starts_with("data:")) {
                        if (const usize comma = us->find(','); comma != std::string_view::npos) {
                            if (auto raw = sk_decode_base64(us->substr(comma + 1))) {
                                jobs.push_back(SkImageDecodeJob{
                                    .img_idx = img_idx,
                                    .owned = std::move(*raw),
                                    .hint = std::move(mime),
                                });
                            }
                        }
                    } else if (auto raw = vfs.read_bytes(sk_join_path(base_dir, *us))) {
                        jobs.push_back(SkImageDecodeJob{
                            .img_idx = img_idx,
                            .owned = std::move(*raw),
                            .hint = std::string{*us},
                        });
                    }
                }
            }
        }

        auto run_job = [&](usize ji) {
            const auto& job = jobs[ji];
            const std::span<const byte> span = job.owned.empty() ? job.view : std::span<const byte>{job.owned};
            if (auto dec = decode_image_auto(span, job.hint)) {
                asset.images[static_cast<usize>(job.img_idx)] = std::move(*dec);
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
    }

    // 6. 拼接材质分组索引缓冲区并生成 SkinnedSubMesh（超 256 骨骼时按三角形自动拆分）
    const usize final_joint_count = asset.skeleton.joints.size();
    std::vector<bool> mapped(asset.vertices.size());
    std::unordered_map<u32, std::vector<u32>> duplicated_verts;
    for (i32 mat_idx : mat_order) {
        const auto& grp = indices_by_mat[mat_idx];
        if (grp.empty()) continue;

        auto make_sm_meta = [&]() {
            SkinnedSubMesh sm{};
            if (mat_idx >= 0 && static_cast<usize>(mat_idx) < mats.size()) {
                const auto& m = mats[static_cast<usize>(mat_idx)];
                sm.base_color = m.base_color;
                sm.metallic = m.metallic;
                sm.roughness = m.roughness;
                sm.emissive_strength = m.emissive_strength;
                sm.normal_scale = m.normal_scale;
                sm.alpha_mode = m.alpha_mode;
                sm.alpha_cutoff = m.alpha_cutoff;
                sm.double_sided = m.double_sided;
                sm.shading_model = m.shading_model;
                sm.albedo_image = m.albedo_image;
                sm.normal_image = m.normal_image;
                sm.mr_image = m.mr_image;
                sm.emissive_image = m.emissive_image;
                if (m.double_sided && m.alpha_mode == AlphaMode::Blend &&
                    m.albedo_image >= 0 && static_cast<usize>(m.albedo_image) < asset.images.size() &&
                    asset.images[static_cast<usize>(m.albedo_image)].is_valid()) {
                    sm.layered = sk_is_layered_image(asset.images[static_cast<usize>(m.albedo_image)]);
                }
            }
            return sm;
        };

        if (final_joint_count <= kDrawSkinJoints) {
            SkinnedSubMesh sm = make_sm_meta();
            sm.index_offset = static_cast<u32>(asset.indices.size());
            sm.index_count = static_cast<u32>(grp.size());
            asset.indices.insert(asset.indices.end(), grp.begin(), grp.end());
            asset.submeshes.push_back(std::move(sm));
            continue;
        }

        // 先统计本材质使用的不同骨骼数量
        std::unordered_set<u32> distinct;
        for (const u32 index : grp) {
            const auto& v = asset.vertices[index];
            for (usize k = 0; k < 8; ++k) {
                const f32 weight = k < 4 ? v.joint_weights[k] : v.extra_weights[k - 4];
                if (!(weight > 0.0f)) continue;
                const f32 j = k < 4 ? v.joint_indices[k] : v.extra_indices[k - 4];
                if (!(j >= 0.0f && j < static_cast<f32>(final_joint_count))) {
                    return err(ErrorCode::InvalidArgument, "蒙皮索引无效");
                }
                distinct.insert(static_cast<u32>(j));
            }
        }

        if (distinct.size() <= kDrawSkinJoints) {
            SkinnedSubMesh sm = make_sm_meta();
            sm.index_offset = static_cast<u32>(asset.indices.size());
            sm.index_count = static_cast<u32>(grp.size());
            std::unordered_map<u32, u32> local;
            for (const u32 index : grp) {
                if (mapped[index]) continue;
                mapped[index] = true;
                auto& v = asset.vertices[index];
                for (usize k = 0; k < 8; ++k) {
                    auto& j = k < 4 ? v.joint_indices[k] : v.extra_indices[k - 4];
                    const f32 weight = k < 4 ? v.joint_weights[k] : v.extra_weights[k - 4];
                    if (!(weight > 0.0f)) {
                        j = 0.0f;
                        continue;
                    }
                    const u32 id = static_cast<u32>(j);
                    auto [it, added] = local.emplace(id, static_cast<u32>(sm.palette.size()));
                    if (added) sm.palette.push_back(id);
                    j = static_cast<f32>(it->second);
                }
            }
            asset.indices.insert(asset.indices.end(), grp.begin(), grp.end());
            asset.submeshes.push_back(std::move(sm));
            continue;
        }

        // 单材质骨骼超 256 时按三角形分块，并复制跨块顶点确保调色板局部索引互不干扰
        std::vector<u32> chunk_indices;
        std::vector<u32> chunk_palette;
        std::unordered_map<u32, u32> chunk_local;
        std::unordered_map<u32, u32> chunk_vmap;
        auto flush_chunk = [&]() {
            if (chunk_indices.empty()) return;
            SkinnedSubMesh sm = make_sm_meta();
            sm.palette = std::move(chunk_palette);
            sm.index_offset = static_cast<u32>(asset.indices.size());
            sm.index_count = static_cast<u32>(chunk_indices.size());
            asset.indices.insert(asset.indices.end(), chunk_indices.begin(), chunk_indices.end());
            asset.submeshes.push_back(std::move(sm));
            chunk_indices.clear();
            chunk_palette.clear();
            chunk_local.clear();
            chunk_vmap.clear();
        };

        for (usize t = 0; t + 2 < grp.size(); t += 3) {
            std::vector<u32> needed;
            for (usize c = 0; c < 3; ++c) {
                const auto& v = asset.vertices[grp[t + c]];
                for (usize k = 0; k < 8; ++k) {
                    const f32 weight = k < 4 ? v.joint_weights[k] : v.extra_weights[k - 4];
                    if (!(weight > 0.0f)) continue;
                    const u32 id = static_cast<u32>(k < 4 ? v.joint_indices[k] : v.extra_indices[k - 4]);
                    if (!chunk_local.contains(id) &&
                        std::find(needed.begin(), needed.end(), id) == needed.end()) {
                        needed.push_back(id);
                    }
                }
            }
            if (!chunk_indices.empty() && chunk_palette.size() + needed.size() > kDrawSkinJoints) {
                flush_chunk();
            }
            for (const u32 id : needed) {
                chunk_local.emplace(id, static_cast<u32>(chunk_palette.size()));
                chunk_palette.push_back(id);
            }
            for (usize c = 0; c < 3; ++c) {
                const u32 src_vi = grp[t + c];
                auto [vit, inserted] = chunk_vmap.emplace(src_vi, static_cast<u32>(asset.vertices.size()));
                if (inserted) {
                    const u32 dst_vi = vit->second;
                    duplicated_verts[src_vi].push_back(dst_vi);
                    SkinnedVertex3D nv = asset.vertices[src_vi];
                    for (usize k = 0; k < 8; ++k) {
                        auto& j = k < 4 ? nv.joint_indices[k] : nv.extra_indices[k - 4];
                        const f32 weight = k < 4 ? nv.joint_weights[k] : nv.extra_weights[k - 4];
                        if (!(weight > 0.0f)) {
                            j = 0.0f;
                            continue;
                        }
                        j = static_cast<f32>(chunk_local[static_cast<u32>(j)]);
                    }
                    asset.vertices.push_back(nv);
                }
                chunk_indices.push_back(vit->second);
            }
        }
        flush_chunk();
    }

    // 超 256 骨骼分块产生复制顶点时，同步将对应 MorphDelta 复制到新顶点索引
    if (!duplicated_verts.empty() && !asset.morph_targets.empty()) {
        for (auto& ch : asset.morph_targets) {
            const usize orig_count = ch.deltas.size();
            for (usize di = 0; di < orig_count; ++di) {
                const MorphDelta md = ch.deltas[di];
                if (auto it = duplicated_verts.find(md.vertex_index); it != duplicated_verts.end()) {
                    for (const u32 dst_vi : it->second) {
                        ch.deltas.push_back(MorphDelta{
                            .vertex_index = dst_vi,
                            .position_delta = md.position_delta,
                            .normal_delta = md.normal_delta,
                        });
                    }
                }
            }
        }
    }

    // 7. 高速扁平解析全部动画片段
    if (const auto ait = slices.find("animations"); ait != slices.end()) {
        sk_parse_animations(ait->second, node_to_joints, accessors, views, buffers, asset.clips);
    }

    // 8. 多骨架无内置动画时，将次级骨架根骨骼挂载至主骨架语义锚点并严格保持静息姿态
    if (skins_arr.size() > 1 && asset.clips.empty()) {
        usize primary_skin = 0;
        for (usize si = 1; si < skins_arr.size(); ++si) {
            if (skin_joint_counts[si] > skin_joint_counts[primary_skin]) {
                primary_skin = si;
            }
        }
        const usize jcnt = asset.skeleton.joints.size();
        std::vector<math::Mat4> gposes(jcnt, math::Mat4::identity());
        std::vector<u8> gstate(jcnt, 0);
        auto eval_g = [&](auto&& self, usize idx) -> const math::Mat4& {
            if (gstate[idx] == 2u) return gposes[idx];
            if (gstate[idx] == 1u) return gposes[idx];
            gstate[idx] = 1u;
            const auto& jt = asset.skeleton.joints[idx];
            const math::Mat4 local = jt.pre_transform * jt.rest_local.to_mat4();
            if (jt.parent_index >= 0 && static_cast<usize>(jt.parent_index) < jcnt) {
                gposes[idx] = self(self, static_cast<usize>(jt.parent_index)) * local;
            } else {
                gposes[idx] = local;
            }
            gstate[idx] = 2u;
            return gposes[idx];
        };
        for (usize i = 0; i < jcnt; ++i) {
            (void)eval_g(eval_g, i);
        }

        const usize p_begin = skin_joint_offsets[primary_skin];
        const usize p_end = p_begin + skin_joint_counts[primary_skin];
        auto find_primary_joint = [&](std::initializer_list<std::string_view> aliases) -> i32 {
            for (const auto alias : aliases) {
                for (usize ji = p_begin; ji < p_end; ++ji) {
                    if (sk_norm_joint_name(asset.skeleton.joints[ji].name) == alias) {
                        return static_cast<i32>(ji);
                    }
                }
            }
            return -1;
        };

        const i32 anchor_spine = find_primary_joint({"spine", "spine01", "cspine"});
        i32 anchor_hips = -1;
        for (const auto alias : {"hips", "hip", "pelvis", "cpelvis"}) {
            const i32 cand = find_primary_joint({alias});
            if (cand < 0) continue;
            if (anchor_hips < 0) anchor_hips = cand;
            if (anchor_spine >= 0) {
                i32 cur = asset.skeleton.joints[static_cast<usize>(anchor_spine)].parent_index;
                u32 guard = 0;
                bool is_anc = false;
                while (cur >= 0 && static_cast<usize>(cur) < jcnt && guard++ < 256u) {
                    if (cur == cand) {
                        is_anc = true;
                        break;
                    }
                    cur = asset.skeleton.joints[static_cast<usize>(cur)].parent_index;
                }
                if (is_anc) {
                    anchor_hips = cand;
                    break;
                }
            }
        }
        const i32 anchor_chest = find_primary_joint({"chest", "upperchest", "spine2", "spine02", "cchest"});
        const i32 anchor_neck = find_primary_joint({"neck", "cneck"});
        const i32 anchor_head = find_primary_joint({"head", "chead"});

        for (usize si = 0; si < skins_arr.size(); ++si) {
            if (si == primary_skin || skin_joint_counts[si] == 0) continue;
            const usize s_begin = skin_joint_offsets[si];
            const usize s_end = s_begin + skin_joint_counts[si];
            std::vector<usize> roots;
            std::string hint = sk_lower_ascii(skin_names[si]);
            math::Vec3 avg_pos = math::Vec3::zero();
            u32 pos_count = 0;
            for (usize ji = s_begin; ji < s_end; ++ji) {
                if (asset.skeleton.joints[ji].parent_index == -1) {
                    roots.push_back(ji);
                    const i32 ni = joint_nodes[ji];
                    if (ni >= 0 && static_cast<usize>(ni) < nodes_arr.size() && parent_of[static_cast<usize>(ni)] >= 0) {
                        if (const auto* pnv = nodes_arr[static_cast<usize>(parent_of[static_cast<usize>(ni)])].find("name")) {
                            if (auto s = pnv->as_string()) {
                                hint.push_back(' ');
                                hint.append(sk_lower_ascii(*s));
                            }
                        }
                    }
                    if (sk_lower_ascii(asset.skeleton.joints[ji].name).find("neutral") == std::string::npos) {
                        avg_pos += gposes[ji].cols[3].xyz();
                        ++pos_count;
                    }
                }
            }
            if (roots.empty()) continue;

            i32 chosen = -1;
            auto has_any = [&](std::initializer_list<std::string_view> tokens) {
                for (const auto t : tokens) {
                    if (hint.find(t) != std::string::npos) return true;
                }
                return false;
            };
            if (anchor_head >= 0 && has_any({"hair", "ear", "hat", "head", "face", "ribbon", "eyebrow", "eyelash"})) {
                chosen = anchor_head;
            } else if (anchor_hips >= 0 && has_any({"skirt", "belt", "waist", "pant", "dress", "hip", "pelvis", "tail"})) {
                chosen = anchor_hips;
            } else if (pos_count > 0) {
                const math::Vec3 center = avg_pos / static_cast<f32>(pos_count);
                f32 best_d2 = std::numeric_limits<f32>::max();
                for (const i32 cand : {anchor_head, anchor_neck, anchor_chest, anchor_spine, anchor_hips}) {
                    if (cand < 0) continue;
                    const f32 d2 = math::length_sq(center - gposes[static_cast<usize>(cand)].cols[3].xyz());
                    if (d2 < best_d2) {
                        best_d2 = d2;
                        chosen = cand;
                    }
                }
            }
            if (chosen < 0) continue;
            if (auto inv = gposes[static_cast<usize>(chosen)].inverse()) {
                for (const usize rj : roots) {
                    auto& rjoint = asset.skeleton.joints[rj];
                    rjoint.parent_index = chosen;
                    rjoint.pre_transform = (*inv) * rjoint.pre_transform;
                }
            }
        }
    }

    if (asset.clips.empty()) bind_default_humanoid_clips(asset);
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

    // 自动统一校准多部位皮肤子网格的色温亮度与粗糙度，消除脸部/颈部/躯干/四肢自带贴图色差
    calibrate_character_skin_submeshes(asset);

    return asset;
}

void calibrate_character_skin_submeshes(SkeletonAsset& asset) {
    if (asset.submeshes.size() < 2u || asset.vertices.empty() || asset.indices.empty()) {
        return;
    }

    auto srgb_to_linear = [](u8 v) noexcept -> f32 {
        const f32 x = static_cast<f32>(v) / 255.0f;
        return x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
    };
    auto median_of = [](std::vector<f32>& vals) -> f32 {
        if (vals.empty()) return 0.0f;
        const usize mid = vals.size() / 2u;
        std::nth_element(vals.begin(), vals.begin() + static_cast<std::ptrdiff_t>(mid), vals.end());
        return vals[mid];
    };

    struct SkinPartStats {
        usize submesh_idx{0};
        f32 med_r{0.0f};
        f32 med_g{0.0f};
        f32 med_b{0.0f};
        f32 med_rough{0.55f};
        bool has_rough{false};
    };

    std::vector<SkinPartStats> parts;
    std::vector<f32> rs, gs, bs, rgs;

    for (usize si = 0; si < asset.submeshes.size(); ++si) {
        const auto& sm = asset.submeshes[si];
        if (sm.shading_model != SurfaceShadingModel::Skin) continue;
        if (sm.albedo_image < 0 || static_cast<usize>(sm.albedo_image) >= asset.images.size()) continue;
        const auto& albedo_img = asset.images[static_cast<usize>(sm.albedo_image)];
        if (!albedo_img.is_valid()) continue;
        if (sm.index_count == 0u || static_cast<usize>(sm.index_offset) + sm.index_count > asset.indices.size()) {
            continue;
        }

        const ImageData* mr_img = nullptr;
        if (sm.mr_image >= 0 && static_cast<usize>(sm.mr_image) < asset.images.size()) {
            const auto& cand = asset.images[static_cast<usize>(sm.mr_image)];
            if (cand.is_valid()) mr_img = &cand;
        }

        rs.clear();
        gs.clear();
        bs.clear();
        rgs.clear();

        const usize max_samples = 4096u;
        const usize step = std::max<usize>(1u, static_cast<usize>(sm.index_count) / max_samples);
        const usize end_idx = static_cast<usize>(sm.index_offset) + static_cast<usize>(sm.index_count);
        for (usize ii = sm.index_offset; ii < end_idx; ii += step) {
            const u32 vi = asset.indices[ii];
            if (vi >= asset.vertices.size()) continue;
            const math::Vec2 uv = asset.vertices[vi].uv;
            const f32 fu = uv.x - std::floor(uv.x);
            const f32 fv = uv.y - std::floor(uv.y);
            const u32 px = std::min(albedo_img.width - 1u, static_cast<u32>(fu * static_cast<f32>(albedo_img.width - 1u)));
            const u32 py = std::min(albedo_img.height - 1u, static_cast<u32>(fv * static_cast<f32>(albedo_img.height - 1u)));
            const usize off = (static_cast<usize>(py) * albedo_img.width + px) * 4u;
            if (off + 3u >= albedo_img.rgba8.size()) continue;
            if (albedo_img.rgba8[off + 3u] < 128u) continue;

            const f32 lr = srgb_to_linear(albedo_img.rgba8[off + 0u]) * sm.base_color.r;
            const f32 lg = srgb_to_linear(albedo_img.rgba8[off + 1u]) * sm.base_color.g;
            const f32 lb = srgb_to_linear(albedo_img.rgba8[off + 2u]) * sm.base_color.b;
            const f32 luma = 0.2126f * lr + 0.7152f * lg + 0.0722f * lb;
            if (luma < 0.04f) continue; // 跳过眼窝、黑斑与 UV 背景暗角

            rs.push_back(lr);
            gs.push_back(lg);
            bs.push_back(lb);

            if (mr_img != nullptr) {
                const u32 mx = std::min(mr_img->width - 1u, static_cast<u32>(fu * static_cast<f32>(mr_img->width - 1u)));
                const u32 my = std::min(mr_img->height - 1u, static_cast<u32>(fv * static_cast<f32>(mr_img->height - 1u)));
                const usize moff = (static_cast<usize>(my) * mr_img->width + mx) * 4u;
                if (moff + 1u < mr_img->rgba8.size()) {
                    const f32 eff_r = (static_cast<f32>(mr_img->rgba8[moff + 1u]) / 255.0f) * sm.roughness;
                    rgs.push_back(std::clamp(eff_r, 0.04f, 1.0f));
                }
            } else {
                rgs.push_back(std::clamp(sm.roughness, 0.04f, 1.0f));
            }
        }

        if (rs.size() < 8u) continue;
        parts.push_back(SkinPartStats{
            .submesh_idx = si,
            .med_r = median_of(rs),
            .med_g = median_of(gs),
            .med_b = median_of(bs),
            .med_rough = rgs.empty() ? sm.roughness : median_of(rgs),
            .has_rough = !rgs.empty(),
        });
    }

    if (parts.size() < 2u) return;

    std::vector<f32> ref_rs, ref_gs, ref_bs, ref_rgs;
    ref_rs.reserve(parts.size());
    ref_gs.reserve(parts.size());
    ref_bs.reserve(parts.size());
    ref_rgs.reserve(parts.size());
    for (const auto& p : parts) {
        ref_rs.push_back(p.med_r);
        ref_gs.push_back(p.med_g);
        ref_bs.push_back(p.med_b);
        if (p.has_rough) ref_rgs.push_back(p.med_rough);
    }
    const f32 ref_r = median_of(ref_rs);
    const f32 ref_g = median_of(ref_gs);
    const f32 ref_b = median_of(ref_bs);
    const f32 ref_rough = ref_rgs.empty() ? 0.55f : median_of(ref_rgs);

    for (const auto& p : parts) {
        auto& sm = asset.submeshes[p.submesh_idx];
        const f32 gain_r = std::clamp(ref_r / std::max(p.med_r, 0.02f), 0.80f, 1.28f);
        const f32 gain_g = std::clamp(ref_g / std::max(p.med_g, 0.02f), 0.80f, 1.28f);
        const f32 gain_b = std::clamp(ref_b / std::max(p.med_b, 0.02f), 0.80f, 1.28f);
        sm.base_color.r *= gain_r;
        sm.base_color.g *= gain_g;
        sm.base_color.b *= gain_b;
        if (p.has_rough) {
            const f32 rough_gain = std::clamp(ref_rough / std::max(p.med_rough, 0.05f), 0.80f, 1.25f);
            sm.roughness = std::clamp(sm.roughness * rough_gain, 0.25f, 0.95f);
        }
    }
}

Result<SkeletonAsset> load_gltf_animation_library(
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
    if (!slices.contains("animations")) {
        return err(ErrorCode::InvalidArgument, "glTF 动画库不包含 animations 数据");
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
    const auto nodes_opt = parse_slice("nodes");
    const auto skins_opt = parse_slice("skins");
    if (!nodes_opt || !nodes_opt->is_array() || nodes_opt->as_array()->empty()) {
        return err(ErrorCode::InvalidArgument, "glTF 动画库缺少有效 nodes");
    }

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
                    return err(ErrorCode::InvalidArgument, "glTF 动画库 buffer 缺少 uri 且无内嵌 BIN 块");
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

    SkeletonAsset asset{};
    std::unordered_map<i32, std::vector<u32>> node_to_joints;
    if (skins_opt && skins_opt->is_array() && !skins_opt->as_array()->empty()) {
        const auto& skins_arr = *skins_opt->as_array();
        std::vector<i32> joint_nodes;
        std::vector<i32> joint_skin_owner;
        std::vector<std::unordered_map<i32, u32>> skin_node_to_joint(skins_arr.size());
        usize total_joints = 0;
        for (usize si = 0; si < skins_arr.size(); ++si) {
            const auto* jv = skins_arr[si].find("joints");
            if (!jv || !jv->is_array()) continue;
            for (const auto& jitem : *jv->as_array()) {
                if (total_joints >= kMaxSkinJoints) break;
                const i32 ni = static_cast<i32>(jitem.as_i64().value_or(-1));
                const u32 gj = static_cast<u32>(total_joints++);
                joint_nodes.push_back(ni);
                joint_skin_owner.push_back(static_cast<i32>(si));
                if (ni >= 0) {
                    skin_node_to_joint[si].emplace(ni, gj);
                    node_to_joints[ni].push_back(gj);
                }
            }
        }
        asset.skeleton.joints.resize(total_joints);
        for (usize gi = 0; gi < total_joints; ++gi) {
            const i32 ni = joint_nodes[gi];
            const usize si = static_cast<usize>(joint_skin_owner[gi]);
            Joint j{};
            if (ni >= 0 && static_cast<usize>(ni) < nodes_arr.size()) {
                const auto& jnode = nodes_arr[static_cast<usize>(ni)];
                if (const auto* nv = jnode.find("name")) {
                    if (auto s = nv->as_string()) j.name = std::string{*s};
                }
                math::Mat4 node_pre = math::Mat4::identity();
                if (jnode.find("matrix") != nullptr) {
                    node_pre = sk_read_node_local_matrix(jnode);
                    j.rest_local = math::Transform::identity();
                } else {
                    j.rest_local = sk_read_node_trs(jnode);
                }
                std::vector<i32> pivots;
                i32 cur_p = parent_of[static_cast<usize>(ni)];
                u32 guard = 0;
                while (cur_p >= 0 && static_cast<usize>(cur_p) < nodes_arr.size() && guard++ < 256u) {
                    if (const auto pit = skin_node_to_joint[si].find(cur_p); pit != skin_node_to_joint[si].end()) {
                        j.parent_index = static_cast<i32>(pit->second);
                        break;
                    }
                    if (const auto git = node_to_joints.find(cur_p); git != node_to_joints.end() && !git->second.empty()) {
                        j.parent_index = static_cast<i32>(git->second.front());
                        break;
                    }
                    pivots.push_back(cur_p);
                    cur_p = parent_of[static_cast<usize>(cur_p)];
                }
                math::Mat4 pre = math::Mat4::identity();
                for (auto it = pivots.rbegin(); it != pivots.rend(); ++it) {
                    pre = pre * sk_read_node_local_matrix(nodes_arr[static_cast<usize>(*it)]);
                }
                j.pre_transform = pre * node_pre;
            }
            asset.skeleton.joints[gi] = std::move(j);
        }
    } else {
        // 无 skins 的纯节点动画库：直接将全部节点构建为层级骨架
        const usize ncount = std::min<usize>(nodes_arr.size(), kMaxSkinJoints);
        asset.skeleton.joints.resize(ncount);
        for (usize ni = 0; ni < ncount; ++ni) {
            const auto& jnode = nodes_arr[ni];
            Joint j{};
            if (const auto* nv = jnode.find("name")) {
                if (auto s = nv->as_string()) j.name = std::string{*s};
            }
            if (parent_of[ni] >= 0 && static_cast<usize>(parent_of[ni]) < ncount) {
                j.parent_index = parent_of[ni];
            }
            if (jnode.find("matrix") != nullptr) {
                j.pre_transform = sk_read_node_local_matrix(jnode);
                j.rest_local = math::Transform::identity();
            } else {
                j.rest_local = sk_read_node_trs(jnode);
            }
            node_to_joints[static_cast<i32>(ni)].push_back(static_cast<u32>(ni));
            asset.skeleton.joints[ni] = std::move(j);
        }
    }

    if (const auto ait = slices.find("animations"); ait != slices.end()) {
        sk_parse_animations(ait->second, node_to_joints, accessors, views, buffers, asset.clips);
    }
    if (asset.clips.empty()) {
        return err(ErrorCode::InvalidArgument, "glTF 动画库未解析到任何有效动画片段");
    }
    return asset;
}

} // namespace vx::engine
