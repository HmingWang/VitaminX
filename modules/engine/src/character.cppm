// ============================================================================
// 模块分区：vx.engine:character（第三人称角色控制器、弹簧臂相机与人形骨骼资产）
// 功能：提供与物理世界、动画状态机解耦的第三人称胶囊体角色控制器（默认采用
//       魔兽世界 WoW 经典操作与跳跃物理：跑速 7.0 / 走速 2.5 / 倒退 4.5 m/s、
//       跳高 1.64 m / 腾空 0.825 s、起跳惯性锁定、A/D 转向与 Q/E 平移、
//       鼠标左键环绕 / 右键转向 / 双键前进 / 自动奔跑；同时支持 ActionOrbit 模式），
//       带多射线探针防穿墙与移动自动回正的弹簧臂相机、13 骨骼程序化人形演示资产，
//       以及面向 glTF 骨骼模型的动作剪辑、朝向偏航偏移与挂点骨骼适配工具。
// 核心接口：
//   CharacterControlMode, LocomotionClipBindings
//   CharacterControllerComponent（theoretical_jump_height/theoretical_air_time）
//   SpringArmCameraComponent（add_look_delta/add_zoom_delta/yaw_rad/forward）
//   apply_wow_character_preset(), apply_action_character_preset(), apply_wow_camera_preset()
//   make_demo_skinned_humanoid(), make_demo_combat_humanoid()
//   RetargetOptions, retarget_humanoid_clips(), retarget_gltf_clips_into()
//   AsyncMotionImportFailure, AsyncMotionBatchCommitSummary, AsyncMotionBatchImport
//   HumanoidBoneSlotInfo, ResolvedHumanoidBone
//   humanoid_bone_slots(), inspect_humanoid_mapping(), reapply_motion_libraries()
//   restore_deleted_clips()
//   apply_character_ik()
//   resolve_locomotion_clips(), resolve_socket_bone_name()
//   WeaponSocketPose, resolve_left_socket_bone_name(), resolve_weapon_socket_pose()
//   configure_locomotion_state_machine(), apply_character_locomotion()
//   build_locomotion_blend_space()
//   fit_capsule_to_bounds(), estimate_model_yaw_offset_deg(), apply_character_rotation()
//   resolve_spring_arm_target(), preview_spring_arm_camera()
//   step_character_controller(), step_spring_arm_camera()
// 依赖：vx.core, vx.math, vx.io, vx.async, vx.ecs, vx.physics, vx.platform, :components, :animation
// 用法：
//   import vx.engine;
//   auto asset = std::make_shared<vx::engine::SkeletonAsset>(vx::engine::make_demo_skinned_humanoid());
//   auto binds = vx::engine::resolve_locomotion_clips(*asset);
//   vx::engine::configure_locomotion_state_machine(anim, binds);
//   vx::engine::step_character_controller(tf, cc, &anim, physics, dt);
//   vx::engine::step_spring_arm_camera(world, physics, cam_e, cam_tf, arm, dt);
// ============================================================================
export module vx.engine:character;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.async;
import vx.ecs;
import vx.physics;
import vx.platform;
import :components;
import :animation;

