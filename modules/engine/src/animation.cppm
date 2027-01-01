// ============================================================================
// 模块分区：vx.engine:animation（骨骼蒙皮动画、交叉融合、状态机与事件）
// 功能：定义 128 字节蒙皮顶点布局（含显式切线）、最多 1024 骨骼的 Skeleton / AnimationClip
//       数据结构、关键帧事件、双剪辑交叉淡入淡出混合（Crossfade）、轻量动画
//       状态机（AnimationStateMachine）、全局骨骼姿态导出（供骨骼挂点 Socket），
//       多材质子网格蒙皮资产与完整 glTF 2.0 骨骼动画加载接口。
// 核心接口：
//   kMaxSkinJoints (1024), SkinnedVertex3D（128B）, Joint, Skeleton
//   SkinnedSubMesh, GpuSkinnedSubMesh, MorphDelta, MorphTargetChannel
//   AnimationEvent, AnimationChannel, AnimationClip
//   SkeletonAsset, GpuSkinnedMesh, AnimationStateMachine
//   BlendSpaceType, BlendSpaceSample, BlendSpaceWeight, BlendSpace
//   TransitionCompare, TransitionCondition, AnimationState, AnimationTransition
//   BoneMaskPreset, BoneMask, LayerBlendMode, AnimationLayer
//   LookAtIkConfig, FootIkConfig, FacialPreset, FacialExpressionState, SpringPhysicsConfig
//   SpringMaterialPreset, SpringCategory
//   SkinnedLoadResult, AnimatorComponent
//   evaluate_animation(), evaluate_animation_ex(), evaluate_blended_animation()
//   compute_blend_space_weights(), evaluate_multi_blended_animation(), evaluate_blend_space_step()
//   find_root_motion_joint(), resolve_bone_mask_weights()
//   apply_spring_material_preset(), inject_spring_motion_and_wind(), add_spring_impulse()
//   set_facial_preset(), trigger_animator_hit_flash()
//   clip_stable_id(), ensure_clip_ids(), clone_animation_asset()
//   find_clip_by_id(), find_clip_by_display_name(), find_clip_index()
//   apply_animator_clip_overrides(), rename_animator_clip(), delete_animator_clip()
//   resolve_state_clip_index(), sync_animator_clip_references()
//   sort_animation_events(), sync_animator_clip_events(), sample_channel_local_transform()
//   update_facial_morphs(), advance_animator(), draw_animator_spring_debug()
//   has_gltf_skin(), load_gltf_skinned_asset(), load_gltf_animation_library(), load_fbx_animation_library(), load_fbx_skinned_asset()
//   load_gltf_skinned_asset_cached(), load_gltf_skinned_asset_cached_readonly()
//   make_demo_skinned_beacon()
//   create_gpu_skinned_mesh(), destroy_gpu_skinned_mesh()
// 依赖：vx.core, vx.math, vx.io, vx.rhi
// 用法：
//   import vx.engine;
//   auto asset = vx::engine::make_demo_skinned_beacon();
//   vx::engine::AnimatorComponent anim{};
//   anim.asset = std::make_shared<vx::engine::SkeletonAsset>(asset);
//   anim.crossfade_to(1, 0.3f);
//   vx::engine::advance_animator(anim, 1.0f / 60.0f);
// ============================================================================
export module vx.engine:animation;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.rhi;
import :components;
import :assets;
import :debug_draw;
import :loaders;

