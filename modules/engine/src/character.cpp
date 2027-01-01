module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.async;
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

f32 wrap_angle_deg_signed(f32 deg) noexcept {
    while (deg > 180.0f) deg -= 360.0f;
    while (deg <= -180.0f) deg += 360.0f;
    if (std::abs(deg + 180.0f) < 1e-4f) deg = 180.0f;
    return deg;
}

bool is_ascii_lower(char c) noexcept {
    return c >= 'a' && c <= 'z';
}

bool is_ascii_upper(char c) noexcept {
    return c >= 'A' && c <= 'Z';
}

bool is_ascii_digit(char c) noexcept {
    return c >= '0' && c <= '9';
}

bool is_ascii_alpha(char c) noexcept {
    return is_ascii_lower(c) || is_ascii_upper(c);
}

struct SymmetricSideInfo {
    char side{0}; // 'L' 或 'R'
    std::string stem{};
};

bool contains_any(std::string_view lower, std::span<const std::string_view> tokens) noexcept {
    for (const auto tok : tokens) {
        if (lower.find(tok) != std::string_view::npos) {
            return true;
        }
    }
    return false;
}

std::optional<SymmetricSideInfo> parse_symmetric_bone_side(std::string_view name) {
    if (name.size() < 2) {
        return std::nullopt;
    }
    const std::string lower = to_lower_ascii(name);
    static constexpr std::array<std::string_view, 15> kBodyKeywords{
        "shoulder", "arm", "hand", "foot", "leg", "thigh", "calf", "knee",
        "hip", "eye", "ear", "clavicle", "elbow", "wrist", "ankle",
    };
    if (!contains_any(lower, kBodyKeywords)) {
        return std::nullopt;
    }

    auto make_stem = [&](usize start, usize len) {
        std::string stem;
        stem.reserve(lower.size() - len + 1u);
        stem.append(lower.data(), start);
        stem.push_back('#');
        stem.append(lower.data() + start + len, lower.size() - start - len);
        return stem;
    };

    // 1. 单词级 left / right（兼容 LeftHand、hand_left、bone_RightFoot、myLeftHand）
    auto try_word = [&](std::string_view tok, char side) -> std::optional<SymmetricSideInfo> {
        usize pos = 0;
        while ((pos = lower.find(tok, pos)) != std::string::npos) {
            const usize end = pos + tok.size();
            const bool left_ok = (pos == 0) || !is_ascii_alpha(name[pos - 1u]) ||
                                 (is_ascii_upper(name[pos]) && pos + 1u < name.size() && is_ascii_lower(name[pos + 1u]));
            const bool right_ok = (end == name.size()) || !is_ascii_alpha(name[end]) || is_ascii_upper(name[end]);
            if (left_ok && right_ok) {
                return SymmetricSideInfo{side, make_stem(pos, tok.size())};
            }
            pos = end;
        }
        return std::nullopt;
    };
    if (auto s = try_word("left", 'L')) return s;
    if (auto s = try_word("right", 'R')) return s;

    // 2. 分隔符后缀 _l / _r、.l / .r、-l / -r、" l" / " r"
    if (lower.size() >= 3) {
        const char sep = lower[lower.size() - 2u];
        const char last = lower[lower.size() - 1u];
        if ((sep == '_' || sep == '.' || sep == '-' || sep == ' ') && (last == 'l' || last == 'r')) {
            return SymmetricSideInfo{last == 'l' ? 'L' : 'R', make_stem(lower.size() - 1u, 1u)};
        }
    }

    // 3. 驼峰单字母大写后缀（如 bone_HandL / bone_ShoulderR / bone_FootL）
    {
        const char prev = name[name.size() - 2u];
        const char last = name[name.size() - 1u];
        if ((is_ascii_lower(prev) || is_ascii_digit(prev)) && (last == 'L' || last == 'R')) {
            return SymmetricSideInfo{last, make_stem(lower.size() - 1u, 1u)};
        }
    }

    // 4. 中段标记 _l_ / _r_ 或 _l1_ / _r1_（如 bone_EXP_L1_Eye1 / bone_EXP_R1_Eye1）
    for (usize i = 0; i + 2u < lower.size(); ++i) {
        if (lower[i] != '_') continue;
        const char ch = lower[i + 1u];
        if (ch != 'l' && ch != 'r') continue;
        usize j = i + 2u;
        while (j < lower.size() && is_ascii_digit(lower[j])) {
            ++j;
        }
        if (j < lower.size() && lower[j] == '_') {
            return SymmetricSideInfo{ch == 'l' ? 'L' : 'R', make_stem(i + 1u, 1u)};
        }
    }

    return std::nullopt;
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
    return find_clip_index(asset, name);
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

bool skeletons_match(const Skeleton& a, const Skeleton& b) noexcept {
    if (a.joints.size() != b.joints.size()) return false;
    for (usize i = 0; i < a.joints.size(); ++i) {
        const auto& ja = a.joints[i];
        const auto& jb = b.joints[i];
        if (ja.name != jb.name || ja.parent_index != jb.parent_index) return false;
        if (math::length(ja.rest_local.position - jb.rest_local.position) > 1e-5f) return false;
        if (math::length(ja.rest_local.scale - jb.rest_local.scale) > 1e-5f) return false;
        const math::Quat qa = ja.rest_local.rotation.normalize();
        const math::Quat qb = jb.rest_local.rotation.normalize();
        const f32 dot = std::abs(qa.x * qb.x + qa.y * qb.y + qa.z * qb.z + qa.w * qb.w);
        if (dot < 1.0f - 1e-4f) return false;
    }
    return true;
}

} // namespace

static void append_base_clips(SkeletonAsset& asset);

static SkeletonAsset make_base_humanoid() {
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

    append_base_clips(asset);
    return asset;
}

// 20 槽位内部人形动画索引（前 13 个槽位与 make_base_humanoid 演示骨架一一对应，
// 后 7 个为小腿/脚踝/颈部/锁骨扩展槽位，供完整 glTF 人形骨架使用）
enum HumanoidSlot : u32 {
    kSlotRoot = 0,
    kSlotHips = 1,
    kSlotSpine = 2,
    kSlotChest = 3,
    kSlotHead = 4,
    kSlotLeftUpperArm = 5,
    kSlotLeftForeArm = 6,
    kSlotLeftHand = 7,
    kSlotRightUpperArm = 8,
    kSlotRightForeArm = 9,
    kSlotRightHand = 10,
    kSlotLeftUpperLeg = 11,
    kSlotRightUpperLeg = 12,
    kSlotLeftLowerLeg = 13,
    kSlotRightLowerLeg = 14,
    kSlotLeftFoot = 15,
    kSlotRightFoot = 16,
    kSlotNeck = 17,
    kSlotLeftClavicle = 18,
    kSlotRightClavicle = 19,
    kHumanoidSlotCount = 20,
};

static f32 wrap_unit_phase(f32 p) noexcept {
    p = std::fmod(p, 1.0f);
    if (p < 0.0f) p += 1.0f;
    return p;
}

static f32 periodic_gauss(f32 p, f32 center, f32 width) noexcept {
    f32 d = wrap_unit_phase(p) - wrap_unit_phase(center);
    if (d > 0.5f) d -= 1.0f;
    if (d < -0.5f) d += 1.0f;
    const f32 s = d / std::max(1e-4f, width);
    return std::exp(-0.5f * s * s);
}

