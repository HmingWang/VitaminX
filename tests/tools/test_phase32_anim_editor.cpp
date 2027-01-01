// ============================================================================
// Phase 32.1 独立动画编辑器核心功能单元测试
// 覆盖：人形骨骼映射检视/覆写、手动映射重重定向、动画库重应用、事件排序与写时拷贝、
//       通道采样、场景 JSON 往返与事件触发验证。
// ============================================================================
import std;
import vx.core;
import vx.io;
import vx.async;
import vx.math;
import vx.ecs;
import vx.physics;
import vx.rhi;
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

const test::TestRegistrar kAutoMatchAfterRenameWithoutManualSlot{
    "tools", "phase32_1_1_auto_match_after_rename_without_manual_slot", [] {
        AnimatorComponent anim{};
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        ensure_clip_ids(anim.asset->clips);

        const auto walk_idx = find_clip_by_id(*anim.asset, "Walk");
        const auto swim_idx = find_clip_by_id(*anim.asset, "Swim");
        test::require_true(walk_idx.has_value() && swim_idx.has_value());

        test::require_true(rename_animator_clip(anim, *walk_idx, "优雅步行"));
        test::require_true(rename_animator_clip(anim, *swim_idx, "自由泳"));

        // 不配置任何手动槽位，仍应通过稳定 ID 自动匹配到重命名后的步行与游泳剪辑
        const auto binds = resolve_locomotion_clips(*anim.asset);
        test::expect_true(binds.has_walk);
        test::expect_eq(binds.walk_clip, *walk_idx);
        test::expect_eq(binds.swim_clip, *swim_idx);
    }};

const test::TestRegistrar kFindClipByIdVsDisplayNameConflict{
    "tools", "phase32_1_1_find_clip_by_id_vs_display_name_conflict", [] {
        SkeletonAsset asset{};
        asset.clips.push_back(AnimationClip{.name = "Run", .source_id = "Walk", .duration = 1.0f});
        asset.clips.push_back(AnimationClip{.name = "快速奔跑", .source_id = "Run", .duration = 1.0f});

        const auto by_id = find_clip_by_id(asset, "Run");
        const auto by_display = find_clip_by_display_name(asset, "Run");
        const auto by_compat = find_clip_index(asset, "Run");
        test::require_true(by_id.has_value() && by_display.has_value() && by_compat.has_value());
        test::expect_eq(*by_id, static_cast<usize>(1));
        test::expect_eq(*by_display, static_cast<usize>(0));
        test::expect_eq(*by_compat, static_cast<usize>(1));
    }};

const test::TestRegistrar kRestoreDeletedClipsAtomicOnFailureAndSuccess{
    "tools", "phase32_1_1_restore_deleted_clips_atomic_on_failure_and_success", [] {
        io::VirtualFileSystem vfs;
        AnimatorComponent anim{};
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        ensure_clip_ids(anim.asset->clips);

        const auto walk_idx = find_clip_by_id(*anim.asset, "Walk");
        const auto run_idx = find_clip_by_id(*anim.asset, "Run");
        test::require_true(walk_idx.has_value() && run_idx.has_value());
        test::require_true(delete_animator_clip(anim, *run_idx));
        const auto kept_walk_idx = find_clip_by_id(*anim.asset, "Walk");
        test::require_true(kept_walk_idx.has_value());
        anim.clip_index = *kept_walk_idx;

        const usize clips_before_fail = anim.asset->clips.size();
        const usize deleted_before_fail = anim.deleted_clip_ids.size();

        // 挂接一个不存在的外部动作库，恢复必须失败并保持原有状态完好无损
        anim.motion_libraries.push_back({"/missing/non_existent.fbx", true});
        const auto fail_st = restore_deleted_clips(vfs, anim, make_demo_skinned_humanoid());
        test::expect_true(!fail_st.has_value());
        test::expect_eq(anim.asset->clips.size(), clips_before_fail);
        test::expect_eq(anim.deleted_clip_ids.size(), deleted_before_fail);
        test::expect_true(!find_clip_by_id(*anim.asset, "Run").has_value());

        // 移除无效路径后再次恢复，应原子成功恢复 Run 并保留当前 Walk 选中项
        anim.motion_libraries.clear();
        const auto ok_st = restore_deleted_clips(vfs, anim, make_demo_skinned_humanoid());
        test::expect_ok(ok_st);
        test::expect_true(anim.deleted_clip_ids.empty());
        test::expect_true(find_clip_by_id(*anim.asset, "Run").has_value());
        test::expect_eq(clip_stable_id(anim.asset->clips[anim.clip_index]), std::string_view{"Walk"});
    }};

const test::TestRegistrar kCloneAnimationAssetZeroGeometryCopy{
    "tools", "phase32_1_2_clone_animation_asset_zero_geometry_copy", [] {
        auto orig = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        orig->images.push_back(make_solid_image(4, 4, {1.0f, 0.5f, 0.25f, 1.0f}));
        orig->morph_targets.push_back(MorphTargetChannel{
            .name = "Smile",
            .default_weight = 0.0f,
            .deltas = {{0u, {0.0f, 0.02f, 0.0f}, {0.0f, 0.0f, 0.0f}}},
        });
        const usize orig_geom_bytes = orig->owned_geometry_bytes();
        test::expect_true(orig_geom_bytes > 0);
        test::expect_true(!orig->shares_geometry());

        auto cloned = clone_animation_asset(orig);
        test::require_true(cloned != nullptr);
        test::expect_true(cloned->shares_geometry());
        test::expect_eq(cloned->owned_geometry_bytes(), static_cast<usize>(0));
        test::expect_true(&cloned->geometry() == orig.get());

        // 修改克隆体动画剪辑不影响原资产
        const usize orig_clip_count = orig->clips.size();
        cloned->clips.push_back(AnimationClip{.name = "Extra", .source_id = "Extra", .duration = 0.5f});
        test::expect_eq(orig->clips.size(), orig_clip_count);

        // 共享几何副本仍可正常创建 GPU 蒙皮网格
        auto dev = rhi::create_null_device("NullSharedGeomTest");
        auto gpu = create_gpu_skinned_mesh(*dev, *cloned);
        test::expect_ok(gpu);
        destroy_gpu_skinned_mesh(*dev, *gpu);
    }};