export namespace vx::engine {

// 第三人称角色控制模式
enum class CharacterControlMode : u8 {
    WowMmo = 0,      // 默认：魔兽世界经典操作与跳跃物理模式
    ActionOrbit = 1, // 自由动作 / 相机相对移动模式
};

// 无缝大世界角色移动形态
enum class MovementMode : u8 {
    Ground = 0,   // 陆行与跳跃（WoW 默认）
    Swimming = 1, // 水面游泳与 3D 自由潜水
    Flying = 2,   // 3D 自由飞行（WoW 飞行坐骑）
};

// 角色所在位置的水体采样结果
struct CharacterWaterSample {
    bool in_water{false};
    f32 water_surface_y{0.0f};
    f32 submerge_depth{0.0f}; // water_surface_y - foot_y
    std::string_view water_zone_name{};
};

// 角色移动与动作动画剪辑索引映射
struct LocomotionClipBindings {
    usize idle_clip{0};
    usize walk_clip{0};
    usize run_clip{0};
    usize sprint_clip{0};
    usize backward_clip{0};
    usize strafe_left_clip{0};
    usize strafe_right_clip{0};
    usize swim_idle_clip{0};
    usize swim_clip{0};
    usize swim_back_clip{0};
    usize swim_left_clip{0};
    usize swim_right_clip{0};
    usize jump_clip{0};
    usize jump_start_clip{0};
    usize jump_end_clip{0};
    usize attack_clip{0};
    usize cast_clip{0};
    usize hit_clip{0};
    usize death_clip{0};
    bool has_walk{false};
    bool has_run{false};
    bool has_sprint{false};
    bool has_backward{false};
    bool has_strafe_left{false};
    bool has_strafe_right{false};
    bool has_jump{false};
    bool has_jump_start{false};
    bool has_jump_end{false};
    bool has_attack{false};
    bool has_cast{false};
    bool has_hit{false};
    bool has_death{false};
};

// 第三人称胶囊体角色控制器组件（默认采用魔兽世界权威移动与跳跃参数）
struct CharacterControllerComponent {
    // 控制模式
    CharacterControlMode control_mode{CharacterControlMode::WowMmo};

    // 配置参数
    bool enabled{true};
    bool accept_input{true};
    f32 capsule_radius{0.35f};
    f32 capsule_half_height{0.55f};
    u32 collision_layer_mask{0xFFFFFFFFu};
    f32 max_slope_cos{0.65f};
    f32 walk_speed{2.5f};
    f32 run_speed{7.0f};
    f32 backward_speed{4.5f};
    f32 strafe_speed{7.0f};
    f32 acceleration{65.0f};
    f32 deceleration{75.0f};
    f32 air_control{0.0f};
    f32 jump_speed{7.9555f};
    f32 gravity_scale{1.9665f}; // 19.2914 m/s^2 / 9.81 m/s^2 -> 跳高 1.64 m, 腾空 0.825 s
    f32 coyote_time_sec{0.08f};
    f32 jump_buffer_sec{0.10f};
    f32 turn_speed_rad{11.0f};
    f32 key_turn_speed_deg{180.0f};
    f32 model_yaw_offset_deg{0.0f};
    f32 walk_threshold{0.20f};
    f32 run_threshold{4.8f};
    bool default_run{true};
    bool walk_toggle{false};
    bool lock_air_momentum{true};
    bool drive_animator{true};
    bool camera_relative_movement{true};
    bool use_blend_space{false};
    f32 sprint_speed{10.0f};
    bool enable_turn_lean{true};       // 高速转向时身体自然侧倾
    f32 max_lean_angle_deg{12.0f};
    f32 lean_smooth_speed{10.0f};
    bool enable_slope_snap{true};      // 下坡奔跑贴地吸附，防离地抖动
    f32 slope_snap_distance{0.35f};
    f32 hard_land_speed_threshold{10.0f}; // 触发 hard_land 的峰值下落速度阈值（m/s）

    // 可选手动覆写动作剪辑名称（空串表示按规则自动匹配）
    std::string idle_clip_name{};
    std::string walk_clip_name{};
    std::string run_clip_name{};
    std::string sprint_clip_name{};
    std::string backward_clip_name{};
    std::string strafe_left_clip_name{};
    std::string strafe_right_clip_name{};
    std::string swim_idle_clip_name{};
    std::string swim_clip_name{};
    std::string swim_back_clip_name{};
    std::string swim_left_clip_name{};
    std::string swim_right_clip_name{};
    std::string jump_clip_name{};
    std::string jump_start_clip_name{};
    std::string jump_end_clip_name{};
    std::string attack_clip_name{};
    std::string cast_clip_name{};
    std::string hit_clip_name{};
    std::string death_clip_name{};

