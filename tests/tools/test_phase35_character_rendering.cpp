// ============================================================================
// Phase 35 角色渲染与画质提升单元测试
// 覆盖：布料丝绒着色分类、动态表情预设平滑融合与自动回归平静、
//       受击闪光触发与衰减、轮廓背光与表情配置 JSON 往返。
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

const test::TestRegistrar kClothShadingModelClassification{
    "tools", "phase35_cloth_shading_model_classification", [] {
        test::expect_eq(classify_character_shading_model("Velvet_Skirt", 0.0f), SurfaceShadingModel::Cloth);
        test::expect_eq(classify_character_shading_model("Silk_Cape", 0.0f), SurfaceShadingModel::Cloth);
        test::expect_eq(classify_character_shading_model("Mage_Robe", 0.0f), SurfaceShadingModel::Cloth);
        test::expect_eq(classify_character_shading_model("Winter_Coat", 0.1f), SurfaceShadingModel::Cloth);
        test::expect_eq(classify_character_shading_model("Cloth_Tunic", 0.0f), SurfaceShadingModel::Cloth);

        // 兼容性断言：高金属度裙装、金属护甲、发带、皮靴保持 Standard
        test::expect_eq(classify_character_shading_model("PC0002_11_Skirt", 1.0f), SurfaceShadingModel::Standard);
        test::expect_eq(classify_character_shading_model("Plate_Armor_Coat", 0.0f), SurfaceShadingModel::Standard);
        test::expect_eq(classify_character_shading_model("Hair_Ribbon", 0.0f), SurfaceShadingModel::Standard);
        test::expect_eq(classify_character_shading_model("Leather_Boot", 0.0f), SurfaceShadingModel::Standard);

        // 皮肤、头发、眼球分类保持不变
        test::expect_eq(classify_character_shading_model("Face_Skin", 0.0f), SurfaceShadingModel::Skin);
        test::expect_eq(classify_character_shading_model("Character_Hair", 0.0f), SurfaceShadingModel::Hair);
        test::expect_eq(classify_character_shading_model("Iris_Left", 0.0f), SurfaceShadingModel::Eye);
    }};

const test::TestRegistrar kFacialPresetSmoothingAndReturn{
    "tools", "phase35_facial_preset_smoothing_and_auto_return", [] {
        auto asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        auto add_morph = [&](std::string name, math::Vec3 pos_delta) {
            MorphTargetChannel ch{};
            ch.name = std::move(name);
            ch.default_weight = 0.0f;
            ch.deltas.push_back({0u, pos_delta, {0.0f, 0.0f, 0.0f}});
            asset->morph_targets.push_back(std::move(ch));
        };
        add_morph("MouthSmile", {0.0f, 0.05f, 0.0f});
        add_morph("JawOpen", {0.0f, -0.04f, 0.0f});
        add_morph("BrowDown", {0.0f, -0.02f, 0.0f});
        add_morph("EyeSquint", {0.0f, -0.01f, 0.0f});

        AnimatorComponent anim{};
        anim.asset = asset;
        anim.playing = true;
        anim.facial.auto_blink = false;

        set_facial_preset(anim.facial, FacialPreset::Pain, 0.25f, 16.0f);
        update_facial_morphs(anim, 0.15f);
        test::expect_true(anim.facial.brow_down > 0.5f);
        test::expect_true(anim.facial.squint > 0.6f);
        test::expect_true(anim.facial.jaw_open > 0.3f);
        test::expect_true(anim.facial.gpu_dirty);
        test::require_true(!anim.facial.morphed_vertices.empty());

        // 超过 hold_sec 后应自动切换回 Neutral 并平滑趋近于 0
        for (int i = 0; i < 30; ++i) {
            update_facial_morphs(anim, 1.0f / 60.0f);
        }
        test::expect_true(anim.facial.active_preset == FacialPreset::Neutral);
        test::expect_true(anim.facial.brow_down < 0.05f);
        test::expect_true(anim.facial.squint < 0.05f);
        test::expect_true(anim.facial.jaw_open < 0.05f);
    }};

const test::TestRegistrar kHitFlashTriggerAndDecay{
    "tools", "phase35_hit_flash_trigger_and_decay", [] {
        AnimatorComponent anim{};
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_beacon());
        trigger_animator_hit_flash(anim, {1.0f, 0.25f, 0.15f, 1.0f}, 0.9f);
        test::expect_near(anim.hit_flash_intensity, 0.9f, 1e-4f);
        test::expect_near(anim.hit_flash_color.r, 1.0f, 1e-4f);

        for (int i = 0; i < 60; ++i) {
            advance_animator(anim, 1.0f / 60.0f);
        }
        test::expect_true(anim.hit_flash_intensity < 0.01f);
    }};

const test::TestRegistrar kFacialAndRimJsonRoundtrip{
    "tools", "phase35_facial_and_rim_json_roundtrip", [] {
        Scene src;
        const auto hero = src.spawn("RenderHero").entity();
        AnimatorComponent anim{};
        anim.asset_path = "procedural:demo_beacon";
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_beacon());
        anim.rim_light_strength = 0.72f;
        anim.facial.auto_blink = false;
        anim.facial.auto_combat_expression = false;
        set_facial_preset(anim.facial, FacialPreset::Happy, 0.0f);
        src.world().emplace<AnimatorComponent>(hero, std::move(anim));

        const std::string text = io::dump_json(src.to_json(), 2);
        auto parsed = io::parse_json(text);
        test::require_true(parsed.has_value());

        Scene dst;
        test::expect_ok(dst.from_json(*parsed));
        const auto r_hero = dst.find_by_name("RenderHero");
        test::require_true(r_hero.is_valid());
        const auto& ra = dst.world().get<AnimatorComponent>(r_hero);
        test::expect_near(ra.rim_light_strength, 0.72f, 1e-4f);
        test::expect_false(ra.facial.auto_blink);
        test::expect_false(ra.facial.auto_combat_expression);
        test::expect_true(ra.facial.active_preset == FacialPreset::Happy);
    }};

} // namespace