const test::TestRegistrar kAsyncMotionBatchImportProgressCancelAndFailures{
    "tools", "phase32_1_2_async_motion_batch_import_progress_cancel_and_failures", [] {
        async::JobSystem jobs{2};
        io::VirtualFileSystem vfs;
        auto mem = std::make_shared<io::MemoryMount>();
        test::expect_ok(vfs.mount("/mem", mem));
        test::expect_ok(vfs.write_text("/mem/corrupt.fbx", "not a valid fbx payload"));

        AnimatorComponent anim{};
        auto shared = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        anim.asset = shared;
        const usize orig_clips = shared->clips.size();

        // 1. 验证失败记录与进度统计
        std::vector<MotionLibraryRef> requests{
            {"/mem/missing.fbx", true},
            {"/mem/corrupt.fbx", true},
            {"relative/invalid.glb", true},
        };
        AsyncMotionBatchImport batch;
        batch.start(jobs, vfs, anim.asset->skeleton, anim.humanoid_bone_overrides, requests, anim.motion_libraries);
        while (batch.is_active() && !batch.is_finished()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        test::expect_eq(batch.completed_count(), static_cast<usize>(3));
        test::expect_near(batch.progress(), 1.0f, 1e-4f);
        test::expect_eq(batch.failed_items().size(), static_cast<usize>(3));

        const auto summary = batch.commit_to(anim);
        test::expect_eq(summary.succeeded, static_cast<usize>(0));
        test::expect_eq(summary.failed, static_cast<usize>(3));
        test::expect_eq(summary.failures.size(), static_cast<usize>(3));
        test::expect_eq(shared->clips.size(), orig_clips);
        test::expect_true(!batch.is_active());

        // 2. 验证取消接口可安全收尾且计总数一致
        std::vector<MotionLibraryRef> cancel_requests;
        for (int i = 0; i < 8; ++i) {
            cancel_requests.push_back({std::format("/mem/missing_{}.fbx", i), true});
        }
        batch.start(jobs, vfs, anim.asset->skeleton, anim.humanoid_bone_overrides, cancel_requests, anim.motion_libraries);
        batch.cancel();
        const auto cancel_summary = batch.commit_to(anim);
        test::expect_eq(cancel_summary.succeeded + cancel_summary.failed + cancel_summary.cancelled, static_cast<usize>(8));
        test::expect_true(!batch.is_active());
    }};

const test::TestRegistrar kBlendSpace1DExactWeights{
    "tools", "phase32_2_blend_space_1d_exact_weights", [] {
        SkeletonAsset asset{};
        asset.clips.push_back(AnimationClip{.name = "Idle", .source_id = "Idle", .duration = 1.0f});
        asset.clips.push_back(AnimationClip{.name = "Walk", .source_id = "Walk", .duration = 1.0f});
        asset.clips.push_back(AnimationClip{.name = "Run", .source_id = "Run", .duration = 0.8f});
        asset.clips.push_back(AnimationClip{.name = "Sprint", .source_id = "Sprint", .duration = 0.6f});

        BlendSpace bs{};
        bs.name = "Locomotion1D";
        bs.type = BlendSpaceType::Blend1D;
        bs.param_x = "speed";
        bs.min_bounds = {0.0f, 0.0f};
        bs.max_bounds = {10.0f, 0.0f};
        bs.samples = {
            {"Idle", {0.0f, 0.0f}, 1.0f, false},
            {"Walk", {2.5f, 0.0f}, 1.0f, true},
            {"Run", {7.0f, 0.0f}, 1.0f, true},
            {"Sprint", {10.0f, 0.0f}, 1.0f, true},
        };

        auto weight_of = [&](f32 speed, usize clip_idx) -> f32 {
            const auto ws = compute_blend_space_weights(asset, bs, {speed, 0.0f});
            f32 sum = 0.0f;
            f32 found = 0.0f;
            for (const auto& w : ws) {
                sum += w.weight;
                if (w.clip_index == clip_idx) found = w.weight;
            }
            test::expect_near(sum, 1.0f, 1e-4f);
            return found;
        };

        test::expect_near(weight_of(0.0f, 0), 1.0f, 1e-4f);
        test::expect_near(weight_of(-2.0f, 0), 1.0f, 1e-4f);
        test::expect_near(weight_of(1.25f, 0), 0.5f, 1e-4f);
        test::expect_near(weight_of(1.25f, 1), 0.5f, 1e-4f);
        test::expect_near(weight_of(2.5f, 1), 1.0f, 1e-4f);
        test::expect_near(weight_of(4.75f, 1), 0.5f, 1e-4f);
        test::expect_near(weight_of(4.75f, 2), 0.5f, 1e-4f);
        test::expect_near(weight_of(7.0f, 2), 1.0f, 1e-4f);
        test::expect_near(weight_of(10.0f, 3), 1.0f, 1e-4f);
        test::expect_near(weight_of(15.0f, 3), 1.0f, 1e-4f);
    }};

const test::TestRegistrar kBlendSpace2DEightWayGradientBand{
    "tools", "phase32_2_blend_space_2d_eight_way_gradient_band", [] {
        SkeletonAsset asset{};
        asset.clips.push_back(AnimationClip{.name = "Idle", .source_id = "Idle", .duration = 1.0f});
        asset.clips.push_back(AnimationClip{.name = "WalkFwd", .source_id = "WalkFwd", .duration = 1.0f});
        asset.clips.push_back(AnimationClip{.name = "WalkBack", .source_id = "WalkBack", .duration = 1.0f});
        asset.clips.push_back(AnimationClip{.name = "StrafeLeft", .source_id = "StrafeLeft", .duration = 1.0f});
        asset.clips.push_back(AnimationClip{.name = "StrafeRight", .source_id = "StrafeRight", .duration = 1.0f});

        BlendSpace bs{};
        bs.name = "Locomotion2D";
        bs.type = BlendSpaceType::Blend2D;
        bs.param_x = "move_x";
        bs.param_y = "move_y";
        bs.min_bounds = {-2.5f, -2.5f};
        bs.max_bounds = {2.5f, 2.5f};
        bs.samples = {
            {"Idle", {0.0f, 0.0f}, 1.0f, false},
            {"WalkFwd", {0.0f, 2.5f}, 1.0f, true},
            {"WalkBack", {0.0f, -2.5f}, 1.0f, true},
            {"StrafeLeft", {-2.5f, 0.0f}, 1.0f, true},
            {"StrafeRight", {2.5f, 0.0f}, 1.0f, true},
        };

        auto get_w = [&](math::Vec2 p, usize clip_idx) -> f32 {
            const auto ws = compute_blend_space_weights(asset, bs, p);
            f32 sum = 0.0f;
            f32 found = 0.0f;
            for (const auto& w : ws) {
                sum += w.weight;
                if (w.clip_index == clip_idx) found = w.weight;
            }
            test::expect_near(sum, 1.0f, 1e-4f);
            return found;
        };

        // 精确命中各采样点
        test::expect_near(get_w({0.0f, 0.0f}, 0), 1.0f, 1e-4f);
        test::expect_near(get_w({0.0f, 2.5f}, 1), 1.0f, 1e-4f);
        test::expect_near(get_w({0.0f, -2.5f}, 2), 1.0f, 1e-4f);
        test::expect_near(get_w({-2.5f, 0.0f}, 3), 1.0f, 1e-4f);
        test::expect_near(get_w({2.5f, 0.0f}, 4), 1.0f, 1e-4f);

        // 前走半速：50% Idle + 50% WalkFwd
        test::expect_near(get_w({0.0f, 1.25f}, 0), 0.5f, 1e-3f);
        test::expect_near(get_w({0.0f, 1.25f}, 1), 0.5f, 1e-3f);

        // 右前斜向：50% WalkFwd + 50% StrafeRight，后退与左移权重为 0
        test::expect_near(get_w({2.5f, 2.5f}, 1), 0.5f, 1e-3f);
        test::expect_near(get_w({2.5f, 2.5f}, 4), 0.5f, 1e-3f);
        test::expect_near(get_w({2.5f, 2.5f}, 2), 0.0f, 1e-4f);
        test::expect_near(get_w({2.5f, 2.5f}, 3), 0.0f, 1e-4f);
    }};

const test::TestRegistrar kGaitPhaseSyncAndMultiBlend{
    "tools", "phase32_2_gait_phase_synchronization_and_multi_blend", [] {
        Skeleton sk{};
        Joint root{};
        root.name = "Root";
        root.parent_index = -1;
        root.rest_local.scale = {1.0f, 1.0f, 1.0f};
        root.inverse_bind_matrix = math::Mat4::identity();
        sk.joints.push_back(root);

        // 两个周期不同的移动剪辑（1.0s 与 0.5s），均在相位 0.5 达到峰值 y=2 与 y=4
        AnimationClip walk{.name = "Walk", .source_id = "Walk", .duration = 1.0f};
        walk.channels.push_back({0, {0.0f, 0.5f, 1.0f}, {{0, 0, 0}, {0, 2, 0}, {0, 0, 0}}, {}, {}, {}, {}});
        AnimationClip run{.name = "Run", .source_id = "Run", .duration = 0.5f};
        run.channels.push_back({0, {0.0f, 0.25f, 0.5f}, {{0, 0, 0}, {0, 4, 0}, {0, 0, 0}}, {}, {}, {}, {}});

        auto asset = std::make_shared<SkeletonAsset>();
        asset->skeleton = sk;
        asset->clips = {walk, run};

        BlendSpace bs{};
        bs.name = "Sync1D";
        bs.type = BlendSpaceType::Blend1D;
        bs.phase_sync = true;
        bs.samples = {
            {"Walk", {0.0f, 0.0f}, 1.0f, true},
            {"Run", {1.0f, 0.0f}, 1.0f, true},
        };

        AnimatorComponent anim{};
        anim.asset = asset;
        anim.playing = true;
        // 50/50 混合的有效周期 = 0.5*1.0 + 0.5*0.5 = 0.75s，推进 0.375s 应恰好到达 phase=0.5
        evaluate_blend_space_step(anim, bs, {0.5f, 0.0f}, 0.375f);
        test::expect_near(anim.blend_phase, 0.5f, 1e-3f);
        // 同步相位 0.5 时 Walk 处于 y=2，Run 处于 y=4，50/50 混合高度应恰好为 3.0
        test::expect_near(anim.global_bone_poses[0].cols[3].y, 3.0f, 1e-3f);

        // 直接测试 evaluate_multi_blended_animation
        const std::array<const AnimationClip*, 2> clip_ptrs{&asset->clips[0], &asset->clips[1]};
        const std::array<f32, 2> times{0.5f, 0.25f};
        const std::array<f32, 2> weights{0.25f, 0.75f};
        std::array<math::Mat4, kMaxSkinJoints> pal{}, gp{};
        evaluate_multi_blended_animation(sk, clip_ptrs, times, weights, pal, &gp, true);
        test::expect_near(gp[0].cols[3].y, 3.5f, 1e-3f);
    }};

const test::TestRegistrar kBlendSpaceStateMachineAndControllerDrive{
    "tools", "phase32_2_blend_space_state_machine_and_controller_drive", [] {
        physics::PhysicsWorld physics;
        physics.create_body({
            .type = physics::BodyType::Static,
            .shape = physics::ColliderShape::make_box({20.0f, 0.5f, 20.0f}),
            .position = {0.0f, -0.5f, 0.0f},
        });
        auto asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        ensure_clip_ids(asset->clips);

        AnimatorComponent anim{};
        anim.asset = asset;
        CharacterControllerComponent cc{};
        cc.use_blend_space = true;
        cc.drive_animator = true;
        cc.facing_yaw_rad = 0.0f;
        cc.grounded = true;
        apply_character_locomotion(anim, cc);

        test::require_true(!anim.blend_spaces.empty());
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Locomotion"});
        test::expect_true(anim.state_machine.states[0].blend_space_index >= 0);

        TransformComponent tf{};
        tf.set_position({0.0f, 0.02f, 0.0f});
        cc.move_input = {0.0f, 1.0f};
        step_character_controller(tf, cc, &anim, physics, 0.05f);
        advance_animator(anim, 0.05f);
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Locomotion"});
        test::expect_true(!anim.last_blend_weights.empty());
        test::expect_true(anim.state_machine.get_float("speed") > 0.0f);
        test::expect_true(anim.state_machine.get_float("move_y") > 0.0f);

        // 触发攻击状态转移应正常离开 Locomotion
        anim.state_machine.fire_trigger("attack");
        advance_animator(anim, 0.02f);
        test::expect_eq(anim.state_machine.current_state_name(), std::string_view{"Attack"});
    }};

const test::TestRegistrar kBlendSpaceSceneJsonRoundTrip{
    "tools", "phase32_2_blend_space_scene_json_roundtrip", [] {
        Scene src;
        const auto hero = src.spawn("BsHero").entity();
        AnimatorComponent anim{};
        anim.asset_path = "procedural:demo_humanoid";
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        ensure_clip_ids(anim.asset->clips);
        anim.blend_spaces.push_back(BlendSpace{
            .name = "Ground2D",
            .type = BlendSpaceType::Blend2D,
            .param_x = "move_x",
            .param_y = "move_y",
            .min_bounds = {-7.0f, -4.5f},
            .max_bounds = {7.0f, 10.0f},
            .phase_sync = true,
            .samples = {
                {"Idle", {0.0f, 0.0f}, 1.0f, false},
                {"Walk", {0.0f, 2.5f}, 1.2f, true},
            },
        });
        anim.active_blend_space = 0;

        CharacterControllerComponent cc{};
        cc.use_blend_space = true;
        cc.sprint_speed = 11.5f;
        cc.sprint_clip_name = "Run";
        cc.strafe_left_clip_name = "Walk";
        cc.strafe_right_clip_name = "Walk";
        cc.drive_animator = false;

        src.world().emplace<AnimatorComponent>(hero, std::move(anim));
        src.world().emplace<CharacterControllerComponent>(hero, std::move(cc));

        const std::string json_text = io::dump_json(src.to_json(), 2);
        auto parsed = io::parse_json(json_text);
        test::require_true(parsed.has_value());

        Scene dst;
        test::expect_ok(dst.from_json(*parsed));
        const auto r_hero = dst.find_by_name("BsHero");
        test::require_true(r_hero.is_valid());
        const auto* r_anim = dst.world().try_get<AnimatorComponent>(r_hero);
        const auto* r_cc = dst.world().try_get<CharacterControllerComponent>(r_hero);
        test::require_true(r_anim != nullptr && r_cc != nullptr);

        test::require_true(r_anim->blend_spaces.size() == 1);
        const auto& bs = r_anim->blend_spaces[0];
        test::expect_eq(bs.name, std::string{"Ground2D"});
        test::expect_true(bs.type == BlendSpaceType::Blend2D);
        test::expect_eq(bs.param_x, std::string{"move_x"});
        test::expect_eq(bs.param_y, std::string{"move_y"});
        test::expect_near(bs.max_bounds.y, 10.0f, 1e-4f);
        test::expect_true(bs.phase_sync);
        test::require_true(bs.samples.size() == 2);
        test::expect_eq(bs.samples[1].clip_id, std::string{"Walk"});
        test::expect_near(bs.samples[1].speed_scale, 1.2f, 1e-4f);
        test::expect_eq(r_anim->active_blend_space, 0);

        test::expect_true(r_cc->use_blend_space);
        test::expect_near(r_cc->sprint_speed, 11.5f, 1e-4f);
        test::expect_eq(r_cc->sprint_clip_name, std::string{"Run"});
    }};

const test::TestRegistrar kBlendSpaceEventFiring{
    "tools", "phase32_2_blend_space_event_firing", [] {
        auto asset = std::make_shared<SkeletonAsset>();
        Joint root{};
        root.name = "Root";
        root.parent_index = -1;
        root.rest_local.scale = {1.0f, 1.0f, 1.0f};
        root.inverse_bind_matrix = math::Mat4::identity();
        asset->skeleton.joints.push_back(root);

        AnimationClip walk{.name = "Walk", .source_id = "Walk", .duration = 1.0f};
        walk.events.push_back({0.25f, "left_footstep"});
        AnimationClip run{.name = "Run", .source_id = "Run", .duration = 1.0f};
        run.events.push_back({0.25f, "run_footstep"});
        asset->clips = {walk, run};

        BlendSpace bs{};
        bs.name = "Evt1D";
        bs.type = BlendSpaceType::Blend1D;
        bs.phase_sync = true;
        bs.samples = {
            {"Walk", {0.0f, 0.0f}, 1.0f, true},
            {"Run", {1.0f, 0.0f}, 1.0f, true},
        };

        AnimatorComponent anim{};
        anim.asset = asset;
        anim.playing = true;
        evaluate_blend_space_step(anim, bs, {0.8f, 0.0f}, 0.30f);
        test::require_true(!anim.fired_events.empty());
        test::expect_eq(anim.fired_events[0], std::string{"run_footstep"});
    }};

const test::TestRegistrar kStateMachineExitTimeAndPriority{
    "tools", "phase32_3_state_machine_exit_time_and_priority", [] {
        auto asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        AnimatorComponent anim{};
        anim.asset = asset;
        anim.looping = true;
        anim.speed = 1.0f;

        const usize c_idle = 0;
        const usize c_a = std::min<usize>(1, asset->clips.size() - 1u);
        const usize c_b = std::min<usize>(2, asset->clips.size() - 1u);
        asset->clips[c_idle].duration = 1.0f;

        auto& sm = anim.state_machine;
        sm.add_state({"Idle", c_idle, 1.0f, true});
        sm.add_state({"LowPrio", c_a, 1.0f, true});
        sm.add_state({"HighPrio", c_b, 1.0f, true});

        AnimationTransition tr_exit{};
        tr_exit.from_state = "Idle";
        tr_exit.to_state = "LowPrio";
        tr_exit.has_exit_time = true;
        tr_exit.exit_time_normalized = 0.80f;
        tr_exit.priority = 1;
        tr_exit.blend_duration = 0.3f;
        sm.add_transition(tr_exit);

        AnimationTransition tr_hi{};
        tr_hi.from_state = "Idle";
        tr_hi.to_state = "HighPrio";
        tr_hi.condition_param = "go_high";
        tr_hi.expected_value = true;
        tr_hi.priority = 10;
        tr_hi.blend_duration = 0.25f;
        sm.add_transition(tr_hi);

        AnimationTransition tr_block{};
        tr_block.from_state = "HighPrio";
        tr_block.to_state = "LowPrio";
        tr_block.condition_param = "go_low";
        tr_block.expected_value = true;
        tr_block.can_interrupt = false;
        tr_block.blend_duration = 0.1f;
        sm.add_transition(tr_block);

        // 1. 退出时间未到时不得转移
        advance_animator(anim, 0.50f);
        test::expect_eq(sm.current_state_name(), std::string_view{"Idle"});

        // 2. 步前 time=0.50 < 0.80 仍在 Idle；步后 time=0.85 >= 0.80，满足退出时间
        advance_animator(anim, 0.35f);
        test::expect_eq(sm.current_state_name(), std::string_view{"Idle"});

        // 3. 同时满足低优先级 exit_time 与高优先级 go_high 时，应优先进入 HighPrio 并保持混合中
        sm.set_bool("go_high", true);
        advance_animator(anim, 0.05f);
        test::expect_eq(sm.current_state_name(), std::string_view{"HighPrio"});
        test::expect_true(anim.blending);

        // 4. Crossfade 期间 can_interrupt=false 的转移不得打断
        sm.set_bool("go_low", true);
        advance_animator(anim, 0.05f);
        test::expect_eq(sm.current_state_name(), std::string_view{"HighPrio"});

        // 5. 混合结束后允许触发转移
        advance_animator(anim, 0.25f);
        test::expect_true(!anim.blending);
        advance_animator(anim, 0.02f);
        test::expect_eq(sm.current_state_name(), std::string_view{"LowPrio"});

        // 6. 单独验证纯 exit_time 自动触发（无 bool 条件）
        AnimatorComponent anim_exit{};
        anim_exit.asset = asset;
        anim_exit.looping = true;
        anim_exit.speed = 1.0f;
        anim_exit.state_machine.add_state({"Idle", c_idle, 1.0f, true});
        anim_exit.state_machine.add_state({"LowPrio", c_a, 1.0f, true});
        anim_exit.state_machine.add_transition(tr_exit);
        advance_animator(anim_exit, 0.85f);
        test::expect_eq(anim_exit.state_machine.current_state_name(), std::string_view{"Idle"});
        advance_animator(anim_exit, 0.02f);
        test::expect_eq(anim_exit.state_machine.current_state_name(), std::string_view{"LowPrio"});
    }};

const test::TestRegistrar kStateMachineMultiConditionAndTriggerPreservation{
    "tools", "phase32_3_state_machine_multi_condition_and_trigger_preservation", [] {
        auto asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        AnimatorComponent anim{};
        anim.asset = asset;

        auto& sm = anim.state_machine;
        sm.add_state({"Idle", 0, 1.0f, true});
        sm.add_state({"Attack", std::min<usize>(1, asset->clips.size() - 1u), 1.0f, false});

        AnimationTransition tr{};
        tr.from_state = "Idle";
        tr.to_state = "Attack";
        tr.condition_param = "attack";
        tr.is_trigger = true;
        tr.extra_conditions.push_back({"stamina", TransitionCompare::FloatGreater, true, false, 10.0f});
        sm.add_transition(tr);

        // Trigger 已触发但额外条件不满足：不得转移，且不得误消费 Trigger
        sm.set_float("stamina", 5.0f);
        sm.fire_trigger("attack");
        advance_animator(anim, 0.016f);
        test::expect_eq(sm.current_state_name(), std::string_view{"Idle"});
        test::expect_true(sm.triggers.contains("attack"));

        // 额外条件满足后应顺利转移并消费 Trigger
        sm.set_float("stamina", 20.0f);
        advance_animator(anim, 0.016f);
        test::expect_eq(sm.current_state_name(), std::string_view{"Attack"});
        test::expect_true(!sm.triggers.contains("attack"));
    }};

const test::TestRegistrar kRootMotionExtractionAndWrap{
    "tools", "phase32_3_root_motion_extraction_and_wrap", [] {
        auto asset = std::make_shared<SkeletonAsset>();
        Joint hips{};
        hips.name = "Hips";
        hips.parent_index = -1;
        hips.rest_local.position = {0.0f, 1.0f, 0.0f};
        hips.rest_local.scale = {1.0f, 1.0f, 1.0f};
        hips.inverse_bind_matrix = math::Mat4::identity();
        asset->skeleton.joints.push_back(hips);

        AnimationClip walk{.name = "WalkRM", .source_id = "WalkRM", .duration = 1.0f};
        AnimationChannel ch{};
        ch.joint_index = 0;
        ch.pos_times = {0.0f, 1.0f};
        ch.positions = {{0.0f, 1.0f, 0.0f}, {0.0f, 1.1f, 2.0f}};
        walk.channels.push_back(std::move(ch));
        asset->clips.push_back(std::move(walk));

        AnimatorComponent anim{};
        anim.asset = asset;
        anim.looping = true;
        anim.state_machine.add_state({"Walk", 0, 1.0f, true, -1, true, {20.0f, 30.0f}, true});

        // 首帧建立基准
        advance_animator(anim, 0.0f);
        test::expect_near(anim.root_motion_delta.z, 0.0f, 1e-4f);

        // 前进 0.25s 应提取 Δz = 0.5m，同时全局根骨局部 Z 保持归零
        advance_animator(anim, 0.25f);
        test::expect_near(anim.root_motion_delta.z, 0.5f, 1e-3f);
        test::expect_near(anim.global_bone_poses[0].cols[3].z, 0.0f, 1e-4f);
        test::expect_near(anim.global_bone_poses[0].cols[3].y, 1.025f, 1e-3f);

        // 跨越循环边界（0.25s -> 0.85s -> 0.15s）增量仍保持连续正向
        advance_animator(anim, 0.60f);
        test::expect_near(anim.root_motion_delta.z, 1.2f, 1e-3f);
        advance_animator(anim, 0.30f);
        test::expect_near(anim.root_motion_delta.z, 0.6f, 1e-3f);
    }};

const test::TestRegistrar kStateMachineJsonRoundtrip{
    "tools", "phase32_3_state_machine_json_roundtrip", [] {
        Scene src;
        const auto hero = src.spawn("SmHero").entity();
        AnimatorComponent anim{};
        anim.asset_path = "procedural:demo_beacon";
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_beacon());
        auto& sm = anim.state_machine;
        sm.add_state({"Idle", 0, 1.0f, true, -1, false, {10.0f, 20.0f}, true});
        sm.add_state({"Alert", std::min<usize>(1, anim.asset->clips.size() - 1u), 1.4f, false, -1, true, {240.0f, 80.0f}, true});
        AnimationTransition tr{};
        tr.from_state = "Idle";
        tr.to_state = "Alert";
        tr.condition_param = "alert";
        tr.expected_value = true;
        tr.blend_duration = 0.22f;
        tr.has_exit_time = true;
        tr.exit_time_normalized = 0.75f;
        tr.priority = 7;
        tr.can_interrupt = false;
        tr.extra_conditions.push_back({"speed", TransitionCompare::FloatGreaterEqual, true, false, 1.5f});
        sm.add_transition(tr);
        sm.set_bool("alert", false);
        sm.set_float("speed", 2.0f);

        CharacterControllerComponent cc{};
        cc.drive_animator = true;

        src.world().emplace<AnimatorComponent>(hero, std::move(anim));
        src.world().emplace<CharacterControllerComponent>(hero, std::move(cc));

        const std::string text = io::dump_json(src.to_json(), 2);
        auto parsed = io::parse_json(text);
        test::require_true(parsed.has_value());

        Scene dst;
        test::expect_ok(dst.from_json(*parsed));
        const auto r_hero = dst.find_by_name("SmHero");
        test::require_true(r_hero.is_valid());
        const auto* r_anim = dst.world().try_get<AnimatorComponent>(r_hero);
        test::require_true(r_anim != nullptr);

        // 应完整保留自定义状态机而非被 CharacterController 懒初始化覆盖
        const auto& rsm = r_anim->state_machine;
        test::expect_true(rsm.active);
        test::require_true(rsm.states.size() == 2);
        test::expect_eq(rsm.states[1].name, std::string{"Alert"});
        test::expect_true(rsm.states[1].root_motion);
        test::expect_true(rsm.states[1].has_editor_pos);
        test::expect_near(rsm.states[1].editor_pos.x, 240.0f, 1e-3f);
        test::expect_near(rsm.states[1].speed, 1.4f, 1e-3f);
        test::require_true(rsm.transitions.size() == 1);
        test::expect_true(rsm.transitions[0].has_exit_time);
        test::expect_near(rsm.transitions[0].exit_time_normalized, 0.75f, 1e-3f);
        test::expect_eq(rsm.transitions[0].priority, 7);
        test::expect_true(!rsm.transitions[0].can_interrupt);
        test::require_true(rsm.transitions[0].extra_conditions.size() == 1);
        test::expect_eq(rsm.transitions[0].extra_conditions[0].param, std::string{"speed"});
        test::expect_near(rsm.get_float("speed"), 2.0f, 1e-3f);
    }};

