// ============================================================================
// Phase 34 头发、衣物与角色物理升级单元测试
// 覆盖：风场湍流与分类风敏度、移动迎风惯性、水下浮力与阻尼、地面防穿插、
//       冲击脉冲衰减、材质预设与 SpringPhysicsConfig JSON 往返。
// ============================================================================
import std;
import vx.core;
import vx.math;
import vx.io;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

std::shared_ptr<SkeletonAsset> make_hair_and_skirt_rig() {
    auto asset = std::make_shared<SkeletonAsset>();
    auto add = [&](std::string nm, i32 parent, math::Vec3 pos) -> usize {
        Joint j{};
        j.name = std::move(nm);
        j.parent_index = parent;
        j.rest_local.position = pos;
        j.rest_local.scale = {1.0f, 1.0f, 1.0f};
        j.inverse_bind_matrix = math::Mat4::identity();
        asset->skeleton.joints.push_back(std::move(j));
        return asset->skeleton.joints.size() - 1u;
    };
    const usize hips = add("Hips", -1, {0.0f, 0.9f, 0.0f});
    const usize spine = add("Spine", static_cast<i32>(hips), {0.0f, 0.35f, 0.0f});
    const usize head = add("Head", static_cast<i32>(spine), {0.0f, 0.35f, 0.0f});
    const usize hair_a = add("Hair_A_Phy", static_cast<i32>(head), {0.0f, 0.05f, -0.05f});
    (void)add("Hair_B_Phy", static_cast<i32>(hair_a), {0.0f, -0.25f, 0.0f});

    // 长裙摆从骨盆垂至接近地面（y = 0.08m）
    const usize skirt_a = add("Skirt_A_Phy", static_cast<i32>(hips), {0.0f, -0.35f, 0.05f});
    (void)add("Skirt_B_Phy", static_cast<i32>(skirt_a), {0.0f, -0.45f, 0.0f});

    asset->clips.push_back(AnimationClip{.name = "Idle", .source_id = "Idle", .duration = 2.0f});
    return asset;
}

const test::TestRegistrar kWindAndMotionInertia{
    "tools", "phase34_wind_and_motion_inertia_deflection", [] {
        AnimatorComponent anim{};
        anim.asset = make_hair_and_skirt_rig();
        anim.playing = true;
        anim.looping = true;
        anim.spring_config.wind_world = {6.0f, 0.0f, 0.0f};
        anim.spring_config.wind_turbulence = 0.0f;
        anim.spring_config.hair_wind_scale = 1.4f;
        anim.spring_config.cloth_wind_scale = 1.6f;

        advance_animator(anim, 0.0f); // 初始化弹簧
        const f32 rest_hair_x = anim.global_bone_poses[3].cols[3].x;
        const f32 rest_skirt_x = anim.global_bone_poses[5].cols[3].x;

        for (int i = 0; i < 40; ++i) {
            advance_animator(anim, 1.0f / 60.0f);
        }
        // 正向 +X 风应推动发丝与裙摆尾部向 +X 方向偏转
        f32 max_hair_dx = -1.0f;
        f32 max_skirt_dx = -1.0f;
        for (const auto& sp : anim.springs) {
            if (sp.category == SpringCategory::Hair) max_hair_dx = std::max(max_hair_dx, sp.position.x - rest_hair_x);
            if (sp.category == SpringCategory::Cloth) max_skirt_dx = std::max(max_skirt_dx, sp.position.x - rest_skirt_x);
        }
        test::expect_true(max_hair_dx > 0.01f);
        test::expect_true(max_skirt_dx > 0.01f);

        // 取消环境风，注入 +Z 高速奔跑速度：迎风惯性应把发丝与裙摆吹向 -Z
        anim.spring_config.wind_world = math::Vec3::zero();
        for (int i = 0; i < 45; ++i) {
            inject_spring_motion_and_wind(anim, math::Mat4::identity(), {0.0f, 0.0f, 12.0f}, false, 1.0f / 60.0f);
            advance_animator(anim, 1.0f / 60.0f);
        }
        bool any_back_deflect = false;
        for (const auto& sp : anim.springs) {
            if (sp.category == SpringCategory::Cloth && sp.position.z < 0.0f) {
                any_back_deflect = true;
            }
        }
        test::expect_true(any_back_deflect);
    }};