export namespace vx::engine {

inline constexpr usize kMaxSkinJoints = 1024;
inline constexpr usize kDrawSkinJoints = 256;

// GPU 骨骼蒙皮顶点布局：12 + 12 + 16 + 8 + 16 + 16 + 16 + 16 + 16 = 128 字节
struct SkinnedVertex3D {
    math::Vec3 position{math::Vec3::zero()};
    math::Vec3 normal{math::Vec3::up()};
    math::Color color{math::Color::white()};
    math::Vec2 uv{0.0f, 0.0f};
    math::Vec4 joint_indices{0.0f, 0.0f, 0.0f, 0.0f};
    math::Vec4 joint_weights{1.0f, 0.0f, 0.0f, 0.0f};
    math::Vec4 extra_indices{0,0,0,0};
    math::Vec4 extra_weights{0,0,0,0};
    math::Vec4 tangent{0.0f, 0.0f, 0.0f, 0.0f}; // xyz=切线，w=副切线手性(±1；0表示回退屏幕导数)
};

static_assert(std::is_trivially_copyable_v<SkinnedVertex3D> && sizeof(SkinnedVertex3D) == 128);

// 骨骼节点定义（pre_transform 保存非骨骼中间 Pivot 父节点的累积变换）
struct Joint {
    std::string name{};
    i32 parent_index{-1};
    math::Mat4 pre_transform{math::Mat4::identity()};
    math::Transform rest_local{math::Transform::identity()};
    math::Mat4 inverse_bind_matrix{math::Mat4::identity()};
};

// 骨架层级容器
struct Skeleton {
    std::vector<Joint> joints{};
};

// 动画时间轴事件
struct AnimationEvent {
    f32 time_sec{0.0f};
    std::string name{};
};

// 单骨骼关键帧通道
struct AnimationChannel {
    u32 joint_index{0};
    std::vector<f32> pos_times{};
    std::vector<math::Vec3> positions{};
    std::vector<f32> rot_times{};
    std::vector<math::Quat> rotations{};
    std::vector<f32> scale_times{};
    std::vector<math::Vec3> scales{};
};

// 骨骼动画片段
struct AnimationClip {
    std::string name{};
    std::string source_id{}; // 稳定资源标识（重命名显示名称时不变；空串回退 name）
    f32 duration{1.0f};
    std::vector<AnimationChannel> channels{};
    std::vector<AnimationEvent> events{};
};

// 按材质分组的 CPU 蒙皮子网格
struct SkinnedSubMesh {
    std::vector<u32> palette{};
    u32 index_offset{0};
    u32 index_count{0};
    math::Color base_color{math::Color::white()};
    f32 metallic{0.0f};
    f32 roughness{0.65f};
    f32 emissive_strength{0.0f};
    f32 normal_scale{1.0f};
    AlphaMode alpha_mode{AlphaMode::Opaque};
    f32 alpha_cutoff{0.5f};
    bool double_sided{false};
    bool layered{false};
    SurfaceShadingModel shading_model{SurfaceShadingModel::Standard};
    i32 albedo_image{-1};
    i32 normal_image{-1};
    i32 mr_image{-1};
    i32 emissive_image{-1};
};

// 按材质分组的 GPU 蒙皮子网格
struct GpuSkinnedSubMesh {
    std::vector<u32> palette{};
    u32 index_offset{0};
    u32 index_count{0};
    TextureAssetHandle albedo_texture{TextureAssetHandle::invalid()};
    TextureAssetHandle normal_texture{TextureAssetHandle::invalid()};
    TextureAssetHandle mr_texture{TextureAssetHandle::invalid()};
    TextureAssetHandle emissive_texture{TextureAssetHandle::invalid()};
    math::Color base_color{math::Color::white()};
    f32 metallic{0.0f};
    f32 roughness{0.65f};
    f32 emissive_strength{0.0f};
    f32 normal_scale{1.0f};
    AlphaMode alpha_mode{AlphaMode::Opaque};
    f32 alpha_cutoff{0.5f};
    bool double_sided{false};
    bool layered{false};
    SurfaceShadingModel shading_model{SurfaceShadingModel::Standard};
};

// 紧凑稀疏形态键顶点增量
struct MorphDelta {
    u32 vertex_index{0};
    math::Vec3 position_delta{math::Vec3::zero()};
    math::Vec3 normal_delta{math::Vec3::zero()};
};

static_assert(std::is_trivially_copyable_v<MorphDelta> && sizeof(MorphDelta) == 28);

// 单个运行时动态形态键通道（跨同角色多子网格合并）
struct MorphTargetChannel {
    std::string name{};
    f32 default_weight{0.0f};
    std::vector<MorphDelta> deltas{};
};

// 完整 CPU 蒙皮资产（网格 + 骨架 + 动画片段 + 可选多材质子网格与贴图）
struct SkeletonAsset {
    std::vector<SkinnedVertex3D> vertices{};
    std::vector<u32> indices{};
    math::Aabb bounds{math::Aabb::empty()};
    Skeleton skeleton{};
    std::vector<AnimationClip> clips{};
    std::vector<SkinnedSubMesh> submeshes{};
    std::vector<ImageData> images{};
    std::vector<std::string> external_images{}; // 供项目打包收集 FBX 的外链贴图
    std::vector<MorphTargetChannel> morph_targets{};
    usize default_clip_index{0};