    // 移动形态与无缝大世界参数（陆行台阶 / 游泳潜水 / 自由飞行）
    MovementMode movement_mode{MovementMode::Ground};
    f32 step_height{0.42f};
    f32 swim_speed{4.8f};
    f32 swim_backward_speed{3.0f};
    f32 swim_enter_depth{1.15f};
    f32 swim_exit_depth{0.88f};
    f32 fly_speed{22.0f};
    f32 fly_vertical_speed{14.0f};
    bool can_fly{true};
    bool flight_toggle_requested{false};
    f32 vertical_input{0.0f};     // +1 上浮/爬升（Space），-1 下潜/俯冲（X / LeftCtrl）
    f32 camera_pitch_rad{0.0f};   // 由弹簧臂相机同步，供游泳与飞行按视角 3D 俯仰前进
    f32 max_breath_sec{45.0f};
    f32 breath_remaining_sec{45.0f};
    bool head_underwater{false};
    f32 current_water_surface_y{-10000.0f};
    f32 swim_reenter_cooldown{0.0f};

    // 输入与运行态
    math::Vec2 move_input{0.0f, 0.0f};
    f32 turn_input{0.0f};   // +1 左转，-1 右转
    f32 strafe_input{0.0f}; // -1 左平移，+1 右平移
    bool mouse_steer_active{false};
    bool auto_run{false};
    bool moving_backward{false};
    bool sprint_requested{false};
    bool jump_requested{false};
    bool attack_requested{false};
    f32 reference_yaw_rad{0.0f};
    math::Vec3 velocity{math::Vec3::zero()};
    math::Vec2 air_launch_velocity{0.0f, 0.0f};
    f32 horizontal_speed{0.0f};
    f32 facing_yaw_rad{0.0f};
    bool grounded{false};
    math::Vec3 ground_normal{math::Vec3::up()};
    f32 coyote_timer{0.0f};
    f32 jump_buffer_timer{0.0f};
    f32 air_time{0.0f};
    f32 jump_start_y{0.0f};
    f32 last_jump_peak_height{0.0f};
    f32 last_air_duration{0.0f};
    u32 collision_count{0};
    f32 current_lean_rad{0.0f};
    f32 angular_velocity_yaw{0.0f};
    f32 prev_facing_yaw_rad{0.0f};
    bool has_prev_facing_yaw{false};
    f32 current_slope_deg{0.0f};
    f32 move_alignment{1.0f};
    bool is_pivoting{false};
    f32 peak_fall_speed{0.0f};
    f32 landing_impact{0.0f};

    // 保存两个物理步的显示高度，传送时丢弃旧样本。
    f32 previous_visual_y{};
    f32 visual_y{};
    std::optional<f32> last_foot_y{};

    void sample_height(f32 from, f32 to, bool stayed_grounded, f32 dt) noexcept {
        previous_visual_y = last_foot_y == from ? visual_y : from;
        last_foot_y = to;
        visual_y = to;
        if (stayed_grounded && std::abs(to - from) <= step_height + 0.03f) {
            const f32 lag = std::clamp(previous_visual_y - to, -0.22f, 0.22f);
            visual_y += lag * std::exp(-26.0f * dt);
        }
    }

    f32 height_offset(f32 foot_y, f32 alpha) const noexcept {
        if (!enabled || last_foot_y != foot_y) return 0.0f;
        return std::lerp(previous_visual_y, visual_y, alpha) - foot_y;
    }

    // 奔跑起跳、落地与飞行共用同一物理步的水平样本，避免水平与高度错开一帧。
    math::Vec2 horizontal_end{};
    math::Vec2 horizontal_delta{};

    void sample_horizontal(math::Vec3 from, math::Vec3 to) noexcept {
        horizontal_end = {to.x, to.z};
        horizontal_delta = {to.x - from.x, to.z - from.z};
    }