const test::TestRegistrar kUnderwaterBuoyancyAndDrag{
    "tools", "phase34_underwater_buoyancy_and_drag", [] {
        AnimatorComponent anim{};
        anim.asset = make_hair_and_skirt_rig();
        anim.playing = true;
        apply_spring_material_preset(anim.spring_config, SpringMaterialPreset::Underwater);
        anim.spring_config.underwater_buoyancy = 6.0f;
        anim.spring_config.wind_turbulence = 0.0f;

        advance_animator(anim, 0.0f);
        math::Vec3 rest_pos{};
        for (const auto& sp : anim.springs) {
            if (sp.index == 5) rest_pos = sp.position;
        }
        for (int i = 0; i < 60; ++i) {
            inject_spring_motion_and_wind(anim, math::Mat4::identity(), math::Vec3::zero(), true, 1.0f / 60.0f);
            advance_animator(anim, 1.0f / 60.0f);
        }
        math::Vec3 uw_pos{};
        for (const auto& sp : anim.springs) {
            if (sp.index == 5) uw_pos = sp.position;
        }
        // 水下浮力结合水波径向扰动应产生显著漂浮偏转且高于静息下垂最低点
        test::expect_true(math::length(uw_pos - rest_pos) > 0.01f);
        test::expect_true(uw_pos.y > rest_pos.y);
    }};

const test::TestRegistrar kFloorCollisionAndImpulse{
    "tools", "phase34_floor_plane_collision_and_impulse", [] {
        AnimatorComponent anim{};
        anim.asset = make_hair_and_skirt_rig();
        anim.playing = true;
        anim.spring_config.enable_floor_collision = true;
        anim.spring_config.floor_height_local = 0.15f;
        anim.spring_config.wind_turbulence = 0.0f;

        advance_animator(anim, 0.0f);
        // 向下强力冲击测试地板防穿插
        add_spring_impulse(anim, math::Mat4::identity(), {0.0f, -25.0f, 0.0f});
        const f32 initial_imp = math::length(anim.spring_config.runtime_impulse_local);
        test::expect_true(initial_imp > 10.0f);

        for (int i = 0; i < 30; ++i) {
            advance_animator(anim, 1.0f / 60.0f);
            for (const auto& sp : anim.springs) {
                if (sp.floor_clamp_eligible && sp.bone_length > 0.0f) {
                    test::expect_true(sp.position.y >= anim.spring_config.floor_height_local - 1e-3f);
                }
            }
        }
        // 冲击脉冲应随时间指数衰减
        test::expect_true(math::length(anim.spring_config.runtime_impulse_local) < initial_imp * 0.15f);
    }};

const test::TestRegistrar kSpringPresetsAndJsonRoundtrip{
    "tools", "phase34_spring_presets_and_json_roundtrip", [] {
        Scene src;
        const auto hero = src.spawn("SpringHero").entity();
        AnimatorComponent anim{};
        anim.asset_path = "procedural:demo_beacon";
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_beacon());
        apply_spring_material_preset(anim.spring_config, SpringMaterialPreset::LightRibbon);
        anim.spring_config.wind_world = {3.5f, 0.2f, -1.5f};
        anim.spring_config.floor_height_local = 0.08f;
        src.world().emplace<AnimatorComponent>(hero, std::move(anim));

        const std::string text = io::dump_json(src.to_json(), 2);
        auto parsed = io::parse_json(text);
        test::require_true(parsed.has_value());

        Scene dst;
        test::expect_ok(dst.from_json(*parsed));
        const auto r_hero = dst.find_by_name("SpringHero");
        test::require_true(r_hero.is_valid());
        const auto& rsp = dst.world().get<AnimatorComponent>(r_hero).spring_config;
        test::expect_near(rsp.stiffness_scale, 0.55f, 1e-4f);
        test::expect_near(rsp.cloth_wind_scale, 1.80f, 1e-4f);
        test::expect_near(rsp.wind_turbulence, 0.65f, 1e-4f);
        test::expect_near(rsp.wind_world.x, 3.5f, 1e-4f);
        test::expect_near(rsp.wind_world.z, -1.5f, 1e-4f);
        test::expect_near(rsp.floor_height_local, 0.08f, 1e-4f);
    }};

} // namespace