    // 编辑副本只保留动画数据，几何、贴图和表情通道始终指向原始资源。
    std::shared_ptr<const SkeletonAsset> geometry_owner{};
    const SkeletonAsset& geometry() const noexcept {
        return geometry_owner ? *geometry_owner : *this;
    }
    bool shares_geometry() const noexcept { return geometry_owner != nullptr; }
    usize owned_geometry_bytes() const noexcept {
        usize total = vertices.size() * sizeof(SkinnedVertex3D) +
                      indices.size() * sizeof(u32) +
                      submeshes.size() * sizeof(SkinnedSubMesh);
        for (const auto& img : images) total += img.rgba8.size();
        for (const auto& mt : morph_targets) total += mt.deltas.size() * sizeof(MorphDelta);
        return total;
    }
};

// GPU 蒙皮网格缓冲资源
struct GpuSkinnedMesh {
    rhi::BufferHandle vertex_buffer{rhi::BufferHandle::invalid()};
    rhi::BufferHandle index_buffer{rhi::BufferHandle::invalid()};
    u32 index_count{0};
    math::Aabb bounds{math::Aabb::empty()};
    std::vector<GpuSkinnedSubMesh> submeshes{};
};

// 1D / 2D Blend Space 混合空间类型
enum class BlendSpaceType : u8 {
    Blend1D = 0, // 一维标量连续混合（如 speed: Idle -> Walk -> Run -> Sprint）
    Blend2D = 1, // 二维笛卡尔方向混合（如 move_x / move_y: 八方向移动 + 待机）
};

// Blend Space 采样点定义
struct BlendSpaceSample {
    std::string clip_id{};           // 剪辑稳定 ID（优先按 find_clip_by_id 查找，兼容显示名）
    math::Vec2 position{0.0f, 0.0f}; // 1D 使用 x；2D 使用 (x=右正左负, y=前正后负)
    f32 speed_scale{1.0f};           // 播放速率倍率
    bool sync_phase{true};           // 是否参与归一化步态相位同步（Idle 通常设 false）
};

// Blend Space 单帧求值权重项
struct BlendSpaceWeight {
    usize sample_index{0};
    usize clip_index{0};
    f32 weight{0.0f};
    bool sync_phase{true};
    f32 speed_scale{1.0f};
};

// 1D / 2D 连续动作混合空间
struct BlendSpace {
    std::string name{"Locomotion"};
    BlendSpaceType type{BlendSpaceType::Blend1D};
    std::string param_x{"speed"};
    std::string param_y{"move_y"};
    math::Vec2 min_bounds{0.0f, 0.0f};
    math::Vec2 max_bounds{10.0f, 10.0f};
    bool phase_sync{true};
    std::vector<BlendSpaceSample> samples{};
};

// 轻量动画状态机状态与转移规则
struct AnimationState {
    std::string name{};
    usize clip_index{0};
    f32 speed{1.0f};
    bool looping{true};
    i32 blend_space_index{-1}; // >= 0 时由 anim.blend_spaces[blend_space_index] 驱动连续混合
    bool root_motion{false};   // 启用后从根骨骼提取水平位移增量并归零局部水平偏移
    math::Vec2 editor_pos{0.0f, 0.0f};
    bool has_editor_pos{false};
    std::string clip_id{}; // 稳定剪辑标识（优先用于解析 clip_index，避免删剪辑或重载时错位）
};

// 动画状态机转移比较方式
enum class TransitionCompare : u8 {
    BoolOrTrigger = 0,
    FloatGreater,
    FloatLess,
    FloatGreaterEqual,
    FloatLessEqual,
    OnClipFinished,
};

// 额外转移条件项（多条件间按 AND 逻辑组合）
struct TransitionCondition {
    std::string param{};
    TransitionCompare compare{TransitionCompare::BoolOrTrigger};
    bool expected_value{true};
    bool is_trigger{false};
    f32 threshold{0.0f};
};

struct AnimationTransition {
    std::string from_state{};
    std::string to_state{};
    std::string condition_param{}; // bool、float 或 trigger 参数名
    bool expected_value{true};
    bool is_trigger{false};
    f32 blend_duration{0.25f};
    TransitionCompare compare{TransitionCompare::BoolOrTrigger};
    f32 threshold{0.0f};
    bool has_exit_time{false};
    f32 exit_time_normalized{0.85f};
    i32 priority{0};               // 数值越高越优先判定（打断优先级）
    bool can_interrupt{true};      // false 时在 Crossfade 混合期间不可触发该转移
    std::vector<TransitionCondition> extra_conditions{};
};

struct AnimationStateMachine {
    std::vector<AnimationState> states{};
    std::vector<AnimationTransition> transitions{};
    std::unordered_map<std::string, bool> bool_params{};
    std::unordered_map<std::string, f32> float_params{};
    std::unordered_set<std::string> triggers{};
    usize current_state{0};
    bool active{false};

    void add_state(AnimationState state);
    void add_transition(AnimationTransition transition);
    bool remove_state(usize state_index);
    bool rename_state(usize state_index, std::string_view new_name);
    void auto_layout_editor_nodes();
    void set_bool(std::string_view name, bool value);
    bool get_bool(std::string_view name) const noexcept;
    void set_float(std::string_view name, f32 value);
    f32 get_float(std::string_view name) const noexcept;
    void fire_trigger(std::string_view name);
    const AnimationState* find_state(std::string_view name) const noexcept;
    std::string_view current_state_name() const noexcept;
};

// 骨骼遮罩预设类型
enum class BoneMaskPreset : u8 {
    FullBody = 0,
    UpperBody,
    LowerBody,
    HeadOnly,
    LeftArm,
    RightArm,
    Custom,
};

// 骨骼遮罩配置（支持预设子树、手动包含/排除子树、逐骨骼权重覆写与 _Phy 物理骨保护）
struct BoneMask {
    std::string name{"UpperBody"};
    BoneMaskPreset preset{BoneMaskPreset::UpperBody};
    bool exclude_physics_bones{true}; // 默认排除 _Phy 及其后代骨骼，保护头发/裙子弹簧模拟
    std::vector<std::string> include_roots{};
    std::vector<std::string> exclude_roots{};
    std::unordered_map<std::string, f32> bone_weights{};
};

// 动画层混合模式
enum class LayerBlendMode : u8 {
    Override = 0, // 覆盖混合（lerp / slerp）
    Additive = 1, // 叠加混合（相对静息姿态计算增量并叠加）
};

// 独立动画层（支持单独剪辑、Crossfade、状态机、权重平滑淡入淡出与骨骼遮罩）
struct AnimationLayer {
    std::string name{"UpperBody"};
    bool enabled{true};
    f32 weight{0.0f};
    LayerBlendMode blend_mode{LayerBlendMode::Override};
    BoneMask mask{};
    std::string clip_id{};
    usize clip_index{0};
    f32 time_sec{0.0f};
    f32 speed{1.0f};
    bool playing{true};
    bool looping{false};
    bool auto_fade_out{false};
    f32 fade_out_duration{0.18f};
    f32 target_weight{0.0f};
    f32 weight_blend_speed{0.0f};

