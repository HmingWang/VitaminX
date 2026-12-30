module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.ecs;
import vx.physics;
import vx.platform;

namespace vx::engine {

namespace {

std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

f32 wrap_angle_rad(f32 a) noexcept {
    while (a > math::kPi) a -= math::kTwoPi;
    while (a < -math::kPi) a += math::kTwoPi;
    return a;
}

math::Vec2 move_towards_vec2(math::Vec2 current, math::Vec2 target, f32 max_delta) noexcept {
    const math::Vec2 diff = target - current;
    const f32 dist_sq = math::length_sq(diff);
    if (dist_sq <= max_delta * max_delta || dist_sq <= 1e-10f) {
        return target;
    }
    const f32 dist = std::sqrt(dist_sq);
    return current + diff * (max_delta / dist);
}

void push_skinned_box(
    std::vector<SkinnedVertex3D>& verts,
    std::vector<u32>& indices,
    math::Vec3 center,
    math::Vec3 half,
    math::Color color,
    u32 joint_idx) {
    struct FaceDef {
        math::Vec3 normal;
        std::array<math::Vec3, 4> corners;
    };
    const f32 x0 = center.x - half.x;
    const f32 x1 = center.x + half.x;
    const f32 y0 = center.y - half.y;
    const f32 y1 = center.y + half.y;
    const f32 z0 = center.z - half.z;
    const f32 z1 = center.z + half.z;

    const std::array<FaceDef, 6> faces{{
        {{ 0.0f,  0.0f,  1.0f}, {{{x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}}}},
        {{ 0.0f,  0.0f, -1.0f}, {{{x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}}}},
        {{ 1.0f,  0.0f,  0.0f}, {{{x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}}}},
        {{-1.0f,  0.0f,  0.0f}, {{{x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}}}},
        {{ 0.0f,  1.0f,  0.0f}, {{{x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}}}},
        {{ 0.0f, -1.0f,  0.0f}, {{{x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}}}},
    }};

    const std::array<math::Vec2, 4> uvs{{{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}}};
    const f32 jf = static_cast<f32>(joint_idx);
    for (const auto& f : faces) {
        const auto base = static_cast<u32>(verts.size());
        for (usize i = 0; i < 4; ++i) {
            verts.push_back(SkinnedVertex3D{
                .position = f.corners[i],
                .normal = f.normal,
                .color = color,
                .uv = uvs[i],
                .joint_indices = {jf, 0.0f, 0.0f, 0.0f},
                .joint_weights = {1.0f, 0.0f, 0.0f, 0.0f},
            });
        }
        indices.push_back(base + 0u);
        indices.push_back(base + 1u);
        indices.push_back(base + 2u);
        indices.push_back(base + 0u);
        indices.push_back(base + 2u);
        indices.push_back(base + 3u);
    }
}

void compute_inverse_bind_matrices(Skeleton& skeleton) {
    const usize n = skeleton.joints.size();
    std::vector<math::Mat4> globals(n, math::Mat4::identity());
    for (usize i = 0; i < n; ++i) {
        const math::Mat4 local = skeleton.joints[i].pre_transform * skeleton.joints[i].rest_local.to_mat4();
        const i32 p = skeleton.joints[i].parent_index;
        if (p >= 0 && static_cast<usize>(p) < i) {
            globals[i] = globals[static_cast<usize>(p)] * local;
        } else {
            globals[i] = local;
        }
        if (auto inv = globals[i].inverse()) {
            skeleton.joints[i].inverse_bind_matrix = *inv;
        } else {
            skeleton.joints[i].inverse_bind_matrix = math::Mat4::identity();
        }
    }
}

AnimationChannel make_rot_channel(
    u32 joint_idx,
    std::initializer_list<f32> times,
    std::initializer_list<math::Vec3> euler_deg) {
    AnimationChannel ch{};
    ch.joint_index = joint_idx;
    ch.rot_times.assign(times.begin(), times.end());
    ch.rotations.reserve(euler_deg.size());
    for (const auto& e : euler_deg) {
        ch.rotations.push_back(math::Quat::from_euler_xyz({
            math::to_radians(e.x),
            math::to_radians(e.y),
            math::to_radians(e.z),
        }));
    }
    return ch;
}

AnimationChannel make_pos_channel(
    u32 joint_idx,
    std::initializer_list<f32> times,
    std::initializer_list<math::Vec3> positions) {
    AnimationChannel ch{};
    ch.joint_index = joint_idx;
    ch.pos_times.assign(times.begin(), times.end());
    ch.positions.assign(positions.begin(), positions.end());
    return ch;
}

bool contains_any(std::string_view lower, std::span<const std::string_view> tokens) noexcept {
    for (const auto tok : tokens) {
        if (lower.find(tok) != std::string_view::npos) {
            return true;
        }
    }
    return false;
}

bool equals_ignore_case_ascii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (usize i = 0; i < a.size(); ++i) {
        const auto ca = static_cast<unsigned char>(a[i]);
        const auto cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb)) {
            return false;
        }
    }
    return true;
}

std::optional<usize> find_clip_by_name(const SkeletonAsset& asset, std::string_view name) noexcept {
    if (name.empty()) {
        return std::nullopt;
    }
    for (usize i = 0; i < asset.clips.size(); ++i) {
        if (asset.clips[i].name == name) {
            return i;
        }
    }
    for (usize i = 0; i < asset.clips.size(); ++i) {
        if (equals_ignore_case_ascii(asset.clips[i].name, name)) {
            return i;
        }
    }
    return std::nullopt;
}