const test::TestRegistrar kBoneMaskPresetsAndPhysicsExclusion{
    "tools", "phase32_4_bone_mask_presets_and_physics_exclusion", [] {
        Skeleton sk{};
        auto add = [&](std::string nm, i32 parent) -> usize {
            Joint j{};
            j.name = std::move(nm);
            j.parent_index = parent;
            j.rest_local.scale = {1.0f, 1.0f, 1.0f};
            j.inverse_bind_matrix = math::Mat4::identity();
            sk.joints.push_back(std::move(j));
            return sk.joints.size() - 1u;
        };
        const usize hips = add("Hips", -1);
        const usize leg = add("LeftUpLeg", static_cast<i32>(hips));
        const usize spine = add("Spine", static_cast<i32>(hips));
        const usize head = add("Head", static_cast<i32>(spine));
        const usize hair = add("Hair_Phy", static_cast<i32>(head));
        const usize hair_tip = add("Hair_Tip", static_cast<i32>(hair));
        const usize larm = add("LeftUpperArm", static_cast<i32>(spine));

        BoneMask upper{.name = "Upper", .preset = BoneMaskPreset::UpperBody, .exclude_physics_bones = true};
        const auto uw = resolve_bone_mask_weights(sk, upper);
        test::expect_near(uw[hips], 0.0f, 1e-4f);
        test::expect_near(uw[leg], 0.0f, 1e-4f);
        test::expect_near(uw[spine], 1.0f, 1e-4f);
        test::expect_near(uw[head], 1.0f, 1e-4f);
        test::expect_near(uw[larm], 1.0f, 1e-4f);
        test::expect_near(uw[hair], 0.0f, 1e-4f);
        test::expect_near(uw[hair_tip], 0.0f, 1e-4f);

        BoneMask lower{.name = "Lower", .preset = BoneMaskPreset::LowerBody, .exclude_physics_bones = true};
        const auto lw = resolve_bone_mask_weights(sk, lower);
        test::expect_near(lw[hips], 1.0f, 1e-4f);
        test::expect_near(lw[leg], 1.0f, 1e-4f);
        test::expect_near(lw[spine], 0.0f, 1e-4f);

        BoneMask head_only{.name = "Head", .preset = BoneMaskPreset::HeadOnly, .exclude_physics_bones = true};
        const auto hw = resolve_bone_mask_weights(sk, head_only);
        test::expect_near(hw[head], 1.0f, 1e-4f);
        test::expect_near(hw[spine], 0.0f, 1e-4f);
        test::expect_near(hw[hair], 0.0f, 1e-4f);

        BoneMask custom{};
        custom.preset = BoneMaskPreset::Custom;
        custom.exclude_physics_bones = false;
        custom.include_roots = {"LeftUpperArm"};
        custom.bone_weights["Head"] = 0.5f;
        const auto cw = resolve_bone_mask_weights(sk, custom);
        test::expect_near(cw[larm], 1.0f, 1e-4f);
        test::expect_near(cw[head], 0.5f, 1e-4f);
        test::expect_near(cw[hips], 0.0f, 1e-4f);
    }};