    math::Vec2 horizontal_offset(math::Vec3 foot, f32 alpha) const noexcept {
        if (!enabled || foot.x != horizontal_end.x || foot.z != horizontal_end.y || last_foot_y != foot.y) return {};
        return horizontal_delta * (std::clamp(alpha, 0.0f, 1.0f) - 1.0f);
    }

    // 保留只处理飞行的调用方式。
    void sample_flight(math::Vec3 from, math::Vec3 to) noexcept {
        sample_horizontal(movement_mode == MovementMode::Flying ? from : to, to);
    }

    math::Vec2 flight_offset(math::Vec3 foot, f32 alpha) const noexcept {
        return movement_mode == MovementMode::Flying ? horizontal_offset(foot, alpha) : math::Vec2{};
    }

    // 脚底原点到胶囊体中心的垂直偏移量
    f32 capsule_center_offset_y() const noexcept {
        return capsule_radius + capsule_half_height;
    }

    // 理论跳跃最大高度（米）
    f32 theoretical_jump_height(f32 world_gravity = 9.81f) const noexcept {
        const f32 g = std::max(0.01f, std::abs(world_gravity) * std::max(0.01f, gravity_scale));
        return (jump_speed * jump_speed) / (2.0f * g);
    }

    // 理论平地腾空总时间（秒）
    f32 theoretical_air_time(f32 world_gravity = 9.81f) const noexcept {
        const f32 g = std::max(0.01f, std::abs(world_gravity) * std::max(0.01f, gravity_scale));
        return (2.0f * std::max(0.0f, jump_speed)) / g;
    }
};

// 第三人称弹簧臂防穿墙相机组件（默认采用魔兽世界经典视角行为）
struct SpringArmCameraComponent {
    // 配置参数
    bool enabled{true};
    bool wow_camera_mode{true};
    bool auto_follow_behind{true};
    f32 auto_follow_speed{6.5f};
    f32 zoom_smooth_speed{14.0f};
    ecs::Entity target_entity{ecs::Entity::invalid()};
    std::string target_name{};
    math::Vec3 target_offset{0.0f, 1.50f, 0.0f};
    math::Vec3 shoulder_offset{0.0f, 0.0f, 0.0f};
    f32 yaw_deg{0.0f};
    f32 pitch_deg{-18.0f};
    f32 min_pitch_deg{-82.0f};
    f32 max_pitch_deg{70.0f};
    f32 arm_length{6.8f};
    f32 min_arm_length{0.6f};
    f32 max_arm_length{24.0f};
    f32 probe_radius{0.25f};
    u32 collision_layer_mask{0xFFFFFFFFu};
    f32 follow_stiffness{24.0f};
    f32 retract_speed{36.0f};
    f32 recover_speed{8.5f};
    f32 mouse_sensitivity{0.18f};
    f32 gamepad_look_speed_deg{120.0f};
    f32 zoom_sensitivity{1.15f};
    bool accept_input{true};
    bool sync_target_reference_yaw{true};
    bool preview_in_editor{true};
    bool enable_dynamic_fov{true};
    f32 base_fov_deg{58.0f};
    f32 sprint_fov_bonus_deg{8.0f};
    f32 fov_smooth_speed{6.0f};
    f32 min_collision_hold_sec{0.12f}; // 障碍物脱离后短暂停留缓冲，防止掠过柱子时抽搐
    ecs::Entity lock_on_target{ecs::Entity::invalid()};
    f32 lock_on_blend_speed{6.0f};

    // 运行态
    bool orbit_dragging{false};
    bool steer_dragging{false};
    bool user_orbit_offset_active{false};
    f32 smoothed_target_arm_length{6.8f};
    f32 prev_target_facing_yaw{0.0f};
    bool has_prev_target_facing{false};
    f32 current_arm_length{6.8f};
    math::Vec3 smoothed_pivot{math::Vec3::zero()};
    bool initialized{false};
    bool collision_hit{false};
    f32 hit_distance{6.8f};
    f32 current_fov_deg{58.0f};
    f32 collision_hold_timer{0.0f};
    f32 held_collision_len{6.8f};
    f32 camera_shake_trauma{0.0f};
    f32 camera_shake_time{0.0f};