std::optional<usize> find_clip_by_priority(
    const std::vector<std::string>& lower_names,
    std::span<const std::string_view> exact_names,
    std::span<const std::string_view> prefix_names,
    std::span<const std::string_view> contains_names,
    std::span<const std::string_view> excluded_tokens) noexcept {
    for (const auto ex : exact_names) {
        for (usize i = 0; i < lower_names.size(); ++i) {
            if (lower_names[i] == ex) {
                return i;
            }
        }
    }
    for (const auto pf : prefix_names) {
        for (usize i = 0; i < lower_names.size(); ++i) {
            if (lower_names[i].starts_with(pf) && !contains_any(lower_names[i], excluded_tokens)) {
                return i;
            }
        }
    }
    for (const auto sub : contains_names) {
        for (usize i = 0; i < lower_names.size(); ++i) {
            if (lower_names[i].find(sub) != std::string::npos && !contains_any(lower_names[i], excluded_tokens)) {
                return i;
            }
        }
    }
    for (const auto sub : contains_names) {
        for (usize i = 0; i < lower_names.size(); ++i) {
            if (lower_names[i].find(sub) != std::string::npos) {
                return i;
            }
        }
    }
    return std::nullopt;
}

} // namespace

SkeletonAsset make_demo_skinned_humanoid() {
    SkeletonAsset asset{};

    // 13 根骨骼标准人形层级（脚底 y=0，头顶 y≈1.82）
    auto add_joint = [&](std::string name, i32 parent, math::Vec3 rest_pos) {
        Joint j{};
        j.name = std::move(name);
        j.parent_index = parent;
        j.rest_local.position = rest_pos;
        asset.skeleton.joints.push_back(std::move(j));
    };

    add_joint("Root", -1, {0.0f, 0.0f, 0.0f});          // 0
    add_joint("Hips", 0, {0.0f, 0.92f, 0.0f});          // 1
    add_joint("Spine", 1, {0.0f, 0.22f, 0.0f});         // 2 (world y=1.14)
    add_joint("Chest", 2, {0.0f, 0.24f, 0.0f});         // 3 (world y=1.38)
    add_joint("Head", 3, {0.0f, 0.28f, 0.0f});          // 4 (world y=1.66)
    add_joint("LeftUpperArm", 3, {-0.26f, 0.16f, 0.0f});  // 5 (world -0.26, 1.54, 0)
    add_joint("LeftForeArm", 5, {0.0f, -0.28f, 0.0f});    // 6 (world -0.26, 1.26, 0)
    add_joint("LeftHand", 6, {0.0f, -0.26f, 0.0f});       // 7 (world -0.26, 1.00, 0)
    add_joint("RightUpperArm", 3, {0.26f, 0.16f, 0.0f});  // 8 (world +0.26, 1.54, 0)
    add_joint("RightForeArm", 8, {0.0f, -0.28f, 0.0f});   // 9 (world +0.26, 1.26, 0)
    add_joint("RightHand", 9, {0.0f, -0.26f, 0.0f});      // 10 (world +0.26, 1.00, 0)
    add_joint("LeftLeg", 1, {-0.14f, 0.0f, 0.0f});        // 11 (world -0.14, 0.92, 0)
    add_joint("RightLeg", 1, {0.14f, 0.0f, 0.0f});        // 12 (world +0.14, 0.92, 0)

    compute_inverse_bind_matrices(asset.skeleton);

    const math::Color armor{0.22f, 0.62f, 0.90f, 1.0f};
    const math::Color trim{0.92f, 0.78f, 0.34f, 1.0f};
    const math::Color cloth{0.18f, 0.24f, 0.34f, 1.0f};
    const math::Color skin{0.95f, 0.80f, 0.68f, 1.0f};

    // 绑定模型空间静态几何到对应骨骼
    push_skinned_box(asset.vertices, asset.indices, {0.0f, 0.95f, 0.0f}, {0.18f, 0.10f, 0.11f}, trim, 1);
    push_skinned_box(asset.vertices, asset.indices, {0.0f, 1.16f, 0.0f}, {0.16f, 0.12f, 0.10f}, cloth, 2);
    push_skinned_box(asset.vertices, asset.indices, {0.0f, 1.40f, 0.0f}, {0.20f, 0.16f, 0.12f}, armor, 3);
    push_skinned_box(asset.vertices, asset.indices, {0.0f, 1.69f, 0.0f}, {0.13f, 0.13f, 0.13f}, skin, 4);
    // 左臂
    push_skinned_box(asset.vertices, asset.indices, {-0.28f, 1.40f, 0.0f}, {0.07f, 0.14f, 0.07f}, armor, 5);
    push_skinned_box(asset.vertices, asset.indices, {-0.28f, 1.14f, 0.0f}, {0.06f, 0.13f, 0.06f}, cloth, 6);
    push_skinned_box(asset.vertices, asset.indices, {-0.28f, 0.97f, 0.0f}, {0.055f, 0.055f, 0.055f}, skin, 7);
    // 右臂
    push_skinned_box(asset.vertices, asset.indices, {0.28f, 1.40f, 0.0f}, {0.07f, 0.14f, 0.07f}, armor, 8);
    push_skinned_box(asset.vertices, asset.indices, {0.28f, 1.14f, 0.0f}, {0.06f, 0.13f, 0.06f}, cloth, 9);
    push_skinned_box(asset.vertices, asset.indices, {0.28f, 0.97f, 0.0f}, {0.055f, 0.055f, 0.055f}, skin, 10);
    // 双腿（脚底严格位于 y=0.0）
    push_skinned_box(asset.vertices, asset.indices, {-0.14f, 0.46f, 0.0f}, {0.08f, 0.46f, 0.09f}, cloth, 11);
    push_skinned_box(asset.vertices, asset.indices, { 0.14f, 0.46f, 0.0f}, {0.08f, 0.46f, 0.09f}, cloth, 12);

    asset.bounds = math::Aabb::empty();
    for (const auto& v : asset.vertices) {
        asset.bounds.expand(v.position);
    }

    // 0: Stand（呼吸待机）
    {
        AnimationClip clip{.name = "Stand", .duration = 2.0f};
        clip.channels.push_back(make_pos_channel(
            1, {0.0f, 1.0f, 2.0f},
            {{0.0f, 0.92f, 0.0f}, {0.0f, 0.945f, 0.0f}, {0.0f, 0.92f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            3, {0.0f, 1.0f, 2.0f},
            {{0.0f, 0.0f, 0.0f}, {-2.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            5, {0.0f, 1.0f, 2.0f},
            {{0.0f, 0.0f, 4.0f}, {3.0f, 0.0f, 8.0f}, {0.0f, 0.0f, 4.0f}}));
        clip.channels.push_back(make_rot_channel(
            8, {0.0f, 1.0f, 2.0f},
            {{-4.0f, 0.0f, -4.0f}, {-8.0f, 0.0f, -8.0f}, {-4.0f, 0.0f, -4.0f}}));
        asset.clips.push_back(std::move(clip));
    }

    // 1: Walk（步行周期 + 左右脚步事件）
    {
        AnimationClip clip{.name = "Walk", .duration = 0.9f};
        clip.channels.push_back(make_pos_channel(
            1, {0.0f, 0.225f, 0.45f, 0.675f, 0.9f},
            {{0.0f, 0.91f, 0.0f}, {0.0f, 0.94f, 0.0f}, {0.0f, 0.91f, 0.0f}, {0.0f, 0.94f, 0.0f}, {0.0f, 0.91f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            11, {0.0f, 0.225f, 0.45f, 0.675f, 0.9f},
            {{28.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {-28.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {28.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            12, {0.0f, 0.225f, 0.45f, 0.675f, 0.9f},
            {{-28.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {28.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {-28.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            5, {0.0f, 0.45f, 0.9f},
            {{-22.0f, 0.0f, 5.0f}, {22.0f, 0.0f, 5.0f}, {-22.0f, 0.0f, 5.0f}}));
        clip.channels.push_back(make_rot_channel(
            8, {0.0f, 0.45f, 0.9f},
            {{22.0f, 0.0f, -5.0f}, {-22.0f, 0.0f, -5.0f}, {22.0f, 0.0f, -5.0f}}));
        clip.events.push_back({.time_sec = 0.22f, .name = "footstep_l"});
        clip.events.push_back({.time_sec = 0.67f, .name = "footstep_r"});
        asset.clips.push_back(std::move(clip));
    }

    // 2: Run（奔跑前倾与大幅摆臂）
    {
        AnimationClip clip{.name = "Run", .duration = 0.6f};
        clip.channels.push_back(make_pos_channel(
            1, {0.0f, 0.15f, 0.30f, 0.45f, 0.6f},
            {{0.0f, 0.89f, 0.0f}, {0.0f, 0.97f, 0.0f}, {0.0f, 0.89f, 0.0f}, {0.0f, 0.97f, 0.0f}, {0.0f, 0.89f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            2, {0.0f, 0.6f},
            {{-14.0f, 0.0f, 0.0f}, {-14.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            11, {0.0f, 0.30f, 0.6f},
            {{48.0f, 0.0f, 0.0f}, {-48.0f, 0.0f, 0.0f}, {48.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            12, {0.0f, 0.30f, 0.6f},
            {{-48.0f, 0.0f, 0.0f}, {48.0f, 0.0f, 0.0f}, {-48.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            5, {0.0f, 0.30f, 0.6f},
            {{-45.0f, 0.0f, 8.0f}, {45.0f, 0.0f, 8.0f}, {-45.0f, 0.0f, 8.0f}}));
        clip.channels.push_back(make_rot_channel(
            8, {0.0f, 0.30f, 0.6f},
            {{45.0f, 0.0f, -8.0f}, {-45.0f, 0.0f, -8.0f}, {45.0f, 0.0f, -8.0f}}));
        clip.events.push_back({.time_sec = 0.15f, .name = "footstep_l"});
        clip.events.push_back({.time_sec = 0.45f, .name = "footstep_r"});
        asset.clips.push_back(std::move(clip));
    }

    // 3: Jump（腾空姿态）
    {
        AnimationClip clip{.name = "Jump", .duration = 0.8f};
        clip.channels.push_back(make_rot_channel(
            5, {0.0f, 0.4f, 0.8f},
            {{-85.0f, 0.0f, 22.0f}, {-110.0f, 0.0f, 28.0f}, {-85.0f, 0.0f, 22.0f}}));
        clip.channels.push_back(make_rot_channel(
            8, {0.0f, 0.4f, 0.8f},
            {{-85.0f, 0.0f, -22.0f}, {-110.0f, 0.0f, -28.0f}, {-85.0f, 0.0f, -22.0f}}));
        clip.channels.push_back(make_rot_channel(
            11, {0.0f, 0.4f, 0.8f},
            {{-26.0f, 0.0f, 0.0f}, {-36.0f, 0.0f, 0.0f}, {-26.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            12, {0.0f, 0.4f, 0.8f},
            {{20.0f, 0.0f, 0.0f}, {28.0f, 0.0f, 0.0f}, {20.0f, 0.0f, 0.0f}}));
        asset.clips.push_back(std::move(clip));
    }

    // 4: Attack（右手大幅挥砍轨迹）
    {
        AnimationClip clip{.name = "Attack", .duration = 0.55f};
        clip.channels.push_back(make_rot_channel(
            3, {0.0f, 0.16f, 0.30f, 0.55f},
            {{0.0f, 0.0f, 0.0f}, {0.0f, -26.0f, 0.0f}, {-8.0f, 32.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            8, {0.0f, 0.16f, 0.30f, 0.55f},
            {{0.0f, 0.0f, 0.0f}, {-130.0f, -20.0f, -24.0f}, {42.0f, 35.0f, -10.0f}, {0.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            9, {0.0f, 0.16f, 0.30f, 0.55f},
            {{0.0f, 0.0f, 0.0f}, {-35.0f, 0.0f, 0.0f}, {-15.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}));
        clip.events.push_back({.time_sec = 0.24f, .name = "weapon_swing"});
        asset.clips.push_back(std::move(clip));
    }

    asset.default_clip_index = 0;
    return asset;
}

LocomotionClipBindings resolve_locomotion_clips(const SkeletonAsset& asset) noexcept {
    LocomotionClipBindings out{};
    if (asset.clips.empty()) {
        return out;
    }

    std::vector<std::string> lower_names;
    lower_names.reserve(asset.clips.size());
    for (const auto& c : asset.clips) {
        lower_names.push_back(to_lower_ascii(c.name));
    }

    const std::array<std::string_view, 2> idle_exact{"stand", "idle"};
    const std::array<std::string_view, 2> idle_prefix{"stand", "idle"};
    const std::array<std::string_view, 2> idle_sub{"stand", "idle"};
    const std::array<std::string_view, 4> idle_excl{"wound", "dead", "stun", "combat"};
    if (auto idx = find_clip_by_priority(lower_names, idle_exact, idle_prefix, idle_sub, idle_excl)) {
        out.idle_clip = *idx;
    } else {
        out.idle_clip = std::min(asset.default_clip_index, asset.clips.size() - 1u);
    }

    const std::array<std::string_view, 1> walk_exact{"walk"};
    const std::array<std::string_view, 1> walk_prefix{"walk"};
    const std::array<std::string_view, 1> walk_sub{"walk"};
    const std::array<std::string_view, 3> dir_excl{"back", "left", "right"};
    if (auto idx = find_clip_by_priority(lower_names, walk_exact, walk_prefix, walk_sub, dir_excl)) {
        out.walk_clip = *idx;
        out.has_walk = true;
    } else {
        out.walk_clip = out.idle_clip;
    }

    const std::array<std::string_view, 1> run_exact{"run"};
    const std::array<std::string_view, 1> run_prefix{"run"};
    const std::array<std::string_view, 2> run_sub{"run", "sprint"};
    if (auto idx = find_clip_by_priority(lower_names, run_exact, run_prefix, run_sub, dir_excl)) {
        out.run_clip = *idx;
        out.has_run = true;
    } else {
        out.run_clip = out.has_walk ? out.walk_clip : out.idle_clip;
    }

    const std::array<std::string_view, 4> jump_exact{"jump", "jumpstart", "jump_start", "fall"};
    const std::array<std::string_view, 2> jump_prefix{"jump", "fall"};
    const std::array<std::string_view, 2> jump_sub{"jump", "fall"};
    if (auto idx = find_clip_by_priority(lower_names, jump_exact, jump_prefix, jump_sub, {})) {
        out.jump_clip = *idx;
        out.has_jump = true;
    } else {
        out.jump_clip = out.idle_clip;
    }

    const std::array<std::string_view, 7> atk_exact{
        "attack1h", "attack2h", "attackunarmed", "attack", "slash", "spellcast", "wave"};
    const std::array<std::string_view, 4> atk_prefix{"attack", "slash", "spell", "wave"};
    const std::array<std::string_view, 4> atk_sub{"attack", "slash", "spellcast", "wave"};
    if (auto idx = find_clip_by_priority(lower_names, atk_exact, atk_prefix, atk_sub, {})) {
        out.attack_clip = *idx;
        out.has_attack = true;
    } else {
        out.attack_clip = out.idle_clip;
    }

    return out;
}

LocomotionClipBindings resolve_locomotion_clips(
    const SkeletonAsset& asset,
    const CharacterControllerComponent& cc) noexcept {
    LocomotionClipBindings out = resolve_locomotion_clips(asset);
    if (asset.clips.empty()) {
        return out;
    }
    if (auto idx = find_clip_by_name(asset, cc.idle_clip_name)) {
        out.idle_clip = *idx;
    }
    if (auto idx = find_clip_by_name(asset, cc.walk_clip_name)) {
        out.walk_clip = *idx;
        out.has_walk = true;
    }
    if (auto idx = find_clip_by_name(asset, cc.run_clip_name)) {
        out.run_clip = *idx;
        out.has_run = true;
    }
    if (auto idx = find_clip_by_name(asset, cc.jump_clip_name)) {
        out.jump_clip = *idx;
        out.has_jump = true;
    }
    if (auto idx = find_clip_by_name(asset, cc.attack_clip_name)) {
        out.attack_clip = *idx;
        out.has_attack = true;
    }
    return out;
}

std::string resolve_socket_bone_name(
    const SkeletonAsset& asset,
    std::span<const std::string_view> preferred,
    std::string_view fallback_substring) {
    if (asset.skeleton.joints.empty()) {
        return {};
    }

    static constexpr std::array<std::string_view, 9> kDefaultPreferred{
        "RightHand", "Hand_R", "HandR", "R_Hand", "WristR", "RightWrist", "WeaponR", "bone_hand_r", "Crown",
    };
    const std::span<const std::string_view> candidates =
        preferred.empty() ? std::span<const std::string_view>{kDefaultPreferred} : preferred;

    std::vector<std::string> lower_joints;
    lower_joints.reserve(asset.skeleton.joints.size());
    for (const auto& j : asset.skeleton.joints) {
        lower_joints.push_back(to_lower_ascii(j.name));
    }

    // 1. 精确匹配（忽略大小写）
    for (const auto cand : candidates) {
        const std::string lc = to_lower_ascii(cand);
        for (usize i = 0; i < lower_joints.size(); ++i) {
            if (lower_joints[i] == lc) {
                return asset.skeleton.joints[i].name;
            }
        }
    }

    // 2. 候选子串匹配
    for (const auto cand : candidates) {
        const std::string lc = to_lower_ascii(cand);
        for (usize i = 0; i < lower_joints.size(); ++i) {
            if (lower_joints[i].find(lc) != std::string::npos) {
                return asset.skeleton.joints[i].name;
            }
        }
    }

    // 3. 通用回退子串
    if (!fallback_substring.empty()) {
        const std::string lf = to_lower_ascii(fallback_substring);
        for (usize i = 0; i < lower_joints.size(); ++i) {
            if (lower_joints[i].find(lf) != std::string::npos) {
                return asset.skeleton.joints[i].name;
            }
        }
    }

    // 4. 最终回退到中上段或末尾有效骨骼
    const usize fallback_idx = std::min(asset.skeleton.joints.size() / 2u, asset.skeleton.joints.size() - 1u);
    return asset.skeleton.joints[fallback_idx].name;
}

void configure_locomotion_state_machine(
    AnimatorComponent& anim,
    const LocomotionClipBindings& bindings,
    f32 walk_threshold,
    f32 run_threshold) {
    auto& sm = anim.state_machine;
    sm.states.clear();
    sm.transitions.clear();
    sm.bool_params.clear();
    sm.float_params.clear();
    sm.triggers.clear();
    sm.current_state = 0;

    sm.add_state({"Idle", bindings.idle_clip, 1.0f, true});
    sm.add_state({"Walk", bindings.walk_clip, 1.0f, true});
    sm.add_state({"Run", bindings.run_clip, 1.0f, true});
    sm.add_state({"Jump", bindings.jump_clip, 1.0f, true});
    sm.add_state({"Attack", bindings.attack_clip, 1.0f, false});

    // 高优先级一次性动作与空中状态转移
    sm.add_transition({"*", "Attack", "attack", true, true, 0.10f, TransitionCompare::BoolOrTrigger, 0.0f});
    sm.add_transition({"Attack", "Idle", "", true, false, 0.16f, TransitionCompare::OnClipFinished, 0.0f});
    sm.add_transition({"*", "Jump", "jump", true, true, 0.10f, TransitionCompare::BoolOrTrigger, 0.0f});
    sm.add_transition({"Idle", "Jump", "grounded", false, false, 0.14f, TransitionCompare::BoolOrTrigger, 0.0f});
    sm.add_transition({"Walk", "Jump", "grounded", false, false, 0.14f, TransitionCompare::BoolOrTrigger, 0.0f});
    sm.add_transition({"Run", "Jump", "grounded", false, false, 0.14f, TransitionCompare::BoolOrTrigger, 0.0f});
    sm.add_transition({"Jump", "Idle", "grounded", true, false, 0.14f, TransitionCompare::BoolOrTrigger, 0.0f});

    // 速度阈值驱动的 Idle <-> Walk <-> Run 移动融合（更严格的 Run->Idle 须优先于 Run->Walk）
    sm.add_transition({"Idle", "Walk", "speed", true, false, 0.18f, TransitionCompare::FloatGreaterEqual, walk_threshold});
    sm.add_transition({"Walk", "Run", "speed", true, false, 0.18f, TransitionCompare::FloatGreaterEqual, run_threshold});
    sm.add_transition({"Run", "Idle", "speed", true, false, 0.22f, TransitionCompare::FloatLess, walk_threshold});
    sm.add_transition({"Run", "Walk", "speed", true, false, 0.20f, TransitionCompare::FloatLess, run_threshold});
    sm.add_transition({"Walk", "Idle", "speed", true, false, 0.20f, TransitionCompare::FloatLess, walk_threshold});

    sm.set_float("speed", 0.0f);
    sm.set_bool("moving", false);
    sm.set_bool("running", false);
    sm.set_bool("grounded", true);
    sm.set_bool("falling", false);

    anim.clip_index = bindings.idle_clip;
    anim.time_sec = 0.0f;
    anim.speed = 1.0f;
    anim.looping = true;
    anim.playing = true;
    anim.blending = false;
    advance_animator(anim, 0.0f);
}

void apply_character_locomotion(
    AnimatorComponent& anim,
    const CharacterControllerComponent& cc) {
    if (!anim.asset) {
        return;
    }
    const auto bindings = resolve_locomotion_clips(*anim.asset, cc);
    configure_locomotion_state_machine(anim, bindings, cc.walk_threshold, cc.run_threshold);
}

bool fit_capsule_to_bounds(
    CharacterControllerComponent& cc,
    const math::Aabb& local_bounds,
    math::Vec3 scale) noexcept {
    if (!local_bounds.is_valid()) {
        return false;
    }
    const math::Vec3 raw_size = local_bounds.size();
    const f32 sx = std::max(0.01f, raw_size.x * std::max(0.001f, math::abs_f32(scale.x)));
    const f32 sy = std::max(0.01f, raw_size.y * std::max(0.001f, math::abs_f32(scale.y)));
    const f32 sz = std::max(0.01f, raw_size.z * std::max(0.001f, math::abs_f32(scale.z)));
    const f32 radius = std::clamp(std::max(sx, sz) * 0.38f, 0.15f, 1.5f);
    const f32 half_height = std::clamp(sy * 0.5f - radius, 0.15f, 2.5f);
    cc.capsule_radius = radius;
    cc.capsule_half_height = half_height;
    return true;
}

ecs::Entity resolve_spring_arm_target(
    ecs::World& world,
    SpringArmCameraComponent& arm) noexcept {
    if (arm.target_entity.is_valid() && world.alive(arm.target_entity)) {
        if (!arm.target_name.empty()) {
            const auto* nc = world.try_get<NameComponent>(arm.target_entity);
            if (!nc || nc->name != arm.target_name) {
                arm.target_entity = ecs::Entity::invalid();
            }
        } else if (const auto* nc = world.try_get<NameComponent>(arm.target_entity); nc && !nc->name.empty()) {
            arm.target_name = nc->name;
        }
    } else {
        arm.target_entity = ecs::Entity::invalid();
    }

    if (!arm.target_entity.is_valid() && !arm.target_name.empty()) {
        world.view<NameComponent>().each([&](ecs::Entity e, const NameComponent& nc) {
            if (!arm.target_entity.is_valid() && nc.name == arm.target_name) {
                arm.target_entity = e;
            }
        });
    }
    return (arm.target_entity.is_valid() && world.alive(arm.target_entity))
               ? arm.target_entity
               : ecs::Entity::invalid();
}

bool preview_spring_arm_camera(
    ecs::World& world,
    TransformComponent& cam_tf,
    SpringArmCameraComponent& arm) noexcept {
    const ecs::Entity target = resolve_spring_arm_target(world, arm);
    if (!target.is_valid()) {
        return false;
    }
    const auto* target_tf = world.try_get<TransformComponent>(target);
    if (!target_tf) {
        return false;
    }
    const math::Vec3 world_pos = target_tf->world_matrix.cols[3].xyz();
    const math::Vec3 target_pos = std::isfinite(world_pos.x) && std::isfinite(world_pos.y) && std::isfinite(world_pos.z)
                                      ? world_pos
                                      : target_tf->local.position;
    const f32 lo_arm = std::max(0.2f, std::min(arm.min_arm_length, arm.max_arm_length));
    const f32 hi_arm = std::max(lo_arm, arm.max_arm_length);
    const f32 target_arm_len = std::clamp(arm.arm_length, lo_arm, hi_arm);

    const f32 lo_pitch = std::min(arm.min_pitch_deg, arm.max_pitch_deg);
    const f32 hi_pitch = std::max(arm.min_pitch_deg, arm.max_pitch_deg);
    arm.pitch_deg = std::clamp(arm.pitch_deg, lo_pitch, hi_pitch);

    arm.smoothed_pivot = target_pos + arm.target_offset;
    arm.current_arm_length = target_arm_len;
    arm.hit_distance = target_arm_len;
    arm.collision_hit = false;
    arm.initialized = true;

    const math::Vec3 fwd = arm.forward();
    const math::Vec3 right = math::normalize_safe(math::cross(fwd, math::Vec3::up()), math::Vec3::right());
    const math::Vec3 up = math::normalize_safe(math::cross(right, fwd), math::Vec3::up());
    const math::Vec3 pivot = arm.smoothed_pivot +
                             right * arm.shoulder_offset.x +
                             up * arm.shoulder_offset.y +
                             fwd * arm.shoulder_offset.z;

    cam_tf.local.position = pivot - fwd * arm.current_arm_length;
    math::Mat3 rot_m{};
    rot_m.cols[0] = right;
    rot_m.cols[1] = up;
    rot_m.cols[2] = -fwd;
    cam_tf.local.rotation = math::Quat::from_mat3(rot_m).normalize();
    cam_tf.world_matrix = cam_tf.local.to_mat4();
    cam_tf.dirty = true;

    if (arm.sync_target_reference_yaw) {
        if (auto* target_cc = world.try_get<CharacterControllerComponent>(target)) {
            target_cc->reference_yaw_rad = arm.yaw_rad();
        }
    }
    return true;
}

void step_character_controller(
    TransformComponent& tf,
    CharacterControllerComponent& cc,
    AnimatorComponent* anim,
    const physics::PhysicsWorld& physics,
    f32 dt,
    ecs::Entity ignore_entity) {
    if (!cc.enabled || dt <= 0.0f) {
        return;
    }

    math::Vec2 in = cc.move_input;
    const f32 in_len_sq = math::length_sq(in);
    if (in_len_sq > 1.0f) {
        const f32 inv = 1.0f / std::sqrt(in_len_sq);
        in.x *= inv;
        in.y *= inv;
    }
    const f32 input_mag = std::min(1.0f, math::length(in));

    math::Vec3 move_dir = math::Vec3::zero();
    if (cc.camera_relative_movement) {
        const f32 sy = std::sin(cc.reference_yaw_rad);
        const f32 cy = std::cos(cc.reference_yaw_rad);
        const math::Vec3 cam_fwd{-sy, 0.0f, -cy};
        const math::Vec3 cam_right{cy, 0.0f, -sy};
        move_dir = cam_right * in.x + cam_fwd * in.y;
    } else {
        move_dir = {in.x, 0.0f, -in.y};
    }

    const f32 move_len_sq = math::length_sq(move_dir);
    if (move_len_sq > 1e-6f) {
        move_dir = move_dir * (1.0f / std::sqrt(move_len_sq));
    } else {
        move_dir = math::Vec3::zero();
    }

    const f32 target_speed = (cc.sprint_requested ? cc.run_speed : cc.walk_speed) * input_mag;
    const math::Vec2 desired_horiz{move_dir.x * target_speed, move_dir.z * target_speed};
    const math::Vec2 cur_horiz{cc.velocity.x, cc.velocity.z};
    const f32 rate = (input_mag > 1e-3f ? cc.acceleration : cc.deceleration) *
                     (cc.grounded ? 1.0f : cc.air_control);
    const math::Vec2 new_horiz = move_towards_vec2(cur_horiz, desired_horiz, std::max(rate, 0.0f) * dt);

    // 跳跃缓冲与土狼时间处理
    if (cc.jump_requested) {
        cc.jump_buffer_timer = cc.jump_buffer_sec;
        cc.jump_requested = false;
    } else {
        cc.jump_buffer_timer = std::max(0.0f, cc.jump_buffer_timer - dt);
    }

    if (cc.grounded) {
        cc.coyote_timer = cc.coyote_time_sec;
    } else {
        cc.coyote_timer = std::max(0.0f, cc.coyote_timer - dt);
    }

    bool jumped_this_step = false;
    if (cc.jump_buffer_timer > 0.0f && cc.coyote_timer > 0.0f) {
        cc.velocity.y = cc.jump_speed;
        cc.grounded = false;
        cc.coyote_timer = 0.0f;
        cc.jump_buffer_timer = 0.0f;
        jumped_this_step = true;
    }

    const math::Vec3 center_offset{0.0f, cc.capsule_center_offset_y(), 0.0f};
    const math::Vec3 capsule_center = tf.local.position + center_offset;
    const auto move_res = physics.move_capsule_character(
        capsule_center,
        cc.velocity,
        {new_horiz.x, 0.0f, new_horiz.y},
        cc.capsule_radius,
        cc.capsule_half_height,
        dt,
        cc.collision_layer_mask,
        cc.max_slope_cos,
        ignore_entity);

    tf.set_position(move_res.position - center_offset);
    cc.velocity = move_res.velocity;
    cc.grounded = move_res.grounded;
    cc.ground_normal = move_res.ground_normal;
    cc.collision_count = move_res.collision_count;
    cc.horizontal_speed = std::hypot(cc.velocity.x, cc.velocity.z);
    if (cc.grounded) {
        cc.air_time = 0.0f;
    } else {
        cc.air_time += dt;
    }

    // 有移动输入时平滑转向角色面向方向
    if (move_len_sq > 1e-4f) {
        const f32 target_yaw = std::atan2(move_dir.x, move_dir.z);
        const f32 delta = wrap_angle_rad(target_yaw - cc.facing_yaw_rad);
        const f32 max_step = std::max(cc.turn_speed_rad, 0.0f) * dt;
        if (std::abs(delta) <= max_step) {
            cc.facing_yaw_rad = target_yaw;
        } else {
            cc.facing_yaw_rad = wrap_angle_rad(cc.facing_yaw_rad + (delta > 0.0f ? max_step : -max_step));
        }
        tf.set_rotation(math::Quat::from_axis_angle(
            math::Vec3::up(),
            cc.facing_yaw_rad + math::to_radians(cc.model_yaw_offset_deg)));
    }

    // 同步动画状态机参数（若手动挂组件后尚未初始化状态机，自动懒初始化）
    if (cc.drive_animator && anim != nullptr && anim->asset != nullptr) {
        if (anim->state_machine.states.empty()) {
            apply_character_locomotion(*anim, cc);
        }
        auto& sm = anim->state_machine;
        sm.set_float("speed", cc.horizontal_speed);
        sm.set_bool("moving", cc.horizontal_speed >= cc.walk_threshold);
        sm.set_bool("running", cc.horizontal_speed >= cc.run_threshold);
        sm.set_bool("grounded", cc.grounded);
        sm.set_bool("falling", !cc.grounded && cc.velocity.y < -0.25f);
        if (jumped_this_step) {
            sm.fire_trigger("jump");
        }
        if (cc.attack_requested) {
            sm.fire_trigger("attack");
            cc.attack_requested = false;
        }
    }
}

void step_spring_arm_camera(
    ecs::World& world,
    const physics::PhysicsWorld& physics,
    ecs::Entity camera_entity,
    TransformComponent& cam_tf,
    SpringArmCameraComponent& arm,
    f32 dt) {
    if (!arm.enabled) {
        return;
    }

    // 解析并同步目标实体（支持 target_name 修改后自动切换重绑）
    const ecs::Entity target = resolve_spring_arm_target(world, arm);
    if (!target.is_valid()) {
        return;
    }

    const auto* target_tf = world.try_get<TransformComponent>(target);
    if (!target_tf) {
        return;
    }

    const math::Vec3 world_pos = target_tf->world_matrix.cols[3].xyz();
    const math::Vec3 target_pos = std::isfinite(world_pos.x) && std::isfinite(world_pos.y) && std::isfinite(world_pos.z)
                                      ? world_pos
                                      : target_tf->local.position;
    const math::Vec3 desired_pivot = target_pos + arm.target_offset;

    const f32 lo_arm = std::max(0.2f, std::min(arm.min_arm_length, arm.max_arm_length));
    const f32 hi_arm = std::max(lo_arm, arm.max_arm_length);
    const f32 target_arm_len = std::clamp(arm.arm_length, lo_arm, hi_arm);

    if (!arm.initialized || dt <= 0.0f) {
        arm.smoothed_pivot = desired_pivot;
        arm.current_arm_length = target_arm_len;
        arm.initialized = true;
    } else {
        const f32 alpha = 1.0f - std::exp(-std::max(arm.follow_stiffness, 0.0f) * dt);
        arm.smoothed_pivot = math::lerp(arm.smoothed_pivot, desired_pivot, alpha);
    }

    const f32 lo_pitch = std::min(arm.min_pitch_deg, arm.max_pitch_deg);
    const f32 hi_pitch = std::max(arm.min_pitch_deg, arm.max_pitch_deg);
    arm.pitch_deg = std::clamp(arm.pitch_deg, lo_pitch, hi_pitch);

    const math::Vec3 fwd = arm.forward();
    const math::Vec3 right = math::normalize_safe(math::cross(fwd, math::Vec3::up()), math::Vec3::right());
    const math::Vec3 up = math::normalize_safe(math::cross(right, fwd), math::Vec3::up());

    const math::Vec3 pivot = arm.smoothed_pivot +
                             right * arm.shoulder_offset.x +
                             up * arm.shoulder_offset.y +
                             fwd * arm.shoulder_offset.z;

    // 5 射线探针防穿墙检测（中心 + 上下左右偏移）
    const math::Vec3 ray_dir = -fwd;
    const f32 probe_spread = std::max(arm.probe_radius * 0.65f, 0.0f);
    const std::array<math::Vec3, 5> probe_offsets{{
        math::Vec3::zero(),
        right * probe_spread,
        -right * probe_spread,
        up * probe_spread,
        -up * probe_spread,
    }};

    const f32 max_ray_dist = target_arm_len + std::max(arm.probe_radius, 0.0f);
    bool hit_any = false;
    f32 min_dist = max_ray_dist;

    for (const auto& off : probe_offsets) {
        const math::Ray ray{pivot + off, ray_dir};
        const auto hits = physics.raycast_all(ray, max_ray_dist, arm.collision_layer_mask, false);
        for (const auto& h : hits) {
            if (h.entity == arm.target_entity || h.entity == camera_entity) {
                continue;
            }
            if (h.distance < min_dist) {
                min_dist = h.distance;
                hit_any = true;
            }
            break; // raycast_all 已按距离升序排列，取首个非自身障碍即可
        }
    }

    f32 desired_len = target_arm_len;
    if (hit_any) {
        arm.collision_hit = true;
        arm.hit_distance = min_dist;
        const f32 hard_min = std::min(0.35f, lo_arm);
        desired_len = std::clamp(min_dist - arm.probe_radius, hard_min, target_arm_len);
    } else {
        arm.collision_hit = false;
        arm.hit_distance = target_arm_len;
    }

    if (dt <= 0.0f) {
        arm.current_arm_length = desired_len;
    } else {
        const f32 speed = (desired_len < arm.current_arm_length) ? arm.retract_speed : arm.recover_speed;
        const f32 alpha = 1.0f - std::exp(-std::max(speed, 0.0f) * dt);
        arm.current_arm_length = math::lerp(arm.current_arm_length, desired_len, alpha);
    }

    cam_tf.local.position = pivot - fwd * arm.current_arm_length;
    math::Mat3 rot_m{};
    rot_m.cols[0] = right;
    rot_m.cols[1] = up;
    rot_m.cols[2] = -fwd;
    cam_tf.local.rotation = math::Quat::from_mat3(rot_m).normalize();
    cam_tf.world_matrix = cam_tf.local.to_mat4();
    cam_tf.dirty = true;

    if (arm.sync_target_reference_yaw) {
        if (auto* target_cc = world.try_get<CharacterControllerComponent>(arm.target_entity)) {
            target_cc->reference_yaw_rad = arm.yaw_rad();
        }
    }
}

} // namespace vx::engine
