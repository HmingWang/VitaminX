// ============================================================================
// Phase 32.1 独立动画编辑器核心功能单元测试
// 覆盖：人形骨骼映射检视/覆写、手动映射重重定向、动画库重应用、事件排序与写时拷贝、
//       通道采样、场景 JSON 往返与事件触发验证。
// ============================================================================
import std;
import vx.core;
import vx.io;
import vx.math;
import vx.ecs;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

const test::TestRegistrar kHumanoidMappingInspectAndOverride{
    "tools", "phase32_humanoid_mapping_inspect_and_override", [] {
        const auto slots = humanoid_bone_slots();
        test::expect_eq(slots.size(), static_cast<usize>(21));

        const SkeletonAsset demo = make_demo_skinned_humanoid();
        const auto auto_map = inspect_humanoid_mapping(demo.skeleton);
        test::expect_eq(auto_map.size(), static_cast<usize>(21));

        usize required_ok = 0;
        usize required_total = 0;
        for (const auto& entry : auto_map) {
            if (entry.required) {
                ++required_total;
                if (entry.joint_index >= 0) ++required_ok;
            }
            test::expect_true(!entry.overridden);
            test::expect_eq(entry.joint_index, entry.auto_joint_index);
        }
        test::expect_eq(required_total, static_cast<usize>(6));
        test::expect_eq(required_ok, static_cast<usize>(6));

        // 对 LeftHand 手动指定为头部骨骼名，验证覆写标记与索引更新
        i32 head_idx = -1;
        std::string head_name;
        for (usize i = 0; i < demo.skeleton.joints.size(); ++i) {
            if (demo.skeleton.joints[i].name == "Head" || demo.skeleton.joints[i].name == "head") {
                head_idx = static_cast<i32>(i);
                head_name = demo.skeleton.joints[i].name;
                break;
            }
        }
        test::require_true(head_idx >= 0);

        std::unordered_map<std::string, std::string> ov{{"LeftHand", head_name}};
        const auto ov_map = inspect_humanoid_mapping(demo.skeleton, ov);
        bool found = false;
        for (const auto& entry : ov_map) {
            if (entry.key == "LeftHand") {
                found = true;
                test::expect_true(entry.overridden);
                test::expect_eq(entry.joint_index, head_idx);
            }
        }
        test::expect_true(found);
    }};

const test::TestRegistrar kRetargetWithManualBoneOverride{
    "tools", "phase32_retarget_with_manual_bone_override", [] {
        const SkeletonAsset src = make_demo_skinned_humanoid();
        SkeletonAsset dst = make_demo_skinned_humanoid();
        dst.clips.clear();

        // 将目标骨架中的左上臂改名为非标准名称，模拟自制/异构角色
        usize renamed_idx = dst.skeleton.joints.size();
        for (usize i = 0; i < dst.skeleton.joints.size(); ++i) {
            if (dst.skeleton.joints[i].name == "LeftUpperArm" ||
                dst.skeleton.joints[i].name == "left_upper_arm") {
                dst.skeleton.joints[i].name = "CustomWing_L";
                renamed_idx = i;
                break;
            }
        }
        test::require_true(renamed_idx < dst.skeleton.joints.size());

        // 不带手动覆写时核心映射缺失，重重定向返回 0
        test::expect_eq(retarget_humanoid_clips(src, dst, {}), static_cast<usize>(0));

        // 带手动覆写后成功重定向并生成 CustomWing_L 通道
        std::unordered_map<std::string, std::string> ov{{"LeftUpperArm", "CustomWing_L"}};
        const usize added = retarget_humanoid_clips(src, dst, {.target_bone_overrides = &ov});
        test::expect_true(added > 0);
        test::require_true(!dst.clips.empty());

        bool has_custom_channel = false;
        for (const auto& clip : dst.clips) {
            for (const auto& ch : clip.channels) {
                if (ch.joint_index == static_cast<u32>(renamed_idx)) {
                    has_custom_channel = true;
                    break;
                }
            }
            if (has_custom_channel) break;
        }
        test::expect_true(has_custom_channel);
    }};