    void add_look_delta(f32 delta_yaw_deg, f32 delta_pitch_deg) noexcept {
        yaw_deg += delta_yaw_deg;
        while (yaw_deg > 180.0f) yaw_deg -= 360.0f;
        while (yaw_deg < -180.0f) yaw_deg += 360.0f;
        const f32 lo = std::min(min_pitch_deg, max_pitch_deg);
        const f32 hi = std::max(min_pitch_deg, max_pitch_deg);
        pitch_deg = std::clamp(pitch_deg + delta_pitch_deg, lo, hi);
    }

    void add_zoom_delta(f32 wheel_delta) noexcept {
        const f32 lo = std::max(0.2f, std::min(min_arm_length, max_arm_length));
        const f32 hi = std::max(lo, max_arm_length);
        arm_length = std::clamp(arm_length - wheel_delta * zoom_sensitivity, lo, hi);
    }

    f32 yaw_rad() const noexcept {
        return math::to_radians(yaw_deg);
    }

    math::Vec3 forward() const noexcept {
        const f32 yaw = math::to_radians(yaw_deg);
        const f32 pitch = math::to_radians(pitch_deg);
        const f32 cp = std::cos(pitch);
        return math::normalize_safe(
            {-std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp},
            math::Vec3::forward());
    }
};

// 应用魔兽世界经典角色移动与跳跃物理预设
void apply_wow_character_preset(CharacterControllerComponent& cc) noexcept;

// 应用自由动作 / 相机相对移动预设
void apply_action_character_preset(CharacterControllerComponent& cc) noexcept;

// 应用魔兽世界经典弹簧臂相机预设
void apply_wow_camera_preset(SpringArmCameraComponent& arm) noexcept;

// 生成 13 骨骼程序化人形演示角色（含站立、行走、跑动、跳跃、攻击、踩水和游泳动作）
SkeletonAsset make_demo_skinned_humanoid();

// 外部动作重定向选项
struct RetargetOptions {
    bool overwrite_existing{false};
    bool in_place{false};
    bool scale_root_translation{true};
    std::string name_prefix{};
    const std::unordered_map<std::string, std::string>* target_bone_overrides{nullptr};
};

struct HumanoidBoneSlotInfo {
    std::string_view key{};
    std::string_view label_zh{};
    bool required{false};
};

struct ResolvedHumanoidBone {
    std::string_view key{};
    std::string_view label_zh{};
    bool required{false};
    i32 joint_index{-1};      // 最终映射到的骨骼索引（-1 表示未映射）
    i32 auto_joint_index{-1}; // 自动识别得到的骨骼索引
    bool overridden{false};   // 是否已应用手动校正
};

// 返回 21 个标准人形骨骼槽位定义（19 躯干/四肢槽位 + 左右眼）
std::span<const HumanoidBoneSlotInfo> humanoid_bone_slots() noexcept;

// 检视目标骨架的人形骨骼映射结果（含自动识别与手动覆写对比）
std::vector<ResolvedHumanoidBone> inspect_humanoid_mapping(
    const Skeleton& skeleton,
    const std::unordered_map<std::string, std::string>& overrides = {});

// 使用当前 humanoid_bone_overrides 重新重定向全部已挂接的外部动作库，返回刷新的剪辑数
Result<usize> reapply_motion_libraries(
    const io::VirtualFileSystem& vfs,
    AnimatorComponent& anim);

// 仅在原始剪辑和外部库均可恢复时替换动画数据。
Status restore_deleted_clips(const io::VirtualFileSystem& vfs, AnimatorComponent& anim, SkeletonAsset&& base);

struct AsyncMotionImportFailure {
    std::string path{};
    std::string error_message{};
};

struct AsyncMotionBatchCommitSummary {
    usize succeeded{0};
    usize failed{0};
    usize cancelled{0};
    bool target_mismatch{false};
    std::optional<usize> first_clip_index{};
    std::vector<AsyncMotionImportFailure> failures{};
};

// 多线程异步外部动画批量导入器（后台线程解码与重定向，主线程轮询进度并提交）
class AsyncMotionBatchImport : public NonMovable {
public:
    AsyncMotionBatchImport() = default;
    ~AsyncMotionBatchImport();