const test::TestRegistrar kLayeredOverrideUpperLowerBody{
    "tools", "phase32_4_layered_override_upper_lower_body", [] {
        auto asset = std::make_shared<SkeletonAsset>();
        auto add = [&](std::string nm, i32 parent) -> u32 {
            Joint j{};
            j.name = std::move(nm);
            j.parent_index = parent;
            j.rest_local.scale = {1.0f, 1.0f, 1.0f};
            j.inverse_bind_matrix = math::Mat4::identity();
            asset->skeleton.joints.push_back(std::move(j));
            return static_cast<u32>(asset->skeleton.joints.size() - 1u);
        };
        const u32 hips = add("Hips", -1);
        const u32 spine = add("Spine", static_cast<i32>(hips));

        AnimationClip walk{.name = "Walk", .source_id = "Walk", .duration = 1.0f};
        walk.channels.push_back({hips, {0.0f, 1.0f}, {{0.0f, 0.2f, 0.0f}, {0.0f, 0.2f, 0.0f}}, {}, {}, {}, {}});
        walk.channels.push_back({spine, {0.0f, 1.0f}, {{0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}}, {}, {}, {}, {}});

        AnimationClip slash{.name = "Slash", .source_id = "Slash", .duration = 1.0f};
        slash.channels.push_back({hips, {0.0f, 1.0f}, {{0.0f, 9.0f, 0.0f}, {0.0f, 9.0f, 0.0f}}, {}, {}, {}, {}});
        slash.channels.push_back({spine, {0.0f, 1.0f}, {{0.0f, 2.5f, 0.0f}, {0.0f, 2.5f, 0.0f}}, {}, {}, {}, {}});
        asset->clips = {walk, slash};

        AnimatorComponent anim{};
        anim.asset = asset;
        anim.clip_index = 0;
        anim.looping = true;
        auto& upper = anim.ensure_layer("UpperBody", BoneMaskPreset::UpperBody);
        upper.blend_mode = LayerBlendMode::Override;
        test::expect_true(anim.play_layer_clip("UpperBody", 1, 1.0f, 0.0f, true, false));

        advance_animator(anim, 0.1f);
        // 下半身 Hips 必须保留 Walk(0.2)，上半身 Spine 必须被 Slash(2.5) 覆盖
        test::expect_near(anim.global_bone_poses[hips].cols[3].y, 0.2f, 1e-3f);
        test::expect_near(anim.global_bone_poses[spine].cols[3].y, 2.7f, 1e-3f);
    }};