static AnimationChannel make_rot_channel_vec(
    u32 joint_idx,
    const std::vector<f32>& times,
    const std::vector<math::Vec3>& euler_deg) {
    AnimationChannel ch{};
    ch.joint_index = joint_idx;
    ch.rot_times = times;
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

static AnimationChannel make_pos_channel_vec(
    u32 joint_idx,
    const std::vector<f32>& times,
    const std::vector<math::Vec3>& positions) {
    AnimationChannel ch{};
    ch.joint_index = joint_idx;
    ch.pos_times = times;
    ch.positions = positions;
    return ch;
}

static void trim_channels_for_skeleton(AnimationClip& clip, const SkeletonAsset& asset) {
    if (asset.skeleton.joints.empty()) {
        return;
    }
    const usize joint_count = asset.skeleton.joints.size();
    std::erase_if(clip.channels, [joint_count](const AnimationChannel& ch) {
        return static_cast<usize>(ch.joint_index) >= joint_count;
    });
}

static void append_base_clips(SkeletonAsset& asset) {
    // 坐标系约定（右手系 right, up, z；角色面向 forward = -z）：
    // - 绕 +right (+rx)：朝下四肢向前摆/前屈（大腿前迈、上臂前摆、手肘前屈），
    //   负值 (-rx) 向后摆/膝盖后屈；朝上躯干/头负值前倾、正值后仰；
    //   朝前脚正值背屈（勾脚尖）、负值跖屈（蹬地）。
    // - 绕 +up (+ry)：向左转（左肩/左胯向后、右肩/右胯向前）；负值向右转。
    // - 绕 +z (+rz)：朝下左臂负值向外展、右臂正值向外展；朝上骨盆/躯干正值向左倾。

    constexpr usize kHarmonicSamples = 17u; // 16 段平滑谐波周期，首尾严格闭合

    // 0: Stand（3.2s，16 段平滑呼吸待机，自然外展 9.5° 与微屈肘）
    {
        const f32 dur = 3.2f;
        AnimationClip clip{.name = "Stand", .duration = dur};
        std::vector<f32> ts(kHarmonicSamples);
        std::vector<math::Vec3> hips_pos(kHarmonicSamples);
        std::vector<math::Vec3> spine_r(kHarmonicSamples), chest_r(kHarmonicSamples);
        std::vector<math::Vec3> neck_r(kHarmonicSamples), head_r(kHarmonicSamples);
        std::vector<math::Vec3> clav_l(kHarmonicSamples), clav_r(kHarmonicSamples);
        std::vector<math::Vec3> ua_l(kHarmonicSamples), ua_r(kHarmonicSamples);
        std::vector<math::Vec3> fa_l(kHarmonicSamples), fa_r(kHarmonicSamples);

        for (usize s = 0; s < kHarmonicSamples; ++s) {
            const f32 p = (s == kHarmonicSamples - 1u) ? 0.0f : static_cast<f32>(s) / static_cast<f32>(kHarmonicSamples - 1u);
            const f32 u = math::kTwoPi * p;
            ts[s] = (s == kHarmonicSamples - 1u) ? dur : p * dur;
            hips_pos[s] = {0.004f * std::sin(u), 0.9245f - 0.0045f * std::cos(u), 0.0f};
            spine_r[s] = {-0.5f + 0.5f * std::cos(u), 0.0f, -0.4f * std::sin(u)};
            chest_r[s] = {-0.3f - 1.2f * std::cos(u), 0.0f, 0.4f * std::sin(u)};
            neck_r[s] = {0.6f + 0.5f * std::cos(u), 0.0f, 0.0f};
            head_r[s] = {0.4f + 0.6f * std::cos(u), 0.0f, 0.0f};
            clav_l[s] = {0.0f, 0.0f, 0.6f - 0.6f * std::cos(u)};
            clav_r[s] = {0.0f, 0.0f, -0.6f + 0.6f * std::cos(u)};
            const f32 arm_abduct = 10.5f + 1.0f * (0.5f - 0.5f * std::cos(u));
            const f32 arm_pitch = 2.0f - 0.8f * (0.5f - 0.5f * std::cos(u));
            ua_l[s] = {arm_pitch, -2.0f, -arm_abduct};
            ua_r[s] = {arm_pitch,  2.0f,  arm_abduct};
            const f32 elbow = 11.0f + 2.0f * (0.5f - 0.5f * std::cos(u));
            fa_l[s] = {elbow, 0.0f, 0.0f};
            fa_r[s] = {elbow, 0.0f, 0.0f};
        }
        clip.channels.push_back(make_pos_channel_vec(kSlotHips, ts, hips_pos));
        clip.channels.push_back(make_rot_channel_vec(kSlotSpine, ts, spine_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotChest, ts, chest_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotNeck, ts, neck_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotHead, ts, head_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftClavicle, ts, clav_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightClavicle, ts, clav_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftUpperArm, ts, ua_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightUpperArm, ts, ua_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftForeArm, ts, fa_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightForeArm, ts, fa_r));
        trim_channels_for_skeleton(clip, asset);
        asset.clips.push_back(std::move(clip));
    }

    // 1: Walk（1.05s，16 段生物力学谐波步态：重心横移与起伏、骨盆侧沉反扭转、
    //           双峰屈膝、脚跟-脚掌-脚尖滚动、锁骨牵引、滞后摆臂与滞后屈肘）
    {
        const f32 dur = 1.05f;
        AnimationClip clip{.name = "Walk", .duration = dur};
        std::vector<f32> ts(kHarmonicSamples);
        std::vector<math::Vec3> hips_pos(kHarmonicSamples), hips_r(kHarmonicSamples);
        std::vector<math::Vec3> spine_r(kHarmonicSamples), chest_r(kHarmonicSamples);
        std::vector<math::Vec3> neck_r(kHarmonicSamples), head_r(kHarmonicSamples);
        std::vector<math::Vec3> clav_l(kHarmonicSamples), clav_r(kHarmonicSamples);
        std::vector<math::Vec3> thigh_l(kHarmonicSamples), thigh_r(kHarmonicSamples);
        std::vector<math::Vec3> shin_l(kHarmonicSamples), shin_r(kHarmonicSamples);
        std::vector<math::Vec3> foot_l(kHarmonicSamples), foot_r(kHarmonicSamples);
        std::vector<math::Vec3> ua_l(kHarmonicSamples), ua_r(kHarmonicSamples);
        std::vector<math::Vec3> fa_l(kHarmonicSamples), fa_r(kHarmonicSamples);

        auto thigh_rx = [](f32 p) noexcept {
            const f32 u = math::kTwoPi * p;
            return 2.5f + 19.5f * std::cos(u) + 1.5f * std::sin(2.0f * u);
        };
        auto knee_rx = [](f32 p) noexcept {
            return -3.5f
                   - 10.0f * periodic_gauss(p, 0.12f, 0.09f)
                   - 50.0f * periodic_gauss(p, 0.71f, 0.13f);
        };
        auto foot_rx = [](f32 p) noexcept {
            return 9.0f * periodic_gauss(p, 0.00f, 0.10f)
                   - 17.0f * periodic_gauss(p, 0.50f, 0.13f)
                   + 4.0f * periodic_gauss(p, 0.82f, 0.10f);
        };

        for (usize s = 0; s < kHarmonicSamples; ++s) {
            const f32 p = (s == kHarmonicSamples - 1u) ? 0.0f : static_cast<f32>(s) / static_cast<f32>(kHarmonicSamples - 1u);
            const f32 pr = wrap_unit_phase(p + 0.5f);
            const f32 u = math::kTwoPi * p;
            const f32 u_arm = math::kTwoPi * wrap_unit_phase(p - 0.06f);
            const f32 u_fa = math::kTwoPi * wrap_unit_phase(p - 0.14f);
            ts[s] = (s == kHarmonicSamples - 1u) ? dur : p * dur;

            hips_pos[s] = {
                -0.022f * std::sin(u),
                0.918f - 0.016f * std::cos(2.0f * u - 0.4f),
                0.0f,
            };
            hips_r[s] = {1.0f * std::cos(2.0f * u), -6.0f * std::cos(u), -3.2f * std::sin(u)};
            spine_r[s] = {-1.8f + 0.6f * std::cos(2.0f * u), 2.8f * std::cos(u), 1.6f * std::sin(u)};
            chest_r[s] = {-1.5f + 0.5f * std::cos(2.0f * u), 5.2f * std::cos(u), 1.6f * std::sin(u)};
            neck_r[s] = {1.6f - 0.5f * std::cos(2.0f * u), -1.0f * std::cos(u), 0.0f};
            head_r[s] = {1.2f - 0.4f * std::cos(2.0f * u), -1.0f * std::cos(u), 0.0f};

            // 锁骨随同侧摆臂轻微前牵
            clav_l[s] = {0.0f, 2.2f * std::cos(u_arm), 0.0f};
            clav_r[s] = {0.0f, 2.2f * std::cos(u_arm), 0.0f};

            // 大腿沿中线微内收（左腿 +rz、右腿 -rz）
            thigh_l[s] = {thigh_rx(p), 0.0f,  2.5f};
            thigh_r[s] = {thigh_rx(pr), 0.0f, -2.5f};
            shin_l[s] = {knee_rx(p), 0.0f, 0.0f};
            shin_r[s] = {knee_rx(pr), 0.0f, 0.0f};
            foot_l[s] = {foot_rx(p), 0.0f, 0.0f};
            foot_r[s] = {foot_rx(pr), 0.0f, 0.0f};

            // 手臂相对腿部滞后 6% 相位，优雅外展 11.5°~13.0°，前摆带轻微自然内旋
            const f32 abd = 11.5f + 1.5f * std::abs(std::sin(u_arm));
            ua_l[s] = {0.5f - 15.5f * std::cos(u_arm), -1.5f - 1.25f * (0.5f - 0.5f * std::cos(u_arm)), -abd};
            ua_r[s] = {0.5f + 15.5f * std::cos(u_arm),  1.5f + 1.25f * (0.5f + 0.5f * std::cos(u_arm)),  abd};
            // 前臂相对上臂再滞后 8% 相位
            fa_l[s] = {17.0f - 9.0f * std::cos(u_fa), 0.0f, 0.0f};
            fa_r[s] = {17.0f + 9.0f * std::cos(u_fa), 0.0f, 0.0f};
        }

        clip.channels.push_back(make_pos_channel_vec(kSlotHips, ts, hips_pos));
        clip.channels.push_back(make_rot_channel_vec(kSlotHips, ts, hips_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotSpine, ts, spine_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotChest, ts, chest_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotNeck, ts, neck_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotHead, ts, head_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftClavicle, ts, clav_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightClavicle, ts, clav_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftUpperLeg, ts, thigh_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightUpperLeg, ts, thigh_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftLowerLeg, ts, shin_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightLowerLeg, ts, shin_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftFoot, ts, foot_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightFoot, ts, foot_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftUpperArm, ts, ua_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightUpperArm, ts, ua_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftForeArm, ts, fa_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightForeArm, ts, fa_r));
        clip.events.push_back({.time_sec = 0.10f * dur, .name = "footstep_l"});
        clip.events.push_back({.time_sec = 0.60f * dur, .name = "footstep_r"});
        trim_channels_for_skeleton(clip, asset);
        asset.clips.push_back(std::move(clip));
    }

    // 2: Run（0.64s，16 段平滑奔跑周期：前倾躯干、高折腿、弹性起伏、明显滞后曲臂摆动）
    {
        const f32 dur = 0.64f;
        AnimationClip clip{.name = "Run", .duration = dur};
        std::vector<f32> ts(kHarmonicSamples);
        std::vector<math::Vec3> hips_pos(kHarmonicSamples), hips_r(kHarmonicSamples);
        std::vector<math::Vec3> spine_r(kHarmonicSamples), chest_r(kHarmonicSamples);
        std::vector<math::Vec3> neck_r(kHarmonicSamples), head_r(kHarmonicSamples);
        std::vector<math::Vec3> clav_l(kHarmonicSamples), clav_r(kHarmonicSamples);
        std::vector<math::Vec3> thigh_l(kHarmonicSamples), thigh_r(kHarmonicSamples);
        std::vector<math::Vec3> shin_l(kHarmonicSamples), shin_r(kHarmonicSamples);
        std::vector<math::Vec3> foot_l(kHarmonicSamples), foot_r(kHarmonicSamples);
        std::vector<math::Vec3> ua_l(kHarmonicSamples), ua_r(kHarmonicSamples);
        std::vector<math::Vec3> fa_l(kHarmonicSamples), fa_r(kHarmonicSamples);

        auto run_knee_rx = [](f32 p) noexcept {
            return -10.0f
                   - 12.0f * periodic_gauss(p, 0.12f, 0.085f)
                   - 64.0f * periodic_gauss(p, 0.68f, 0.125f);
        };
        auto run_foot_rx = [](f32 p) noexcept {
            return 7.0f * periodic_gauss(p, 0.00f, 0.09f)
                   - 22.0f * periodic_gauss(p, 0.48f, 0.12f)
                   + 4.0f * periodic_gauss(p, 0.82f, 0.10f);
        };

        for (usize s = 0; s < kHarmonicSamples; ++s) {
            const f32 p = (s == kHarmonicSamples - 1u) ? 0.0f : static_cast<f32>(s) / static_cast<f32>(kHarmonicSamples - 1u);
            const f32 pr = wrap_unit_phase(p + 0.5f);
            const f32 u = math::kTwoPi * p;
            const f32 u_arm = math::kTwoPi * wrap_unit_phase(p - 0.05f);
            const f32 u_fa = math::kTwoPi * wrap_unit_phase(p - 0.11f);
            ts[s] = (s == kHarmonicSamples - 1u) ? dur : p * dur;

            hips_pos[s] = {
                -0.016f * std::sin(u),
                0.920f - 0.042f * std::cos(2.0f * u - 0.55f),
                0.0f,
            };
            hips_r[s] = {-1.5f + 1.5f * std::cos(2.0f * u), -8.0f * std::cos(u), -3.5f * std::sin(u)};
            spine_r[s] = {-8.0f + 1.5f * std::cos(2.0f * u), 4.0f * std::cos(u), 1.8f * std::sin(u)};
            chest_r[s] = {-5.0f + 1.0f * std::cos(2.0f * u), 8.5f * std::cos(u), 1.8f * std::sin(u)};
            neck_r[s] = {4.5f, -2.0f * std::cos(u), 0.0f};
            head_r[s] = {4.0f, -2.5f * std::cos(u), 0.0f};
            clav_l[s] = {0.0f, 3.5f * std::cos(u_arm), 0.0f};
            clav_r[s] = {0.0f, 3.5f * std::cos(u_arm), 0.0f};

            thigh_l[s] = {5.0f + 33.0f * std::cos(u), 0.0f,  2.5f};
            thigh_r[s] = {5.0f - 33.0f * std::cos(u), 0.0f, -2.5f};
            shin_l[s] = {run_knee_rx(p), 0.0f, 0.0f};
            shin_r[s] = {run_knee_rx(pr), 0.0f, 0.0f};
            foot_l[s] = {run_foot_rx(p), 0.0f, 0.0f};
            foot_r[s] = {run_foot_rx(pr), 0.0f, 0.0f};

            const f32 abd = 12.0f + 1.5f * std::abs(std::sin(u_arm));
            ua_l[s] = {1.0f - 35.0f * std::cos(u_arm), -2.5f - 1.5f * (0.5f - 0.5f * std::cos(u_arm)), -abd};
            ua_r[s] = {1.0f + 35.0f * std::cos(u_arm),  2.5f + 1.5f * (0.5f + 0.5f * std::cos(u_arm)),  abd};
            fa_l[s] = {66.0f - 10.0f * std::cos(u_fa), 0.0f, 0.0f};
            fa_r[s] = {66.0f + 10.0f * std::cos(u_fa), 0.0f, 0.0f};
        }

        clip.channels.push_back(make_pos_channel_vec(kSlotHips, ts, hips_pos));
        clip.channels.push_back(make_rot_channel_vec(kSlotHips, ts, hips_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotSpine, ts, spine_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotChest, ts, chest_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotNeck, ts, neck_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotHead, ts, head_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftClavicle, ts, clav_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightClavicle, ts, clav_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftUpperLeg, ts, thigh_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightUpperLeg, ts, thigh_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftLowerLeg, ts, shin_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightLowerLeg, ts, shin_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftFoot, ts, foot_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightFoot, ts, foot_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftUpperArm, ts, ua_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightUpperArm, ts, ua_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftForeArm, ts, fa_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightForeArm, ts, fa_r));
        clip.events.push_back({.time_sec = 0.10f * dur, .name = "footstep_l"});
        clip.events.push_back({.time_sec = 0.42f * dur, .name = "footstep_r"});
        trim_channels_for_skeleton(clip, asset);
        asset.clips.push_back(std::move(clip));
    }

    // 3: Jump（腾空姿态：双手向前上方舒展外展，前腿提膝、后腿略收）
    {
        AnimationClip clip{.name = "Jump", .duration = 0.8f};
        clip.channels.push_back(make_rot_channel(
            kSlotLeftUpperArm, {0.0f, 0.4f, 0.8f},
            {{85.0f, 0.0f, -24.0f}, {110.0f, 0.0f, -30.0f}, {85.0f, 0.0f, -24.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotRightUpperArm, {0.0f, 0.4f, 0.8f},
            {{85.0f, 0.0f, 24.0f}, {110.0f, 0.0f, 30.0f}, {85.0f, 0.0f, 24.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotLeftForeArm, {0.0f, 0.4f, 0.8f},
            {{28.0f, 0.0f, 0.0f}, {36.0f, 0.0f, 0.0f}, {28.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotRightForeArm, {0.0f, 0.4f, 0.8f},
            {{28.0f, 0.0f, 0.0f}, {36.0f, 0.0f, 0.0f}, {28.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotLeftUpperLeg, {0.0f, 0.4f, 0.8f},
            {{26.0f, 0.0f, 0.0f}, {36.0f, 0.0f, 0.0f}, {26.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotRightUpperLeg, {0.0f, 0.4f, 0.8f},
            {{-20.0f, 0.0f, 0.0f}, {-28.0f, 0.0f, 0.0f}, {-20.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotLeftLowerLeg, {0.0f, 0.4f, 0.8f},
            {{-34.0f, 0.0f, 0.0f}, {-46.0f, 0.0f, 0.0f}, {-34.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotRightLowerLeg, {0.0f, 0.4f, 0.8f},
            {{-20.0f, 0.0f, 0.0f}, {-28.0f, 0.0f, 0.0f}, {-20.0f, 0.0f, 0.0f}}));
        trim_channels_for_skeleton(clip, asset);
        asset.clips.push_back(std::move(clip));
    }

    // 4: Attack（右手大幅向前挥砍轨迹，右臂正 rz 外展、正 rx 上举前挥与屈肘）
    {
        AnimationClip clip{.name = "Attack", .duration = 0.55f};
        clip.channels.push_back(make_rot_channel(
            kSlotChest, {0.0f, 0.16f, 0.30f, 0.55f},
            {{0.0f, 0.0f, 0.0f}, {0.0f, -26.0f, 0.0f}, {-8.0f, 32.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotRightUpperArm, {0.0f, 0.16f, 0.30f, 0.55f},
            {{2.0f, 0.0f, 12.0f}, {130.0f, -20.0f, 24.0f}, {-38.0f, 35.0f, 14.0f}, {2.0f, 0.0f, 12.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotRightForeArm, {0.0f, 0.16f, 0.30f, 0.55f},
            {{12.0f, 0.0f, 0.0f}, {38.0f, 0.0f, 0.0f}, {16.0f, 0.0f, 0.0f}, {12.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotLeftUpperArm, {0.0f, 0.16f, 0.30f, 0.55f},
            {{2.0f, 0.0f, -12.0f}, {-18.0f, 0.0f, -18.0f}, {22.0f, 0.0f, -16.0f}, {2.0f, 0.0f, -12.0f}}));
        clip.events.push_back({.time_sec = 0.24f, .name = "weapon_swing"});
        trim_channels_for_skeleton(clip, asset);
        asset.clips.push_back(std::move(clip));
    }

    asset.default_clip_index = 0;
}

// 只改变髋部与四肢姿态，不移动根骨，水平位移由角色控制器负责。
// 程序化人形局部坐标系：Left=-X, Right=+X, Up=+Y, Forward=-Z；
// 右手定则下绕 +X 轴负角度使 +Y 躯干向前俯卧转向 -Z，绕 +X 轴正角度使头/上臂向前上方抬起。
static void append_swim_clips(SkeletonAsset& asset) {
    constexpr usize kSwimSamples = 17;

    // 1. Swim（俯卧前游：蛙泳对称抱水划臂 + 自由泳交替打水，抬头平视前方水面）
    {
        constexpr f32 dur = 1.15f;
        AnimationClip clip{.name = "Swim", .duration = dur};
        std::vector<f32> ts(kSwimSamples);
        std::vector<math::Vec3> hips_pos(kSwimSamples), hips_r(kSwimSamples);
        std::vector<math::Vec3> spine_r(kSwimSamples), chest_r(kSwimSamples);
        std::vector<math::Vec3> neck_r(kSwimSamples), head_r(kSwimSamples);
        std::vector<math::Vec3> ua_l(kSwimSamples), ua_r(kSwimSamples);
        std::vector<math::Vec3> fa_l(kSwimSamples), fa_r(kSwimSamples);
        std::vector<math::Vec3> th_l(kSwimSamples), th_r(kSwimSamples);
        std::vector<math::Vec3> sh_l(kSwimSamples), sh_r(kSwimSamples);
        std::vector<math::Vec3> ft_l(kSwimSamples), ft_r(kSwimSamples);

        for (usize s = 0; s < kSwimSamples; ++s) {
            const f32 p = (s == kSwimSamples - 1u) ? 0.0f : static_cast<f32>(s) / static_cast<f32>(kSwimSamples - 1u);
            const f32 u = math::kTwoPi * p;
            ts[s] = (s == kSwimSamples - 1u) ? dur : p * dur;

            const f32 su = std::sin(u);
            const f32 cu = std::cos(u);

            // 骨盆俯卧 -72°，略带自然呼吸起伏与滚肩
            hips_pos[s] = {0.0f, 0.78f + 0.025f * su, 0.0f};
            hips_r[s] = {-72.0f + 2.5f * su, 0.0f, 6.0f * su};

            // 脊柱+胸+颈+头合计抬头 +70°，抵消 -72° 俯趴，双眼自然平视前方水面
            spine_r[s] = {8.0f, 0.0f, -2.5f * su};
            chest_r[s] = {10.0f, 0.0f, -3.5f * su};
            neck_r[s] = {22.0f, 0.0f, 0.0f};
            head_r[s] = {30.0f - 3.0f * su, 0.0f, 0.0f};

            // 蛙泳对称划臂：前伸超过头顶 (rx=+155°) -> 向两侧抱水划回 (rx=+48°)，外展避免穿胸
            const f32 sweep = 0.5f - 0.5f * cu; // 0=前伸, 1=划回最宽
            const f32 arm_rx = math::lerp(155.0f, 48.0f, sweep);
            const f32 arm_abd = math::lerp(16.0f, 68.0f, sweep);
            const f32 elbow_bend = math::lerp(16.0f, 58.0f, sweep);
            ua_l[s] = {arm_rx, 0.0f, -arm_abd};
            ua_r[s] = {arm_rx, 0.0f,  arm_abd};
            fa_l[s] = {elbow_bend, 0.0f, 0.0f};
            fa_r[s] = {elbow_bend, 0.0f, 0.0f};

            // 自由泳交替打水
            th_l[s] = {-6.0f + 16.0f * cu, 0.0f, -6.0f};
            th_r[s] = {-6.0f - 16.0f * cu, 0.0f,  6.0f};
            sh_l[s] = {-18.0f - 14.0f * su, 0.0f, 0.0f};
            sh_r[s] = {-18.0f + 14.0f * su, 0.0f, 0.0f};
            ft_l[s] = {-28.0f, 0.0f, 0.0f};
            ft_r[s] = {-28.0f, 0.0f, 0.0f};
        }

        clip.channels.push_back(make_pos_channel_vec(kSlotHips, ts, hips_pos));
        clip.channels.push_back(make_rot_channel_vec(kSlotHips, ts, hips_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotSpine, ts, spine_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotChest, ts, chest_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotNeck, ts, neck_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotHead, ts, head_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftUpperArm, ts, ua_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightUpperArm, ts, ua_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftForeArm, ts, fa_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightForeArm, ts, fa_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftUpperLeg, ts, th_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightUpperLeg, ts, th_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftLowerLeg, ts, sh_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightLowerLeg, ts, sh_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftFoot, ts, ft_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightFoot, ts, ft_r));
        trim_channels_for_skeleton(clip, asset);
        asset.clips.push_back(std::move(clip));
    }

    // 2. SwimIdle（水中直立踩水：微前倾浮水，双手胸前两侧柔和拨水，双腿交替慢踩水）
    {
        constexpr f32 dur = 1.60f;
        AnimationClip clip{.name = "SwimIdle", .duration = dur};
        std::vector<f32> ts(kSwimSamples);
        std::vector<math::Vec3> hips_pos(kSwimSamples), hips_r(kSwimSamples);
        std::vector<math::Vec3> spine_r(kSwimSamples), neck_r(kSwimSamples), head_r(kSwimSamples);
        std::vector<math::Vec3> ua_l(kSwimSamples), ua_r(kSwimSamples);
        std::vector<math::Vec3> fa_l(kSwimSamples), fa_r(kSwimSamples);
        std::vector<math::Vec3> th_l(kSwimSamples), th_r(kSwimSamples);
        std::vector<math::Vec3> sh_l(kSwimSamples), sh_r(kSwimSamples);
        std::vector<math::Vec3> ft_l(kSwimSamples), ft_r(kSwimSamples);

        for (usize s = 0; s < kSwimSamples; ++s) {
            const f32 p = (s == kSwimSamples - 1u) ? 0.0f : static_cast<f32>(s) / static_cast<f32>(kSwimSamples - 1u);
            const f32 u = math::kTwoPi * p;
            ts[s] = (s == kSwimSamples - 1u) ? dur : p * dur;

            const f32 su = std::sin(u);
            const f32 cu = std::cos(u);

            hips_pos[s] = {0.0f, 0.62f + 0.035f * su, 0.0f};
            hips_r[s] = {-14.0f + 2.0f * cu, 0.0f, 0.0f};
            spine_r[s] = {4.0f, 0.0f, 0.0f};
            neck_r[s] = {5.0f, 0.0f, 0.0f};
            head_r[s] = {6.0f, 0.0f, 0.0f};

            ua_l[s] = {32.0f + 16.0f * su, 0.0f, -(38.0f + 14.0f * cu)};
            ua_r[s] = {32.0f + 16.0f * su, 0.0f,  (38.0f + 14.0f * cu)};
            fa_l[s] = {48.0f + 14.0f * cu, 0.0f, 0.0f};
            fa_r[s] = {48.0f + 14.0f * cu, 0.0f, 0.0f};

            th_l[s] = {16.0f + 16.0f * su, 0.0f, -7.0f};
            th_r[s] = {16.0f - 16.0f * su, 0.0f,  7.0f};
            sh_l[s] = {-34.0f - 16.0f * cu, 0.0f, 0.0f};
            sh_r[s] = {-34.0f + 16.0f * cu, 0.0f, 0.0f};
            ft_l[s] = {-18.0f, 0.0f, 0.0f};
            ft_r[s] = {-18.0f, 0.0f, 0.0f};
        }

        clip.channels.push_back(make_pos_channel_vec(kSlotHips, ts, hips_pos));
        clip.channels.push_back(make_rot_channel_vec(kSlotHips, ts, hips_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotSpine, ts, spine_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotNeck, ts, neck_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotHead, ts, head_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftUpperArm, ts, ua_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightUpperArm, ts, ua_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftForeArm, ts, fa_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightForeArm, ts, fa_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftUpperLeg, ts, th_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightUpperLeg, ts, th_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftLowerLeg, ts, sh_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightLowerLeg, ts, sh_r));
        clip.channels.push_back(make_rot_channel_vec(kSlotLeftFoot, ts, ft_l));
        clip.channels.push_back(make_rot_channel_vec(kSlotRightFoot, ts, ft_r));
        trim_channels_for_skeleton(clip, asset);
        asset.clips.push_back(std::move(clip));
    }
}

SkeletonAsset make_demo_skinned_humanoid() {
    auto asset = make_base_humanoid();
    append_swim_clips(asset);
    return asset;
}

namespace {

// 人形 20 槽位映射与辅助眼球骨骼索引
struct HumanoidRig {
    std::array<usize, kHumanoidSlotCount> map{};
    usize left_eye{0};
    usize right_eye{0};
    usize count{0};

    bool has(usize slot) const noexcept { return slot < kHumanoidSlotCount && map[slot] < count; }
    bool is_core_valid() const noexcept {
        for (auto i : {kSlotHips, kSlotSpine, kSlotLeftUpperArm, kSlotRightUpperArm, kSlotLeftUpperLeg, kSlotRightUpperLeg}) {
            if (map[i] >= count) return false;
        }
        return true;
    }
};

constexpr std::array<HumanoidBoneSlotInfo, 21> kHumanoidSlotInfos{{
    {"Hips", "骨盆", true},
    {"Spine", "脊柱", true},
    {"Chest", "胸腔", false},
    {"Neck", "颈部", false},
    {"Head", "头部", false},
    {"LeftClavicle", "左锁骨", false},
    {"LeftUpperArm", "左上臂", true},
    {"LeftForeArm", "左前臂", false},
    {"LeftHand", "左手", false},
    {"RightClavicle", "右锁骨", false},
    {"RightUpperArm", "右上臂", true},
    {"RightForeArm", "右前臂", false},
    {"RightHand", "右手", false},
    {"LeftUpperLeg", "左大腿", true},
    {"LeftLowerLeg", "左小腿", false},
    {"LeftFoot", "左脚", false},
    {"RightUpperLeg", "右大腿", true},
    {"RightLowerLeg", "右小腿", false},
    {"RightFoot", "右脚", false},
    {"LeftEye", "左眼", false},
    {"RightEye", "右眼", false},
}};

usize find_joint_index_by_name(const Skeleton& skeleton, std::string_view name) noexcept {
    const usize n = skeleton.joints.size();
    if (name.empty()) return n;
    for (usize i = 0; i < n; ++i) {
        if (skeleton.joints[i].name == name) return i;
    }
    for (usize i = 0; i < n; ++i) {
        if (equals_ignore_case_ascii(skeleton.joints[i].name, name)) return i;
    }
    return n;
}

usize* rig_slot_ptr(HumanoidRig& rig, std::string_view key) noexcept {
    if (key == "Hips") return &rig.map[kSlotHips];
    if (key == "Spine") return &rig.map[kSlotSpine];
    if (key == "Chest") return &rig.map[kSlotChest];
    if (key == "Neck") return &rig.map[kSlotNeck];
    if (key == "Head") return &rig.map[kSlotHead];
    if (key == "LeftClavicle") return &rig.map[kSlotLeftClavicle];
    if (key == "LeftUpperArm") return &rig.map[kSlotLeftUpperArm];
    if (key == "LeftForeArm") return &rig.map[kSlotLeftForeArm];
    if (key == "LeftHand") return &rig.map[kSlotLeftHand];
    if (key == "RightClavicle") return &rig.map[kSlotRightClavicle];
    if (key == "RightUpperArm") return &rig.map[kSlotRightUpperArm];
    if (key == "RightForeArm") return &rig.map[kSlotRightForeArm];
    if (key == "RightHand") return &rig.map[kSlotRightHand];
    if (key == "LeftUpperLeg") return &rig.map[kSlotLeftUpperLeg];
    if (key == "LeftLowerLeg") return &rig.map[kSlotLeftLowerLeg];
    if (key == "LeftFoot") return &rig.map[kSlotLeftFoot];
    if (key == "RightUpperLeg") return &rig.map[kSlotRightUpperLeg];
    if (key == "RightLowerLeg") return &rig.map[kSlotRightLowerLeg];
    if (key == "RightFoot") return &rig.map[kSlotRightFoot];
    if (key == "LeftEye") return &rig.left_eye;
    if (key == "RightEye") return &rig.right_eye;
    return nullptr;
}

const usize* rig_slot_ptr(const HumanoidRig& rig, std::string_view key) noexcept {
    return rig_slot_ptr(const_cast<HumanoidRig&>(rig), key);
}

HumanoidRig resolve_humanoid_rig(
    const Skeleton& skeleton,
    const std::unordered_map<std::string, std::string>* overrides = nullptr) {
    const auto& joints = skeleton.joints;
    const usize n = joints.size();
    HumanoidRig rig{};
    rig.count = n;
    rig.map.fill(n);
    rig.left_eye = n;
    rig.right_eye = n;
    if (n < 6 || n > kMaxSkinJoints) return rig;

    // 只接受完整别名，避免把辅助骨、扭转骨或小腿当成大腿。
    std::unordered_map<std::string, usize> names;
    for (usize i = 0; i < n; ++i) {
        auto name = to_lower_ascii(joints[i].name);
        if (const auto pos = name.find_last_of(':'); pos != std::string::npos) {
            name.erase(0, pos + 1u);
        }
        std::erase_if(name, [](char c) { return c == '_' || c == '.' || c == '-' || c == ' '; });
        for (std::string_view prefix : {"mixamorig", "bip001", "bip01", "jbip", "def"}) {
            if (name.starts_with(prefix)) name.erase(0, prefix.size());
        }
        if (!names.emplace(name, i).second) names[name] = n;
    }
    auto find = [&](std::initializer_list<const char*> aliases) {
        for (auto alias : aliases) {
            if (auto it = names.find(alias); it != names.end()) return it->second;
        }
        return n;
    };
    auto find_excluding = [&](std::initializer_list<const char*> aliases, usize excluded) {
        for (auto alias : aliases) {
            if (auto it = names.find(alias); it != names.end() && it->second != excluded) {
                return it->second;
            }
        }
        return n;
    };
    auto is_ancestor = [&](usize anc, usize node) -> bool {
        if (anc >= n || node >= n) return false;
        i32 cur = joints[node].parent_index;
        u32 guard = 0;
        while (cur >= 0 && static_cast<usize>(cur) < n && guard++ < n) {
            if (static_cast<usize>(cur) == anc) return true;
            cur = joints[static_cast<usize>(cur)].parent_index;
        }
        return false;
    };

    const usize spine_id = find({"spine","spine01","cspine"});
    // 若同时存在 hip 与叶节点 pelvis，优先选择作为 spine 祖先的髋部骨骼。
    usize hips_id = n;
    for (auto alias : {"hips","hip","pelvis","cpelvis"}) {
        const usize cand = find({alias});
        if (cand == n) continue;
        if (hips_id == n) hips_id = cand;
        if (spine_id != n && is_ancestor(cand, spine_id)) {
            hips_id = cand;
            break;
        }
    }
    const usize left_thigh_id = find({"leftupleg","leftupperleg","thighl","lthigh","lupperleg","leftleg"});
    const usize right_thigh_id = find({"rightupleg","rightupperleg","thighr","rthigh","rupperleg","rightleg"});
    const usize left_lower_leg_id = find_excluding(
        {"leftlowerleg","leftshin","leftcalf","shinl","lowerlegl","calfl","lshin","llowerleg","lcalf","leftleg","lleg","legl"},
        left_thigh_id);
    const usize right_lower_leg_id = find_excluding(
        {"rightlowerleg","rightshin","rightcalf","shinr","lowerlegr","calfr","rshin","rlowerleg","rcalf","rightleg","rleg","legr"},
        right_thigh_id);
    const usize left_hand_id = find({"lefthand","handl","lhand"});
    const usize right_hand_id = find({"righthand","handr","rhand"});
    const usize left_clavicle_id = find({"claviclel","lclavicle","leftshoulder","shoulderl","lshoulder"});
    const usize right_clavicle_id = find({"clavicler","rclavicle","rightshoulder","shoulderr","rshoulder"});

    rig.map = {
        n, hips_id, spine_id,
        find({"chest","upperchest","spine2","spine02","cchest"}),
        find({"head","chead"}),
        find({"leftupperarm","leftarm","upperarml","lupperarm","larm"}),
        find({"leftforearm","leftlowerarm","forearml","lowerarml","lforearm","llowerarm"}),
        left_hand_id,
        find({"rightupperarm","rightarm","upperarmr","rupperarm","rarm"}),
        find({"rightforearm","rightlowerarm","forearmr","lowerarmr","rforearm","rlowerarm"}),
        right_hand_id,
        left_thigh_id,
        right_thigh_id,
        left_lower_leg_id,
        right_lower_leg_id,
        find({"leftfoot","footl","lfoot","leftankle","anklel"}),
        find({"rightfoot","footr","rfoot","rightankle","ankler"}),
        find({"neck","cneck"}),
        left_clavicle_id,
        right_clavicle_id,
    };
    rig.left_eye = find({"eyel","lefteye","leye"});
    rig.right_eye = find({"eyer","righteye","reye"});
    if (overrides && !overrides->empty()) {
        for (const auto& info : kHumanoidSlotInfos) {
            const auto it = overrides->find(std::string{info.key});
            if (it == overrides->end() || it->second.empty()) continue;
            const usize idx = find_joint_index_by_name(skeleton, it->second);
            if (idx < n) {
                if (usize* slot = rig_slot_ptr(rig, info.key)) {
                    *slot = idx;
                }
            }
        }
    }
    return rig;
}

// 修复 DAZ/Rigify 风格 arm_parent 直接挂在 hip/root 下导致胸腔旋转时手臂脱节的问题
bool reparent_detached_arms(
    Skeleton& skeleton,
    const HumanoidRig& rig,
    std::array<math::Mat4, kMaxSkinJoints>& global) {
    auto& joints = skeleton.joints;
    const usize n = joints.size();
    auto is_ancestor = [&](usize anc, usize node) -> bool {
        if (anc >= n || node >= n) return false;
        i32 cur = joints[node].parent_index;
        u32 guard = 0;
        while (cur >= 0 && static_cast<usize>(cur) < n && guard++ < n) {
            if (static_cast<usize>(cur) == anc) return true;
            cur = joints[static_cast<usize>(cur)].parent_index;
        }
        return false;
    };
    bool reparented = false;
    const usize hips_id = rig.map[kSlotHips];
    const usize spine_id = rig.map[kSlotSpine];
    const usize chest_id = rig.map[kSlotChest];
    const usize left_thigh_id = rig.map[kSlotLeftUpperLeg];
    const usize right_thigh_id = rig.map[kSlotRightUpperLeg];
    auto try_reparent_arm = [&](usize ua_id, usize other_ua_id, usize clavicle_id) {
        if ((chest_id != n && is_ancestor(chest_id, ua_id)) || is_ancestor(spine_id, ua_id)) {
            return;
        }
        usize new_parent = n;
        if (clavicle_id != n &&
            ((chest_id != n && is_ancestor(chest_id, clavicle_id)) || is_ancestor(spine_id, clavicle_id))) {
            new_parent = clavicle_id;
        } else if (chest_id != n) {
            new_parent = chest_id;
        } else {
            new_parent = spine_id;
        }
        if (new_parent == n) return;
        usize arm_root = ua_id;
        u32 guard = 0;
        while (guard++ < n) {
            const i32 p = joints[arm_root].parent_index;
            if (p < 0 || static_cast<usize>(p) >= n) break;
            const usize pu = static_cast<usize>(p);
            if (pu == hips_id || pu == new_parent || pu == spine_id ||
                (chest_id != n && pu == chest_id) ||
                is_ancestor(pu, spine_id) ||
                (chest_id != n && is_ancestor(pu, chest_id)) ||
                is_ancestor(pu, left_thigh_id) ||
                is_ancestor(pu, right_thigh_id) ||
                pu == other_ua_id ||
                is_ancestor(pu, other_ua_id)) {
                break;
            }
            arm_root = pu;
        }
        if (arm_root == new_parent || is_ancestor(arm_root, new_parent)) return;
        const i32 old_p = joints[arm_root].parent_index;
        const math::Mat4 g_old_parent =
            (old_p >= 0 && static_cast<usize>(old_p) < n) ? global[static_cast<usize>(old_p)] : math::Mat4::identity();
        if (auto inv = global[new_parent].inverse()) {
            joints[arm_root].parent_index = static_cast<i32>(new_parent);
            joints[arm_root].pre_transform = (*inv) * g_old_parent * joints[arm_root].pre_transform;
            reparented = true;
        }
    };
    try_reparent_arm(rig.map[kSlotLeftUpperArm], rig.map[kSlotRightUpperArm], rig.map[kSlotLeftClavicle]);
    try_reparent_arm(rig.map[kSlotRightUpperArm], rig.map[kSlotLeftUpperArm], rig.map[kSlotRightClavicle]);
    return reparented;
}

math::Quat mat4_rot_to_quat(const math::Mat4& m) noexcept {
    const math::Vec3 c0 = math::normalize_safe(m.cols[0].xyz(), math::Vec3::right());
    const math::Vec3 c1 = math::normalize_safe(m.cols[1].xyz(), math::Vec3::up());
    const math::Vec3 c2 = math::normalize_safe(m.cols[2].xyz(), math::Vec3{0.0f, 0.0f, 1.0f});
    const f32 m00 = c0.x, m10 = c0.y, m20 = c0.z;
    const f32 m01 = c1.x, m11 = c1.y, m21 = c1.z;
    const f32 m02 = c2.x, m12 = c2.y, m22 = c2.z;
    const f32 trace = m00 + m11 + m22;
    math::Quat q{};
    if (trace > 0.0f) {
        const f32 s = std::sqrt(trace + 1.0f) * 2.0f;
        q.w = 0.25f * s;
        q.x = (m21 - m12) / s;
        q.y = (m02 - m20) / s;
        q.z = (m10 - m01) / s;
    } else if (m00 > m11 && m00 > m22) {
        const f32 s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
        q.w = (m21 - m12) / s;
        q.x = 0.25f * s;
        q.y = (m01 + m10) / s;
        q.z = (m02 + m20) / s;
    } else if (m11 > m22) {
        const f32 s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
        q.w = (m02 - m20) / s;
        q.x = (m01 + m10) / s;
        q.y = 0.25f * s;
        q.z = (m12 + m21) / s;
    } else {
        const f32 s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
        q.w = (m10 - m01) / s;
        q.x = (m02 + m20) / s;
        q.y = (m12 + m21) / s;
        q.z = 0.25f * s;
    }
    return q.normalize();
}

math::Quat shortest_arc_quat(math::Vec3 from, math::Vec3 to) noexcept {
    const math::Vec3 f = math::normalize_safe(from, math::Vec3::down());
    const math::Vec3 t = math::normalize_safe(to, math::Vec3::down());
    const f32 d = std::clamp(math::dot(f, t), -1.0f, 1.0f);
    const math::Vec3 axis = math::cross(f, t);
    if (math::length_sq(axis) < 1e-8f) {
        if (d < 0.0f) {
            const math::Vec3 ortho = (std::abs(f.x) < 0.9f) ? math::Vec3::right() : math::Vec3::forward();
            return math::Quat::from_axis_angle(math::normalize_safe(math::cross(f, ortho), math::Vec3::up()), math::kPi);
        }
        return math::Quat::identity();
    }
    return math::Quat{axis.x, axis.y, axis.z, 1.0f + d}.normalize();
}

bool is_descendant_of(const Skeleton& skeleton, usize root, usize node) noexcept {
    const usize n = skeleton.joints.size();
    if (node >= n || root >= n) return false;
    i32 cur = skeleton.joints[node].parent_index;
    u32 guard = 0;
    while (cur >= 0 && static_cast<usize>(cur) < n && guard++ < n) {
        if (static_cast<usize>(cur) == root) return true;
        cur = skeleton.joints[static_cast<usize>(cur)].parent_index;
    }
    return false;
}

void apply_subtree_world_delta(AnimatorComponent& anim, usize root_joint, const math::Mat4& delta) {
    if (!anim.asset) return;
    const auto& sk = anim.asset->skeleton;
    const usize n = std::min(sk.joints.size(), kMaxSkinJoints);
    if (root_joint >= n) return;
    anim.global_bone_poses[root_joint] = delta * anim.global_bone_poses[root_joint];
    anim.bone_palette[root_joint] = anim.global_bone_poses[root_joint] * sk.joints[root_joint].inverse_bind_matrix;
    for (usize i = 0; i < n; ++i) {
        if (i == root_joint) continue;
        if (is_descendant_of(sk, root_joint, i)) {
            anim.global_bone_poses[i] = delta * anim.global_bone_poses[i];
            anim.bone_palette[i] = anim.global_bone_poses[i] * sk.joints[i].inverse_bind_matrix;
        }
    }
}

void apply_subtree_rotation_at(AnimatorComponent& anim, usize root_joint, const math::Quat& rot) {
    if (!anim.asset || root_joint >= anim.asset->skeleton.joints.size()) return;
    const math::Vec3 pivot = anim.global_bone_poses[root_joint].cols[3].xyz();
    const math::Mat4 delta = math::Mat4::translation(pivot) * rot.to_mat4() * math::Mat4::translation(-pivot);
    apply_subtree_world_delta(anim, root_joint, delta);
}

} // namespace

bool bind_default_humanoid_clips(SkeletonAsset& asset) {
    auto& joints = asset.skeleton.joints;
    const usize n = joints.size();
    if (!asset.clips.empty() || n < 6 || n > kMaxSkinJoints) return false;

    const HumanoidRig rig = resolve_humanoid_rig(asset.skeleton);
    if (!rig.is_core_valid()) return false;
    const auto& map = rig.map;
    const usize left_hand_id = map[kSlotLeftHand];
    const usize right_hand_id = map[kSlotRightHand];

    std::array<math::Mat4, kMaxSkinJoints> palette{}, global{};
    evaluate_animation_ex(asset.skeleton, {}, 0, palette, &global);

    if (reparent_detached_arms(asset.skeleton, rig, global)) {
        evaluate_animation_ex(asset.skeleton, {}, 0, palette, &global);
    }

    auto pos = [&](usize i) { return global[map[i]].cols[3].xyz(); };
    const auto up = math::Vec3::up();
    const auto right = math::normalize_safe(
        (pos(kSlotRightUpperLeg) - pos(kSlotLeftUpperLeg)) * math::Vec3{1, 0, 1}, math::Vec3::right());
    const auto z = math::cross(right, up);
    const f32 size = math::length((pos(kSlotLeftUpperArm) + pos(kSlotRightUpperArm)) * 0.5f - pos(kSlotHips)) / 0.62f;

    // 预计算左右上臂从静息姿态垂落到 -up 的模型空间最短弧旋转，以及静息前臂预弯角
    std::array<math::Quat, 2> lower_worlds{math::Quat::identity(), math::Quat::identity()};
    std::array<f32, 2> rest_elbow_bend{0.0f, 0.0f};
    const std::array<usize, 2> ua_slots{kSlotLeftUpperArm, kSlotRightUpperArm};
    const std::array<usize, 2> fa_slots{kSlotLeftForeArm, kSlotRightForeArm};
    const std::array<usize, 2> hand_ids{left_hand_id, right_hand_id};
    for (usize side = 0; side < 2; ++side) {
        if (map[fa_slots[side]] == n) continue;
        const auto arm = math::normalize_safe(pos(fa_slots[side]) - pos(ua_slots[side]), -up);
        const f32 dot_down = std::clamp(math::dot(arm, -up), -1.0f, 1.0f);
        const auto arc_axis = math::cross(arm, -up);
        if (math::length_sq(arc_axis) < 1e-6f) {
            lower_worlds[side] = (dot_down < 0.0f)
                ? math::Quat::from_axis_angle(z, math::kPi)
                : math::Quat::identity();
        } else {
            lower_worlds[side] = math::Quat{arc_axis.x, arc_axis.y, arc_axis.z, 1.0f + dot_down}.normalize();
        }
        if (hand_ids[side] != n) {
            const auto fa_dir = math::normalize_safe(
                global[hand_ids[side]].cols[3].xyz() - pos(fa_slots[side]), -up);
            const auto fa_d = lower_worlds[side].rotate(fa_dir);
            const f32 fwd_comp = math::dot(fa_d, -z);
            const f32 down_comp = math::dot(fa_d, -up);
            if (down_comp > 1e-4f || fwd_comp > 1e-4f) {
                rest_elbow_bend[side] = std::clamp(
                    std::atan2(fwd_comp, down_comp), 0.0f, math::to_radians(30.0f));
            }
        }
    }

    SkeletonAsset source{};
    append_base_clips(source);
    append_swim_clips(source);
    for (auto& clip : source.clips) {
        std::erase_if(clip.channels, [&](const auto& ch) { return map.at(ch.joint_index) == n; });
        for (auto& ch : clip.channels) {
            const auto slot = ch.joint_index;
            const usize id = map[slot];
            ch.joint_index = static_cast<u32>(id);
            const auto& rest = joints[id].rest_local;
            const auto& basis = global[id].cols;
            // 将模型空间的动作轴转换到目标关节静息坐标系，保留原有骨骼朝向。
            auto local = [&](math::Vec3 v) {
                auto project = [&](usize k) {
                    return math::dot(math::normalize_safe(basis[k].xyz(), math::Vec3::zero()), v);
                };
                return math::Vec3{project(0), project(1), project(2)};
            };
            for (auto& p : ch.positions) {
                const auto delta = local((right * p.x + up * (p.y - 0.92f) + z * p.z) * size);
                auto offset = [&](usize k) {
                    return rest.scale[k] / std::max(1e-6f, math::length(basis[k].xyz()));
                };
                p = rest.position + rest.rotation.rotate(delta * math::Vec3{offset(0), offset(1), offset(2)});
            }
            if ((slot == kSlotLeftUpperArm || slot == kSlotRightUpperArm) && map[slot + 1u] != n) {
                const usize side = (slot == kSlotLeftUpperArm) ? 0u : 1u;
                const auto lw = lower_worlds[side];
                const auto axis_l = local({lw.x, lw.y, lw.z});
                const auto lower = math::Quat{axis_l.x, axis_l.y, axis_l.z, lw.w}.normalize();
                for (auto& q : ch.rotations) {
                    const auto axis = local(right * q.x + up * q.y + z * q.z);
                    q = (rest.rotation * math::Quat{axis.x, axis.y, axis.z, q.w} * lower).normalize();
                }
            } else if (slot == kSlotLeftForeArm || slot == kSlotRightForeArm) {
                const usize side = (slot == kSlotLeftForeArm) ? 0u : 1u;
                const auto lw_inv = lower_worlds[side].conjugate();
                const f32 bend = rest_elbow_bend[side];
                for (auto& q : ch.rotations) {
                    math::Quat q_adj = q;
                    if (bend > 1e-4f) {
                        if (std::abs(q_adj.y) < 1e-4f && std::abs(q_adj.z) < 1e-4f) {
                            const f32 ang = 2.0f * std::atan2(q_adj.x, q_adj.w);
                            q_adj = math::Quat::from_axis_angle({1.0f, 0.0f, 0.0f}, ang - bend);
                        } else {
                            q_adj = (q_adj * math::Quat::from_axis_angle({1.0f, 0.0f, 0.0f}, -bend)).normalize();
                        }
                    }
                    // 将垂落参考系的屈肘轴逆转回静息模型空间，消除 T-Pose / A-Pose 肘轴偏斜。
                    const auto u_world = lw_inv.rotate(right * q_adj.x + up * q_adj.y + z * q_adj.z);
                    const auto axis = local(u_world);
                    q = (rest.rotation * math::Quat{axis.x, axis.y, axis.z, q_adj.w}).normalize();
                }
            } else {
                for (auto& q : ch.rotations) {
                    const auto axis = local(right * q.x + up * q.y + z * q.z);
                    q = (rest.rotation * math::Quat{axis.x, axis.y, axis.z, q.w}).normalize();
                }
            }
        }
    }
    asset.clips = std::move(source.clips);
    asset.default_clip_index = 0;
    return true;
}

usize retarget_humanoid_clips(
    const SkeletonAsset& source,
    SkeletonAsset& target,
    const RetargetOptions& options) {
    if (source.clips.empty()) return 0;
    const HumanoidRig src_rig = resolve_humanoid_rig(source.skeleton);
    const HumanoidRig dst_rig = resolve_humanoid_rig(target.skeleton, options.target_bone_overrides);
    if (!src_rig.is_core_valid() || !dst_rig.is_core_valid()) {
        return 0;
    }

    std::array<math::Mat4, kMaxSkinJoints> tmp_pal{}, src_global{}, dst_global{};
    evaluate_animation_ex(source.skeleton, {}, 0.0f, tmp_pal, &src_global);
    evaluate_animation_ex(target.skeleton, {}, 0.0f, tmp_pal, &dst_global);
    if (reparent_detached_arms(target.skeleton, dst_rig, dst_global)) {
        evaluate_animation_ex(target.skeleton, {}, 0.0f, tmp_pal, &dst_global);
    }

    auto calc_right = [&](const HumanoidRig& rig, const std::array<math::Mat4, kMaxSkinJoints>& g) {
        const math::Vec3 l_leg = g[rig.map[kSlotLeftUpperLeg]].cols[3].xyz();
        const math::Vec3 r_leg = g[rig.map[kSlotRightUpperLeg]].cols[3].xyz();
        return math::normalize_safe((r_leg - l_leg) * math::Vec3{1.0f, 0.0f, 1.0f}, math::Vec3::right());
    };
    const math::Vec3 up = math::Vec3::up();
    const math::Vec3 src_right = calc_right(src_rig, src_global);
    const math::Vec3 src_z = math::normalize_safe(math::cross(src_right, up), math::Vec3{0.0f, 0.0f, 1.0f});
    const math::Vec3 dst_right = calc_right(dst_rig, dst_global);
    const math::Vec3 dst_z = math::normalize_safe(math::cross(dst_right, up), math::Vec3{0.0f, 0.0f, 1.0f});

    math::Mat4 src_basis = math::Mat4::identity();
    src_basis.cols[0] = {src_right.x, src_right.y, src_right.z, 0.0f};
    src_basis.cols[1] = {up.x, up.y, up.z, 0.0f};
    src_basis.cols[2] = {src_z.x, src_z.y, src_z.z, 0.0f};
    math::Mat4 dst_basis = math::Mat4::identity();
    dst_basis.cols[0] = {dst_right.x, dst_right.y, dst_right.z, 0.0f};
    dst_basis.cols[1] = {up.x, up.y, up.z, 0.0f};
    dst_basis.cols[2] = {dst_z.x, dst_z.y, dst_z.z, 0.0f};
    const math::Quat q_align = (mat4_rot_to_quat(dst_basis) * mat4_rot_to_quat(src_basis).conjugate()).normalize();

    const f32 src_hips_y = src_global[src_rig.map[kSlotHips]].cols[3].y;
    const f32 dst_hips_y = dst_global[dst_rig.map[kSlotHips]].cols[3].y;
    f32 height_ratio = 1.0f;
    if (options.scale_root_translation) {
        if (src_hips_y > 0.05f && dst_hips_y > 0.05f) {
            height_ratio = dst_hips_y / src_hips_y;
        } else {
            const f32 src_torso = math::length(
                (src_global[src_rig.map[kSlotLeftUpperArm]].cols[3].xyz() +
                 src_global[src_rig.map[kSlotRightUpperArm]].cols[3].xyz()) * 0.5f -
                src_global[src_rig.map[kSlotHips]].cols[3].xyz());
            const f32 dst_torso = math::length(
                (dst_global[dst_rig.map[kSlotLeftUpperArm]].cols[3].xyz() +
                 dst_global[dst_rig.map[kSlotRightUpperArm]].cols[3].xyz()) * 0.5f -
                dst_global[dst_rig.map[kSlotHips]].cols[3].xyz());
            if (src_torso > 0.05f && dst_torso > 0.05f) {
                height_ratio = dst_torso / src_torso;
            }
        }
    }

    std::unordered_map<u32, usize> src_joint_to_slot;
    for (usize s = 0; s < kHumanoidSlotCount; ++s) {
        if (src_rig.has(s)) {
            src_joint_to_slot.emplace(static_cast<u32>(src_rig.map[s]), s);
        }
    }

    // T-Pose <-> A-Pose 上臂静息姿态差补偿（仅当夹角 > 12° 时启用）
    std::array<math::Quat, 2> arm_rest_comp{math::Quat::identity(), math::Quat::identity()};
    const std::array<usize, 2> ua_slots{kSlotLeftUpperArm, kSlotRightUpperArm};
    const std::array<usize, 2> fa_slots{kSlotLeftForeArm, kSlotRightForeArm};
    for (usize side = 0; side < 2; ++side) {
        if (src_rig.has(ua_slots[side]) && src_rig.has(fa_slots[side]) &&
            dst_rig.has(ua_slots[side]) && dst_rig.has(fa_slots[side])) {
            const math::Vec3 src_dir = math::normalize_safe(
                src_global[src_rig.map[fa_slots[side]]].cols[3].xyz() -
                src_global[src_rig.map[ua_slots[side]]].cols[3].xyz(), -up);
            const math::Vec3 dst_dir = math::normalize_safe(
                dst_global[dst_rig.map[fa_slots[side]]].cols[3].xyz() -
                dst_global[dst_rig.map[ua_slots[side]]].cols[3].xyz(), -up);
            const math::Vec3 src_aligned_dir = q_align.rotate(src_dir);
            const f32 cos_ang = std::clamp(math::dot(src_aligned_dir, dst_dir), -1.0f, 1.0f);
            if (cos_ang < std::cos(math::to_radians(12.0f))) {
                arm_rest_comp[side] = shortest_arc_quat(dst_dir, src_aligned_dir);
            }
        }
    }

    usize added = 0;
    for (const auto& src_clip : source.clips) {
        const std::string dst_name = options.name_prefix + src_clip.name;
        usize existing_idx = target.clips.size();
        for (usize i = 0; i < target.clips.size(); ++i) {
            if (target.clips[i].name == dst_name) {
                existing_idx = i;
                break;
            }
        }
        if (existing_idx < target.clips.size() && !options.overwrite_existing) {
            continue;
        }

        AnimationClip dst_clip{};
        dst_clip.name = dst_name;
        dst_clip.duration = src_clip.duration;
        dst_clip.events = src_clip.events;

        for (const auto& src_ch : src_clip.channels) {
            const auto sit = src_joint_to_slot.find(src_ch.joint_index);
            if (sit == src_joint_to_slot.end()) continue;
            const usize slot = sit->second;
            if (!dst_rig.has(slot)) continue;

            const usize src_j = src_rig.map[slot];
            const usize dst_j = dst_rig.map[slot];
            const auto& src_rest = source.skeleton.joints[src_j].rest_local;
            const auto& dst_rest = target.skeleton.joints[dst_j].rest_local;
            const math::Quat r_src_g = mat4_rot_to_quat(src_global[src_j]);
            const math::Quat r_dst_g = mat4_rot_to_quat(dst_global[dst_j]);

            AnimationChannel dst_ch{};
            dst_ch.joint_index = static_cast<u32>(dst_j);

            if (!src_ch.rotations.empty() && !src_ch.rot_times.empty()) {
                dst_ch.rot_times = src_ch.rot_times;
                dst_ch.rotations.reserve(src_ch.rotations.size());
                math::Quat comp = math::Quat::identity();
                if (slot == kSlotLeftUpperArm) comp = arm_rest_comp[0];
                else if (slot == kSlotRightUpperArm) comp = arm_rest_comp[1];
                for (const auto& q_src : src_ch.rotations) {
                    const math::Quat dq_local = (src_rest.rotation.conjugate() * q_src).normalize();
                    const math::Quat dq_src_world = (r_src_g * dq_local * r_src_g.conjugate()).normalize();
                    const math::Quat dq_dst_world = (q_align * dq_src_world * q_align.conjugate()).normalize();
                    const math::Quat dq_dst_local = (r_dst_g.conjugate() * dq_dst_world * r_dst_g).normalize();
                    const math::Quat q_comp = (r_dst_g.conjugate() * comp * r_dst_g).normalize();
                    dst_ch.rotations.push_back((dst_rest.rotation * dq_dst_local * q_comp).normalize());
                }
            }

            if (slot == kSlotHips && !src_ch.positions.empty() && !src_ch.pos_times.empty()) {
                dst_ch.pos_times = src_ch.pos_times;
                dst_ch.positions.reserve(src_ch.positions.size());
                // 位移键使用父空间，不能套用骨盆自身的静止旋转和缩放。
                auto parent_frame = [](const Joint& joint, const auto& globals) {
                    return joint.parent_index < 0 || static_cast<usize>(joint.parent_index) >= globals.size()
                        ? joint.pre_transform :
                        globals[static_cast<usize>(joint.parent_index)] * joint.pre_transform;
                };
                const auto src_parent = parent_frame(source.skeleton.joints[src_j], src_global);
                const auto dst_inverse = parent_frame(target.skeleton.joints[dst_j], dst_global)
                                             .inverse().value_or(math::Mat4::identity());
                // 只移除整段水平净位移，保留骨盆起伏与左右摆动。
                const auto drift = src_parent.transform_vector(src_ch.positions.back() - src_ch.positions.front())
                                   * math::Vec3{1.0f, 0.0f, 1.0f};
                const f32 span = src_ch.pos_times.back() - src_ch.pos_times.front();
                for (usize key = 0; key < src_ch.positions.size(); ++key) {
                    const auto& p_src = src_ch.positions[key];
                    const math::Vec3 dp_local = p_src - src_rest.position;
                    auto dp_src_world = src_parent.transform_vector(dp_local);
                    if (options.in_place && span > 0.0f && key < src_ch.pos_times.size()) {
                        dp_src_world -= drift * ((src_ch.pos_times[key] - src_ch.pos_times.front()) / span);
                    }
                    const math::Vec3 dp_dst_world = q_align.rotate(dp_src_world) * height_ratio;
                    dst_ch.positions.push_back(
                        dst_rest.position + dst_inverse.transform_vector(dp_dst_world));
                }
            }

            if (!dst_ch.rotations.empty() || !dst_ch.positions.empty()) {
                dst_clip.channels.push_back(std::move(dst_ch));
            }
        }

        if (dst_clip.channels.empty()) continue;
        if (existing_idx < target.clips.size()) {
            target.clips[existing_idx] = std::move(dst_clip);
        } else {
            target.clips.push_back(std::move(dst_clip));
        }
        ++added;
    }
    return added;
}

Result<usize> retarget_gltf_clips_into(
    const io::VirtualFileSystem& vfs,
    std::string_view motion_gltf_path,
    SkeletonAsset& target,
    const RetargetOptions& options) {
    auto lib_res = load_gltf_animation_library(vfs, motion_gltf_path);
    if (!lib_res) {
        return std::unexpected(lib_res.error());
    }
    return retarget_humanoid_clips(*lib_res, target, options);
}

std::span<const HumanoidBoneSlotInfo> humanoid_bone_slots() noexcept {
    return kHumanoidSlotInfos;
}

std::vector<ResolvedHumanoidBone> inspect_humanoid_mapping(
    const Skeleton& skeleton,
    const std::unordered_map<std::string, std::string>& overrides) {
    const usize n = skeleton.joints.size();
    const HumanoidRig auto_rig = resolve_humanoid_rig(skeleton, nullptr);
    const HumanoidRig final_rig = resolve_humanoid_rig(skeleton, overrides.empty() ? nullptr : &overrides);

    std::vector<ResolvedHumanoidBone> out;
    out.reserve(kHumanoidSlotInfos.size());
    for (const auto& info : kHumanoidSlotInfos) {
        const usize auto_idx = *rig_slot_ptr(auto_rig, info.key);
        const usize final_idx = *rig_slot_ptr(final_rig, info.key);
        bool overridden = false;
        if (const auto it = overrides.find(std::string{info.key});
            it != overrides.end() && !it->second.empty()) {
            overridden = (find_joint_index_by_name(skeleton, it->second) < n);
        }
        out.push_back(ResolvedHumanoidBone{
            .key = info.key,
            .label_zh = info.label_zh,
            .required = info.required,
            .joint_index = (final_idx < n) ? static_cast<i32>(final_idx) : -1,
            .auto_joint_index = (auto_idx < n) ? static_cast<i32>(auto_idx) : -1,
            .overridden = overridden,
        });
    }
    return out;
}

Result<usize> attach_motion_library(const io::VirtualFileSystem& vfs,
                                   AnimatorComponent& anim, MotionLibraryRef library) {
    if (!anim.asset || !library.path.starts_with('/'))
        return err(ErrorCode::InvalidArgument, "请选择骨骼角色和有效的动作路径");
    auto source = to_lower_ascii(library.path).ends_with(".fbx")
        ? load_fbx_animation_library(vfs, library.path)
        : load_gltf_animation_library(vfs, library.path);
    if (!source) return std::unexpected(source.error());
    auto& refs = anim.motion_libraries;
    auto it = std::ranges::find(refs, library.path, &MotionLibraryRef::path);
    const auto prefix = std::format("动作{}_", it - refs.begin() + 1);
    // 先在小型骨架副本上验证，失败时保留原有动作和共享缓存。
    SkeletonAsset staged{};
    staged.skeleton = anim.asset->skeleton;
    if (!retarget_humanoid_clips(*source, staged, {
            .in_place = library.in_place,
            .name_prefix = prefix,
            .target_bone_overrides = &anim.humanoid_bone_overrides}))
        return err(ErrorCode::InvalidArgument, "无法匹配人形骨架或没有有效动作");
    if (anim.asset.use_count() > 1) anim.asset = clone_animation_asset(anim.asset);
    ensure_clip_ids(anim.asset->clips);
    auto& clips = anim.asset->clips;
    usize first = clips.size();
    anim.asset->skeleton = std::move(staged.skeleton);
    for (auto& clip : staged.clips) {
        clip.source_id = clip.name;
        // 显式重新导入该动作库时允许恢复先前删除的剪辑
        anim.deleted_clip_ids.erase(clip.source_id);
        auto found = std::ranges::find_if(clips, [&](const AnimationClip& existing) {
            return clip_stable_id(existing) == clip.source_id;
        });
        first = std::min(first, static_cast<usize>(found - clips.begin()));
        if (found == clips.end()) clips.push_back(std::move(clip));
        else *found = std::move(clip);
    }
    if (it == refs.end()) refs.push_back(std::move(library));
    else *it = std::move(library);
    apply_animator_clip_overrides(anim);
    return first;
}

Result<usize> reapply_motion_libraries(
    const io::VirtualFileSystem& vfs,
    AnimatorComponent& anim) {
    if (!anim.asset) {
        return err(ErrorCode::InvalidArgument, "请选择骨骼角色后再重新应用动作映射");
    }
    if (anim.motion_libraries.empty()) {
        apply_animator_clip_overrides(anim);
        return usize{0};
    }

    SkeletonAsset staged{};
    staged.skeleton = anim.asset->skeleton;
    usize total_refreshed = 0;
    for (usize i = 0; i < anim.motion_libraries.size(); ++i) {
        const auto& ref = anim.motion_libraries[i];
        if (!ref.path.starts_with('/')) return err(ErrorCode::InvalidArgument, "无效的动作库路径");
        auto source = to_lower_ascii(ref.path).ends_with(".fbx")
            ? load_fbx_animation_library(vfs, ref.path)
            : load_gltf_animation_library(vfs, ref.path);
        if (!source) return std::unexpected(source.error());
        const auto prefix = std::format("动作{}_", i + 1);
        const auto refreshed = retarget_humanoid_clips(*source, staged, {
            .overwrite_existing = true,
            .in_place = ref.in_place,
            .name_prefix = prefix,
            .target_bone_overrides = &anim.humanoid_bone_overrides,
        });
        if (!refreshed) return err(ErrorCode::InvalidArgument, "动作库无法映射到当前骨架");
        total_refreshed += refreshed;
    }
    if (total_refreshed == 0) {
        return err(ErrorCode::InvalidArgument, "当前骨骼映射无法匹配已挂接的外部动作库");
    }
    if (anim.asset.use_count() > 1) {
        anim.asset = clone_animation_asset(anim.asset);
    }
    anim.asset->skeleton = std::move(staged.skeleton);
    ensure_clip_ids(anim.asset->clips);
    auto& clips = anim.asset->clips;
    for (auto& clip : staged.clips) {
        clip.source_id = clip.name;
        auto found = std::ranges::find_if(clips, [&](const AnimationClip& existing) {
            return clip_stable_id(existing) == clip.source_id;
        });
        if (found == clips.end()) clips.push_back(std::move(clip));
        else *found = std::move(clip);
    }
    apply_animator_clip_overrides(anim);
    return total_refreshed;
}

Status restore_deleted_clips(const io::VirtualFileSystem& vfs, AnimatorComponent& anim, SkeletonAsset&& base) {
    if (!anim.asset) return err(ErrorCode::InvalidArgument, "未绑定骨骼资产");
    AnimatorComponent staged{};
    staged.asset = clone_animation_asset(anim.asset);
    staged.asset->clips = std::move(base.clips);
    staged.asset->default_clip_index = base.default_clip_index;
    staged.motion_libraries = anim.motion_libraries;
    staged.humanoid_bone_overrides = anim.humanoid_bone_overrides;
    staged.clip_renames = anim.clip_renames;
    staged.clip_event_overrides = anim.clip_event_overrides;
    auto result = reapply_motion_libraries(vfs, staged);
    if (!result) return std::unexpected(result.error());
    for (const auto& id : anim.deleted_clip_ids) {
        if (!find_clip_by_id(*staged.asset, id))
            return err(ErrorCode::InvalidArgument, std::format("原始资源中缺少剪辑 {}", id));
    }
    for (const auto& clip : anim.asset->clips) {
        if (!find_clip_by_id(*staged.asset, clip_stable_id(clip)))
            return err(ErrorCode::InvalidArgument, "原始资源已变化，无法保留当前剪辑");
    }
    sync_animator_clip_references(anim);
    if (anim.clip_index < anim.asset->clips.size()) {
        anim.clip_index = *find_clip_by_id(*staged.asset, clip_stable_id(anim.asset->clips[anim.clip_index]));
    } else anim.clip_index = 0;
    anim.asset = std::move(staged.asset);
    anim.deleted_clip_ids.clear();
    anim.blending = false;
    anim.has_prev_root_pos_ = false;
    anim.prev_root_clip_ = std::numeric_limits<usize>::max();
    for (auto& layer : anim.layers) {
        layer.blending = false;
    }
    sync_animator_clip_references(anim);
    return {};
}

struct AsyncMotionBatchImport::SharedState {
    struct Item {
        MotionLibraryRef ref{};
        bool succeeded{false};
        bool cancelled{false};
        std::string error_message{};
        std::vector<AnimationClip> clips{};
        Skeleton retargeted_skeleton{};
        bool has_skeleton{false};
    };

    Skeleton target_skeleton{};
    std::unordered_map<std::string, std::string> bone_overrides{};
    std::vector<Item> items{};
    async::JobCounter counter{};
    std::atomic<bool> cancel_requested{false};
    std::atomic<usize> completed{0};
    std::atomic<usize> succeeded{0};
    std::atomic<usize> failed{0};
    mutable std::mutex mutex{};
    std::string current_path{};
};

AsyncMotionBatchImport::~AsyncMotionBatchImport() {
    cancel();
    wait_and_reset();
}

void AsyncMotionBatchImport::start(
    async::JobSystem& jobs,
    const io::VirtualFileSystem& vfs,
    const Skeleton& target_skeleton,
    const std::unordered_map<std::string, std::string>& bone_overrides,
    std::vector<MotionLibraryRef> requests,
    const std::vector<MotionLibraryRef>& existing_libraries) {
    cancel();
    wait_and_reset();
    if (requests.empty()) return;

    auto state = std::make_shared<SharedState>();
    state->target_skeleton = target_skeleton;
    state->bone_overrides = bone_overrides;
    state->items.reserve(requests.size());

    (void)existing_libraries;
    // 不在 start() 提前分配 动作N_ 编号，改为在主线程提交时按实际成功的 motion_libraries 槽位分配
    for (auto& req : requests) {
        SharedState::Item item{};
        item.ref = std::move(req);
        state->items.push_back(std::move(item));
    }

    state_ = state;
    const usize count = state->items.size();
    for (usize i = 0; i < count; ++i) {
        jobs.submit([state, &vfs, i]() {
            auto& item = state->items[i];
            if (state->cancel_requested.load(std::memory_order_acquire)) {
                item.cancelled = true;
                state->completed.fetch_add(1, std::memory_order_release);
                return;
            }

            {
                std::lock_guard lock(state->mutex);
                state->current_path = item.ref.path;
            }

            if (!item.ref.path.starts_with('/')) {
                item.error_message = "无效的动作路径";
                state->failed.fetch_add(1, std::memory_order_release);
                state->completed.fetch_add(1, std::memory_order_release);
                return;
            }

            auto source = to_lower_ascii(item.ref.path).ends_with(".fbx")
                ? load_fbx_animation_library(vfs, item.ref.path)
                : load_gltf_animation_library(vfs, item.ref.path);
            if (!source) {
                item.error_message = source.error().format();
                state->failed.fetch_add(1, std::memory_order_release);
                state->completed.fetch_add(1, std::memory_order_release);
                return;
            }

            if (state->cancel_requested.load(std::memory_order_acquire)) {
                item.cancelled = true;
                state->completed.fetch_add(1, std::memory_order_release);
                return;
            }

            SkeletonAsset staged{};
            staged.skeleton = state->target_skeleton;
            const usize added = retarget_humanoid_clips(*source, staged, {
                .in_place = item.ref.in_place,
                .name_prefix = {},
                .target_bone_overrides = &state->bone_overrides,
            });
            if (added == 0 || staged.clips.empty()) {
                item.error_message = "无法匹配人形骨架或没有有效动作";
                state->failed.fetch_add(1, std::memory_order_release);
                state->completed.fetch_add(1, std::memory_order_release);
                return;
            }

            item.clips = std::move(staged.clips);
            item.retargeted_skeleton = std::move(staged.skeleton);
            item.has_skeleton = true;
            item.succeeded = true;
            state->succeeded.fetch_add(1, std::memory_order_release);
            state->completed.fetch_add(1, std::memory_order_release);
        }, state->counter);
    }
}

void AsyncMotionBatchImport::cancel() noexcept {
    if (state_) {
        state_->cancel_requested.store(true, std::memory_order_release);
    }
}

void AsyncMotionBatchImport::wait_and_reset() {
    if (state_) {
        state_->counter.wait();
        state_.reset();
    }
}

bool AsyncMotionBatchImport::is_active() const noexcept {
    return state_ != nullptr;
}

bool AsyncMotionBatchImport::is_finished() const noexcept {
    return state_ != nullptr && state_->counter.is_complete();
}

bool AsyncMotionBatchImport::is_cancel_requested() const noexcept {
    return state_ != nullptr && state_->cancel_requested.load(std::memory_order_acquire);
}

usize AsyncMotionBatchImport::total_count() const noexcept {
    return state_ ? state_->items.size() : 0;
}

usize AsyncMotionBatchImport::completed_count() const noexcept {
    return state_ ? state_->completed.load(std::memory_order_acquire) : 0;
}

usize AsyncMotionBatchImport::succeeded_count() const noexcept {
    return state_ ? state_->succeeded.load(std::memory_order_acquire) : 0;
}

usize AsyncMotionBatchImport::failed_count() const noexcept {
    return state_ ? state_->failed.load(std::memory_order_acquire) : 0;
}

f32 AsyncMotionBatchImport::progress() const noexcept {
    if (!state_ || state_->items.empty()) return 0.0f;
    return static_cast<f32>(state_->completed.load(std::memory_order_acquire)) /
           static_cast<f32>(state_->items.size());
}

std::string AsyncMotionBatchImport::current_item_path() const {
    if (!state_) return {};
    std::lock_guard lock(state_->mutex);
    return state_->current_path;
}

std::vector<AsyncMotionImportFailure> AsyncMotionBatchImport::failed_items() const {
    std::vector<AsyncMotionImportFailure> out;
    if (!state_ || !state_->counter.is_complete()) return out;
    for (const auto& item : state_->items) {
        if (!item.succeeded && !item.cancelled) {
            out.push_back({item.ref.path, item.error_message});
        }
    }
    return out;
}

bool AsyncMotionBatchImport::is_compatible_with(const AnimatorComponent& anim) const noexcept {
    if (!state_ || !anim.asset) return false;
    return skeletons_match(state_->target_skeleton, anim.asset->skeleton) &&
           state_->bone_overrides == anim.humanoid_bone_overrides;
}

AsyncMotionBatchCommitSummary AsyncMotionBatchImport::commit_to(AnimatorComponent& anim) {
    AsyncMotionBatchCommitSummary summary{};
    if (!state_) return summary;
    state_->counter.wait();

    if (!is_compatible_with(anim)) {
        summary.target_mismatch = true;
        state_.reset();
        return summary;
    }

    bool any_success = false;
    for (const auto& item : state_->items) {
        if (item.succeeded) any_success = true;
        else if (item.cancelled) ++summary.cancelled;
        else {
            ++summary.failed;
            summary.failures.push_back({item.ref.path, item.error_message});
        }
    }

    if (any_success && anim.asset) {
        if (anim.asset.use_count() > 1) {
            anim.asset = clone_animation_asset(anim.asset);
        }
        ensure_clip_ids(anim.asset->clips);
        auto& clips = anim.asset->clips;
        usize first = clips.size();
        bool skeleton_applied = false;

        for (auto& item : state_->items) {
            if (!item.succeeded) continue;
            ++summary.succeeded;
            if (!skeleton_applied && item.has_skeleton) {
                anim.asset->skeleton = std::move(item.retargeted_skeleton);
                skeleton_applied = true;
            }
            auto lib_it = std::ranges::find(anim.motion_libraries, item.ref.path, &MotionLibraryRef::path);
            const usize slot_idx = static_cast<usize>(lib_it - anim.motion_libraries.begin());
            const std::string prefix = std::format("动作{}_", slot_idx + 1);
            for (auto& clip : item.clips) {
                clip.name = prefix + clip.name;
                clip.source_id = clip.name;
                anim.deleted_clip_ids.erase(clip.source_id);
                auto found = std::ranges::find_if(clips, [&](const AnimationClip& existing) {
                    return clip_stable_id(existing) == clip.source_id;
                });
                first = std::min(first, static_cast<usize>(found - clips.begin()));
                if (found == clips.end()) clips.push_back(std::move(clip));
                else *found = std::move(clip);
            }
            if (lib_it == anim.motion_libraries.end()) anim.motion_libraries.push_back(std::move(item.ref));
            else *lib_it = std::move(item.ref);
        }

        apply_animator_clip_overrides(anim);
        sync_animator_clip_references(anim);
        if (first < anim.asset->clips.size()) {
            summary.first_clip_index = first;
        }
    }

    state_.reset();
    return summary;
}

void apply_character_ik(
    AnimatorComponent& anim,
    const TransformComponent& tf,
    const physics::PhysicsWorld* physics,
    f32 dt,
    ecs::Entity ignore_entity,
    bool is_grounded,
    f32 landing_compression) {
    if (!anim.asset) return;
    const bool do_foot = anim.foot_ik.enabled && anim.foot_ik.weight > 1e-3f;
    const bool do_look = anim.look_at_ik.enabled && anim.look_at_ik.weight > 1e-3f;
    if (!do_foot && !do_look) return;

    const auto& sk = anim.asset->skeleton;
    const HumanoidRig rig = resolve_humanoid_rig(
        sk, anim.humanoid_bone_overrides.empty() ? nullptr : &anim.humanoid_bone_overrides);
    if (!rig.is_core_valid()) return;

    const math::Mat4 world_mat = tf.world_matrix;
    const auto world_inv_opt = world_mat.inverse();
    if (!world_inv_opt) return;
    const math::Mat4 world_inv = *world_inv_opt;

    const f32 scale_y = std::max(1e-3f, math::length(world_mat.cols[1].xyz()));
    const f32 foot_alpha = (dt > 0.0f) ? (1.0f - std::exp(-std::max(1.0f, anim.foot_ik.smooth_speed) * dt)) : 1.0f;
    const f32 look_alpha = (dt > 0.0f) ? (1.0f - std::exp(-std::max(1.0f, anim.look_at_ik.smooth_speed) * dt)) : 1.0f;

    const math::Vec3 up = math::Vec3::up();
    const math::Vec3 leg_right = math::normalize_safe(
        (anim.global_bone_poses[rig.map[kSlotRightUpperLeg]].cols[3].xyz() -
         anim.global_bone_poses[rig.map[kSlotLeftUpperLeg]].cols[3].xyz()) * math::Vec3{1.0f, 0.0f, 1.0f},
        math::Vec3::right());
    const math::Vec3 model_fwd = math::normalize_safe(-math::cross(leg_right, up), math::Vec3{0.0f, 0.0f, 1.0f});

    // 1. 双骨骼足部贴地 IK（Two-Bone Analytical Foot IK）
    if (do_foot && physics != nullptr &&
        rig.has(kSlotLeftLowerLeg) && rig.has(kSlotRightLowerLeg) &&
        rig.has(kSlotLeftFoot) && rig.has(kSlotRightFoot)) {
        auto& fik = anim.foot_ik;
        const f32 w = math::saturate(fik.weight);

        if (!is_grounded) {
            fik.smoothed_pelvis_offset = math::lerp(fik.smoothed_pelvis_offset, 0.0f, foot_alpha);
            fik.smoothed_left_offset = math::lerp(fik.smoothed_left_offset, 0.0f, foot_alpha);
            fik.smoothed_right_offset = math::lerp(fik.smoothed_right_offset, 0.0f, foot_alpha);
            fik.left_grounded = false;
            fik.right_grounded = false;
        } else {
            f32 sole_offset = fik.foot_height_offset;
            if (sole_offset <= 0.0f) {
                if (fik.cached_sole_source != anim.asset.get() || fik.cached_sole_offset < 0.0f) {
                    std::array<math::Mat4, kMaxSkinJoints> tp{}, rg{};
                    evaluate_animation_ex(sk, {}, 0.0f, tp, &rg);
                    const f32 rest_ankle_y = 0.5f * (
                        rg[rig.map[kSlotLeftFoot]].cols[3].y +
                        rg[rig.map[kSlotRightFoot]].cols[3].y);
                    const f32 min_y = anim.asset->bounds.is_valid() ? anim.asset->bounds.min.y : 0.0f;
                    fik.cached_sole_offset = std::clamp(rest_ankle_y - min_y, 0.02f, 0.25f);
                    fik.cached_sole_source = anim.asset.get();
                }
                sole_offset = std::clamp(fik.cached_sole_offset * scale_y, 0.03f, 0.16f);
            }

            auto trace_foot = [&](usize foot_j, f32& out_dh, math::Vec3& out_normal) -> bool {
                const math::Vec3 foot_w = world_mat.transform_point(anim.global_bone_poses[foot_j].cols[3].xyz());
                const math::Vec3 origin = foot_w + math::Vec3{0.0f, fik.raycast_up, 0.0f};
                const f32 max_d = std::max(0.05f, fik.raycast_up + fik.raycast_down);
                const auto hits = physics->raycast_all({origin, -math::Vec3::up()}, max_d, fik.collision_layer_mask, false);
                for (const auto& h : hits) {
                    if (ignore_entity.is_valid() && h.entity == ignore_entity) continue;
                    const f32 target_y = h.point.y + sole_offset;
                    out_dh = std::clamp(target_y - foot_w.y, -fik.max_pelvis_drop, fik.max_pelvis_drop);
                    out_normal = h.normal;
                    return true;
                }
                out_dh = 0.0f;
                out_normal = math::Vec3::up();
                return false;
            };

            f32 dh_l = 0.0f, dh_r = 0.0f;
            math::Vec3 n_l = math::Vec3::up(), n_r = math::Vec3::up();
            fik.left_grounded = trace_foot(rig.map[kSlotLeftFoot], dh_l, n_l);
            fik.right_grounded = trace_foot(rig.map[kSlotRightFoot], dh_r, n_r);

            const f32 comp = std::clamp(std::max(landing_compression, fik.landing_pelvis_drop), 0.0f, fik.max_pelvis_drop);
            const f32 target_pelvis = std::clamp(std::min(0.0f, std::min(dh_l, dh_r)) - comp, -fik.max_pelvis_drop, 0.0f) * w;
            fik.smoothed_pelvis_offset = math::lerp(fik.smoothed_pelvis_offset, target_pelvis, foot_alpha);
            fik.smoothed_left_offset = math::lerp(fik.smoothed_left_offset, dh_l * w, foot_alpha);
            fik.smoothed_right_offset = math::lerp(fik.smoothed_right_offset, dh_r * w, foot_alpha);

            if (std::abs(fik.smoothed_pelvis_offset) > 1e-4f) {
                const f32 local_dy = fik.smoothed_pelvis_offset / scale_y;
                apply_subtree_world_delta(anim, rig.map[kSlotHips], math::Mat4::translation({0.0f, local_dy, 0.0f}));
            }

            auto solve_two_bone_leg = [&](usize thigh_j, usize shin_j, usize foot_j, f32 target_dh_world, const math::Vec3& hit_normal_w, bool hit) {
                const math::Vec3 hip_p = anim.global_bone_poses[thigh_j].cols[3].xyz();
                const math::Vec3 knee_p = anim.global_bone_poses[shin_j].cols[3].xyz();
                const math::Vec3 ankle_p = anim.global_bone_poses[foot_j].cols[3].xyz();
                const f32 world_shift = target_dh_world - fik.smoothed_pelvis_offset;
                const math::Vec3 target_ankle = ankle_p + math::Vec3{0.0f, world_shift / scale_y, 0.0f};
                if (std::abs(world_shift) > 1e-4f) {
                    const f32 l1 = math::length(knee_p - hip_p);
                    const f32 l2 = math::length(ankle_p - knee_p);
                    if (l1 > 1e-3f && l2 > 1e-3f) {
                        const math::Vec3 hip_to_tgt = target_ankle - hip_p;
                        const f32 min_d = std::abs(l1 - l2) + 1e-3f;
                        const f32 max_d = l1 + l2 - 1e-3f;
                        const f32 d = std::clamp(math::length(hip_to_tgt), min_d, max_d);
                        const math::Vec3 dir_ht = math::normalize_safe(hip_to_tgt, -up);

                        math::Vec3 pole = knee_p - (hip_p + dir_ht * math::dot(knee_p - hip_p, dir_ht));
                        if (math::length_sq(pole) < 1e-5f) {
                            pole = model_fwd - dir_ht * math::dot(model_fwd, dir_ht);
                        }
                        pole = math::normalize_safe(pole, model_fwd);

                        const f32 cos_a = std::clamp((l1 * l1 + d * d - l2 * l2) / (2.0f * l1 * d), -1.0f, 1.0f);
                        const f32 sin_a = std::sqrt(std::max(0.0f, 1.0f - cos_a * cos_a));
                        const math::Vec3 new_knee = hip_p + dir_ht * (l1 * cos_a) + pole * (l1 * sin_a);

                        const math::Quat q_thigh = shortest_arc_quat(knee_p - hip_p, new_knee - hip_p);
                        apply_subtree_rotation_at(anim, thigh_j, q_thigh);

                        const math::Vec3 updated_knee = anim.global_bone_poses[shin_j].cols[3].xyz();
                        const math::Vec3 updated_ankle = anim.global_bone_poses[foot_j].cols[3].xyz();
                        const math::Quat q_shin = shortest_arc_quat(updated_ankle - updated_knee, target_ankle - updated_knee);
                        apply_subtree_rotation_at(anim, shin_j, q_shin);
                    }
                }
                if (hit && math::length_sq(hit_normal_w) > 1e-4f) {
                    const math::Vec3 local_n = math::normalize_safe(world_inv.transform_vector(hit_normal_w), up);
                    const f32 cos_n = std::clamp(math::dot(up, local_n), -1.0f, 1.0f);
                    const f32 ang = std::min(std::acos(cos_n), math::to_radians(25.0f)) * w;
                    if (ang > 1e-3f) {
                        const math::Vec3 axis = math::normalize_safe(math::cross(up, local_n), leg_right);
                        apply_subtree_rotation_at(anim, foot_j, math::Quat::from_axis_angle(axis, ang));
                    }
                }
            };

            solve_two_bone_leg(rig.map[kSlotLeftUpperLeg], rig.map[kSlotLeftLowerLeg], rig.map[kSlotLeftFoot],
                               fik.smoothed_left_offset, n_l, fik.left_grounded);
            solve_two_bone_leg(rig.map[kSlotRightUpperLeg], rig.map[kSlotRightLowerLeg], rig.map[kSlotRightFoot],
                               fik.smoothed_right_offset, n_r, fik.right_grounded);
        }
    }

    // 2. 头部 / 颈部 / 眼球注视 IK（Look-At IK）
    if (do_look && rig.has(kSlotHead)) {
        auto& lik = anim.look_at_ik;
        const math::Vec3 raw_target_local = world_inv.transform_point(lik.target_world);
        if (!lik.has_smoothed) {
            lik.smoothed_target_local = raw_target_local;
            lik.has_smoothed = true;
        } else {
            lik.smoothed_target_local = math::lerp(lik.smoothed_target_local, raw_target_local, look_alpha);
        }

        const usize head_j = rig.map[kSlotHead];
        const math::Vec3 head_pos = anim.global_bone_poses[head_j].cols[3].xyz();
        const math::Vec3 to_tgt = math::normalize_safe(lik.smoothed_target_local - head_pos, model_fwd);

        const f32 fwd_c = math::dot(to_tgt, model_fwd);
        const f32 right_c = math::dot(to_tgt, leg_right);
        const f32 up_c = math::dot(to_tgt, up);
        const f32 raw_yaw = std::atan2(right_c, fwd_c);
        const f32 raw_pitch = std::asin(std::clamp(up_c, -1.0f, 1.0f));

        f32 eff_w = math::saturate(lik.weight);
        const f32 abs_yaw_deg = math::to_degrees(std::abs(raw_yaw));
        if (abs_yaw_deg > 110.0f) {
            const f32 fade = math::saturate(1.0f - (abs_yaw_deg - 110.0f) / 35.0f);
            eff_w *= fade;
        }
        if (eff_w > 1e-4f) {
            const f32 max_yaw = math::to_radians(std::clamp(lik.max_yaw_deg, 5.0f, 85.0f));
            const f32 max_pitch = math::to_radians(std::clamp(lik.max_pitch_deg, 5.0f, 65.0f));
            const f32 cyaw = std::clamp(raw_yaw, -max_yaw, max_yaw);
            const f32 cpitch = std::clamp(raw_pitch, -max_pitch, max_pitch);
            const f32 cp = std::cos(cpitch);
            const math::Vec3 clamped_dir = math::normalize_safe(
                model_fwd * (std::cos(cyaw) * cp) + leg_right * (std::sin(cyaw) * cp) + up * std::sin(cpitch),
                model_fwd);
            const math::Quat q_total = shortest_arc_quat(model_fwd, clamped_dir);

            if (rig.has(kSlotNeck) && lik.neck_weight > 1e-4f) {
                const math::Quat q_neck = math::slerp(
                    math::Quat::identity(), q_total, math::saturate(eff_w * lik.neck_weight));
                apply_subtree_rotation_at(anim, rig.map[kSlotNeck], q_neck);
            }
            if (lik.head_weight > 1e-4f) {
                const math::Quat q_head = math::slerp(
                    math::Quat::identity(), q_total, math::saturate(eff_w * lik.head_weight));
                apply_subtree_rotation_at(anim, head_j, q_head);
            }
            if (lik.eye_weight > 1e-4f) {
                const f32 eye_max = math::to_radians(std::clamp(lik.eye_max_angle_deg, 2.0f, 35.0f));
                for (usize eye_j : {rig.left_eye, rig.right_eye}) {
                    if (eye_j >= rig.count) continue;
                    const math::Vec3 eye_pos = anim.global_bone_poses[eye_j].cols[3].xyz();
                    const math::Vec3 eye_to = math::normalize_safe(lik.smoothed_target_local - eye_pos, model_fwd);
                    const f32 eyaw = std::clamp(std::atan2(math::dot(eye_to, leg_right), math::dot(eye_to, model_fwd)), -eye_max, eye_max);
                    const f32 epitch = std::clamp(std::asin(std::clamp(math::dot(eye_to, up), -1.0f, 1.0f)), -eye_max, eye_max);
                    const f32 ecp = std::cos(epitch);
                    const math::Vec3 eye_dir = math::normalize_safe(
                        model_fwd * (std::cos(eyaw) * ecp) + leg_right * (std::sin(eyaw) * ecp) + up * std::sin(epitch),
                        model_fwd);
                    const math::Quat q_eye = math::slerp(
                        math::Quat::identity(),
                        shortest_arc_quat(model_fwd, eye_dir),
                        math::saturate(eff_w * lik.eye_weight));
                    apply_subtree_rotation_at(anim, eye_j, q_eye);
                }
            }
        }
    }
}

SkeletonAsset make_demo_combat_humanoid(math::Color armor_color) {
    SkeletonAsset asset = make_base_humanoid();

    // 覆盖胸甲与双臂上段颜色（默认蓝色为第 3/5/8 组包围盒，每组 24 个顶点）
    const auto recolor_range = [&](usize box_idx) {
        const usize begin = box_idx * 24u;
        const usize end = std::min(begin + 24u, asset.vertices.size());
        for (usize i = begin; i < end; ++i) {
            asset.vertices[i].color = armor_color;
        }
    };
    recolor_range(2u); // 胸甲
    recolor_range(4u); // 左大臂
    recolor_range(7u); // 右大臂

    // 5: JumpStart（起跳下蹲蓄力爆发，0.18s）
    {
        AnimationClip clip{.name = "JumpStart", .duration = 0.18f};
        clip.channels.push_back(make_pos_channel(
            kSlotHips, {0.0f, 0.08f, 0.18f},
            {{0.0f, 0.92f, 0.0f}, {0.0f, 0.78f, 0.0f}, {0.0f, 0.98f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotLeftUpperLeg, {0.0f, 0.08f, 0.18f},
            {{0.0f, 0.0f, 0.0f}, {26.0f, 0.0f, 0.0f}, {-18.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotRightUpperLeg, {0.0f, 0.08f, 0.18f},
            {{0.0f, 0.0f, 0.0f}, {26.0f, 0.0f, 0.0f}, {-18.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotLeftUpperArm, {0.0f, 0.08f, 0.18f},
            {{2.0f, 0.0f, -12.0f}, {-25.0f, 0.0f, -14.0f}, {65.0f, 0.0f, -20.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotRightUpperArm, {0.0f, 0.08f, 0.18f},
            {{2.0f, 0.0f, 12.0f}, {-25.0f, 0.0f, 14.0f}, {65.0f, 0.0f, 20.0f}}));
        asset.clips.push_back(std::move(clip));
    }

    // 6: JumpEnd（落地屈膝缓冲回正，0.24s）
    {
        AnimationClip clip{.name = "JumpEnd", .duration = 0.24f};
        clip.channels.push_back(make_pos_channel(
            kSlotHips, {0.0f, 0.10f, 0.24f},
            {{0.0f, 0.90f, 0.0f}, {0.0f, 0.76f, 0.0f}, {0.0f, 0.92f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotSpine, {0.0f, 0.10f, 0.24f},
            {{0.0f, 0.0f, 0.0f}, {-16.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotLeftUpperLeg, {0.0f, 0.10f, 0.24f},
            {{10.0f, 0.0f, 0.0f}, {24.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotRightUpperLeg, {0.0f, 0.10f, 0.24f},
            {{10.0f, 0.0f, 0.0f}, {24.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}));
        clip.events.push_back({.time_sec = 0.02f, .name = "footstep_land"});
        asset.clips.push_back(std::move(clip));
    }

    // 7: SpellCast（双手前伸聚能施法，0.65s）
    {
        AnimationClip clip{.name = "SpellCast", .duration = 0.65f};
        clip.channels.push_back(make_rot_channel(
            kSlotChest, {0.0f, 0.32f, 0.65f},
            {{-8.0f, 0.0f, 0.0f}, {-14.0f, 0.0f, 0.0f}, {-8.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotLeftUpperArm, {0.0f, 0.32f, 0.65f},
            {{78.0f, 16.0f, -14.0f}, {96.0f, 22.0f, -18.0f}, {78.0f, 16.0f, -14.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotRightUpperArm, {0.0f, 0.32f, 0.65f},
            {{78.0f, -16.0f, 14.0f}, {96.0f, -22.0f, 18.0f}, {78.0f, -16.0f, 14.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotLeftForeArm, {0.0f, 0.32f, 0.65f},
            {{24.0f, 0.0f, 0.0f}, {36.0f, 0.0f, 0.0f}, {24.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotRightForeArm, {0.0f, 0.32f, 0.65f},
            {{24.0f, 0.0f, 0.0f}, {36.0f, 0.0f, 0.0f}, {24.0f, 0.0f, 0.0f}}));
        asset.clips.push_back(std::move(clip));
    }

    // 8: CombatWound（受击后仰硬直，0.32s）
    {
        AnimationClip clip{.name = "CombatWound", .duration = 0.32f};
        clip.channels.push_back(make_rot_channel(
            kSlotSpine, {0.0f, 0.10f, 0.32f},
            {{0.0f, 0.0f, 0.0f}, {22.0f, -10.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotHead, {0.0f, 0.10f, 0.32f},
            {{0.0f, 0.0f, 0.0f}, {26.0f, 8.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotLeftUpperArm, {0.0f, 0.10f, 0.32f},
            {{2.0f, 0.0f, -12.0f}, {-26.0f, 0.0f, -24.0f}, {2.0f, 0.0f, -12.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotRightUpperArm, {0.0f, 0.10f, 0.32f},
            {{2.0f, 0.0f, 12.0f}, {-26.0f, 0.0f, 24.0f}, {2.0f, 0.0f, 12.0f}}));
        asset.clips.push_back(std::move(clip));
    }

    // 9: Death（倒地阵亡，0.70s）
    {
        AnimationClip clip{.name = "Death", .duration = 0.70f};
        clip.channels.push_back(make_pos_channel(
            kSlotHips, {0.0f, 0.35f, 0.70f},
            {{0.0f, 0.92f, 0.0f}, {0.0f, 0.56f, -0.25f}, {0.0f, 0.18f, -0.45f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotHips, {0.0f, 0.35f, 0.70f},
            {{0.0f, 0.0f, 0.0f}, {45.0f, 0.0f, 0.0f}, {86.0f, 0.0f, 0.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotLeftUpperArm, {0.0f, 0.70f},
            {{2.0f, 0.0f, -12.0f}, {25.0f, 0.0f, -48.0f}}));
        clip.channels.push_back(make_rot_channel(
            kSlotRightUpperArm, {0.0f, 0.70f},
            {{2.0f, 0.0f, 12.0f}, {20.0f, 0.0f, 48.0f}}));
        asset.clips.push_back(std::move(clip));
    }

    append_swim_clips(asset);
    return asset;
}

static void resolve_swim_clips(LocomotionClipBindings& out, const SkeletonAsset& asset,
                               const CharacterControllerComponent* cc) {
    // 忽略导出器附加的编号、空格与下划线，避免把 SwimBackwards 当成 Swim。
    // 优先匹配所有剪辑的稳定 ID，未命中时再回退匹配显示名称，防止重命名冲突。
    auto normalize = [](std::string_view key) {
        auto name = to_lower_ascii(key);
        if (const auto suffix = name.find('('); suffix != std::string::npos) name.resize(suffix);
        std::erase_if(name, [](char ch) { return ch == ' ' || ch == '_' || ch == '-'; });
        return name;
    };
    std::vector<std::string> stable_names;
    std::vector<std::string> display_names;
    stable_names.reserve(asset.clips.size());
    display_names.reserve(asset.clips.size());
    for (const auto& clip : asset.clips) {
        stable_names.push_back(normalize(clip_stable_id(clip)));
        display_names.push_back(normalize(clip.name));
    }
    const auto pick = [&](const std::string CharacterControllerComponent::* slot,
                          std::initializer_list<std::string_view> aliases) -> std::optional<usize> {
        if (cc) {
            if (auto idx = find_clip_by_name(asset, cc->*slot)) return idx;
        }
        for (auto alias : aliases) {
            for (usize i = 0; i < stable_names.size(); ++i) {
                if (stable_names[i] == alias) return i;
            }
        }
        for (auto alias : aliases) {
            for (usize i = 0; i < display_names.size(); ++i) {
                if (display_names[i] == alias) return i;
            }
        }
        return std::nullopt;
    };
    const auto idle = pick(&CharacterControllerComponent::swim_idle_clip_name, {"swimidle", "treadwater", "idleswim"});
    const auto swim = pick(&CharacterControllerComponent::swim_clip_name, {"swim", "swimforward", "swimming", "swimrun"});
    out.swim_clip = swim.value_or(idle.value_or(out.idle_clip));
    out.swim_idle_clip = idle.value_or(out.swim_clip);
    out.swim_back_clip = pick(&CharacterControllerComponent::swim_back_clip_name,
        {"swimbackwards", "swimbackward", "swimback"}).value_or(out.swim_clip);
    out.swim_left_clip = pick(&CharacterControllerComponent::swim_left_clip_name, {"swimleft"}).value_or(out.swim_clip);
    out.swim_right_clip = pick(&CharacterControllerComponent::swim_right_clip_name, {"swimright"}).value_or(out.swim_clip);
}

LocomotionClipBindings resolve_locomotion_clips(const SkeletonAsset& asset) noexcept {
    LocomotionClipBindings out{};
    if (asset.clips.empty()) {
        return out;
    }

    std::vector<std::string> lower_names;
    std::vector<std::string> display_names;
    for (const auto& c : asset.clips) {
        lower_names.push_back(to_lower_ascii(clip_stable_id(c)));
        display_names.push_back(to_lower_ascii(c.name));
    }
    using Tokens = std::span<const std::string_view>;
    const auto match = [&](Tokens exact, Tokens prefix, Tokens part, Tokens excluded) {
        auto idx = find_clip_by_priority(lower_names, exact, prefix, part, excluded);
        return idx ? idx : find_clip_by_priority(display_names, exact, prefix, part, excluded);
    };

    const std::array<std::string_view, 2> idle_exact{"stand", "idle"};
    const std::array<std::string_view, 2> idle_prefix{"stand", "idle"};
    const std::array<std::string_view, 2> idle_sub{"stand", "idle"};
    const std::array<std::string_view, 4> idle_excl{"wound", "dead", "stun", "combat"};
    if (auto idx = match(idle_exact, idle_prefix, idle_sub, idle_excl)) {
        out.idle_clip = *idx;
    } else {
        out.idle_clip = std::min(asset.default_clip_index, asset.clips.size() - 1u);
    }

    const std::array<std::string_view, 1> walk_exact{"walk"};
    const std::array<std::string_view, 1> walk_prefix{"walk"};
    const std::array<std::string_view, 1> walk_sub{"walk"};
    const std::array<std::string_view, 3> dir_excl{"back", "left", "right"};
    if (auto idx = match(walk_exact, walk_prefix, walk_sub, dir_excl)) {
        out.walk_clip = *idx;
        out.has_walk = true;
    } else {
        out.walk_clip = out.idle_clip;
    }

    const std::array<std::string_view, 1> run_exact{"run"};
    const std::array<std::string_view, 1> run_prefix{"run"};
    const std::array<std::string_view, 2> run_sub{"run", "sprint"};
    if (auto idx = match(run_exact, run_prefix, run_sub, dir_excl)) {
        out.run_clip = *idx;
        out.has_run = true;
    } else {
        out.run_clip = out.has_walk ? out.walk_clip : out.idle_clip;
    }

    const std::array<std::string_view, 4> sprint_exact{"sprint", "fastrun", "fast_run", "dash"};
    const std::array<std::string_view, 3> sprint_prefix{"sprint", "fastrun", "fast_run"};
    if (auto idx = match(sprint_exact, sprint_prefix, sprint_prefix, dir_excl)) {
        out.sprint_clip = *idx;
        out.has_sprint = true;
    } else {
        out.sprint_clip = out.run_clip;
    }

    const std::array<std::string_view, 6> strafe_l_exact{
        "leftstrafe", "strafeleft", "walkleft", "runleft", "left_strafe", "strafe_left"};
    const std::array<std::string_view, 4> strafe_l_prefix{"leftstrafe", "strafeleft", "walkleft", "runleft"};
    const std::array<std::string_view, 1> swim_excl{"swim"};
    if (auto idx = match(strafe_l_exact, strafe_l_prefix, strafe_l_prefix, swim_excl)) {
        out.strafe_left_clip = *idx;
        out.has_strafe_left = true;
    } else {
        out.strafe_left_clip = out.walk_clip;
    }

    const std::array<std::string_view, 6> strafe_r_exact{
        "rightstrafe", "straferight", "walkright", "runright", "right_strafe", "strafe_right"};
    const std::array<std::string_view, 4> strafe_r_prefix{"rightstrafe", "straferight", "walkright", "runright"};
    if (auto idx = match(strafe_r_exact, strafe_r_prefix, strafe_r_prefix, swim_excl)) {
        out.strafe_right_clip = *idx;
        out.has_strafe_right = true;
    } else {
        out.strafe_right_clip = out.walk_clip;
    }

    const std::array<std::string_view, 6> back_exact{
        "walkbackwards", "walk_backwards", "walkback", "walk_back", "runbackwards", "backpedal"};
    const std::array<std::string_view, 4> back_prefix{"walkback", "walk_back", "runback", "backpedal"};
    const std::array<std::string_view, 4> back_sub{"walkback", "walk_back", "runback", "backpedal"};
    if (auto idx = match(back_exact, back_prefix, back_sub, {})) {
        out.backward_clip = *idx;
        out.has_backward = true;
    } else {
        out.backward_clip = out.walk_clip;
    }

    const std::array<std::string_view, 2> jump_exact{"jump", "fall"};
    const std::array<std::string_view, 2> jump_prefix{"jump", "fall"};
    const std::array<std::string_view, 2> jump_sub{"jump", "fall"};
    const std::array<std::string_view, 4> jump_excl{"start", "end", "land", "double"};
    if (auto idx = match(jump_exact, jump_prefix, jump_sub, jump_excl)) {
        out.jump_clip = *idx;
        out.has_jump = true;
    } else {
        out.jump_clip = out.idle_clip;
    }

    const std::array<std::string_view, 2> js_exact{"jumpstart", "jump_start"};
    const std::array<std::string_view, 2> js_prefix{"jumpstart", "jump_start"};
    if (auto idx = match(js_exact, js_prefix, js_prefix, {})) {
        out.jump_start_clip = *idx;
        out.has_jump_start = true;
        if (!out.has_jump) {
            out.jump_clip = *idx;
            out.has_jump = true;
        }
    }

    const std::array<std::string_view, 5> je_exact{"jumpend", "jump_end", "jumpland", "jump_land", "land"};
    const std::array<std::string_view, 5> je_prefix{"jumpend", "jump_end", "jumpland", "jump_land", "land"};
    if (auto idx = match(je_exact, je_prefix, je_prefix, {})) {
        out.jump_end_clip = *idx;
        out.has_jump_end = true;
    }

    const std::array<std::string_view, 7> atk_exact{
        "attack1h", "attack2h", "attackunarmed", "attack", "slash", "spellcast", "wave"};
    const std::array<std::string_view, 4> atk_prefix{"attack", "slash", "spell", "wave"};
    const std::array<std::string_view, 4> atk_sub{"attack", "slash", "spellcast", "wave"};
    if (auto idx = match(atk_exact, atk_prefix, atk_sub, {})) {
        out.attack_clip = *idx;
        out.has_attack = true;
    } else {
        out.attack_clip = out.idle_clip;
    }

    const std::array<std::string_view, 5> cast_exact{
        "spellcastdirected", "spellcastomni", "channelcastdirected", "spellcast", "cast"};
    const std::array<std::string_view, 4> cast_prefix{"spellcast", "channelcast", "cast", "spell"};
    const std::array<std::string_view, 3> cast_sub{"spellcast", "channelcast", "cast"};
    if (auto idx = match(cast_exact, cast_prefix, cast_sub, {})) {
        out.cast_clip = *idx;
        out.has_cast = true;
    } else {
        out.cast_clip = out.attack_clip;
    }

    const std::array<std::string_view, 4> hit_exact{"combatwound", "wound", "hit", "hurt"};
    const std::array<std::string_view, 4> hit_prefix{"combatwound", "wound", "hit", "hurt"};
    const std::array<std::string_view, 4> hit_sub{"combatwound", "wound", "hit", "hurt"};
    if (auto idx = match(hit_exact, hit_prefix, hit_sub, {})) {
        out.hit_clip = *idx;
        out.has_hit = true;
    } else {
        out.hit_clip = out.idle_clip;
    }

    const std::array<std::string_view, 3> death_exact{"death", "dead", "die"};
    const std::array<std::string_view, 3> death_prefix{"death", "dead", "die"};
    const std::array<std::string_view, 3> death_sub{"death", "dead", "die"};
    const std::array<std::string_view, 1> death_excl{"stand"};
    if (auto idx = match(death_exact, death_prefix, death_sub, death_excl)) {
        out.death_clip = *idx;
        out.has_death = true;
    } else {
        out.death_clip = out.idle_clip;
    }

    resolve_swim_clips(out, asset, nullptr);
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
    if (auto idx = find_clip_by_name(asset, cc.sprint_clip_name)) {
        out.sprint_clip = *idx;
        out.has_sprint = true;
    }
    if (auto idx = find_clip_by_name(asset, cc.backward_clip_name)) {
        out.backward_clip = *idx;
        out.has_backward = true;
    }
    if (auto idx = find_clip_by_name(asset, cc.strafe_left_clip_name)) {
        out.strafe_left_clip = *idx;
        out.has_strafe_left = true;
    }
    if (auto idx = find_clip_by_name(asset, cc.strafe_right_clip_name)) {
        out.strafe_right_clip = *idx;
        out.has_strafe_right = true;
    }
    if (auto idx = find_clip_by_name(asset, cc.jump_clip_name)) {
        out.jump_clip = *idx;
        out.has_jump = true;
    }
    if (auto idx = find_clip_by_name(asset, cc.jump_start_clip_name)) {
        out.jump_start_clip = *idx;
        out.has_jump_start = true;
    }
    if (auto idx = find_clip_by_name(asset, cc.jump_end_clip_name)) {
        out.jump_end_clip = *idx;
        out.has_jump_end = true;
    }
    if (auto idx = find_clip_by_name(asset, cc.attack_clip_name)) {
        out.attack_clip = *idx;
        out.has_attack = true;
    }
    if (auto idx = find_clip_by_name(asset, cc.cast_clip_name)) {
        out.cast_clip = *idx;
        out.has_cast = true;
    }
    if (auto idx = find_clip_by_name(asset, cc.hit_clip_name)) {
        out.hit_clip = *idx;
        out.has_hit = true;
    }
    if (auto idx = find_clip_by_name(asset, cc.death_clip_name)) {
        out.death_clip = *idx;
        out.has_death = true;
    }
    resolve_swim_clips(out, asset, &cc);
    return out;
}

std::string resolve_socket_bone_name(
    const SkeletonAsset& asset,
    std::span<const std::string_view> preferred,
    std::string_view fallback_substring) {
    if (asset.skeleton.joints.empty()) {
        return {};
    }

    static constexpr std::array<std::string_view, 13> kDefaultPreferred{
        "r_hand_anchor", "hand_anchor.r", "weapon_r", "WeaponR",
        "RightHand", "hand.r", "Hand_R", "HandR", "R_Hand",
        "WristR", "RightWrist", "bone_hand_r", "Crown",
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

std::string resolve_left_socket_bone_name(
    const SkeletonAsset& asset,
    std::span<const std::string_view> preferred,
    std::string_view fallback_substring) {
    static constexpr std::array<std::string_view, 12> kLeftPreferred{
        "l_hand_anchor", "hand_anchor.l", "weapon_l", "WeaponL",
        "LeftHand", "hand.l", "Hand_L", "HandL", "L_Hand",
        "WristL", "LeftWrist", "bone_hand_l",
    };
    return resolve_socket_bone_name(
        asset,
        preferred.empty() ? std::span<const std::string_view>{kLeftPreferred} : preferred,
        fallback_substring);
}

WeaponSocketPose resolve_weapon_socket_pose(
    const SkeletonAsset& asset,
    bool is_left,
    bool is_greatsword) {
    WeaponSocketPose pose{};
    pose.bone_name = is_left
        ? resolve_left_socket_bone_name(asset)
        : resolve_socket_bone_name(asset);
    const std::string lc = to_lower_ascii(pose.bone_name);
    if (lc.find("anchor") != std::string::npos || lc.find("weapon") != std::string::npos) {
        pose.local_euler_deg = {is_left ? 90.0f : -90.0f, 0.0f, 0.0f};
        pose.local_offset = {0.0f, 0.0f, is_greatsword ? -0.59f : (is_left ? 0.34f : -0.34f)};
    } else if (lc.ends_with(".r") || lc.ends_with(".l")) {
        // Blender / DAZ / FF7 高模手骨风格
        pose.local_euler_deg = {90.0f, 0.0f, 0.0f};
        pose.local_offset = {0.0f, 0.06f, is_greatsword ? 0.52f : 0.32f};
    } else {
        // 传统 WoW / 程序化骨架风格
        pose.local_euler_deg = {-65.0f, 0.0f, 0.0f};
        pose.local_offset = is_greatsword
            ? math::Vec3{0.0f, -0.57f, 0.38f}
            : math::Vec3{0.0f, -0.35f, 0.22f};
    }
    return pose;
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
    sm.add_state({"WalkBack", bindings.has_backward ? bindings.backward_clip : bindings.walk_clip, 1.0f, true});
    sm.add_state({"Jump", bindings.jump_clip, 1.0f, true});
    if (bindings.has_jump_start) {
        sm.add_state({"JumpStart", bindings.jump_start_clip, 1.0f, false});
    }
    if (bindings.has_jump_end) {
        sm.add_state({"JumpEnd", bindings.jump_end_clip, 1.0f, false});
    }
    sm.add_state({"Attack", bindings.attack_clip, 1.0f, false});
    sm.add_state({"Cast", bindings.has_cast ? bindings.cast_clip : bindings.attack_clip, 1.0f, true});
    sm.add_state({"Hit", bindings.has_hit ? bindings.hit_clip : bindings.idle_clip, 1.0f, false});
    sm.add_state({"Death", bindings.has_death ? bindings.death_clip : bindings.idle_clip, 1.0f, false});

    sm.add_state({"SwimIdle", bindings.swim_idle_clip, 1.0f, true});
    sm.add_state({"Swim", bindings.swim_clip, 1.0f, true});
    sm.add_state({"SwimBack", bindings.swim_back_clip, 1.0f, true});
    sm.add_state({"SwimLeft", bindings.swim_left_clip, 1.0f, true});
    sm.add_state({"SwimRight", bindings.swim_right_clip, 1.0f, true});

    // 显式存活状态集合，避免使用 "*" 通配符让 Death 状态被误触发切出
    const std::initializer_list<std::string_view> kAliveStates =
        bindings.has_jump_end
            ? std::initializer_list<std::string_view>{"Idle", "Walk", "Run", "WalkBack", "Jump", "JumpEnd", "Attack", "Cast", "Hit"}
            : std::initializer_list<std::string_view>{"Idle", "Walk", "Run", "WalkBack", "Jump", "Attack", "Cast", "Hit"};
    const std::initializer_list<std::string_view> kGroundStates =
        bindings.has_jump_end
            ? std::initializer_list<std::string_view>{"Idle", "Walk", "Run", "WalkBack", "JumpEnd"}
            : std::initializer_list<std::string_view>{"Idle", "Walk", "Run", "WalkBack"};

    // 1. 最高优先级：死亡锁定与复活
    sm.add_transition({"*", "Death", "dead", true, false, 0.12f, TransitionCompare::BoolOrTrigger, 0.0f});
    sm.add_transition({"Death", "Idle", "dead", false, false, 0.18f, TransitionCompare::BoolOrTrigger, 0.0f});

    // 水中状态优先于离地跳跃，离水时区分跃出和走上岸。
    for (const std::string name : {"SwimIdle", "Swim", "SwimBack", "SwimLeft", "SwimRight"}) {
        sm.add_transition({name, "Hit", "hit", true, true, 0.08f});
        sm.add_transition({name, "Attack", "attack", true, true, 0.10f});
        sm.add_transition({name, "Jump", "jump", true, true, 0.10f});
        sm.add_transition({name, "Idle", "swimming", false, false, 0.16f});
    }
    for (const auto& state : sm.states) {
        if (state.name == "Death" || state.name == "Attack" || state.name == "Hit" || state.name == "Cast") continue;
        for (const std::string target : {"SwimIdle", "Swim", "SwimBack", "SwimLeft", "SwimRight"}) {
            if (target != state.name) sm.add_transition({state.name, target, target, true, false, 0.16f});
        }
    }

    // 2. 战斗动作：受击、施法、普攻（仅允许存活状态进入）
    for (const auto st_name : kAliveStates) {
        if (st_name != "Hit") {
            sm.add_transition({std::string{st_name}, "Hit", "hit", true, true, 0.08f, TransitionCompare::BoolOrTrigger, 0.0f});
        }
    }
    sm.add_transition({"Hit", "Idle", "", true, false, 0.14f, TransitionCompare::OnClipFinished, 0.0f});

    for (const auto st_name : kGroundStates) {
        sm.add_transition({std::string{st_name}, "Cast", "casting", true, false, 0.12f, TransitionCompare::BoolOrTrigger, 0.0f});
    }
    sm.add_transition({"Cast", "Idle", "casting", false, false, 0.14f, TransitionCompare::BoolOrTrigger, 0.0f});

    for (const auto st_name : kAliveStates) {
        if (st_name != "Attack") {
            sm.add_transition({std::string{st_name}, "Attack", "attack", true, true, 0.10f, TransitionCompare::BoolOrTrigger, 0.0f});
        }
    }
    sm.add_transition({"Attack", "Idle", "", true, false, 0.16f, TransitionCompare::OnClipFinished, 0.0f});

    // 3. 跳跃三段衔接（JumpStart -> Jump -> JumpEnd -> Walk/Idle）
    if (bindings.has_jump_start) {
        for (const auto st_name : kGroundStates) {
            sm.add_transition({std::string{st_name}, "JumpStart", "jump", true, true, 0.08f, TransitionCompare::BoolOrTrigger, 0.0f});
        }
        sm.add_transition({"JumpStart", "Jump", "", true, false, 0.10f, TransitionCompare::OnClipFinished, 0.0f});
    } else {
        for (const auto st_name : kAliveStates) {
            if (st_name != "Jump") {
                sm.add_transition({std::string{st_name}, "Jump", "jump", true, true, 0.10f, TransitionCompare::BoolOrTrigger, 0.0f});
            }
        }
    }

    for (const auto st_name : std::initializer_list<std::string_view>{"Idle", "Walk", "Run", "WalkBack"}) {
        sm.add_transition({std::string{st_name}, "Jump", "grounded", false, false, 0.14f, TransitionCompare::BoolOrTrigger, 0.0f});
    }

    if (bindings.has_jump_end) {
        sm.add_transition({"Jump", "JumpEnd", "grounded", true, false, 0.08f, TransitionCompare::BoolOrTrigger, 0.0f});
        if (bindings.has_jump_start) {
            sm.add_transition({"JumpStart", "JumpEnd", "grounded", true, false, 0.08f, TransitionCompare::BoolOrTrigger, 0.0f});
        }
        // 落地移动立即打断缓冲后摇
        sm.add_transition({"JumpEnd", "Walk", "speed", true, false, 0.12f, TransitionCompare::FloatGreaterEqual, walk_threshold});
        sm.add_transition({"JumpEnd", "Idle", "", true, false, 0.16f, TransitionCompare::OnClipFinished, 0.0f});
    } else {
        sm.add_transition({"Jump", "Idle", "grounded", true, false, 0.14f, TransitionCompare::BoolOrTrigger, 0.0f});
    }

    // 4. 倒退移动优先级高于速度融合，避免按 S 误进 Walk/Run
    sm.add_transition({"Idle", "WalkBack", "backward", true, false, 0.14f, TransitionCompare::BoolOrTrigger, 0.0f});
    sm.add_transition({"Walk", "WalkBack", "backward", true, false, 0.14f, TransitionCompare::BoolOrTrigger, 0.0f});
    sm.add_transition({"Run", "WalkBack", "backward", true, false, 0.14f, TransitionCompare::BoolOrTrigger, 0.0f});
    sm.add_transition({"WalkBack", "Idle", "backward", false, false, 0.16f, TransitionCompare::BoolOrTrigger, 0.0f});

    // 5. 速度阈值驱动的 Idle <-> Walk <-> Run 移动融合（更严格的 Run->Idle 须优先于 Run->Walk）
    sm.add_transition({"Idle", "Walk", "speed", true, false, 0.18f, TransitionCompare::FloatGreaterEqual, walk_threshold});
    sm.add_transition({"Walk", "Run", "speed", true, false, 0.18f, TransitionCompare::FloatGreaterEqual, run_threshold});
    sm.add_transition({"Run", "Idle", "speed", true, false, 0.22f, TransitionCompare::FloatLess, walk_threshold});
    sm.add_transition({"Run", "Walk", "speed", true, false, 0.20f, TransitionCompare::FloatLess, run_threshold});
    sm.add_transition({"Walk", "Idle", "speed", true, false, 0.20f, TransitionCompare::FloatLess, walk_threshold});

    sm.set_float("speed", 0.0f);
    sm.set_bool("moving", false);
    sm.set_bool("running", false);
    sm.set_bool("backward", false);
    sm.set_bool("grounded", true);
    sm.set_bool("falling", false);
    sm.set_bool("casting", false);
    sm.set_bool("dead", false);

    if (anim.asset) {
        sync_animator_clip_references(anim);
    }
    anim.clip_index = bindings.idle_clip;
    anim.time_sec = 0.0f;
    anim.speed = 1.0f;
    anim.looping = true;
    anim.playing = true;
    anim.blending = false;
    advance_animator(anim, 0.0f);
}

BlendSpace build_locomotion_blend_space(
    const SkeletonAsset& asset,
    const LocomotionClipBindings& bindings,
    const CharacterControllerComponent& cc,
    bool force_2d) {
    BlendSpace bs{};
    bs.name = "Locomotion";
    bs.phase_sync = true;

    auto id_of = [&](usize idx) -> std::string {
        if (asset.clips.empty()) return {};
        return std::string{clip_stable_id(asset.clips[std::min(idx, asset.clips.size() - 1u)])};
    };

    const bool use_2d = force_2d || bindings.has_backward || bindings.has_strafe_left || bindings.has_strafe_right;
    const f32 walk_s = std::max(0.1f, cc.walk_speed);
    const f32 run_s = std::max(walk_s + 0.1f, cc.run_speed);
    const f32 sprint_s = std::max(run_s + 0.1f, cc.sprint_speed);
    const f32 back_s = std::max(0.1f, cc.backward_speed);
    const f32 strafe_s = std::max(0.1f, cc.strafe_speed);

    if (use_2d) {
        bs.type = BlendSpaceType::Blend2D;
        bs.param_x = "move_x";
        bs.param_y = "move_y";
        bs.samples.push_back({id_of(bindings.idle_clip), {0.0f, 0.0f}, 1.0f, false});
        if (bindings.has_walk) {
            bs.samples.push_back({id_of(bindings.walk_clip), {0.0f, walk_s}, 1.0f, true});
        }
        if (bindings.has_run) {
            bs.samples.push_back({id_of(bindings.run_clip), {0.0f, run_s}, 1.0f, true});
        }
        if (bindings.has_sprint) {
            bs.samples.push_back({id_of(bindings.sprint_clip), {0.0f, sprint_s}, 1.0f, true});
        }
        if (bindings.has_backward) {
            bs.samples.push_back({id_of(bindings.backward_clip), {0.0f, -back_s}, 1.0f, true});
        }
        if (bindings.has_strafe_left) {
            bs.samples.push_back({id_of(bindings.strafe_left_clip), {-strafe_s, 0.0f}, 1.0f, true});
        }
        if (bindings.has_strafe_right) {
            bs.samples.push_back({id_of(bindings.strafe_right_clip), {strafe_s, 0.0f}, 1.0f, true});
        }
    } else {
        bs.type = BlendSpaceType::Blend1D;
        bs.param_x = "speed";
        bs.param_y = "move_y";
        bs.samples.push_back({id_of(bindings.idle_clip), {0.0f, 0.0f}, 1.0f, false});
        if (bindings.has_walk) {
            bs.samples.push_back({id_of(bindings.walk_clip), {walk_s, 0.0f}, 1.0f, true});
        }
        if (bindings.has_run) {
            bs.samples.push_back({id_of(bindings.run_clip), {run_s, 0.0f}, 1.0f, true});
        }
        if (bindings.has_sprint) {
            bs.samples.push_back({id_of(bindings.sprint_clip), {sprint_s, 0.0f}, 1.0f, true});
        }
    }

    math::Vec2 min_b{0.0f, 0.0f}, max_b{0.0f, 0.0f};
    for (const auto& s : bs.samples) {
        min_b.x = std::min(min_b.x, s.position.x);
        min_b.y = std::min(min_b.y, s.position.y);
        max_b.x = std::max(max_b.x, s.position.x);
        max_b.y = std::max(max_b.y, s.position.y);
    }
    if (max_b.x <= min_b.x) max_b.x = min_b.x + 1.0f;
    if (bs.type == BlendSpaceType::Blend2D && max_b.y <= min_b.y) max_b.y = min_b.y + 1.0f;
    bs.min_bounds = min_b;
    bs.max_bounds = max_b;
    return bs;
}

void apply_character_locomotion(
    AnimatorComponent& anim,
    const CharacterControllerComponent& cc) {
    if (!anim.asset) {
        return;
    }
    const auto bindings = resolve_locomotion_clips(*anim.asset, cc);
    if (!cc.use_blend_space) {
        configure_locomotion_state_machine(anim, bindings, cc.walk_threshold, cc.run_threshold);
        return;
    }

    // Blend Space 模式：地面由连续混合空间驱动，保留跳跃/战斗/游泳状态与转移
    BlendSpace bs = build_locomotion_blend_space(*anim.asset, bindings, cc);
    i32 bs_idx = -1;
    for (usize i = 0; i < anim.blend_spaces.size(); ++i) {
        if (anim.blend_spaces[i].name == "Locomotion") {
            anim.blend_spaces[i] = std::move(bs);
            bs_idx = static_cast<i32>(i);
            break;
        }
    }
    if (bs_idx < 0) {
        bs_idx = static_cast<i32>(anim.blend_spaces.size());
        anim.blend_spaces.push_back(std::move(bs));
    }

    auto& sm = anim.state_machine;
    sm.states.clear();
    sm.transitions.clear();
    sm.bool_params.clear();
    sm.float_params.clear();
    sm.triggers.clear();
    sm.current_state = 0;

    sm.add_state({"Locomotion", bindings.idle_clip, 1.0f, true, bs_idx});
    sm.add_state({"Jump", bindings.jump_clip, 1.0f, true});
    if (bindings.has_jump_start) sm.add_state({"JumpStart", bindings.jump_start_clip, 1.0f, false});
    if (bindings.has_jump_end) sm.add_state({"JumpEnd", bindings.jump_end_clip, 1.0f, false});
    sm.add_state({"Attack", bindings.attack_clip, 1.0f, false});
    sm.add_state({"Cast", bindings.has_cast ? bindings.cast_clip : bindings.attack_clip, 1.0f, true});
    sm.add_state({"Hit", bindings.has_hit ? bindings.hit_clip : bindings.idle_clip, 1.0f, false});
    sm.add_state({"Death", bindings.has_death ? bindings.death_clip : bindings.idle_clip, 1.0f, false});
    sm.add_state({"SwimIdle", bindings.swim_idle_clip, 1.0f, true});
    sm.add_state({"Swim", bindings.swim_clip, 1.0f, true});
    sm.add_state({"SwimBack", bindings.swim_back_clip, 1.0f, true});
    sm.add_state({"SwimLeft", bindings.swim_left_clip, 1.0f, true});
    sm.add_state({"SwimRight", bindings.swim_right_clip, 1.0f, true});

    const std::initializer_list<std::string_view> kAliveStates =
        bindings.has_jump_end
            ? std::initializer_list<std::string_view>{"Locomotion", "Jump", "JumpEnd", "Attack", "Cast", "Hit"}
            : std::initializer_list<std::string_view>{"Locomotion", "Jump", "Attack", "Cast", "Hit"};
    const std::initializer_list<std::string_view> kGroundStates =
        bindings.has_jump_end
            ? std::initializer_list<std::string_view>{"Locomotion", "JumpEnd"}
            : std::initializer_list<std::string_view>{"Locomotion"};

    sm.add_transition({"*", "Death", "dead", true, false, 0.12f, TransitionCompare::BoolOrTrigger, 0.0f});
    sm.add_transition({"Death", "Locomotion", "dead", false, false, 0.18f, TransitionCompare::BoolOrTrigger, 0.0f});

    for (const std::string name : {"SwimIdle", "Swim", "SwimBack", "SwimLeft", "SwimRight"}) {
        sm.add_transition({name, "Hit", "hit", true, true, 0.08f});
        sm.add_transition({name, "Attack", "attack", true, true, 0.10f});
        sm.add_transition({name, "Jump", "jump", true, true, 0.10f});
        sm.add_transition({name, "Locomotion", "swimming", false, false, 0.16f});
    }
    for (const auto& state : sm.states) {
        if (state.name == "Death" || state.name == "Attack" || state.name == "Hit" || state.name == "Cast") continue;
        for (const std::string target : {"SwimIdle", "Swim", "SwimBack", "SwimLeft", "SwimRight"}) {
            if (target != state.name) sm.add_transition({state.name, target, target, true, false, 0.16f});
        }
    }

    for (const auto st_name : kAliveStates) {
        if (st_name != "Hit") sm.add_transition({std::string{st_name}, "Hit", "hit", true, true, 0.08f});
    }
    sm.add_transition({"Hit", "Locomotion", "", true, false, 0.14f, TransitionCompare::OnClipFinished, 0.0f});

    for (const auto st_name : kGroundStates) {
        sm.add_transition({std::string{st_name}, "Cast", "casting", true, false, 0.12f});
    }
    sm.add_transition({"Cast", "Locomotion", "casting", false, false, 0.14f});

    for (const auto st_name : kAliveStates) {
        if (st_name != "Attack") sm.add_transition({std::string{st_name}, "Attack", "attack", true, true, 0.10f});
    }
    sm.add_transition({"Attack", "Locomotion", "", true, false, 0.16f, TransitionCompare::OnClipFinished, 0.0f});

    if (bindings.has_jump_start) {
        for (const auto st_name : kGroundStates) {
            sm.add_transition({std::string{st_name}, "JumpStart", "jump", true, true, 0.08f});
        }
        sm.add_transition({"JumpStart", "Jump", "", true, false, 0.10f, TransitionCompare::OnClipFinished, 0.0f});
    } else {
        for (const auto st_name : kAliveStates) {
            if (st_name != "Jump") sm.add_transition({std::string{st_name}, "Jump", "jump", true, true, 0.10f});
        }
    }
    sm.add_transition({"Locomotion", "Jump", "grounded", false, false, 0.14f});

    if (bindings.has_jump_end) {
        sm.add_transition({"Jump", "JumpEnd", "grounded", true, false, 0.08f});
        if (bindings.has_jump_start) sm.add_transition({"JumpStart", "JumpEnd", "grounded", true, false, 0.08f});
        sm.add_transition({"JumpEnd", "Locomotion", "speed", true, false, 0.12f, TransitionCompare::FloatGreaterEqual, cc.walk_threshold});
        sm.add_transition({"JumpEnd", "Locomotion", "", true, false, 0.16f, TransitionCompare::OnClipFinished, 0.0f});
    } else {
        sm.add_transition({"Jump", "Locomotion", "grounded", true, false, 0.14f});
    }

    sm.set_float("speed", 0.0f);
    sm.set_float("move_x", 0.0f);
    sm.set_float("move_y", 0.0f);
    sm.set_bool("moving", false);
    sm.set_bool("running", false);
    sm.set_bool("backward", false);
    sm.set_bool("grounded", true);
    sm.set_bool("falling", false);
    sm.set_bool("casting", false);
    sm.set_bool("dead", false);

    sync_animator_clip_references(anim);
    anim.clip_index = bindings.idle_clip;
    anim.time_sec = 0.0f;
    anim.blend_phase = 0.0f;
    anim.blend_unsynced_time = 0.0f;
    anim.speed = 1.0f;
    anim.looping = true;
    anim.playing = true;
    anim.blending = false;
    advance_animator(anim, 0.0f);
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
    const math::Vec3 world_pos = target_tf->render_matrix().cols[3].xyz();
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
    // 进入播放时从预览距离继续平滑，避免先向旧预设距离回缩。
    arm.smoothed_target_arm_length = target_arm_len;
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

f32 estimate_model_yaw_offset_deg(const SkeletonAsset& asset) noexcept {
    const auto& joints = asset.skeleton.joints;
    const usize n = joints.size();
    if (n == 0) {
        return 0.0f;
    }

    // 1. 记忆化计算全部骨骼在静息姿态下的全局坐标（兼容乱序父子索引与防循环）
    std::vector<math::Mat4> globals(n, math::Mat4::identity());
    std::vector<u8> state(n, 0); // 0=未计算, 1=计算中, 2=已完成

    auto eval_global = [&](auto& self, usize idx) -> const math::Mat4& {
        if (state[idx] == 2) {
            return globals[idx];
        }
        if (state[idx] == 1) {
            return globals[idx];
        }
        state[idx] = 1;
        const math::Mat4 local = joints[idx].pre_transform * joints[idx].rest_local.to_mat4();
        const i32 p = joints[idx].parent_index;
        if (p >= 0 && static_cast<usize>(p) < n && static_cast<usize>(p) != idx) {
            globals[idx] = self(self, static_cast<usize>(p)) * local;
        } else {
            globals[idx] = local;
        }
        state[idx] = 2;
        return globals[idx];
    };

    std::vector<math::Vec3> positions(n, math::Vec3::zero());
    for (usize i = 0; i < n; ++i) {
        positions[i] = eval_global(eval_global, i).cols[3].xyz();
    }

    // 2. 主信号：左右对称骨骼对指向局部右向 (+Right)，由 Up × Right 得局部正前方
    struct SidePair {
        bool has_l{false};
        bool has_r{false};
        math::Vec3 pos_l{math::Vec3::zero()};
        math::Vec3 pos_r{math::Vec3::zero()};
    };
    std::unordered_map<std::string, SidePair> pairs;
    for (usize i = 0; i < n; ++i) {
        const auto info = parse_symmetric_bone_side(joints[i].name);
        if (!info) continue;
        auto& pair = pairs[info->stem];
        if (info->side == 'L' && !pair.has_l) {
            pair.has_l = true;
            pair.pos_l = positions[i];
        } else if (info->side == 'R' && !pair.has_r) {
            pair.has_r = true;
            pair.pos_r = positions[i];
        }
    }

    math::Vec3 right_sum = math::Vec3::zero();
    for (const auto& [stem, pair] : pairs) {
        (void)stem;
        if (!pair.has_l || !pair.has_r) continue;
        const f32 dx = pair.pos_r.x - pair.pos_l.x;
        const f32 dz = pair.pos_r.z - pair.pos_l.z;
        const f32 dist = std::hypot(dx, dz);
        if (dist > 0.02f) {
            right_sum.x += dx / dist;
            right_sum.z += dz / dist;
        }
    }

    math::Vec3 local_fwd = math::Vec3::zero();
    const f32 right_len = std::hypot(right_sum.x, right_sum.z);
    if (right_len > 1e-4f) {
        const f32 rx = right_sum.x / right_len;
        const f32 rz = right_sum.z / right_len;
        // 右手 Y-up：forward = Up × right = (right.z, 0, -right.x)
        local_fwd = {rz, 0.0f, -rx};
    } else {
        // 3. 回退信号：头部 -> 面部骨骼，或后背骨骼 -> 胸/脊柱骨骼
        bool has_head = false;
        math::Vec3 head_pos = math::Vec3::zero();
        math::Vec3 face_sum = math::Vec3::zero();
        u32 face_count = 0;

        math::Vec3 chest_sum = math::Vec3::zero();
        u32 chest_count = 0;
        math::Vec3 back_sum = math::Vec3::zero();
        u32 back_count = 0;

        static constexpr std::array<std::string_view, 4> kFaceTokens{"eye", "nose", "jaw", "face"};
        static constexpr std::array<std::string_view, 3> kBackTokens{"cape", "back", "loinbk"};
        for (usize i = 0; i < n; ++i) {
            const std::string lower = to_lower_ascii(joints[i].name);
            if (!has_head && lower.find("head") != std::string::npos) {
                has_head = true;
                head_pos = positions[i];
            }
            if (contains_any(lower, kFaceTokens)) {
                face_sum += positions[i];
                ++face_count;
            }
            if (lower.find("chest") != std::string::npos || lower.find("spine") != std::string::npos) {
                chest_sum += positions[i];
                ++chest_count;
            }
            if (contains_any(lower, kBackTokens)) {
                back_sum += positions[i];
                ++back_count;
            }
        }

        if (has_head && face_count > 0) {
            const math::Vec3 face_avg = face_sum / static_cast<f32>(face_count);
            const f32 fx = face_avg.x - head_pos.x;
            const f32 fz = face_avg.z - head_pos.z;
            const f32 flen = std::hypot(fx, fz);
            if (flen > 1e-3f) {
                local_fwd = {fx / flen, 0.0f, fz / flen};
            }
        } else if (chest_count > 0 && back_count > 0) {
            const math::Vec3 chest_avg = chest_sum / static_cast<f32>(chest_count);
            const math::Vec3 back_avg = back_sum / static_cast<f32>(back_count);
            const f32 fx = chest_avg.x - back_avg.x;
            const f32 fz = chest_avg.z - back_avg.z;
            const f32 flen = std::hypot(fx, fz);
            if (flen > 1e-3f) {
                local_fwd = {fx / flen, 0.0f, fz / flen};
            }
        }
    }

    const f32 fwd_len = std::hypot(local_fwd.x, local_fwd.z);
    if (fwd_len <= 1e-4f) {
        return 0.0f;
    }

    const f32 current_yaw_deg = math::to_degrees(std::atan2(local_fwd.x, local_fwd.z));
    f32 offset_deg = wrap_angle_deg_signed(-current_yaw_deg);

    // 接近标准 90° 倍数时吸附到精确正交角
    static constexpr std::array<f32, 4> kSnaps{0.0f, 90.0f, -90.0f, 180.0f};
    for (const f32 snap : kSnaps) {
        if (std::abs(wrap_angle_deg_signed(offset_deg - snap)) < 15.0f) {
            offset_deg = snap;
            break;
        }
    }
    return offset_deg;
}

void apply_character_rotation(
    TransformComponent& tf,
    const CharacterControllerComponent& cc) noexcept {
    const math::Quat yaw_q = math::Quat::from_axis_angle(
        math::Vec3::up(),
        cc.facing_yaw_rad + math::to_radians(cc.model_yaw_offset_deg));
    if (cc.enable_turn_lean && std::abs(cc.current_lean_rad) > 1e-4f) {
        const math::Quat roll_q = math::Quat::from_axis_angle({0.0f, 0.0f, 1.0f}, cc.current_lean_rad);
        tf.set_rotation((yaw_q * roll_q).normalize());
    } else {
        tf.set_rotation(yaw_q);
    }
}

void apply_wow_character_preset(CharacterControllerComponent& cc) noexcept {
    cc.control_mode = CharacterControlMode::WowMmo;
    cc.walk_speed = 2.5f;
    cc.run_speed = 7.0f;
    cc.backward_speed = 4.5f;
    cc.strafe_speed = 7.0f;
    cc.acceleration = 65.0f;
    cc.deceleration = 75.0f;
    cc.air_control = 0.0f;
    cc.jump_speed = 7.9555f;
    cc.gravity_scale = 1.9665f;
    cc.coyote_time_sec = 0.08f;
    cc.jump_buffer_sec = 0.10f;
    cc.key_turn_speed_deg = 180.0f;
    cc.walk_threshold = 0.20f;
    cc.run_threshold = 4.8f;
    cc.default_run = true;
    cc.lock_air_momentum = true;
}

void apply_action_character_preset(CharacterControllerComponent& cc) noexcept {
    cc.control_mode = CharacterControlMode::ActionOrbit;
    cc.walk_speed = 2.6f;
    cc.run_speed = 5.8f;
    cc.acceleration = 22.0f;
    cc.deceleration = 26.0f;
    cc.air_control = 0.35f;
    cc.jump_speed = 6.2f;
    cc.gravity_scale = 1.0f;
    cc.coyote_time_sec = 0.12f;
    cc.jump_buffer_sec = 0.12f;
    cc.turn_speed_rad = 11.0f;
    cc.walk_threshold = 0.20f;
    cc.run_threshold = 3.6f;
    cc.lock_air_momentum = false;
}

void apply_wow_camera_preset(SpringArmCameraComponent& arm) noexcept {
    arm.wow_camera_mode = true;
    arm.auto_follow_behind = true;
    arm.auto_follow_speed = 6.5f;
    arm.zoom_smooth_speed = 14.0f;
    arm.target_offset = {0.0f, 1.50f, 0.0f};
    arm.shoulder_offset = {0.0f, 0.0f, 0.0f};
    arm.pitch_deg = -18.0f;
    arm.min_pitch_deg = -82.0f;
    arm.max_pitch_deg = 70.0f;
    arm.arm_length = 6.8f;
    arm.min_arm_length = 0.6f;
    arm.max_arm_length = 24.0f;
    arm.follow_stiffness = 24.0f;
    arm.retract_speed = 36.0f;
    arm.recover_speed = 8.5f;
    arm.zoom_sensitivity = 1.15f;
    arm.smoothed_target_arm_length = arm.arm_length;
    arm.current_arm_length = arm.arm_length;
    arm.hit_distance = arm.arm_length;
}

static void sync_local_velocity_params(AnimationStateMachine& sm, const CharacterControllerComponent& cc) {
    const f32 sy = std::sin(cc.facing_yaw_rad);
    const f32 cy = std::cos(cc.facing_yaw_rad);
    const math::Vec3 char_fwd{sy, 0.0f, cy};
    const math::Vec3 char_right{-cy, 0.0f, sy};
    sm.set_float("move_x", math::dot(cc.velocity, char_right));
    sm.set_float("move_y", math::dot(cc.velocity, char_fwd));
}

static void sync_swim_pose(AnimationStateMachine& sm, const CharacterControllerComponent& cc) {
    const bool swimming = cc.movement_mode == MovementMode::Swimming;
    const bool moving = swimming && (cc.horizontal_speed >= cc.walk_threshold || std::abs(cc.velocity.y) >= 0.25f);
    const bool lateral = moving && std::abs(cc.strafe_input) > std::max(0.1f, std::abs(cc.move_input.y));
    sm.set_bool("swimming", swimming);
    sm.set_bool("SwimIdle", swimming && !moving);
    sm.set_bool("Swim", moving && !lateral && !cc.moving_backward);
    sm.set_bool("SwimBack", moving && !lateral && cc.moving_backward);
    sm.set_bool("SwimLeft", lateral && cc.strafe_input < 0.0f);
    sm.set_bool("SwimRight", lateral && cc.strafe_input > 0.0f);
    if (swimming) sm.triggers.erase("jump");
}

void step_character_controller(
    TransformComponent& tf,
    CharacterControllerComponent& cc,
    AnimatorComponent* anim,
    const physics::PhysicsWorld& physics,
    f32 dt,
    ecs::Entity ignore_entity,
    const CharacterWaterSample* water_sample) {
    if (!cc.enabled || dt <= 0.0f) {
        return;
    }

    const bool was_grounded = cc.grounded;
    const f32 prev_air_time = cc.air_time;

    const bool is_dead = (anim != nullptr && anim->state_machine.get_bool("dead"));
    if (is_dead) {
        cc.jump_requested = false;
        cc.jump_buffer_timer = 0.0f;
        cc.attack_requested = false;
        cc.auto_run = false;
        cc.moving_backward = false;
        cc.flight_toggle_requested = false;
        cc.movement_mode = MovementMode::Ground;
    }

    // 1. 水体深度检测与氧气呼吸更新（优先于飞行，复刻 WoW 落水自动切游泳）
    cc.swim_reenter_cooldown = std::max(0.0f, cc.swim_reenter_cooldown - dt);
    const bool in_water = (water_sample != nullptr && water_sample->in_water);
    const f32 water_y = in_water ? water_sample->water_surface_y : -10000.0f;
    const f32 submerge = in_water ? (water_y - tf.local.position.y) : -10000.0f;
    cc.current_water_surface_y = water_y;
    // 只在水线附近放宽到约 62°，让游泳和涉水陆行共用同一坡度界限。
    const f32 shore_cos = in_water && submerge >= -0.65f && submerge <= cc.swim_enter_depth + 0.2f
        ? std::min(cc.max_slope_cos, 0.47f) : cc.max_slope_cos;

    if (!is_dead && in_water && submerge >= cc.swim_enter_depth && cc.swim_reenter_cooldown <= 0.0f) {
        if (cc.movement_mode != MovementMode::Swimming) {
            cc.movement_mode = MovementMode::Swimming;
            cc.coyote_timer = 0.0f;
            cc.jump_buffer_timer = 0.0f;
            cc.grounded = false;
        }
    } else if (cc.movement_mode == MovementMode::Swimming && (!in_water || submerge < cc.swim_exit_depth)) {
        cc.movement_mode = MovementMode::Ground;
    }

    const bool head_submerged = in_water && ((tf.local.position.y + 1.55f) < water_y);
    cc.head_underwater = head_submerged;
    if (head_submerged && !is_dead) {
        cc.breath_remaining_sec = std::max(0.0f, cc.breath_remaining_sec - dt);
    } else {
        cc.breath_remaining_sec = std::min(cc.max_breath_sec, cc.breath_remaining_sec + dt * 6.0f);
    }

    // 2. 飞行模式切换请求（G 键）
    if (cc.flight_toggle_requested) {
        cc.flight_toggle_requested = false;
        if (cc.can_fly && !is_dead && cc.movement_mode != MovementMode::Swimming) {
            if (cc.movement_mode == MovementMode::Flying) {
                cc.movement_mode = MovementMode::Ground;
            } else {
                cc.movement_mode = MovementMode::Flying;
                cc.grounded = false;
                cc.coyote_timer = 0.0f;
                cc.jump_buffer_timer = 0.0f;
                // 起飞冲量也经过胶囊碰撞。
                cc.velocity.y = 3.0f;
            }
        }
    }

    const math::Vec3 center_offset{0.0f, cc.capsule_center_offset_y(), 0.0f};

    // 3. 游泳 / 3D 潜水模式（支持水面水平游动、缓坡顺坡上岸与 Space 跃出水面）
    bool leaped_from_water = false;
    if (!is_dead && cc.movement_mode == MovementMode::Swimming) {
        cc.jump_buffer_timer = 0.0f;
        if (!cc.mouse_steer_active && std::abs(cc.turn_input) > 1e-4f) {
            cc.facing_yaw_rad = wrap_angle_rad(
                cc.facing_yaw_rad + cc.turn_input * math::to_radians(cc.key_turn_speed_deg) * dt);
        }

        const f32 sy = std::sin(cc.facing_yaw_rad);
        const f32 cy = std::cos(cc.facing_yaw_rad);
        const math::Vec3 char_fwd{sy, 0.0f, cy};
        const math::Vec3 char_right{-cy, 0.0f, sy};

        f32 fwd_in = std::clamp(cc.move_input.y, -1.0f, 1.0f);
        if (fwd_in < -0.1f) {
            cc.auto_run = false;
        } else if (cc.auto_run) {
            fwd_in = 1.0f;
        }
        const f32 strafe_in = std::clamp(cc.strafe_input, -1.0f, 1.0f);
        const f32 vert_in = std::clamp(cc.vertical_input, -1.0f, 1.0f);
        cc.moving_backward = (fwd_in < -0.1f);

        // 水面自然浮力脚底上限（严格位于 swim_exit_depth 与 swim_enter_depth 之间）
        const f32 surface_submerge = std::clamp(
            cc.swim_exit_depth + 0.08f,
            cc.swim_exit_depth + 0.03f,
            std::max(cc.swim_exit_depth + 0.04f, cc.swim_enter_depth - 0.06f));
        const f32 surface_float_foot_y = water_y - surface_submerge;
        const bool near_surface = (tf.local.position.y >= surface_float_foot_y - 0.30f);

        // 上岸路径 A：靠近水面按 Space 跃出水面并切回陆行模式
        if (cc.jump_requested && near_surface) {
            const math::Vec3 horiz_dir = math::normalize_safe(
                char_fwd * fwd_in + char_right * strafe_in, math::Vec3::zero());
            if (math::length_sq(horiz_dir) > 1e-4f) {
                const f32 horiz_spd = (fwd_in < -0.1f) ? cc.swim_backward_speed : cc.swim_speed * 1.05f;
                cc.velocity.x = horiz_dir.x * horiz_spd;
                cc.velocity.z = horiz_dir.z * horiz_spd;
            }
            cc.velocity.y = std::max(6.2f, cc.jump_speed * 0.80f);
            cc.movement_mode = MovementMode::Ground;
            cc.swim_reenter_cooldown = 0.32f;
            cc.grounded = false;
            cc.coyote_timer = 0.0f;
            cc.jump_buffer_timer = 0.0f;
            cc.jump_requested = false;
            cc.jump_start_y = tf.local.position.y;
            cc.last_jump_peak_height = 0.0f;
            cc.air_launch_velocity = {cc.velocity.x, cc.velocity.z};
            leaped_from_water = true;
        } else {
            cc.jump_requested = false;

            // WoW 水面视角俯仰修正：默认 -18° 俯角在水面附近保持水平前进，不把玩家往海底压
            f32 eff_pitch = cc.camera_pitch_rad;
            if (near_surface && eff_pitch < 0.0f && eff_pitch > -0.45f && vert_in >= 0.0f) {
                eff_pitch = 0.0f;
            }
            const f32 sp = std::sin(eff_pitch);
            const f32 cp = std::cos(eff_pitch);
            const math::Vec3 fwd_3d = math::normalize_safe(
                char_fwd * cp + math::Vec3::up() * sp, char_fwd);
            math::Vec3 desired_dir = fwd_3d * fwd_in + char_right * strafe_in + math::Vec3::up() * vert_in;
            const f32 dlen = math::length(desired_dir);
            if (dlen > 1.0f) {
                desired_dir = desired_dir * (1.0f / dlen);
            }
            const f32 spd = (fwd_in < -0.1f) ? cc.swim_backward_speed : cc.swim_speed;
            math::Vec3 desired_vel = desired_dir * spd;

            // 上岸路径 B：浅滩顺坡无缝上岸（朝上坡游动且未主动下潜时沿斜坡切线抬升）
            bool climbing_shore_slope = false;
            const math::Vec3 horiz_vel{desired_vel.x, 0.0f, desired_vel.z};
            if (std::hypot(horiz_vel.x, horiz_vel.z) > 0.1f && vert_in >= 0.0f) {
                const math::Vec3 probe_origin = tf.local.position + math::Vec3{0.0f, cc.capsule_radius + 0.15f, 0.0f};
                const auto down_hits = physics.raycast_all(
                    {probe_origin, -math::Vec3::up()},
                    cc.capsule_radius + 0.55f,
                    cc.collision_layer_mask,
                    false);
                for (const auto& dh : down_hits) {
                    if (ignore_entity.is_valid() && dh.entity == ignore_entity) {
                        continue;
                    }
                    if (dh.normal.y >= shore_cos && math::dot(horiz_vel, dh.normal) < -0.02f) {
                        const f32 slope_up_vy = -(horiz_vel.x * dh.normal.x + horiz_vel.z * dh.normal.z) /
                                                std::max(dh.normal.y, 0.35f);
                        // 胶囊接近斜面才沿切线爬升，限制总速，避免陡岸把人物向上抛出。
                        const f32 clearance = cc.capsule_radius * (1.0f / dh.normal.y - 1.0f);
                        if (tf.local.position.y - dh.point.y > clearance + 0.03f) break;
                        desired_vel.y = std::max(desired_vel.y, slope_up_vy);
                        const f32 speed = math::length(desired_vel);
                        if (speed > spd) desired_vel = desired_vel * (spd / speed);
                        climbing_shore_slope = true;
                    }
                    break;
                }
            }

            // 开放水域柔和钳制上浮高度不超过水面（顺坡上岸时不受限制）
            if (!climbing_shore_slope && desired_vel.y > 0.0f) {
                desired_vel.y = std::min(
                    desired_vel.y,
                    std::max(0.0f, (surface_float_foot_y - tf.local.position.y) / std::max(dt, 1e-4f)));
            }

            const auto move_res = physics.move_capsule_free_3d(
                tf.local.position + center_offset,
                desired_vel,
                cc.capsule_radius,
                cc.capsule_half_height,
                dt,
                cc.collision_layer_mask,
                ignore_entity,
                shore_cos);

            const math::Vec3 new_foot_pos = move_res.position - center_offset;
            tf.set_position(new_foot_pos);
            cc.velocity = move_res.velocity;
            cc.ground_normal = move_res.ground_normal;
            cc.collision_count = move_res.collision_count;
            cc.horizontal_speed = std::hypot(cc.velocity.x, cc.velocity.z);
            cc.air_time = 0.0f;

            // 当帧即时退出检测：顺坡被托举至浅水带时立即切回陆行模式
            const f32 new_submerge = water_y - new_foot_pos.y;
            if (new_submerge < cc.swim_exit_depth) {
                cc.movement_mode = MovementMode::Ground;
                cc.grounded = move_res.grounded && (move_res.ground_normal.y >= shore_cos);
                if (climbing_shore_slope) {
                    cc.velocity.y = 0.0f;
                    cc.air_launch_velocity = {cc.velocity.x, cc.velocity.z};
                }
                if (cc.grounded && cc.velocity.y < 0.0f) {
                    cc.velocity.y = 0.0f;
                }
            } else {
                cc.grounded = false;
            }
            apply_character_rotation(tf, cc);

            if (cc.drive_animator && anim != nullptr && anim->asset != nullptr) {
                if (anim->state_machine.states.empty()) apply_character_locomotion(*anim, cc);
                auto& sm = anim->state_machine;
                sync_swim_pose(sm, cc);
                sync_local_velocity_params(sm, cc);
                sm.set_float("speed", cc.horizontal_speed);
                sm.set_bool("moving", cc.horizontal_speed >= cc.walk_threshold || std::abs(cc.velocity.y) >= 0.25f);
                sm.set_bool("running", false);
                sm.set_bool("backward", cc.moving_backward);
                sm.set_bool("grounded", cc.grounded);
                sm.set_bool("falling", false);
                if (cc.attack_requested) {
                    sm.fire_trigger("attack");
                    cc.attack_requested = false;
                }
            }
            return;
        }
    }

    // 4. 3D 自由飞行模式（按 G 启停，支持俯仰高速飞行与触地自动降落）
    if (!is_dead && cc.movement_mode == MovementMode::Flying) {
        cc.jump_requested = false;
        cc.jump_buffer_timer = 0.0f;
        if (!cc.mouse_steer_active && std::abs(cc.turn_input) > 1e-4f) {
            cc.facing_yaw_rad = wrap_angle_rad(
                cc.facing_yaw_rad + cc.turn_input * math::to_radians(cc.key_turn_speed_deg) * dt);
        }

        const f32 sy = std::sin(cc.facing_yaw_rad);
        const f32 cy = std::cos(cc.facing_yaw_rad);
        const math::Vec3 char_fwd{sy, 0.0f, cy};
        const math::Vec3 char_right{-cy, 0.0f, sy};

        f32 fwd_in = std::clamp(cc.move_input.y, -1.0f, 1.0f);
        if (fwd_in < -0.1f) {
            cc.auto_run = false;
        } else if (cc.auto_run) {
            fwd_in = 1.0f;
        }
        const f32 strafe_in = std::clamp(cc.strafe_input, -1.0f, 1.0f);
        const f32 vert_in = std::clamp(cc.vertical_input, -1.0f, 1.0f);
        cc.moving_backward = (fwd_in < -0.1f);

        const f32 sp = std::sin(cc.camera_pitch_rad);
        const f32 cp = std::cos(cc.camera_pitch_rad);
        const math::Vec3 fwd_3d = math::normalize_safe(
            char_fwd * cp + math::Vec3::up() * sp, char_fwd);
        math::Vec3 desired_vel = fwd_3d * (fwd_in * cc.fly_speed) +
                                 char_right * (strafe_in * cc.fly_speed) +
                                 math::Vec3::up() * (vert_in * cc.fly_vertical_speed);
        const f32 total_spd = math::length(desired_vel);
        if (total_spd > cc.fly_speed) {
            desired_vel = desired_vel * (cc.fly_speed / total_spd);
        }
        // 指数平滑升降速度，松键后逐渐悬停。
        desired_vel.y = std::lerp(cc.velocity.y, desired_vel.y, 1.0f - std::exp(-16.0f * dt));
        if (std::abs(desired_vel.y) < 0.01f) desired_vel.y = 0.0f;

        const auto move_res = physics.move_capsule_free_3d(
            tf.local.position + center_offset,
            desired_vel,
            cc.capsule_radius,
            cc.capsule_half_height,
            dt,
            cc.collision_layer_mask,
            ignore_entity);

        tf.set_position(move_res.position - center_offset);
        cc.velocity = move_res.velocity;
        cc.collision_count = move_res.collision_count;
        cc.horizontal_speed = std::hypot(cc.velocity.x, cc.velocity.z);
        cc.ground_normal = move_res.ground_normal;
        cc.air_time = 0.0f;

        // 向下俯冲或下降触地自动切回陆行模式
        if (desired_vel.y < -0.1f && move_res.grounded && move_res.ground_normal.y >= cc.max_slope_cos) {
            cc.movement_mode = MovementMode::Ground;
            cc.grounded = true;
            cc.velocity.y = 0.0f;
        } else {
            cc.grounded = false;
        }
        apply_character_rotation(tf, cc);

        if (cc.drive_animator && anim != nullptr && anim->asset != nullptr) {
            if (anim->state_machine.states.empty()) apply_character_locomotion(*anim, cc);
            auto& sm = anim->state_machine;
            sync_swim_pose(sm, cc);
            sync_local_velocity_params(sm, cc);
            sm.set_float("speed", cc.horizontal_speed);
            sm.set_bool("moving", cc.horizontal_speed >= cc.walk_threshold);
            sm.set_bool("running", cc.horizontal_speed >= cc.run_threshold);
            sm.set_bool("backward", cc.moving_backward);
            sm.set_bool("grounded", false);
            sm.set_bool("falling", false);
            if (cc.attack_requested) {
                sm.fire_trigger("attack");
                cc.attack_requested = false;
            }
        }
        return;
    }

    // 5. 陆行模式（含 WoW 跳跃缓冲/土狼时间与自动上台阶）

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

    bool jumped_this_step = leaped_from_water;
    bool pivoted_this_step = false;
    bool hard_landed_this_step = false;
    if (!leaped_from_water && cc.jump_buffer_timer > 0.0f && cc.coyote_timer > 0.0f) {
        cc.velocity.y = cc.jump_speed;
        cc.grounded = false;
        cc.coyote_timer = 0.0f;
        cc.jump_buffer_timer = 0.0f;
        cc.jump_start_y = tf.local.position.y;
        cc.last_jump_peak_height = 0.0f;
        jumped_this_step = true;
    }

    math::Vec2 new_horiz{cc.velocity.x, cc.velocity.z};
    const math::Vec2 cur_horiz{cc.velocity.x, cc.velocity.z};

    if (is_dead) {
        new_horiz = move_towards_vec2(cur_horiz, {0.0f, 0.0f}, std::max(cc.deceleration, 0.0f) * dt);
        cc.air_launch_velocity = new_horiz;
    } else if (cc.control_mode == CharacterControlMode::WowMmo) {
        // WoW 键盘原地转向（未按住鼠标右键转向时生效，空中同样允许转向但不改变惯性轨迹）
        if (!cc.mouse_steer_active && std::abs(cc.turn_input) > 1e-4f) {
            cc.facing_yaw_rad = wrap_angle_rad(
                cc.facing_yaw_rad + cc.turn_input * math::to_radians(cc.key_turn_speed_deg) * dt);
        }

        const f32 sy = std::sin(cc.facing_yaw_rad);
        const f32 cy = std::cos(cc.facing_yaw_rad);
        const math::Vec3 char_fwd{sy, 0.0f, cy};
        const math::Vec3 char_right{-cy, 0.0f, sy};

        f32 fwd_in = std::clamp(cc.move_input.y, -1.0f, 1.0f);
        if (fwd_in < -0.1f) {
            cc.auto_run = false;
        } else if (cc.auto_run) {
            fwd_in = 1.0f;
        }
        const f32 strafe_in = std::clamp(cc.strafe_input, -1.0f, 1.0f);
        const f32 input_mag = std::min(1.0f, std::hypot(fwd_in, strafe_in));

        math::Vec3 move_dir = char_fwd * fwd_in + char_right * strafe_in;
        const f32 move_len_sq = math::length_sq(move_dir);
        if (move_len_sq > 1e-6f) {
            move_dir = move_dir * (1.0f / std::sqrt(move_len_sq));
        } else {
            move_dir = math::Vec3::zero();
        }

    const f32 base_speed = (cc.walk_toggle || !cc.default_run)
                               ? cc.walk_speed
                               : ((cc.sprint_requested && fwd_in > 0.1f) ? cc.sprint_speed : cc.run_speed);
        f32 target_speed = base_speed;
        if (fwd_in < -0.1f) {
            target_speed = std::min(cc.backward_speed, base_speed);
        } else if (std::abs(fwd_in) <= 0.1f && std::abs(strafe_in) > 0.1f) {
            target_speed = std::min(cc.strafe_speed, base_speed);
        }
        target_speed *= input_mag;
        const math::Vec2 desired_horiz{move_dir.x * target_speed, move_dir.z * target_speed};
        cc.moving_backward = (fwd_in < -0.1f && input_mag > 0.1f);

        // 180° 急停折返检测（陆行接地高速反向输入）
        const f32 cur_spd = math::length(cur_horiz);
        const f32 des_spd = math::length(desired_horiz);
        bool pivot_now = false;
        if (was_grounded && cur_spd > cc.walk_speed * 0.8f && des_spd > cc.walk_speed * 0.5f) {
            cc.move_alignment = (cur_horiz.x * desired_horiz.x + cur_horiz.y * desired_horiz.y) / (cur_spd * des_spd);
            pivot_now = (cc.move_alignment < -0.55f);
        } else {
            cc.move_alignment = 1.0f;
        }
        pivoted_this_step = pivot_now && !cc.is_pivoting;
        cc.is_pivoting = pivot_now;

        if (jumped_this_step) {
            // 起跳瞬间锁定水平动量（若当帧有输入则按当帧期望速度起跳，避免零速起跳延迟）
            cc.air_launch_velocity = (input_mag > 1e-3f) ? desired_horiz : cur_horiz;
            new_horiz = cc.air_launch_velocity;
        } else if (was_grounded) {
            const f32 rate = ((input_mag > 1e-3f) ? cc.acceleration : cc.deceleration) * (pivot_now ? 1.35f : 1.0f);
            new_horiz = move_towards_vec2(cur_horiz, desired_horiz, std::max(rate, 0.0f) * dt);
            cc.air_launch_velocity = new_horiz;
        } else if (cc.lock_air_momentum && cc.air_control <= 1e-4f) {
            new_horiz = cc.air_launch_velocity;
        } else {
            const f32 rate = (input_mag > 1e-3f ? cc.acceleration : cc.deceleration) *
                             std::max(cc.air_control, 0.0f);
            cc.air_launch_velocity = move_towards_vec2(cc.air_launch_velocity, desired_horiz, rate * dt);
            new_horiz = cc.air_launch_velocity;
        }
    } else {
        // 自由动作模式（相机相对移动 + 平滑转向）
        cc.moving_backward = false;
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
        const f32 rate = (input_mag > 1e-3f ? cc.acceleration : cc.deceleration) *
                         (was_grounded ? 1.0f : cc.air_control);
        new_horiz = move_towards_vec2(cur_horiz, desired_horiz, std::max(rate, 0.0f) * dt);

        if (move_len_sq > 1e-4f) {
            const f32 target_yaw = std::atan2(move_dir.x, move_dir.z);
            const f32 delta = wrap_angle_rad(target_yaw - cc.facing_yaw_rad);
            const f32 max_step = std::max(cc.turn_speed_rad, 0.0f) * dt;
            if (std::abs(delta) <= max_step) {
                cc.facing_yaw_rad = target_yaw;
            } else {
                cc.facing_yaw_rad = wrap_angle_rad(cc.facing_yaw_rad + (delta > 0.0f ? max_step : -max_step));
            }
        }
    }

    const math::Vec3 capsule_center = tf.local.position + center_offset;
    // 若动画启用了 Root Motion，将局部水平增量按当前朝向旋到世界空间并叠加进水平速度
    if (anim && anim->root_motion_enabled && dt > 1e-5f &&
        math::length_sq(anim->root_motion_delta) > 1e-8f) {
        const f32 s = std::sin(cc.facing_yaw_rad);
        const f32 c = std::cos(cc.facing_yaw_rad);
        const math::Vec3 rm = anim->root_motion_delta;
        const f32 wx = rm.x * c + rm.z * s;
        const f32 wz = -rm.x * s + rm.z * c;
        new_horiz.x += wx / dt;
        new_horiz.y += wz / dt;
        anim->root_motion_delta = math::Vec3::zero();
    }
    // 陡岸上若每帧只提交水平速度，法线投影会不断削弱前进分量。
    // 将已接地的上行步沿坡面展开，限制每秒爬升，越过坡顶不继承上抛速度。
    auto step_velocity = cc.velocity;
    const auto n = cc.ground_normal;
    const bool shore_step = shore_cos < cc.max_slope_cos && was_grounded && !jumped_this_step &&
                            n.y >= shore_cos && n.y < cc.max_slope_cos;
    if (shore_step) {
        const f32 rise = -(new_horiz.x * n.x + new_horiz.y * n.z) / n.y;
        if (rise > 0.0f) {
            const f32 scale = std::min(1.0f, cc.swim_speed / rise);
            new_horiz = new_horiz * scale;
            step_velocity.y = rise * scale;
        }
    }
    const auto move_res = physics.move_capsule_character(
        capsule_center,
        step_velocity,
        {new_horiz.x, 0.0f, new_horiz.y},
        cc.capsule_radius,
        cc.capsule_half_height,
        dt,
        cc.collision_layer_mask,
        shore_cos,
        ignore_entity,
        cc.gravity_scale,
        cc.step_height);

    math::Vec3 new_foot_pos = move_res.position - center_offset;
    tf.set_position(new_foot_pos);
    cc.velocity = move_res.velocity;
    cc.grounded = move_res.grounded;
    cc.ground_normal = move_res.ground_normal;

    // 下坡贴地吸附：前帧接地且非起跳时，向下探测可行走坡面，防止高速下坡离地抖动
    if (was_grounded && !jumped_this_step && !cc.grounded && cc.velocity.y <= 0.1f &&
        cc.enable_slope_snap && cc.movement_mode == MovementMode::Ground && cc.slope_snap_distance > 1e-4f) {
        const math::Vec3 probe_origin = new_foot_pos + math::Vec3{0.0f, 0.05f, 0.0f};
        const auto hits = physics.raycast_all({probe_origin, -math::Vec3::up()},
                                              cc.slope_snap_distance + 0.05f,
                                              cc.collision_layer_mask,
                                              false);
        for (const auto& h : hits) {
            if (ignore_entity.is_valid() && h.entity == ignore_entity) continue;
            const f32 drop = new_foot_pos.y - h.point.y;
            if (h.normal.y >= cc.max_slope_cos && drop > 0.0f && drop <= cc.slope_snap_distance) {
                new_foot_pos.y = h.point.y;
                tf.set_position(new_foot_pos);
                cc.grounded = true;
                cc.ground_normal = h.normal;
                cc.velocity.y = 0.0f;
            }
            break;
        }
    }

    // 沿坡抬升由碰撞解算完成，接地时不把法线投影产生的向上速度带到平台。
    if ((cc.grounded && !jumped_this_step) || (shore_step && cc.velocity.y > 0.0f)) cc.velocity.y = 0.0f;
    cc.collision_count = move_res.collision_count;
    cc.horizontal_speed = std::hypot(cc.velocity.x, cc.velocity.z);
    cc.current_slope_deg = math::to_degrees(std::acos(std::clamp(cc.ground_normal.y, -1.0f, 1.0f)));

    // 计算转向角速度与高速转弯侧倾角
    if (cc.has_prev_facing_yaw) {
        cc.angular_velocity_yaw = wrap_angle_rad(cc.facing_yaw_rad - cc.prev_facing_yaw_rad) / std::max(dt, 1e-4f);
    } else {
        cc.angular_velocity_yaw = 0.0f;
    }
    cc.prev_facing_yaw_rad = cc.facing_yaw_rad;
    cc.has_prev_facing_yaw = true;
    const f32 max_lean_rad = math::to_radians(std::max(0.0f, cc.max_lean_angle_deg));
    const f32 target_lean = (cc.enable_turn_lean && cc.grounded && cc.horizontal_speed > cc.walk_threshold)
                                ? std::clamp(-cc.angular_velocity_yaw * (cc.horizontal_speed / std::max(cc.run_speed, 1.0f)) * 0.14f,
                                             -max_lean_rad, max_lean_rad)
                                : 0.0f;
    const f32 lean_alpha = 1.0f - std::exp(-std::max(0.5f, cc.lean_smooth_speed) * dt);
    cc.current_lean_rad = math::lerp(cc.current_lean_rad, target_lean, lean_alpha);

    if (cc.grounded) {
        if (!was_grounded && prev_air_time > 0.0f) {
            cc.last_air_duration = prev_air_time + dt;
            const f32 impact = math::saturate((cc.peak_fall_speed - 4.5f) / std::max(2.0f, cc.hard_land_speed_threshold));
            cc.landing_impact = std::max(cc.landing_impact, impact);
            if (cc.peak_fall_speed >= cc.hard_land_speed_threshold) {
                hard_landed_this_step = true;
            }
            cc.peak_fall_speed = 0.0f;
        } else {
            cc.landing_impact = std::max(0.0f, cc.landing_impact - dt * 3.8f);
        }
        cc.air_time = 0.0f;
        cc.air_launch_velocity = {cc.velocity.x, cc.velocity.z};
    } else {
        cc.peak_fall_speed = std::max(cc.peak_fall_speed, std::max(0.0f, -cc.velocity.y));
        cc.air_time += dt;
        cc.air_launch_velocity = {cc.velocity.x, cc.velocity.z};
        const f32 rel_h = new_foot_pos.y - cc.jump_start_y;
        if (rel_h > cc.last_jump_peak_height) {
            cc.last_jump_peak_height = rel_h;
        }
    }

    apply_character_rotation(tf, cc);

    // 同步动画状态机参数（若手动挂组件后尚未初始化状态机，自动懒初始化）
    if (cc.drive_animator && anim != nullptr && anim->asset != nullptr) {
        if (anim->state_machine.states.empty()) {
            apply_character_locomotion(*anim, cc);
        }
        auto& sm = anim->state_machine;
        sync_swim_pose(sm, cc);
        sync_local_velocity_params(sm, cc);
        sm.set_float("speed", cc.horizontal_speed);
        sm.set_float("vertical_speed", cc.velocity.y);
        sm.set_float("slope_angle_deg", cc.current_slope_deg);
        sm.set_float("turn_rate", cc.angular_velocity_yaw);
        sm.set_float("lean", cc.current_lean_rad);
        sm.set_float("landing_impact", cc.landing_impact);
        sm.set_bool("moving", cc.horizontal_speed >= cc.walk_threshold);
        sm.set_bool("running", cc.horizontal_speed >= cc.run_threshold);
        sm.set_bool("sprint", cc.sprint_requested && cc.horizontal_speed > cc.run_threshold);
        sm.set_bool("pivoting", cc.is_pivoting);
        sm.set_bool("backward", cc.moving_backward);
        sm.set_bool("grounded", cc.grounded);
        sm.set_bool("falling", !cc.grounded && cc.velocity.y < -0.25f);
        if (jumped_this_step) {
            sm.fire_trigger("jump");
        }
        if (pivoted_this_step) {
            sm.fire_trigger("pivot");
        }
        if (hard_landed_this_step) {
            sm.fire_trigger("hard_land");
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

    auto* target_tf = world.try_get<TransformComponent>(target);
    if (!target_tf) {
        return;
    }

    // WoW 经典相机联动：右键转向角色 / 左键自由环绕 / 角色转向跟转 / 移动时自动回正
    auto* target_cc = world.try_get<CharacterControllerComponent>(target);
    if (arm.wow_camera_mode && target_cc != nullptr) {
        if (arm.steer_dragging) {
            target_cc->facing_yaw_rad = wrap_angle_rad(arm.yaw_rad() + math::kPi);
            apply_character_rotation(*target_tf, *target_cc);
            arm.user_orbit_offset_active = false;
        } else if (arm.orbit_dragging) {
            arm.user_orbit_offset_active = true;
        } else {
            if (arm.has_prev_target_facing && !arm.user_orbit_offset_active) {
                const f32 delta_facing = wrap_angle_rad(target_cc->facing_yaw_rad - arm.prev_target_facing_yaw);
                if (std::abs(delta_facing) > 1e-6f) {
                    arm.yaw_deg = wrap_angle_deg_signed(arm.yaw_deg + math::to_degrees(delta_facing));
                }
            }
            const bool has_valid_lock_on =
                arm.lock_on_target.is_valid() && world.try_get<TransformComponent>(arm.lock_on_target) != nullptr;
            if (arm.auto_follow_behind && !has_valid_lock_on && target_cc->horizontal_speed > 0.15f && dt > 0.0f) {
                const f32 behind_yaw_deg = wrap_angle_deg_signed(
                    math::to_degrees(target_cc->facing_yaw_rad) - 180.0f);
                const f32 diff = wrap_angle_deg_signed(behind_yaw_deg - arm.yaw_deg);
                const f32 alpha = 1.0f - std::exp(-std::max(arm.auto_follow_speed, 0.0f) * dt);
                arm.yaw_deg = wrap_angle_deg_signed(arm.yaw_deg + diff * alpha);
                if (std::abs(wrap_angle_deg_signed(behind_yaw_deg - arm.yaw_deg)) < 0.5f) {
                    arm.yaw_deg = behind_yaw_deg;
                    arm.user_orbit_offset_active = false;
                }
            }
        }
        arm.prev_target_facing_yaw = target_cc->facing_yaw_rad;
        arm.has_prev_target_facing = true;
    }

    const math::Vec3 world_pos = target_tf->render_matrix().cols[3].xyz();
    const math::Vec3 target_pos = std::isfinite(world_pos.x) && std::isfinite(world_pos.y) && std::isfinite(world_pos.z)
                                      ? world_pos
                                      : target_tf->local.position;
    const math::Vec3 desired_pivot = target_pos + arm.target_offset;

    const f32 lo_arm = std::max(0.2f, std::min(arm.min_arm_length, arm.max_arm_length));
    const f32 hi_arm = std::max(lo_arm, arm.max_arm_length);
    const f32 target_arm_len = std::clamp(arm.arm_length, lo_arm, hi_arm);

    if (!arm.initialized || dt <= 0.0f) {
        arm.smoothed_pivot = desired_pivot;
        arm.smoothed_target_arm_length = target_arm_len;
        arm.current_arm_length = target_arm_len;
        arm.held_collision_len = target_arm_len;
        if (!arm.initialized) {
            if (const auto* cam_comp = world.try_get<CameraComponent>(camera_entity)) {
                arm.base_fov_deg = cam_comp->fov_y_deg;
                arm.current_fov_deg = cam_comp->fov_y_deg;
            }
        }
        arm.initialized = true;
    } else {
        const f32 alpha = 1.0f - std::exp(-std::max(arm.follow_stiffness, 0.0f) * dt);
        arm.smoothed_pivot = math::lerp(arm.smoothed_pivot, desired_pivot, alpha);
        const f32 zoom_alpha = 1.0f - std::exp(-std::max(arm.zoom_smooth_speed, 0.0f) * dt);
        arm.smoothed_target_arm_length = math::lerp(arm.smoothed_target_arm_length, target_arm_len, zoom_alpha);
    }

    // 软锁敌平滑转向（玩家拖动鼠标环绕或转向时让位于手动输入）
    if (arm.lock_on_target.is_valid() && !arm.orbit_dragging && !arm.steer_dragging && dt > 0.0f) {
        if (const auto* lock_tf = world.try_get<TransformComponent>(arm.lock_on_target)) {
            const math::Vec3 lock_pos = lock_tf->render_matrix().cols[3].xyz();
            const math::Vec3 delta_xz = lock_pos - arm.smoothed_pivot;
            if (delta_xz.x * delta_xz.x + delta_xz.z * delta_xz.z > 0.04f) {
                const f32 desired_yaw_deg = math::to_degrees(std::atan2(-delta_xz.x, -delta_xz.z));
                const f32 diff = wrap_angle_deg_signed(desired_yaw_deg - arm.yaw_deg);
                const f32 lock_alpha = 1.0f - std::exp(-std::max(0.5f, arm.lock_on_blend_speed) * dt);
                arm.yaw_deg = wrap_angle_deg_signed(arm.yaw_deg + diff * lock_alpha);
                arm.user_orbit_offset_active = false;
            }
        }
    }

    const f32 effective_target_arm_len = std::clamp(arm.smoothed_target_arm_length, lo_arm, hi_arm);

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

    const f32 max_ray_dist = effective_target_arm_len + std::max(arm.probe_radius, 0.0f);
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

    f32 desired_len = effective_target_arm_len;
    if (hit_any) {
        arm.collision_hit = true;
        arm.hit_distance = min_dist;
        const f32 hard_min = std::min(0.35f, lo_arm);
        desired_len = std::clamp(min_dist - arm.probe_radius, hard_min, effective_target_arm_len);
        arm.held_collision_len = desired_len;
        arm.collision_hold_timer = std::max(0.0f, arm.min_collision_hold_sec);
    } else {
        arm.collision_hit = false;
        arm.hit_distance = effective_target_arm_len;
        if (arm.collision_hold_timer > 0.0f && dt > 0.0f) {
            arm.collision_hold_timer = std::max(0.0f, arm.collision_hold_timer - dt);
            desired_len = std::min(desired_len, arm.held_collision_len);
        }
    }

    if (dt <= 0.0f) {
        arm.current_arm_length = desired_len;
    } else {
        const f32 speed = (desired_len < arm.current_arm_length) ? arm.retract_speed : arm.recover_speed;
        const f32 alpha = 1.0f - std::exp(-std::max(speed, 0.0f) * dt);
        arm.current_arm_length = math::lerp(arm.current_arm_length, desired_len, alpha);
    }

    // 微震偏移叠加（战斗受击与重落地共用）
    math::Vec3 shake_offset = math::Vec3::zero();
    if (arm.camera_shake_trauma > 1e-4f && dt > 0.0f) {
        arm.camera_shake_time += dt;
        const f32 s = arm.camera_shake_trauma * arm.camera_shake_trauma;
        shake_offset = right * (std::sin(arm.camera_shake_time * 47.0f) * 0.08f * s) +
                       up * (std::cos(arm.camera_shake_time * 61.0f) * 0.06f * s);
        arm.camera_shake_trauma = std::max(0.0f, arm.camera_shake_trauma - dt * 2.2f);
    }

    // 动态速度 FOV（冲刺/飞行时平滑拉宽增强速度感）
    if (arm.enable_dynamic_fov && target_cc != nullptr) {
        f32 bonus_ratio = 0.0f;
        if (target_cc->movement_mode == MovementMode::Flying && target_cc->horizontal_speed > 2.0f) {
            bonus_ratio = math::saturate(target_cc->horizontal_speed / std::max(target_cc->fly_speed, 1.0f));
        } else if (target_cc->horizontal_speed > target_cc->run_speed + 0.1f) {
            const f32 denom = std::max(1.0f, target_cc->sprint_speed - target_cc->run_speed);
            bonus_ratio = math::saturate((target_cc->horizontal_speed - target_cc->run_speed) / denom);
        }
        const f32 target_fov = arm.base_fov_deg + arm.sprint_fov_bonus_deg * bonus_ratio;
        if (dt <= 0.0f) {
            arm.current_fov_deg = target_fov;
        } else {
            const f32 fov_alpha = 1.0f - std::exp(-std::max(0.5f, arm.fov_smooth_speed) * dt);
            arm.current_fov_deg = math::lerp(arm.current_fov_deg, target_fov, fov_alpha);
        }
        if (auto* cam_comp = world.try_get<CameraComponent>(camera_entity)) {
            cam_comp->fov_y_deg = arm.current_fov_deg;
        }
    }

    cam_tf.local.position = pivot - fwd * arm.current_arm_length + shake_offset;
    math::Mat3 rot_m{};
    rot_m.cols[0] = right;
    rot_m.cols[1] = up;
    rot_m.cols[2] = -fwd;
    cam_tf.local.rotation = math::Quat::from_mat3(rot_m).normalize();
    cam_tf.world_matrix = cam_tf.local.to_mat4();
    cam_tf.dirty = true;

    if (arm.sync_target_reference_yaw && target_cc != nullptr) {
        target_cc->reference_yaw_rad = arm.yaw_rad();
        target_cc->camera_pitch_rad = math::to_radians(arm.pitch_deg);
    }
}

} // namespace vx::engine
