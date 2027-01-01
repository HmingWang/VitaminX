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

const test::TestRegistrar kLastFrameSamplingNoWrap{
    "tools", "phase32_1_1_last_frame_sampling_no_wrap", [] {
        Skeleton sk{};
        Joint root{};
        root.name = "Root";
        root.parent_index = -1;
        root.rest_local.position = {0.0f, 0.0f, 0.0f};
        root.rest_local.scale = {1.0f, 1.0f, 1.0f};
        root.inverse_bind_matrix = math::Mat4::identity();
        sk.joints.push_back(root);

        AnimationClip clip{};
        clip.name = "LinearRise";
        clip.duration = 2.0f;
        AnimationChannel ch{};
        ch.joint_index = 0;
        ch.pos_times = {0.0f, 2.0f};
        ch.positions = {{0.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f}};
        clip.channels.push_back(std::move(ch));

        std::array<math::Mat4, kMaxSkinJoints> pal{}, gposes{};

        // 默认 looping=false：精确在 duration 处采样末帧，绝不跳回首帧
        evaluate_animation_ex(sk, clip, 2.0f, pal, &gposes);
        test::expect_near(gposes[0].cols[3].y, 2.0f, 1e-4f);

        // 超出 duration 仍夹紧到末帧
        evaluate_animation_ex(sk, clip, 2.5f, pal, &gposes);
        test::expect_near(gposes[0].cols[3].y, 2.0f, 1e-4f);

        // 显式 looping=true 时才执行回绕
        evaluate_animation_ex(sk, clip, 2.0f, pal, &gposes, true);
        test::expect_near(gposes[0].cols[3].y, 0.0f, 1e-4f);

        // AnimatorComponent：非循环播放完毕停在末帧
        auto asset = std::make_shared<SkeletonAsset>();
        asset->skeleton = sk;
        asset->clips.push_back(clip);
        AnimatorComponent anim{};
        anim.asset = asset;
        anim.clip_index = 0;
        anim.playing = true;
        anim.looping = false;
        advance_animator(anim, 2.5f);
        test::expect_near(anim.time_sec, 2.0f, 1e-4f);
        test::expect_near(anim.global_bone_poses[0].cols[3].y, 2.0f, 1e-4f);

        // AnimatorComponent：即使勾选循环但暂停在末帧，求值仍停在末帧不回跳首帧
        anim.looping = true;
        anim.playing = false;
        anim.time_sec = 2.0f;
        advance_animator(anim, 0.016f);
        test::expect_near(anim.global_bone_poses[0].cols[3].y, 2.0f, 1e-4f);
    }};

const test::TestRegistrar kClipRenameAndDeletePersistence{
    "tools", "phase32_1_1_clip_rename_and_delete_persistence", [] {
        Scene src;
        const auto hero = src.spawn("PersistHero").entity();
        AnimatorComponent anim{};
        anim.asset_path = "procedural:demo_humanoid";
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        ensure_clip_ids(anim.asset->clips);

        const auto walk_idx_opt = find_clip_index(*anim.asset, "Walk");
        const auto run_idx_opt = find_clip_index(*anim.asset, "Run");
        test::require_true(walk_idx_opt.has_value() && run_idx_opt.has_value());

        // 1. 重命名 Walk -> 优雅步行，并以稳定 source_id 添加事件
        test::require_true(rename_animator_clip(anim, *walk_idx_opt, "优雅步行"));
        const std::string walk_id{clip_stable_id(anim.asset->clips[*walk_idx_opt])};
        test::expect_eq(walk_id, std::string{"Walk"});
        test::expect_eq(anim.asset->clips[*walk_idx_opt].name, std::string{"优雅步行"});

        anim.clip_event_overrides[walk_id] = {{0.22f, "graceful_step"}};
        apply_animator_clip_overrides(anim);

        // 2. 删除 Run，并把当前选中剪辑切到 优雅步行
        const auto del_run_opt = find_clip_index(*anim.asset, "Run");
        test::require_true(del_run_opt.has_value());
        test::require_true(delete_animator_clip(anim, *del_run_opt));
        const auto new_walk_idx = find_clip_index(*anim.asset, "优雅步行");
        test::require_true(new_walk_idx.has_value());
        anim.clip_index = *new_walk_idx;

        CharacterControllerComponent cc{};
        cc.walk_clip_name = "优雅步行";
        cc.drive_animator = false; // 保持当前选中剪辑以验证 clip_id 精确恢复

        src.world().emplace<AnimatorComponent>(hero, std::move(anim));
        src.world().emplace<CharacterControllerComponent>(hero, std::move(cc));

        // 3. 执行完整 JSON 往返
        const std::string text = io::dump_json(src.to_json(), 2);
        auto parsed = io::parse_json(text);
        test::require_true(parsed.has_value());

        Scene dst;
        test::expect_ok(dst.from_json(*parsed));
        const auto r_hero = dst.find_by_name("PersistHero");
        test::require_true(r_hero.is_valid());
        auto* r_anim = dst.world().try_get<AnimatorComponent>(r_hero);
        auto* r_cc = dst.world().try_get<CharacterControllerComponent>(r_hero);
        test::require_true(r_anim != nullptr && r_anim->asset != nullptr && r_cc != nullptr);

        // 删除的 Run 不应复活
        test::expect_true(!find_clip_index(*r_anim->asset, "Run").has_value());
        // 重命名的 优雅步行 应保留新名与稳定 source_id
        const auto r_walk = find_clip_index(*r_anim->asset, "优雅步行");
        test::require_true(r_walk.has_value());
        test::expect_eq(r_anim->asset->clips[*r_walk].source_id, std::string{"Walk"});
        test::expect_eq(r_anim->clip_index, *r_walk);
        // 动作槽位绑定仍精确指向 优雅步行
        const auto binds = resolve_locomotion_clips(*r_anim->asset, *r_cc);
        test::expect_eq(binds.walk_clip, *r_walk);
        // 稳定 ID 事件应准确匹配并触发
        test::require_true(r_anim->asset->clips[*r_walk].events.size() == 1);
        test::expect_eq(r_anim->asset->clips[*r_walk].events[0].name, std::string{"graceful_step"});
        r_anim->state_machine.active = false;
        r_anim->time_sec = 0.0f;
        r_anim->playing = true;
        r_anim->speed = 1.0f;
        advance_animator(*r_anim, 0.30f);
        test::expect_eq(r_anim->last_event_name, std::string{"graceful_step"});
    }};