const test::TestRegistrar kLayeredAdditiveAndAutoFadeOut{
    "tools", "phase32_4_layered_additive_and_auto_fade_out", [] {
        auto asset = std::make_shared<SkeletonAsset>();
        Joint spine{};
        spine.name = "Spine";
        spine.parent_index = -1;
        spine.rest_local.position = {0.0f, 1.0f, 0.0f};
        spine.rest_local.scale = {1.0f, 1.0f, 1.0f};
        spine.inverse_bind_matrix = math::Mat4::identity();
        asset->skeleton.joints.push_back(spine);

        AnimationClip base{.name = "Base", .source_id = "Base", .duration = 1.0f};
        base.channels.push_back({0, {0.0f, 1.0f}, {{0.0f, 1.2f, 0.0f}, {0.0f, 1.2f, 0.0f}}, {}, {}, {}, {}});

        AnimationClip add{.name = "Recoil", .source_id = "Recoil", .duration = 0.2f};
        add.channels.push_back({0, {0.0f, 0.2f}, {{0.0f, 1.5f, 0.0f}, {0.0f, 1.5f, 0.0f}}, {}, {}, {}, {}});
        add.events.push_back({0.05f, "recoil_hit"});
        asset->clips = {base, add};

        AnimatorComponent anim{};
        anim.asset = asset;
        anim.clip_index = 0;
        auto& lyr = anim.ensure_layer("AddRecoil", BoneMaskPreset::FullBody);
        lyr.blend_mode = LayerBlendMode::Additive;
        lyr.fade_out_duration = 0.1f;
        test::expect_true(anim.play_layer_clip("AddRecoil", 1, 1.0f, 0.0f, false, true));

        // 0.10s 处：相对 rest(1.0) 增量为 +0.5，叠加到 base(1.2) 后应为 1.7，且应触发事件 recoil_hit
        advance_animator(anim, 0.10f);
        test::expect_near(anim.global_bone_poses[0].cols[3].y, 1.7f, 1e-3f);
        test::require_true(!anim.fired_events.empty());
        test::expect_eq(anim.fired_events[0], std::string{"recoil_hit"});

        // 超过剪辑时长后应自动启动淡出，并最终回到 weight == 0
        advance_animator(anim, 0.15f);
        test::expect_near(lyr.target_weight, 0.0f, 1e-4f);
        advance_animator(anim, 0.20f);
        test::expect_near(lyr.weight, 0.0f, 1e-3f);
        test::expect_near(anim.global_bone_poses[0].cols[3].y, 1.2f, 1e-3f);
    }};

const test::TestRegistrar kAnimationLayersJsonRoundtrip{
    "tools", "phase32_4_animation_layers_json_roundtrip", [] {
        Scene src;
        const auto hero = src.spawn("LayerHero").entity();
        AnimatorComponent anim{};
        anim.asset_path = "procedural:demo_beacon";
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_beacon());
        auto& lyr = anim.ensure_layer("UpperSlash", BoneMaskPreset::UpperBody);
        lyr.weight = 0.75f;
        lyr.blend_mode = LayerBlendMode::Additive;
        lyr.clip_index = std::min<usize>(1, anim.asset->clips.size() - 1u);
        lyr.clip_id = std::string{clip_stable_id(anim.asset->clips[lyr.clip_index])};
        lyr.speed = 1.3f;
        lyr.looping = false;
        lyr.auto_fade_out = true;
        lyr.fade_out_duration = 0.25f;
        lyr.mask.exclude_physics_bones = true;
        lyr.mask.include_roots = {"Mid"};
        lyr.mask.exclude_roots = {"Tip"};
        lyr.mask.bone_weights["Base"] = 0.4f;
        src.world().emplace<AnimatorComponent>(hero, std::move(anim));

        const std::string text = io::dump_json(src.to_json(), 2);
        auto parsed = io::parse_json(text);
        test::require_true(parsed.has_value());

        Scene dst;
        test::expect_ok(dst.from_json(*parsed));
        const auto r_hero = dst.find_by_name("LayerHero");
        test::require_true(r_hero.is_valid());
        const auto* r_anim = dst.world().try_get<AnimatorComponent>(r_hero);
        test::require_true(r_anim != nullptr);
        test::require_true(r_anim->layers.size() == 1);
        const auto& rl = r_anim->layers[0];
        test::expect_eq(rl.name, std::string{"UpperSlash"});
        test::expect_near(rl.weight, 0.75f, 1e-4f);
        test::expect_true(rl.blend_mode == LayerBlendMode::Additive);
        test::expect_near(rl.speed, 1.3f, 1e-4f);
        test::expect_true(rl.auto_fade_out);
        test::expect_near(rl.fade_out_duration, 0.25f, 1e-4f);
        test::expect_true(rl.mask.preset == BoneMaskPreset::UpperBody);
        test::expect_true(rl.mask.exclude_physics_bones);
        test::require_true(rl.mask.include_roots.size() == 1 && rl.mask.include_roots[0] == "Mid");
        test::require_true(rl.mask.exclude_roots.size() == 1 && rl.mask.exclude_roots[0] == "Tip");
        test::expect_near(rl.mask.bone_weights.at("Base"), 0.4f, 1e-4f);
    }};