    // 层内交叉混合状态
    bool blending{false};
    usize prev_clip_index{0};
    f32 prev_time_sec{0.0f};
    bool prev_looping{false};
    f32 blend_elapsed{0.0f};
    f32 blend_duration{0.15f};

    AnimationStateMachine state_machine{};
};

// 头部、颈部与眼球注视 IK 运行时配置（不进入场景序列化）
struct LookAtIkConfig {
    bool enabled{false};
    math::Vec3 target_world{0.0f, 1.5f, 2.0f};
    f32 weight{1.0f};
    f32 head_weight{0.65f};
    f32 neck_weight{0.25f};
    f32 eye_weight{0.85f};
    f32 max_yaw_deg{55.0f};
    f32 max_pitch_deg{35.0f};
    f32 eye_max_angle_deg{22.0f};
    f32 smooth_speed{10.0f};

    // 运行态
    math::Vec3 smoothed_target_local{0.0f, 0.0f, 1.0f};
    bool has_smoothed{false};
};

// 双骨骼足部贴地 IK 运行时配置（不进入场景序列化）
struct FootIkConfig {
    bool enabled{false};
    f32 weight{1.0f};
    f32 foot_height_offset{0.0f}; // <= 0 时自动从静息姿态估算
    f32 raycast_up{0.55f};
    f32 raycast_down{0.65f};
    f32 max_pelvis_drop{0.35f};
    f32 smooth_speed{16.0f};
    u32 collision_layer_mask{0xFFFFFFFFu};
    f32 landing_pelvis_drop{0.0f}; // 落地缓冲附加骨盆压低量（米）

    // 运行态与静息缓存
    f32 smoothed_pelvis_offset{0.0f};
    f32 smoothed_left_offset{0.0f};
    f32 smoothed_right_offset{0.0f};
    bool left_grounded{false};
    bool right_grounded{false};
    f32 cached_sole_offset{-1.0f};
    const SkeletonAsset* cached_sole_source{nullptr};
};

// 面部表情预设枚举
enum class FacialPreset : u8 {
    Neutral = 0,
    Happy = 1,
    Angry = 2,
    Surprised = 3,
    Pain = 4,
    Focused = 5,
    Exhausted = 6,
};

// 动态面部表情与自动眨眼运行时状态
struct FacialExpressionState {
    bool auto_blink{true};
    f32 blink_interval_min{2.6f};
    f32 blink_interval_max{5.4f};
    f32 blink_duration{0.22f};
    f32 blink_timer{1.8f};
    f32 blink_phase{-1.0f};
    f32 current_blink_weight{0.0f};
    f32 smile{0.0f};
    f32 jaw_open{0.0f};
    f32 brow_up{0.0f};
    f32 brow_down{0.0f};
    f32 squint{0.0f};
    std::unordered_map<std::string, f32> custom_weights{};

    // 运行态缓存
    std::vector<f32> applied_weights{};
    std::vector<SkinnedVertex3D> morphed_vertices{};
    u32 dirty_vertex_begin{0};
    u32 dirty_vertex_end{0};
    bool gpu_dirty{false};

    // 表情预设与平滑情绪过渡
    FacialPreset active_preset{FacialPreset::Neutral};
    bool auto_combat_expression{true};
    bool use_preset_smoothing{false};
    f32 preset_blend_speed{8.0f};
    f32 expression_hold_timer{0.0f};
    f32 target_smile{0.0f};
    f32 target_jaw_open{0.0f};
    f32 target_brow_up{0.0f};
    f32 target_brow_down{0.0f};
    f32 target_squint{0.0f};
};

// 头发 / 衣物弹簧物理材质预设
enum class SpringMaterialPreset : u8 {
    Balanced = 0,    // 默认均衡
    SilkyHair = 1,   // 柔顺长发
    HeavyCloth = 2,  // 厚重披风 / 长裙
    LightRibbon = 3, // 轻盈丝带 / 飘带
    Underwater = 4,  // 水下飘动（浮力 + 高流体阻尼）
};

// 弹簧骨链分类（用于风敏度与材质参数独立调控）
enum class SpringCategory : u8 {
    Generic = 0,
    Hair = 1,
    Cloth = 2,
    Accessory = 3,
};

// 骨骼弹簧物理全局调节参数与调试可视化开关
struct SpringPhysicsConfig {
    bool enabled{true};
    f32 stiffness_scale{1.0f};       // 刚度倍率 [0.1, 3.0]
    f32 damping_scale{1.0f};         // 阻尼倍率 [0.2, 3.0]
    f32 follow_scale{1.0f};          // 父级跟随率倍率 [0.0, 1.5]
    f32 max_angle_scale{1.0f};       // 最大摆角缩放 [0.2, 2.0]
    f32 collider_radius_scale{1.0f}; // 胶囊碰撞半径缩放 [0.5, 1.8]
    bool debug_draw_springs{false};  // 绘制 _Phy 物理骨链
    bool debug_draw_colliders{false};// 绘制人体防穿模胶囊碰撞器