const test::TestRegistrar kClipEventsSyncSortAndSampleChannel{
    "tools", "phase32_clip_events_sync_sort_and_sample_channel", [] {
        std::vector<AnimationEvent> events{
            {0.8f, "late"},
            {0.2f, "early"},
            {0.5f, "mid_a"},
            {0.5f, "mid_b"},
        };
        sort_animation_events(events);
        test::expect_eq(events[0].name, std::string{"early"});
        test::expect_eq(events[1].name, std::string{"mid_a"});
        test::expect_eq(events[2].name, std::string{"mid_b"});
        test::expect_eq(events[3].name, std::string{"late"});

        // 验证写时拷贝不会污染共享 SkeletonAsset
        auto shared = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        test::require_true(!shared->clips.empty());
        const std::string target_clip = shared->clips[0].name;
        const usize orig_ev_count = shared->clips[0].events.size();

        AnimatorComponent anim{};
        anim.asset = shared;
        anim.clip_event_overrides[target_clip] = {{0.45f, "custom_hit"}, {0.10f, "custom_start"}, {999.0f, "clamped"}};
        sync_animator_clip_events(anim);

        test::expect_eq(shared->clips[0].events.size(), orig_ev_count);
        test::require_true(anim.asset.get() != shared.get());
        test::require_true(anim.asset->clips[0].events.size() == 3);
        test::expect_eq(anim.asset->clips[0].events[0].name, std::string{"custom_start"});
        test::expect_eq(anim.asset->clips[0].events[1].name, std::string{"custom_hit"});
        test::expect_near(anim.asset->clips[0].events[2].time_sec, anim.asset->clips[0].duration, 1e-4f);

        // 验证 sample_channel_local_transform 线性插值
        Joint joint{};
        joint.rest_local.position = {1.0f, 2.0f, 3.0f};
        joint.rest_local.scale = {1.0f, 1.0f, 1.0f};
        AnimationChannel ch{};
        ch.pos_times = {0.0f, 1.0f};
        ch.positions = {{0.0f, 0.0f, 0.0f}, {2.0f, 4.0f, 6.0f}};
        const auto sampled = sample_channel_local_transform(joint, ch, 0.5f);
        test::expect_near(sampled.position.x, 1.0f, 1e-4f);
        test::expect_near(sampled.position.y, 2.0f, 1e-4f);
        test::expect_near(sampled.position.z, 3.0f, 1e-4f);
        test::expect_near(sampled.scale.y, 1.0f, 1e-4f);
    }};

const test::TestRegistrar kSceneJsonRoundTripOverridesAndEvents{
    "tools", "phase32_scene_json_roundtrip_overrides_and_events", [] {
        Scene src;
        const auto hero = src.spawn("AnimHero").entity();
        AnimatorComponent anim{};
        anim.asset_path = "procedural:demo_humanoid";
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        anim.clip_index = 0;
        anim.playing = true;
        anim.looping = true;
        anim.humanoid_bone_overrides["LeftHand"] = "Head";
        const std::string clip_name = anim.asset->clips[0].name;
        anim.clip_event_overrides[clip_name] = {{0.25f, "sfx_step"}, {0.75f, "sfx_whoosh"}};
        sync_animator_clip_events(anim);
        src.world().emplace<AnimatorComponent>(hero, std::move(anim));

        const std::string json_text = io::dump_json(src.to_json(), 2);
        auto parsed = io::parse_json(json_text);
        test::require_true(parsed.has_value());

        Scene dst;
        test::expect_ok(dst.from_json(*parsed));
        const auto restored_hero = dst.find_by_name("AnimHero");
        test::require_true(restored_hero.is_valid());
        auto* r_anim = dst.world().try_get<AnimatorComponent>(restored_hero);
        test::require_true(r_anim != nullptr && r_anim->asset != nullptr);

        test::expect_eq(r_anim->humanoid_bone_overrides.at("LeftHand"), std::string{"Head"});
        test::require_true(r_anim->clip_event_overrides.contains(clip_name));
        test::require_true(r_anim->asset->clips[0].events.size() == 2);
        test::expect_eq(r_anim->asset->clips[0].events[0].name, std::string{"sfx_step"});

        r_anim->time_sec = 0.0f;
        advance_animator(*r_anim, 0.30f);
        test::expect_eq(r_anim->last_event_name, std::string{"sfx_step"});
    }};

const test::TestRegistrar kReapplyMotionLibrariesEmptyNoCrash{
    "tools", "phase32_reapply_motion_libraries_empty_safe", [] {
        io::VirtualFileSystem vfs;
        AnimatorComponent anim{};
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        const auto res = reapply_motion_libraries(vfs, anim);
        test::expect_ok(res);
        test::expect_eq(*res, static_cast<usize>(0));
    }};

} // namespace