const test::TestRegistrar kFindClipByDisplayNameAndStableId{
    "tools", "phase32_1_1_find_clip_by_display_name_and_stable_id", [] {
        AnimatorComponent anim{};
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        ensure_clip_ids(anim.asset->clips);
        const auto walk_idx = find_clip_index(*anim.asset, "Walk");
        test::require_true(walk_idx.has_value());
        test::require_true(rename_animator_clip(anim, *walk_idx, "慢步巡游"));

        const auto by_display = find_clip_index(*anim.asset, "慢步巡游");
        const auto by_id = find_clip_index(*anim.asset, "Walk");
        const auto by_id_ci = find_clip_index(*anim.asset, "walk");
        test::require_true(by_display.has_value() && by_id.has_value() && by_id_ci.has_value());
        test::expect_eq(*by_display, *walk_idx);
        test::expect_eq(*by_id, *walk_idx);
        test::expect_eq(*by_id_ci, *walk_idx);
    }};

const test::TestRegistrar kCrossfadeFromNonLoopingPreservesEndPose{
    "tools", "phase32_1_1_crossfade_from_nonlooping_preserves_end_pose", [] {
        Skeleton sk{};
        Joint root{};
        root.name = "Root";
        root.parent_index = -1;
        root.rest_local.scale = {1.0f, 1.0f, 1.0f};
        root.inverse_bind_matrix = math::Mat4::identity();
        sk.joints.push_back(root);

        AnimationClip clip_a{.name = "A", .duration = 1.0f};
        AnimationChannel ch_a{};
        ch_a.joint_index = 0;
        ch_a.pos_times = {0.0f, 1.0f};
        ch_a.positions = {{0.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f}};
        clip_a.channels.push_back(ch_a);

        AnimationClip clip_b{.name = "B", .duration = 1.0f};
        AnimationChannel ch_b{};
        ch_b.joint_index = 0;
        ch_b.pos_times = {0.0f, 1.0f};
        ch_b.positions = {{0.0f, 2.0f, 0.0f}, {0.0f, 2.0f, 0.0f}};
        clip_b.channels.push_back(ch_b);

        auto asset = std::make_shared<SkeletonAsset>();
        asset->skeleton = sk;
        asset->clips = {clip_a, clip_b};

        AnimatorComponent anim{};
        anim.asset = asset;
        anim.clip_index = 0;
        anim.looping = false;
        anim.playing = true;
        advance_animator(anim, 1.2f);
        test::expect_near(anim.global_bone_poses[0].cols[3].y, 2.0f, 1e-4f);

        // 从停在末帧的非循环动画交叉淡入到恒为 y=2 的新动画，混合中点绝不能回跳到 y=0 附近
        anim.looping = true;
        anim.crossfade_to(1, 0.4f);
        anim.prev_looping = false;
        advance_animator(anim, 0.2f);
        test::expect_near(anim.global_bone_poses[0].cols[3].y, 2.0f, 1e-4f);
    }};

} // namespace