    // 风场、运动迎风惯性、水下流体与地面防穿插配置（进入场景序列化）
    math::Vec3 wind_world{0.0f, 0.0f, 0.0f};
    f32 wind_turbulence{0.35f};
    f32 wind_frequency{1.8f};
    f32 hair_wind_scale{1.0f};
    f32 cloth_wind_scale{1.25f};
    f32 motion_inertia_scale{0.65f};
    bool enable_floor_collision{true};
    f32 floor_height_local{0.02f};
    bool underwater_mode{false};
    f32 underwater_buoyancy{2.6f};
    f32 underwater_drag_scale{2.4f};

    // 运行态外力缓存（不进入场景序列化）
    math::Vec3 runtime_local_wind{0.0f, 0.0f, 0.0f};
    bool has_runtime_local_wind{false};
    math::Vec3 runtime_impulse_local{0.0f, 0.0f, 0.0f};
    f32 sim_time{0.0f};
};

// 外部动作库的虚拟路径与重定向设置。
struct MotionLibraryRef {
    std::string path{};
    bool in_place{true};
};

// 骨骼动画播放器 ECS 组件（支持交叉淡入淡出、状态机、事件与骨骼挂点姿态）
struct AnimatorComponent {
    std::vector<MotionLibraryRef> motion_libraries{};
    // 人形骨骼映射手动校正表（规范槽位键如 "Hips" -> 目标骨架骨骼名；空串表示自动识别）
    std::unordered_map<std::string, std::string> humanoid_bone_overrides{};
    // 剪辑动画事件覆写表（稳定 source_id -> 编辑后的事件列表，确保随场景与 PIE 快照持久化）
    std::unordered_map<std::string, std::vector<AnimationEvent>> clip_event_overrides{};
    // 剪辑显示名称重命名表（稳定 source_id -> 自定义显示名称）
    std::unordered_map<std::string, std::string> clip_renames{};
    // 已删除剪辑的稳定 source_id 集合（持久化后重载不再复活）
    std::unordered_set<std::string> deleted_clip_ids{};
    std::shared_ptr<SkeletonAsset> asset{};
    std::string asset_path{};           // 可选资产标识（如 "procedural:demo_beacon" 或 glTF VFS 路径）
    GpuSkinnedMesh gpu_mesh{};
    usize clip_index{0};
    f32 time_sec{0.0f};
    f32 speed{1.0f};
    bool playing{true};
    bool looping{true};

    // 交叉淡入淡出混合状态
    bool blending{false};
    usize prev_clip_index{0};
    f32 prev_time_sec{0.0f};
    bool prev_looping{true};
    f32 blend_elapsed{0.0f};
    f32 blend_duration{0.25f};

    AnimationStateMachine state_machine{};
    // 多层动画与骨骼遮罩（在 Base Layer 之后、弹簧物理之前逐层求值）
    std::vector<AnimationLayer> layers{};
    // Blend Space 资产与运行态（步态相位与权重）
    std::vector<BlendSpace> blend_spaces{};
    i32 active_blend_space{-1}; // 非状态机模式下直接激活的 Blend Space 索引（-1 表示未启用）
    f32 blend_phase{0.0f};      // 归一化步态同步相位 [0, 1)
    f32 blend_unsynced_time{0.0f};
    std::vector<BlendSpaceWeight> last_blend_weights{}; // 最近一帧生效的混合权重（供编辑器与调试查看）
    // Root Motion 运行态增量（由状态机或直接开关驱动）
    bool root_motion_enabled{false};
    math::Vec3 root_motion_delta{math::Vec3::zero()};
    math::Vec3 prev_root_pos_{math::Vec3::zero()};
    bool has_prev_root_pos_{false};
    usize prev_root_clip_{std::numeric_limits<usize>::max()};
    f32 prev_root_time_{0.0f};
    std::vector<std::string> fired_events{};
    std::string last_event_name{};
    u64 event_count{0};