// 辅助：构建最小合法的无网格人形动捕 GLB（含自定义剪辑名称）
std::vector<byte> make_test_humanoid_motion_glb(std::string_view clip_name) {
    std::vector<byte> bin;
    auto push_f32 = [&](f32 v) {
        const u32 u = std::bit_cast<u32>(v);
        for (int i = 0; i < 4; ++i) bin.push_back(static_cast<byte>((u >> (i * 8)) & 0xFFu));
    };
    push_f32(0.0f); push_f32(0.5f); push_f32(1.0f);
    push_f32(0.0f); push_f32(0.92f); push_f32(0.0f);
    push_f32(0.0f); push_f32(1.02f); push_f32(0.0f);
    push_f32(0.0f); push_f32(0.92f); push_f32(1.0f);
    const math::Quat q0 = math::Quat::identity();
    const math::Quat q1 = math::Quat::from_axis_angle({1.0f, 0.0f, 0.0f}, math::to_radians(25.0f));
    for (const auto& q : {q0, q1, q0}) {
        push_f32(q.x); push_f32(q.y); push_f32(q.z); push_f32(q.w);
    }

    std::string json = std::format(R"({{
        "asset": {{"version": "2.0"}},
        "buffers": [{{"byteLength": {}}}],
        "bufferViews": [
            {{"buffer": 0, "byteOffset": 0, "byteLength": 12}},
            {{"buffer": 0, "byteOffset": 12, "byteLength": 36}},
            {{"buffer": 0, "byteOffset": 48, "byteLength": 48}}
        ],
        "accessors": [
            {{"bufferView": 0, "componentType": 5126, "count": 3, "type": "SCALAR", "min": [0.0], "max": [1.0]}},
            {{"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"}},
            {{"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC4"}}
        ],
        "nodes": [
            {{"name": "mixamorig:Hips", "translation": [0, 0.92, 0], "children": [1, 4, 5]}},
            {{"name": "mixamorig:Spine", "translation": [0, 0.22, 0], "children": [2, 3]}},
            {{"name": "mixamorig:LeftArm", "translation": [-0.26, 0.32, 0]}},
            {{"name": "mixamorig:RightArm", "translation": [0.26, 0.32, 0]}},
            {{"name": "mixamorig:LeftUpLeg", "translation": [-0.14, 0, 0]}},
            {{"name": "mixamorig:RightUpLeg", "translation": [0.14, 0, 0]}}
        ],
        "animations": [{{
            "name": "{}",
            "samplers": [
                {{"input": 0, "output": 1}},
                {{"input": 0, "output": 2}}
            ],
            "channels": [
                {{"sampler": 0, "target": {{"node": 0, "path": "translation"}}}},
                {{"sampler": 1, "target": {{"node": 2, "path": "rotation"}}}}
            ]
        }}]
    }})", bin.size(), clip_name);

    while (json.size() % 4u != 0u) json.push_back(' ');
    while (bin.size() % 4u != 0u) bin.push_back(byte{0});
    const u32 total_len = static_cast<u32>(12u + 8u + json.size() + 8u + bin.size());
    std::vector<byte> out;
    out.reserve(total_len);
    auto push_u32 = [&](u32 v) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<byte>((v >> (i * 8)) & 0xFFu));
    };
    push_u32(0x46546C67u);
    push_u32(2u);
    push_u32(total_len);
    push_u32(static_cast<u32>(json.size()));
    push_u32(0x4E4F534Au);
    for (char c : json) out.push_back(static_cast<byte>(c));
    push_u32(static_cast<u32>(bin.size()));
    push_u32(0x004E4942u);
    out.insert(out.end(), bin.begin(), bin.end());
    return out;
}