    void start(
        async::JobSystem& jobs,
        const io::VirtualFileSystem& vfs,
        const Skeleton& target_skeleton,
        const std::unordered_map<std::string, std::string>& bone_overrides,
        std::vector<MotionLibraryRef> requests,
        const std::vector<MotionLibraryRef>& existing_libraries);

    void cancel() noexcept;
    void wait_and_reset();

    bool is_active() const noexcept;
    bool is_finished() const noexcept;
    bool is_cancel_requested() const noexcept;
    usize total_count() const noexcept;
    usize completed_count() const noexcept;
    usize succeeded_count() const noexcept;
    usize failed_count() const noexcept;
    f32 progress() const noexcept;
    std::string current_item_path() const;
    std::vector<AsyncMotionImportFailure> failed_items() const;
    bool is_compatible_with(const AnimatorComponent& anim) const noexcept;

    // 主线程调用：将已完成的成功条目按原顺序合并至 AnimatorComponent（共享几何零拷贝）
    AsyncMotionBatchCommitSummary commit_to(AnimatorComponent& anim);

private:
    struct SharedState;
    std::shared_ptr<SharedState> state_{};
};

// 为可识别且尚无动画的人形骨架绑定默认动作。
bool bind_default_humanoid_clips(SkeletonAsset& asset);

// 将源人形骨架资产中的动画剪辑重定向到目标人形骨架
usize retarget_humanoid_clips(
    const SkeletonAsset& source,
    SkeletonAsset& target,
    const RetargetOptions& options = {});

// 加载外部 glTF/GLB 动捕动画库并重定向到目标人形骨架
Result<usize> retarget_gltf_clips_into(
    const io::VirtualFileSystem& vfs,
    std::string_view motion_gltf_path,
    SkeletonAsset& target,
    const RetargetOptions& options = {});

// 为单个角色挂接外部动作，返回首个可预览的剪辑索引。
Result<usize> attach_motion_library(const io::VirtualFileSystem& vfs,
                                   AnimatorComponent& anim, MotionLibraryRef library);

// 应用双骨骼足部贴地 IK（Two-Bone Foot IK）与头部/颈部/眼球注视 IK（Look-At IK）
void apply_character_ik(
    AnimatorComponent& anim,
    const TransformComponent& tf,
    const physics::PhysicsWorld* physics,
    f32 dt,
    ecs::Entity ignore_entity = ecs::Entity::invalid(),
    bool is_grounded = true,
    f32 landing_compression = 0.0f);

// 生成 13 骨骼战斗人形演示角色（含 12 个动作，支持三段跳、战斗和游泳，可自定义铠甲主色）
SkeletonAsset make_demo_combat_humanoid(math::Color armor_color = {0.22f, 0.62f, 0.90f, 1.0f});

// 按名称规则自动匹配骨骼资产中的 Idle/Walk/Run/Jump/Attack 动作剪辑
LocomotionClipBindings resolve_locomotion_clips(const SkeletonAsset& asset) noexcept;

// 在自动匹配基础上应用 CharacterControllerComponent 中的手动动作名覆写
LocomotionClipBindings resolve_locomotion_clips(
    const SkeletonAsset& asset,
    const CharacterControllerComponent& cc) noexcept;

// 自动解析武器/特效挂点骨骼名（忽略大小写精确优先，其次子串回退）
std::string resolve_socket_bone_name(
    const SkeletonAsset& asset,
    std::span<const std::string_view> preferred = {},
    std::string_view fallback_substring = "Hand");

// 武器骨骼挂点推荐配置（骨骼名 + 局部偏移 + 局部欧拉角）
struct WeaponSocketPose {
    std::string bone_name{};
    math::Vec3 local_offset{0.0f, -0.35f, 0.22f};
    math::Vec3 local_euler_deg{-65.0f, 0.0f, 0.0f};
};

// 自动识别左手武器挂点骨骼（优先 l_hand_anchor / LeftHand / hand.L 等）
std::string resolve_left_socket_bone_name(
    const SkeletonAsset& asset,
    std::span<const std::string_view> preferred = {},
    std::string_view fallback_substring = "leftarm");

// 根据骨架风格自动推荐主/副手或双手巨剑的挂点骨骼与局部偏移旋转
WeaponSocketPose resolve_weapon_socket_pose(
    const SkeletonAsset& asset,
    bool is_left = false,
    bool is_greatsword = false);

// 基于动作剪辑绑定构建 Idle/Walk/Run/Jump/Attack 移动融合状态机
void configure_locomotion_state_machine(
    AnimatorComponent& anim,
    const LocomotionClipBindings& bindings,
    f32 walk_threshold = 0.20f,
    f32 run_threshold = 3.6f);

// 按已解析的动作绑定构建 1D（速度）或 2D（八方向）Locomotion Blend Space
BlendSpace build_locomotion_blend_space(
    const SkeletonAsset& asset,
    const LocomotionClipBindings& bindings,
    const CharacterControllerComponent& cc,
    bool force_2d = false);

// 根据角色控制器配置（含动作覆写与速度阈值）应用移动状态机
void apply_character_locomotion(
    AnimatorComponent& anim,
    const CharacterControllerComponent& cc);

// 按实体局部包围盒与缩放自动估算胶囊体半径和半高
bool fit_capsule_to_bounds(
    CharacterControllerComponent& cc,
    const math::Aabb& local_bounds,
    math::Vec3 scale = math::Vec3::one()) noexcept;

// 根据骨骼静息姿态自动估算将模型局部正前方对齐到 +Z 所需的绕 Y 轴偏航修正角度（度）
f32 estimate_model_yaw_offset_deg(const SkeletonAsset& asset) noexcept;

// 将角色控制器的面向偏航角与模型偏航修正角同步至实体变换旋转
void apply_character_rotation(
    TransformComponent& tf,
    const CharacterControllerComponent& cc) noexcept;

// 解析并同步弹簧臂相机的目标实体（支持 target_name 修改后自动切换重绑）
ecs::Entity resolve_spring_arm_target(
    ecs::World& world,
    SpringArmCameraComponent& arm) noexcept;

// 无物理探针的编辑态弹簧臂机位预览（实时更新相机位置/朝向并同步目标参考偏航）
bool preview_spring_arm_camera(
    ecs::World& world,
    TransformComponent& cam_tf,
    SpringArmCameraComponent& arm) noexcept;

// 推进单个第三人称胶囊体角色控制器并同步动画状态机参数（支持陆行/台阶/游泳潜水/自由飞行）
void step_character_controller(
    TransformComponent& tf,
    CharacterControllerComponent& cc,
    AnimatorComponent* anim,
    const physics::PhysicsWorld& physics,
    f32 dt,
    ecs::Entity ignore_entity = ecs::Entity::invalid(),
    const CharacterWaterSample* water_sample = nullptr);

// 推进单个带 5 射线探针防穿墙的弹簧臂相机并回写目标参考朝向
void step_spring_arm_camera(
    ecs::World& world,
    const physics::PhysicsWorld& physics,
    ecs::Entity camera_entity,
    TransformComponent& cam_tf,
    SpringArmCameraComponent& arm,
    f32 dt);

} // namespace vx::engine