    math::Color tint{math::Color::white()};
    f32 metallic{0.45f};
    f32 roughness{0.30f};
    f32 emissive_strength{0.35f};
    f32 hit_flash_intensity{0.0f};
    math::Color hit_flash_color{1.0f, 0.42f, 0.32f, 1.0f};
    f32 rim_light_strength{0.35f};
    // 辅助骨骼阻尼弹簧与人体胶囊碰撞器只在运行时保存，不进入场景文件。
    struct SpringCollider {
        usize joint_a{0};
        usize joint_b{0};   // == joint_a 表示球体或沿局部偏移的胶囊
        math::Vec3 offset_a{math::Vec3::zero()};
        math::Vec3 offset_b{math::Vec3::zero()};
        f32 radius{0.08f};
        u8 group{0};        // 1 = 下肢/骨盆（碰撞裙子/布料），2 = 头/躯干（碰撞头发）
    };
    struct Spring {
        usize index{};
        i32 parent_index{-1};
        math::Vec3 position{};        // 孤立节点存根位置；链节存尾部世界位置
        math::Vec3 velocity{};
        math::Vec3 prev_target{};     // 上一帧目标尾部位置（用于父级跟随衰减惯性）
        math::Vec3 rest_tail_local{}; // 链节在自身静息局部空间的尾部偏移
        f32 bone_length{0.0f};        // 链节长度（> 0 为链式柔体模式，== 0 为孤立质点模式）
        f32 stiffness{140.0f};
        f32 damping{16.0f};
        f32 gravity{0.0f};
        f32 follow{0.0f};             // 父级位移跟随率 [0,1]，抑制多节长发鞭梢放大
        f32 max_angle_rad{0.8f};
        u8 collider_mask{0};          // 位掩码匹配 SpringCollider::group
        SpringCategory category{SpringCategory::Generic};
        f32 wind_sensitivity{1.0f};
        f32 phase_offset{0.0f};
        bool floor_clamp_eligible{false};
        std::vector<f32> rest_collider_dists{};     // 静息尾部到各碰撞胶囊的基线距离
        std::vector<f32> rest_mid_collider_dists{}; // 静息骨段中点到各碰撞胶囊的基线距离
    };
    std::vector<Spring> springs{};
    std::vector<SpringCollider> spring_colliders{};
    const SkeletonAsset* spring_source{nullptr};
    SpringPhysicsConfig spring_config{};
    LookAtIkConfig look_at_ik{};
    FootIkConfig foot_ik{};
    FacialExpressionState facial{};
    // 距离分级动画 LOD 与更新节流
    struct AnimationLodConfig {
        bool enabled{true};
        f32 full_rate_distance{18.0f};    // LOD 0: 全帧率 + 弹簧物理 + IK
        f32 half_rate_distance{40.0f};    // LOD 1: 30Hz 求值 + 弹簧物理（跳过 IK）
        f32 quarter_rate_distance{75.0f}; // LOD 2: 15Hz 求值（跳过弹簧物理与 IK）
        f32 cull_distance{120.0f};        // LOD 3: 超距休眠（仅累计时间，暂停重型求值）
    };
    AnimationLodConfig lod{};
    u8 current_lod_tier{0};
    f32 lod_accumulated_dt{0.0f};
    bool lod_evaluated_last_frame{true};
    std::array<math::Mat4, kMaxSkinJoints> bone_palette{};
    std::array<math::Mat4, kMaxSkinJoints> global_bone_poses{};

    AnimatorComponent() {
        bone_palette.fill(math::Mat4::identity());
        global_bone_poses.fill(math::Mat4::identity());
    }