const test::TestRegistrar kAsyncBatchPartialFailureKeepsStableIds{
    "tools", "phase38_1_async_batch_partial_failure_keeps_stable_clip_ids_across_reload", [] {
        async::JobSystem jobs{2};
        io::VirtualFileSystem vfs;
        auto mem = std::make_shared<io::MemoryMount>();
        test::expect_ok(vfs.mount("/mem", mem));
        test::expect_ok(vfs.write_bytes("/mem/IdleExt.glb", make_test_humanoid_motion_glb("IdleExt")));
        test::expect_ok(vfs.write_text("/mem/RunFail.fbx", "corrupted fbx payload"));
        test::expect_ok(vfs.write_bytes("/mem/WalkExt.glb", make_test_humanoid_motion_glb("WalkExt")));

        Scene src;
        const auto hero = src.spawn("BatchHero").entity();
        auto& anim = src.world().emplace<AnimatorComponent>(hero);
        anim.asset_path = "procedural:demo_humanoid";
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        auto& cc = src.world().emplace<CharacterControllerComponent>(hero);

        std::vector<MotionLibraryRef> requests{
            {"/mem/IdleExt.glb", true},
            {"/mem/RunFail.fbx", true},
            {"/mem/WalkExt.glb", true},
        };
        AsyncMotionBatchImport batch;
        batch.start(jobs, vfs, anim.asset->skeleton, anim.humanoid_bone_overrides, requests, anim.motion_libraries);
        while (batch.is_active() && !batch.is_finished()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        const auto summary = batch.commit_to(anim);
        test::expect_true(!summary.target_mismatch);
        test::expect_eq(summary.succeeded, static_cast<usize>(2));
        test::expect_eq(summary.failed, static_cast<usize>(1));
        test::expect_eq(summary.cancelled, static_cast<usize>(0));
        test::expect_eq(anim.motion_libraries.size(), static_cast<usize>(2));

        const auto idle_idx = find_clip_by_id(*anim.asset, "动作1_IdleExt");
        const auto walk_idx = find_clip_by_id(*anim.asset, "动作2_WalkExt");
        const auto bad_idx = find_clip_by_id(*anim.asset, "动作3_WalkExt");
        test::require_true(idle_idx.has_value());
        test::require_true(walk_idx.has_value());
        test::expect_true(!bad_idx.has_value());

        // 对 动作2_WalkExt 执行重命名、事件覆写与控制器槽位绑定
        test::require_true(rename_animator_clip(anim, *walk_idx, "自定义步行"));
        auto& walk_clip = anim.asset->clips[*walk_idx];
        walk_clip.events.push_back({0.35f, "custom_step"});
        sort_animation_events(walk_clip.events);
        anim.clip_event_overrides["动作2_WalkExt"] = walk_clip.events;
        cc.walk_clip_name = "动作2_WalkExt";

        // 完整场景 JSON 序列化与重载后，编号、显示名、事件与绑定必须完全一致
        const std::string text = io::dump_json(src.to_json(), 2);
        auto parsed = io::parse_json(text);
        test::require_true(parsed.has_value());

        Scene dst;
        test::expect_ok(dst.from_json(*parsed, nullptr, nullptr, &vfs));
        const auto r_hero = dst.find_by_name("BatchHero");
        test::require_true(r_hero.is_valid());
        const auto* r_anim = dst.world().try_get<AnimatorComponent>(r_hero);
        const auto* r_cc = dst.world().try_get<CharacterControllerComponent>(r_hero);
        test::require_true(r_anim != nullptr && r_cc != nullptr);
        test::expect_eq(r_anim->motion_libraries.size(), static_cast<usize>(2));

        const auto r_idle = find_clip_by_id(*r_anim->asset, "动作1_IdleExt");
        const auto r_walk = find_clip_by_id(*r_anim->asset, "动作2_WalkExt");
        test::require_true(r_idle.has_value() && r_walk.has_value());
        test::expect_true(!find_clip_by_id(*r_anim->asset, "动作3_WalkExt").has_value());
        test::expect_eq(r_anim->asset->clips[*r_walk].name, std::string{"自定义步行"});
        test::require_true(!r_anim->asset->clips[*r_walk].events.empty());
        test::expect_eq(r_anim->asset->clips[*r_walk].events[0].name, std::string{"custom_step"});
        test::expect_eq(r_cc->walk_clip_name, std::string{"动作2_WalkExt"});
        const auto binds = resolve_locomotion_clips(*r_anim->asset, *r_cc);
        test::expect_eq(binds.walk_clip, *r_walk);
    }};

const test::TestRegistrar kDeleteAndRestoreClipKeepsStateMachineAndLayersAligned{
    "tools", "phase38_1_delete_and_restore_clip_keeps_state_machine_and_layers_aligned", [] {
        auto make_three_clip_asset = []() -> SkeletonAsset {
            SkeletonAsset asset{};
            Joint hips{};
            hips.name = "Hips";
            hips.parent_index = -1;
            hips.rest_local.scale = {1.0f, 1.0f, 1.0f};
            hips.inverse_bind_matrix = math::Mat4::identity();
            Joint spine{};
            spine.name = "Spine";
            spine.parent_index = 0;
            spine.rest_local.scale = {1.0f, 1.0f, 1.0f};
            spine.inverse_bind_matrix = math::Mat4::identity();
            asset.skeleton.joints = {hips, spine};

            auto make_clip = [](std::string name, f32 hips_y, f32 spine_y) {
                AnimationClip c{.name = name, .source_id = name, .duration = 1.0f};
                c.channels.push_back({0u, {0.0f, 1.0f}, {{0.0f, hips_y, 0.0f}, {0.0f, hips_y, 0.0f}}, {}, {}, {}, {}});
                c.channels.push_back({1u, {0.0f, 1.0f}, {{0.0f, spine_y, 0.0f}, {0.0f, spine_y, 0.0f}}, {}, {}, {}, {}});
                return c;
            };
            asset.clips = {
                make_clip("Idle", 1.0f, 0.5f),
                make_clip("Walk", 2.0f, 1.5f),
                make_clip("Run", 3.0f, 2.5f),
            };
            asset.default_clip_index = 0;
            return asset;
        };

        io::VirtualFileSystem vfs;
        AnimatorComponent anim{};
        anim.asset = std::make_shared<SkeletonAsset>(make_three_clip_asset());
        anim.clip_index = 0;
        anim.looping = true;

        // 主状态机刻意不填写 clip_id，验证 delete_animator_clip 会自动捕获稳定 ID 并同步索引
        auto& sm = anim.state_machine;
        sm.add_state({"Idle", 0, 1.0f, true});
        sm.add_state({"Walk", 1, 1.0f, true});
        sm.add_state({"Run", 2, 1.0f, true});
        sm.add_transition({"Idle", "Walk", "go_walk", true, true, 0.0f});
        sm.add_transition({"Walk", "Run", "go_run", true, true, 0.0f});

        // 覆盖动画层与层内状态机
        auto& upper = anim.ensure_layer("Upper", BoneMaskPreset::UpperBody);
        upper.blend_mode = LayerBlendMode::Override;
        upper.enabled = true;
        upper.weight = 1.0f;
        upper.looping = true;
        upper.clip_index = 2;
        upper.clip_id.clear();
        upper.state_machine.add_state({"LayerWalk", 1, 1.0f, true});
        upper.state_machine.add_state({"LayerRun", 2, 1.0f, true});
        upper.state_machine.add_transition({"LayerWalk", "LayerRun", "layer_run", true, true, 0.0f});

        // Blend Space
        BlendSpace bs{};
        bs.name = "Locomotion1D";
        bs.type = BlendSpaceType::Blend1D;
        bs.samples = {
            {"Idle", {0.0f, 0.0f}, 1.0f, false},
            {"Walk", {2.0f, 0.0f}, 1.0f, true},
            {"Run", {4.0f, 0.0f}, 1.0f, true},
        };
        anim.blend_spaces.push_back(bs);

        // 删除 Idle (index 0)
        test::require_true(delete_animator_clip(anim, 0));
        test::expect_eq(anim.asset->clips.size(), static_cast<usize>(2));
        test::expect_eq(sm.states[0].clip_id, std::string{"Idle"});
        test::expect_eq(sm.states[1].clip_id, std::string{"Walk"});
        test::expect_eq(sm.states[1].clip_index, static_cast<usize>(0));
        test::expect_eq(sm.states[2].clip_id, std::string{"Run"});
        test::expect_eq(sm.states[2].clip_index, static_cast<usize>(1));
        test::expect_eq(upper.clip_id, std::string{"Run"});
        test::expect_eq(upper.clip_index, static_cast<usize>(1));
        test::expect_eq(upper.state_machine.states[0].clip_index, static_cast<usize>(0));
        test::expect_eq(upper.state_machine.states[1].clip_index, static_cast<usize>(1));

        // 触发进入 Walk，实际播放的必须是 Walk(hips_y=2.0) 而非 Run(hips_y=3.0)
        sm.fire_trigger("go_walk");
        advance_animator(anim, 0.02f);
        test::expect_eq(sm.current_state_name(), std::string_view{"Walk"});
        test::expect_eq(anim.clip_index, static_cast<usize>(0));
        test::expect_eq(clip_stable_id(anim.asset->clips[anim.clip_index]), std::string_view{"Walk"});
        test::expect_near(anim.global_bone_poses[0].cols[3].y, 2.0f, 1e-3f);
        // 上半身层绑定 Run(spine_y=2.5)，叠加在 Walk(hips_y=2.0) 上应得到 global spine_y=4.5
        test::expect_near(anim.global_bone_poses[1].cols[3].y, 4.5f, 1e-3f);

        // 触发进入 Run，实际播放 Run(hips_y=3.0)
        sm.fire_trigger("go_run");
        advance_animator(anim, 0.02f);
        test::expect_eq(sm.current_state_name(), std::string_view{"Run"});
        test::expect_eq(anim.clip_index, static_cast<usize>(1));
        test::expect_eq(clip_stable_id(anim.asset->clips[anim.clip_index]), std::string_view{"Run"});
        test::expect_near(anim.global_bone_poses[0].cols[3].y, 3.0f, 1e-3f);

        // Blend Space 跳过已删 Idle，在 3.0 处应得到 Walk/Run 各 0.5
        const auto bs_w = compute_blend_space_weights(*anim.asset, anim.blend_spaces[0], {3.0f, 0.0f});
        test::require_true(bs_w.size() == 2);
        test::expect_near(bs_w[0].weight, 0.5f, 1e-3f);
        test::expect_near(bs_w[1].weight, 0.5f, 1e-3f);

        // 恢复 Idle 后，主状态机、动画层及层内状态机应全部自动重新对齐到 0/1/2
        test::expect_ok(restore_deleted_clips(vfs, anim, make_three_clip_asset()));
        test::expect_eq(anim.asset->clips.size(), static_cast<usize>(3));
        test::expect_eq(sm.states[0].clip_index, static_cast<usize>(0));
        test::expect_eq(sm.states[1].clip_index, static_cast<usize>(1));
        test::expect_eq(sm.states[2].clip_index, static_cast<usize>(2));
        test::expect_eq(upper.clip_index, static_cast<usize>(2));
        test::expect_eq(upper.state_machine.states[0].clip_index, static_cast<usize>(1));
        test::expect_eq(upper.state_machine.states[1].clip_index, static_cast<usize>(2));

        // 验证带 asset_path 的删除 -> JSON 往返序列化 -> 恢复剪辑链路
        Scene src;
        const auto hero = src.spawn("SmDeleteHero").entity();
        auto& s_anim = src.world().emplace<AnimatorComponent>(hero);
        s_anim.asset_path = "procedural:demo_humanoid";
        s_anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        ensure_clip_ids(s_anim.asset->clips);
        const auto stand_idx = find_clip_by_id(*s_anim.asset, "Stand");
        const auto walk_idx = find_clip_by_id(*s_anim.asset, "Walk");
        const auto run_idx = find_clip_by_id(*s_anim.asset, "Run");
        test::require_true(stand_idx && walk_idx && run_idx);
        s_anim.state_machine.add_state({"Stand", *stand_idx, 1.0f, true});
        s_anim.state_machine.add_state({"Walk", *walk_idx, 1.0f, true});
        s_anim.state_machine.add_state({"Run", *run_idx, 1.0f, true});
        test::require_true(delete_animator_clip(s_anim, *stand_idx));

        const std::string json_text = io::dump_json(src.to_json(), 2);
        auto parsed = io::parse_json(json_text);
        test::require_true(parsed.has_value());
        Scene dst;
        test::expect_ok(dst.from_json(*parsed));
        auto* r_anim = dst.world().try_get<AnimatorComponent>(dst.find_by_name("SmDeleteHero"));
        test::require_true(r_anim != nullptr);
        test::require_true(r_anim->state_machine.states.size() == 3);
        test::expect_eq(r_anim->state_machine.states[0].clip_id, std::string{"Stand"});
        test::expect_eq(clip_stable_id(r_anim->asset->clips[r_anim->state_machine.states[1].clip_index]), std::string_view{"Walk"});
        test::expect_eq(clip_stable_id(r_anim->asset->clips[r_anim->state_machine.states[2].clip_index]), std::string_view{"Run"});
        test::expect_ok(restore_deleted_clips(vfs, *r_anim, make_demo_skinned_humanoid()));
        test::expect_eq(clip_stable_id(r_anim->asset->clips[r_anim->state_machine.states[0].clip_index]), std::string_view{"Stand"});
        test::expect_eq(clip_stable_id(r_anim->asset->clips[r_anim->state_machine.states[1].clip_index]), std::string_view{"Walk"});
        test::expect_eq(clip_stable_id(r_anim->asset->clips[r_anim->state_machine.states[2].clip_index]), std::string_view{"Run"});
    }};

const test::TestRegistrar kAsyncBatchSkeletonMismatchAndLateUndoSnapshot{
    "tools", "phase38_1_async_batch_skeleton_mismatch_and_late_undo_snapshot", [] {
        async::JobSystem jobs{2};
        io::VirtualFileSystem vfs;
        auto mem = std::make_shared<io::MemoryMount>();
        test::expect_ok(vfs.mount("/mem", mem));
        test::expect_ok(vfs.write_bytes("/mem/WalkExt.glb", make_test_humanoid_motion_glb("WalkExt")));

        // 1. 验证骨架替换与人形映射变更后拒绝提交
        {
            AnimatorComponent anim{};
            anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
            const usize orig_clips = anim.asset->clips.size();

            AsyncMotionBatchImport batch;
            batch.start(jobs, vfs, anim.asset->skeleton, anim.humanoid_bone_overrides,
                        {{"/mem/WalkExt.glb", true}}, anim.motion_libraries);
            while (batch.is_active() && !batch.is_finished()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            test::expect_true(batch.is_compatible_with(anim));

            // 替换为不同骨架
            anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_beacon());
            test::expect_true(!batch.is_compatible_with(anim));
            const auto mismatch_summary = batch.commit_to(anim);
            test::expect_true(mismatch_summary.target_mismatch);
            test::expect_eq(mismatch_summary.succeeded, static_cast<usize>(0));
            test::expect_true(anim.motion_libraries.empty());

            // 骨架相同但 humanoid_bone_overrides 变更
            anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
            batch.start(jobs, vfs, anim.asset->skeleton, anim.humanoid_bone_overrides,
                        {{"/mem/WalkExt.glb", true}}, anim.motion_libraries);
            while (batch.is_active() && !batch.is_finished()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            anim.humanoid_bone_overrides["LeftHand"] = "Head";
            test::expect_true(!batch.is_compatible_with(anim));
            const auto ov_summary = batch.commit_to(anim);
            test::expect_true(ov_summary.target_mismatch);
            test::expect_eq(ov_summary.succeeded, static_cast<usize>(0));
            test::expect_eq(anim.asset->clips.size(), orig_clips);
            test::expect_true(anim.motion_libraries.empty());
        }

        // 2. 验证提交前即时捕获 Undo 快照：撤销异步导入不会回滚导入期间其他物体的移动
        {
            Scene sc;
            UndoStack undo{16};
            const auto hero = sc.spawn("UndoHero").entity();
            auto& anim = sc.world().emplace<AnimatorComponent>(hero);
            anim.asset_path = "procedural:demo_humanoid";
            anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
            const usize orig_clips = anim.asset->clips.size();

            const auto prop = sc.spawn("PropBox").entity();
            auto& prop_tf = sc.world().get<TransformComponent>(prop);
            prop_tf.set_position({0.0f, 0.0f, 0.0f});

            auto push_snapshot_undo = [&](std::string label, io::JsonValue before_json) {
                io::JsonValue after_json = sc.to_json();
                undo.push(UndoAction{
                    .label = std::move(label),
                    .undo = [&sc, &vfs, before = std::move(before_json)]() {
                        (void)sc.from_json(before, nullptr, nullptr, &vfs);
                    },
                    .redo = [&sc, &vfs, after = std::move(after_json)]() {
                        (void)sc.from_json(after, nullptr, nullptr, &vfs);
                    },
                });
            };

            // 启动异步导入
            AsyncMotionBatchImport batch;
            batch.start(jobs, vfs, anim.asset->skeleton, anim.humanoid_bone_overrides,
                        {{"/mem/WalkExt.glb", true}}, anim.motion_libraries);

            // 导入期间用户移动 PropBox (0,0,0) -> (5,0,0)
            {
                auto move_before = sc.to_json();
                prop_tf.set_position({5.0f, 0.0f, 0.0f});
                push_snapshot_undo("移动 PropBox", std::move(move_before));
            }

            while (batch.is_active() && !batch.is_finished()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            test::require_true(batch.is_compatible_with(anim));

            // 提交前即时捕获快照
            auto import_before = sc.to_json();
            const auto summary = batch.commit_to(anim);
            test::require_true(!summary.target_mismatch && summary.succeeded == 1);
            push_snapshot_undo("异步批量导入动画", std::move(import_before));

            test::expect_eq(sc.world().get<AnimatorComponent>(hero).motion_libraries.size(), static_cast<usize>(1));
            test::expect_near(sc.world().get<TransformComponent>(prop).local.position.x, 5.0f, 1e-4f);

            // 撤销一次：仅撤销导入，PropBox 仍停留在 x=5
            test::require_true(undo.undo());
            const auto h1 = sc.find_by_name("UndoHero");
            const auto p1 = sc.find_by_name("PropBox");
            test::require_true(h1.is_valid() && p1.is_valid());
            test::expect_true(sc.world().get<AnimatorComponent>(h1).motion_libraries.empty());
            test::expect_eq(sc.world().get<AnimatorComponent>(h1).asset->clips.size(), orig_clips);
            test::expect_near(sc.world().get<TransformComponent>(p1).local.position.x, 5.0f, 1e-4f);

            // 再撤销一次：PropBox 回到 x=0
            test::require_true(undo.undo());
            const auto p2 = sc.find_by_name("PropBox");
            test::require_true(p2.is_valid());
            test::expect_near(sc.world().get<TransformComponent>(p2).local.position.x, 0.0f, 1e-4f);
        }
    }};

const test::TestRegistrar kLayerStateMachineJsonRoundtripAndRestore{
    "tools", "phase38_1_layer_state_machine_json_roundtrip_and_deleted_clip_restore", [] {
        io::VirtualFileSystem vfs;
        Scene src;
        const auto hero = src.spawn("LayerSmHero").entity();
        auto& anim = src.world().emplace<AnimatorComponent>(hero);
        anim.asset_path = "procedural:demo_humanoid";
        anim.asset = std::make_shared<SkeletonAsset>(make_demo_skinned_humanoid());
        ensure_clip_ids(anim.asset->clips);

        const auto stand_idx = find_clip_by_id(*anim.asset, "Stand");
        const auto walk_idx = find_clip_by_id(*anim.asset, "Walk");
        const auto run_idx = find_clip_by_id(*anim.asset, "Run");
        test::require_true(stand_idx && walk_idx && run_idx);

        auto& upper = anim.ensure_layer("UpperBody", BoneMaskPreset::UpperBody);
        upper.enabled = true;
        upper.weight = 1.0f;
        upper.clip_index = *walk_idx;
        upper.clip_id = "Walk";
        upper.looping = true;

        auto& lsm = upper.state_machine;
        lsm.add_state({"Stand", *stand_idx, 0.9f, true, -1, false, {10.0f, 20.0f}, true});
        lsm.add_state({"Walk", *walk_idx, 1.15f, true, -1, false, {180.0f, 20.0f}, true});
        lsm.add_state({"Run", *run_idx, 1.35f, false, -1, true, {350.0f, 20.0f}, true});
        lsm.current_state = 1;
        lsm.active = true;

        AnimationTransition tr{};
        tr.from_state = "Walk";
        tr.to_state = "Run";
        tr.condition_param = "layer_run";
        tr.expected_value = true;
        tr.is_trigger = true;
        tr.blend_duration = 0.12f;
        tr.has_exit_time = true;
        tr.exit_time_normalized = 0.5f;
        tr.priority = 9;
        tr.can_interrupt = false;
        tr.extra_conditions.push_back({"stamina", TransitionCompare::FloatGreaterEqual, true, false, 15.0f});
        lsm.add_transition(tr);
        lsm.set_bool("armed", true);
        lsm.set_float("stamina", 25.0f);

        // 删除 Stand 剪辑后执行 JSON 往返序列化
        test::require_true(delete_animator_clip(anim, *stand_idx));
        const std::string json_text = io::dump_json(src.to_json(), 2);
        auto parsed = io::parse_json(json_text);
        test::require_true(parsed.has_value());

        Scene dst;
        test::expect_ok(dst.from_json(*parsed));
        const auto r_hero = dst.find_by_name("LayerSmHero");
        test::require_true(r_hero.is_valid());
        auto* r_anim = dst.world().try_get<AnimatorComponent>(r_hero);
        test::require_true(r_anim != nullptr);
        test::require_true(r_anim->layers.size() == 1);

        auto& r_layer = r_anim->layers[0];
        auto& r_lsm = r_layer.state_machine;
        test::expect_true(r_lsm.active);
        test::expect_eq(r_lsm.current_state, static_cast<usize>(1));
        test::require_true(r_lsm.states.size() == 3);
        test::expect_eq(r_lsm.states[0].clip_id, std::string{"Stand"});
        test::expect_near(r_lsm.states[0].speed, 0.9f, 1e-4f);
        test::expect_eq(clip_stable_id(r_anim->asset->clips[r_lsm.states[1].clip_index]), std::string_view{"Walk"});
        test::expect_near(r_lsm.states[1].speed, 1.15f, 1e-4f);
        test::expect_eq(clip_stable_id(r_anim->asset->clips[r_lsm.states[2].clip_index]), std::string_view{"Run"});
        test::expect_true(r_lsm.states[2].root_motion);
        test::expect_near(r_lsm.states[2].editor_pos.x, 350.0f, 1e-3f);

        test::require_true(r_lsm.transitions.size() == 1);
        const auto& r_tr = r_lsm.transitions[0];
        test::expect_eq(r_tr.from_state, std::string{"Walk"});
        test::expect_eq(r_tr.to_state, std::string{"Run"});
        test::expect_eq(r_tr.condition_param, std::string{"layer_run"});
        test::expect_true(r_tr.is_trigger);
        test::expect_near(r_tr.blend_duration, 0.12f, 1e-4f);
        test::expect_true(r_tr.has_exit_time);
        test::expect_near(r_tr.exit_time_normalized, 0.5f, 1e-4f);
        test::expect_eq(r_tr.priority, 9);
        test::expect_true(!r_tr.can_interrupt);
        test::require_true(r_tr.extra_conditions.size() == 1);
        test::expect_eq(r_tr.extra_conditions[0].param, std::string{"stamina"});
        test::expect_near(r_tr.extra_conditions[0].threshold, 15.0f, 1e-4f);
        test::expect_true(r_lsm.get_bool("armed"));
        test::expect_near(r_lsm.get_float("stamina"), 25.0f, 1e-4f);

        // 重载后触发层内状态机转移 Walk -> Run，验证正常运行并更新 layer.clip_id
        r_lsm.fire_trigger("layer_run");
        advance_animator(*r_anim, 0.02f);
        test::expect_eq(r_lsm.current_state_name(), std::string_view{"Run"});
        test::expect_eq(r_layer.clip_id, std::string{"Run"});
        test::expect_eq(clip_stable_id(r_anim->asset->clips[r_layer.clip_index]), std::string_view{"Run"});

        // 恢复 Stand 剪辑后，层内状态机 Stand 状态应自动重新对齐到恢复后的 Stand 剪辑
        test::expect_ok(restore_deleted_clips(vfs, *r_anim, make_demo_skinned_humanoid()));
        test::expect_eq(clip_stable_id(r_anim->asset->clips[r_lsm.states[0].clip_index]), std::string_view{"Stand"});
        test::expect_eq(clip_stable_id(r_anim->asset->clips[r_lsm.states[1].clip_index]), std::string_view{"Walk"});
        test::expect_eq(clip_stable_id(r_anim->asset->clips[r_lsm.states[2].clip_index]), std::string_view{"Run"});
    }};

} // namespace