    void crossfade_to(usize target_clip, f32 duration_sec = 0.25f);
    std::optional<math::Mat4> find_bone_pose(std::string_view bone_name) const noexcept;
    AnimationLayer* find_layer(std::string_view name) noexcept;
    const AnimationLayer* find_layer(std::string_view name) const noexcept;
    AnimationLayer& ensure_layer(std::string_view name, BoneMaskPreset preset = BoneMaskPreset::UpperBody);
    bool play_layer_clip(
        std::string_view layer_name,
        usize clip_idx,
        f32 target_weight = 1.0f,
        f32 fade_in_sec = 0.12f,
        bool is_looping = false,
        bool auto_fade_out = true);
};

// 动画距离 LOD 单帧评估结果
struct AnimationLodDecision {
    u8 tier{0};
    bool should_evaluate{true};
    bool run_spring_physics{true};
    bool run_ik{true};
    f32 eval_dt{0.0f};
};

// 根据与主相机的距离评估骨骼动画更新层级与本帧实际求值步长
AnimationLodDecision evaluate_animation_lod(
    AnimatorComponent& anim,
    f32 distance_to_camera,
    f32 dt,
    bool always_full_rate = false) noexcept;

// 根据动画时间求解骨骼蒙皮矩阵调色板（global * inverse_bind）；looping=false 时精确夹紧末帧不回绕
void evaluate_animation(
    const Skeleton& skeleton,
    const AnimationClip& clip,
    f32 time_sec,
    std::array<math::Mat4, kMaxSkinJoints>& out_palette,
    bool looping = false);

// 扩展求值接口：同时输出蒙皮调色板与模型空间全局骨骼姿态（供挂点 Socket）；looping=false 时精确夹紧末帧不回绕
void evaluate_animation_ex(
    const Skeleton& skeleton,
    const AnimationClip& clip,
    f32 time_sec,
    std::array<math::Mat4, kMaxSkinJoints>& out_palette,
    std::array<math::Mat4, kMaxSkinJoints>* out_global_poses = nullptr,
    bool looping = false);

// 双剪辑局部 TRS 交叉混合求值（lerp/slerp，weight=0 取 clip_a，weight=1 取 clip_b）
void evaluate_blended_animation(
    const Skeleton& skeleton,
    const AnimationClip& clip_a,
    f32 time_a,
    const AnimationClip& clip_b,
    f32 time_b,
    f32 blend_weight,
    std::array<math::Mat4, kMaxSkinJoints>& out_palette,
    std::array<math::Mat4, kMaxSkinJoints>* out_global_poses = nullptr,
    bool looping_a = false,
    bool looping_b = false);

// 计算 1D / 2D Blend Space 在输入坐标下的归一化权重（最多保留 4 个主权重，总和为 1）
std::vector<BlendSpaceWeight> compute_blend_space_weights(
    const SkeletonAsset& asset,
    const BlendSpace& space,
    math::Vec2 input);

// 多剪辑局部 TRS 加权混合求值（位置/缩放线性加权，旋转半球对齐四元数加权）
void evaluate_multi_blended_animation(
    const Skeleton& skeleton,
    std::span<const AnimationClip* const> clips,
    std::span<const f32> times,
    std::span<const f32> weights,
    std::array<math::Mat4, kMaxSkinJoints>& out_palette,
    std::array<math::Mat4, kMaxSkinJoints>* out_global_poses = nullptr,
    bool looping = false);

// 推进并求值指定 Blend Space（处理归一化步态相位同步、主权重事件采集与骨骼姿态输出）
void evaluate_blend_space_step(
    AnimatorComponent& anim,
    const BlendSpace& space,
    math::Vec2 input,
    f32 dt);

// 推进单个 AnimatorComponent 的动态面部 Morph Targets 与自动眨眼
void update_facial_morphs(AnimatorComponent& anim, f32 dt);

// 切换面部表情预设并启用平滑过渡（hold_sec > 0 时计时结束后自动回归 Neutral）
void set_facial_preset(
    FacialExpressionState& facial,
    FacialPreset preset,
    f32 hold_sec = 0.0f,
    f32 blend_speed = 8.0f) noexcept;

// 触发角色受击/施法材质闪光反馈
void trigger_animator_hit_flash(
    AnimatorComponent& anim,
    math::Color color = {1.0f, 0.42f, 0.32f, 1.0f},
    f32 intensity = 1.0f) noexcept;

// 返回剪辑的稳定标识（优先 source_id，空串回退 name）
std::string_view clip_stable_id(const AnimationClip& clip) noexcept;

// 为缺少 source_id 的剪辑生成唯一稳定标识
void ensure_clip_ids(std::vector<AnimationClip>& clips);

// 共享几何资源，仅复制骨架和动画数据。
std::shared_ptr<SkeletonAsset> clone_animation_asset(const std::shared_ptr<SkeletonAsset>& source);
// 仅按稳定标识 source_id 查找剪辑索引（精确优先，忽略 ASCII 大小写回退，避免与显示名称冲突）
std::optional<usize> find_clip_by_id(const SkeletonAsset& asset, std::string_view stable_id) noexcept;
// 仅按当前显示名称 name 查找剪辑索引（精确优先，忽略 ASCII 大小写回退）
std::optional<usize> find_clip_by_display_name(const SkeletonAsset& asset, std::string_view display_name) noexcept;
// 兼容查找：先按稳定 ID 查找，未命中再按显示名称查找
std::optional<usize> find_clip_index(const SkeletonAsset& asset, std::string_view name_or_id) noexcept;

// 将 deleted_clip_ids、clip_renames 与 clip_event_overrides 统一应用到 asset->clips（必要时写时拷贝）
void apply_animator_clip_overrides(AnimatorComponent& anim);

// 重命名指定剪辑显示名称并记录到 clip_renames（同步迁移旧事件键）
bool rename_animator_clip(AnimatorComponent& anim, usize clip_index, std::string_view new_name);

// 删除指定剪辑并记录到 deleted_clip_ids（至少保留一个有效剪辑）
bool delete_animator_clip(AnimatorComponent& anim, usize clip_index);

// 解析状态机状态绑定的剪辑索引（优先按 clip_id 查找，未命中时安全回退到夹紧后的 clip_index）
usize resolve_state_clip_index(const SkeletonAsset& asset, const AnimationState& state) noexcept;

// 同步主状态机及所有动画层（含层内状态机）的 clip_id 与 clip_index 引用，防止删剪辑或重载错位
void sync_animator_clip_references(AnimatorComponent& anim);

// 按时间升序排列动画事件列表（保持同时间相对顺序）
void sort_animation_events(std::vector<AnimationEvent>& events);

// 将剪辑覆写（含 clip_event_overrides）同步到 asset->clips（兼容旧调用方）
void sync_animator_clip_events(AnimatorComponent& anim);

// 采样单条骨骼通道在指定时间的局部 TRS（未包含的通道退回骨骼静息值）
math::Transform sample_channel_local_transform(
    const Joint& joint,
    const AnimationChannel& channel,
    f32 time_sec) noexcept;

// 推进单个 AnimatorComponent（处理状态机转移、混合计时、事件触发与骨骼求解）
void advance_animator(AnimatorComponent& anim, f32 dt);

// 查找适合作为 Root Motion 位移来源的根骨骼索引（优先匹配 root / hips / pelvis）
usize find_root_motion_joint(const Skeleton& skeleton) noexcept;

// 根据遮罩预设、手动包含/排除子树、逐骨权重与 _Phy 物理骨保护计算每根骨骼的混合权重 [0, 1]
std::vector<f32> resolve_bone_mask_weights(
    const Skeleton& skeleton,
    const BoneMask& mask,
    const std::unordered_map<std::string, std::string>& humanoid_overrides = {});

// 上传 / 释放 GPU 蒙皮网格（可选传入 AssetManager 自动上传子网格材质贴图）
Result<GpuSkinnedMesh> create_gpu_skinned_mesh(
    rhi::IDevice& device,
    const SkeletonAsset& asset,
    AssetManager* assets = nullptr,
    std::string_view asset_key = {});
void destroy_gpu_skinned_mesh(rhi::IDevice& device, GpuSkinnedMesh& mesh);

// 程序化三节骨骼灯塔（含 "Sway" 与 "AlertWave" 两个动作片段及关键帧事件）
SkeletonAsset make_demo_skinned_beacon();

// 快速检测 glTF/GLB 文件是否包含 skins 骨骼蒙皮定义
bool has_gltf_skin(const io::VirtualFileSystem& vfs, std::string_view virtual_path);

// 完整 glTF 2.0 骨骼动画加载器（支持最多 1024 骨骼、中间 Pivot 父节点、多材质贴图与流式动画解析）
Result<SkeletonAsset> load_gltf_skinned_asset(
    const io::VirtualFileSystem& vfs,
    std::string_view virtual_path);

// 带二进制磁盘缓存（.vxskin）的蒙皮资产加载结果
struct SkinnedLoadResult {
    SkeletonAsset asset{};
    f64 load_ms{0.0};
    usize cache_bytes{0};
    bool disk_hit{false};
};

// 将 AnimatorComponent 的弹簧物理骨链与胶囊碰撞器提交到 DebugDraw
void draw_animator_spring_debug(
    const AnimatorComponent& anim,
    const math::Mat4& world_matrix,
    DebugDraw& dbg,
    bool force_springs = false,
    bool force_colliders = false);

// 应用头发/衣物弹簧物理材质预设
void apply_spring_material_preset(SpringPhysicsConfig& cfg, SpringMaterialPreset preset) noexcept;

// 将世界空间风场、角色移动迎风惯性与水下状态注入到弹簧物理局部空间
void inject_spring_motion_and_wind(
    AnimatorComponent& anim,
    const math::Mat4& world_matrix,
    math::Vec3 world_velocity,
    bool underwater,
    f32 dt) noexcept;

// 向弹簧物理注入一次性世界空间冲击脉冲（如重落地、受击或爆风）
void add_spring_impulse(
    AnimatorComponent& anim,
    const math::Mat4& world_matrix,
    math::Vec3 world_impulse) noexcept;

// 自动统一校准多部位角色皮肤子网格（脸/颈/躯干/手臂/腿部）的色温亮度与粗糙度中位数
void calibrate_character_skin_submeshes(SkeletonAsset& asset);

// 带二进制磁盘缓存（.vxskin）的 glTF / FBX 蒙皮资产加载器（命中则跳过解析，未命中自动写入）
Result<SkinnedLoadResult> load_gltf_skinned_asset_cached(
    io::VirtualFileSystem& vfs,
    std::string_view virtual_path,
    std::string_view cache_dir);

// 只读 VFS 版本（命中 .vxskin 缓存则直接读盘，未命中仅解析不写盘）
Result<SkinnedLoadResult> load_gltf_skinned_asset_cached_readonly(
    const io::VirtualFileSystem& vfs,
    std::string_view virtual_path,
    std::string_view cache_dir);

// 从 FBX 加载角色网格、材质、骨骼、形态键及内置动作。
Result<SkeletonAsset> load_fbx_skinned_asset(const io::VirtualFileSystem& vfs, std::string_view path);

// 原生读取 FBX 动作库，忽略网格、材质和贴图。
Result<SkeletonAsset> load_fbx_animation_library(
    const io::VirtualFileSystem& vfs, std::string_view virtual_path);

// 轻量 glTF/GLB 动画库加载器（仅解析骨架与动画片段，跳过网格与贴图）
Result<SkeletonAsset> load_gltf_animation_library(
    const io::VirtualFileSystem& vfs,
    std::string_view virtual_path);

} // namespace vx::engine
