// ============================================================================
// 模块分区：vx.engine:components（引擎内置组件与资产句柄）
// 功能：定义网格/着色器强类型资产句柄与引擎常用 ECS 组件（名称、局部/世界变换、
//       父子层级、透视/正交相机、网格渲染器、线/角速度与局部包围盒），并提供
//       面向 vx.reflect 的一键反射注册函数。
// 核心接口：
//   MeshAssetTag/MeshHandle, TextureAssetTag/TextureAssetHandle, ShaderAssetTag/ShaderAssetHandle
//   NameComponent, TransformComponent, HierarchyComponent
//   ProjectionType, CameraComponent, SurfaceShadingModel, classify_character_shading_model()
//   MaterialParams, MeshRendererComponent
//   PointLightComponent, RigidBodyComponent, AudioListenerComponent, AudioSourceComponent
//   VelocityComponent, BoundsComponent
//   register_builtin_components(registry)
// 用法：
//   import vx.engine;
//   vx::engine::register_builtin_components();
//   vx::engine::CameraComponent cam{.fov_y_deg = 60.0f, .near_plane = 0.1f, .far_plane = 200.0f};
//   auto proj = cam.projection_matrix(16.0f / 9.0f, true);
// ============================================================================
export module vx.engine:components;

import std;
import vx.core;
import vx.math;
import vx.reflect;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.ai;

export namespace vx::engine {

// 引擎级强类型资产句柄标签
struct MeshAssetTag {};
struct TextureAssetTag {};
struct ShaderAssetTag {};

using MeshHandle = Handle<MeshAssetTag>;
using TextureAssetHandle = Handle<TextureAssetTag>;
using ShaderAssetHandle = Handle<ShaderAssetTag>;

// 实体名称组件
struct NameComponent {
    std::string name{};
};

// 空间变换组件：保存局部 TRS 与层级传播后生成的世界矩阵
struct TransformComponent {
    math::Transform local{math::Transform::identity()};
    math::Mat4 world_matrix{math::Mat4::identity()};
    bool dirty{true};
    // 模型和相机共享显示偏移，物理与存档仍用真实变换。
    f32 render_offset_y{0.0f};
    math::Vec2 render_offset_xz{};

    // 祖先的显示偏移已经是世界空间位移，不能再乘模型的单位缩放。
    math::Vec3 inherited_render_offset{};

    math::Vec3 render_offset() const noexcept {
        return inherited_render_offset + math::Vec3{render_offset_xz.x, render_offset_y, render_offset_xz.y};
    }

    math::Mat4 render_matrix() const noexcept {
        auto model = world_matrix;
        const auto delta = render_offset();
        model.cols[3].x += delta.x;
        model.cols[3].y += delta.y;
        model.cols[3].z += delta.z;
        return model;
    }

    void set_position(math::Vec3 pos) noexcept {
        local.position = pos;
        dirty = true;
    }

    void set_rotation(math::Quat rot) noexcept {
        local.rotation = rot;
        dirty = true;
    }

    void set_scale(math::Vec3 s) noexcept {
        local.scale = s;
        dirty = true;
    }

    void mark_dirty() noexcept { dirty = true; }
};

// 场景父子层级组件
struct HierarchyComponent {
    ecs::Entity parent{ecs::Entity::invalid()};
    std::vector<ecs::Entity> children{};
};

// 相机投影模式
enum class ProjectionType : u8 {
    Perspective = 0,
    Orthographic,
};

// 相机组件（右手 Y-up，Vulkan [0, 1] 深度范围）
struct CameraComponent {
    ProjectionType projection{ProjectionType::Perspective};
    f32 fov_y_deg{60.0f};
    f32 ortho_size{5.0f};
    f32 near_plane{0.1f};
    f32 far_plane{200.0f};
    bool flip_y_for_vulkan{true};
    bool primary{true};

    // 生成投影矩阵；apply_vulkan_y_flip 为 true 且开启 flip_y_for_vulkan 时翻转裁剪空间 Y 轴
    math::Mat4 projection_matrix(f32 aspect, bool apply_vulkan_y_flip = false) const noexcept;

    // 由相机世界变换矩阵求观察矩阵（奇异矩阵时回退单位阵）
    static math::Mat4 view_matrix(const math::Mat4& world_matrix) noexcept;
};

// 表面着色模型（区分常规 PBR 与角色皮肤 SSS、各向异性头发、双层角膜眼球、丝绒布料）
enum class SurfaceShadingModel : u8 {
    Standard = 0,
    Skin = 1,
    Hair = 2,
    Eye = 3,
    Cloth = 4,
};

// 根据材质名称与金属度因子智能识别角色表面着色模型
SurfaceShadingModel classify_character_shading_model(
    std::string_view material_name,
    f32 metallic_factor = 0.0f) noexcept;

// PBR 金属度-粗糙度材质参数
struct MaterialParams {
    math::Color base_color{math::Color::white()};
    f32 metallic{0.0f};
    f32 roughness{0.5f};
    f32 ao{1.0f};
    f32 emissive_strength{0.0f};
    SurfaceShadingModel shading_model{SurfaceShadingModel::Standard};
    std::optional<f32> terrain_sea_level{}; // 流式地形启用世界空间材质时的海平面
};

// 网格渲染组件
struct MeshRendererComponent {
    MeshHandle mesh{MeshHandle::invalid()};
    TextureAssetHandle texture{TextureAssetHandle::invalid()};
    TextureAssetHandle normal_texture{TextureAssetHandle::invalid()};
    TextureAssetHandle mr_texture{TextureAssetHandle::invalid()};
    TextureAssetHandle emissive_texture{TextureAssetHandle::invalid()};
    std::string mesh_asset{};           // 可选资产标识（如 "primitive:cube" 或 VFS 路径）
    std::string texture_asset{};        // 可选反照率纹理标识
    std::string normal_texture_asset{}; // 可选切线空间法线贴图标识
    f32 normal_scale{1.0f};
    math::Color tint{math::Color::white()};
    bool visible{true};
    MaterialParams material{};
};

// 点光源组件（前向 PBR 最多同时启用 4 盏）
struct PointLightComponent {
    math::Color color{math::Color::white()};
    f32 intensity{2.5f};
    f32 range{12.0f};
    bool enabled{true};
};

// 物理刚体组件（由 Application 在 FixedUpdate 阶段自动与 PhysicsWorld 双向同步）
struct RigidBodyComponent {
    physics::BodyType body_type{physics::BodyType::Dynamic};
    physics::ColliderShape shape{physics::ColliderShape::make_sphere(0.5f)};
    physics::PhysicsMaterial material{};
    f32 mass{1.0f};
    f32 linear_damping{0.02f};
    f32 gravity_scale{1.0f};
    u32 layer_mask{0xFFFFFFFFu};
    bool is_trigger{false};
    physics::BodyHandle handle{physics::BodyHandle::invalid()};
};

// 3D 音频听者组件（优先使用主听者同步世界位姿，未挂载时回退至主相机）
struct AudioListenerComponent {
    bool primary{true};
};

// 3D/2D 音频源组件（由 Application 在 PostUpdate 阶段自动同步空间位置与音量）
struct AudioSourceComponent {
    audio::AudioClipHandle clip{audio::AudioClipHandle::invalid()};
    std::string clip_asset{};           // 可选音频资产标识（VFS .wav 路径或 "procedural:chime"/"impact"/"sine"）
    audio::AudioBus bus{audio::AudioBus::Sfx};
    f32 volume{1.0f};
    f32 pitch{1.0f};
    bool looping{false};
    bool spatial{true};
    bool play_on_start{false};
    f32 min_distance{1.0f};
    f32 max_distance{25.0f};
    bool started{false};
    audio::VoiceHandle active_voice{audio::VoiceHandle::invalid()};
};

// 刚体运动学速度组件（供内置 FixedUpdate 积分系统使用）
struct VelocityComponent {
    math::Vec3 linear{math::Vec3::zero()};
    math::Vec3 angular_euler{math::Vec3::zero()};
};

// Lua 5.4 脚本组件（支持 VFS 内容哈希自动热重载）
struct ScriptComponent {
    std::string script_path{};
    bool enabled{true};
    u64 loaded_hash{0};
};

// 骨骼挂点组件（将实体吸附到目标骨骼动画实体的指定骨骼节点上）
struct BoneSocketComponent {
    ecs::Entity target_entity{ecs::Entity::invalid()};
    std::string target_name{};
    std::string bone_name{"Crown"};
    math::Vec3 local_offset{0.0f, 0.72f, 0.0f};
    math::Vec3 local_euler_deg{math::Vec3::zero()};
    bool enabled{true};
    bool follow_rotation{true};
    i32 weapon_set{0}; // 0 常显，1 双刀，2 巨剑
};

// AI 寻路代理组件（依托 Scene::nav_grid() 自动执行 A* 路径规划与航点跟随）
struct NavAgentComponent {
    bool enabled{true};
    f32 move_speed{2.4f};
    f32 arrival_radius{0.45f};
    bool loop_patrol{false};
    math::Vec3 target_position{math::Vec3::zero()};
    math::Vec3 start_position{math::Vec3::zero()};
    bool has_start_saved{false};
    bool repath_requested{true};
    usize current_waypoint{0};
    ai::NavPath path{};
};

// 局部空间包围盒组件（用于视锥剔除与空间查询）
struct BoundsComponent {
    math::Aabb local_bounds{math::Aabb::empty()};
};

// 静态三角网格 BVH 碰撞体组件（用于地形块、建筑 WMO、洞穴通道与浮空岛）
struct MeshColliderComponent {
    bool enabled{true};
    u32 layer_mask{0xFFFFFFFFu};
    std::string mesh_asset{};
    std::shared_ptr<const physics::TriangleMeshBvh> bvh{};
    physics::MeshColliderHandle handle{physics::MeshColliderHandle::invalid()};
    bool dirty{true};
};

// 水体体积组件（海洋、湖泊、地下暗河）
struct WaterVolumeComponent {
    bool enabled{true};
    bool is_ocean{false};
    math::Vec3 half_extents{80.0f, 12.0f, 80.0f};
    f32 surface_y{0.0f};
    f32 floor_y{-16.0f};
    f32 buoyancy{1.0f};
    f32 wave_amplitude{0.18f};
    f32 wave_speed{1.4f};
    math::Color shallow_color{0.10f, 0.56f, 0.68f, 0.62f};
    math::Color deep_color{0.03f, 0.18f, 0.34f, 0.86f};
    std::string zone_name{"无尽之海"};

    constexpr bool contains_xz(math::Vec3 center_world, f32 x, f32 z) const noexcept {
        return x >= center_world.x - half_extents.x && x <= center_world.x + half_extents.x &&
               z >= center_world.z - half_extents.z && z <= center_world.z + half_extents.z;
    }
};

// 无缝环境区域体积组件（野外、洞穴、建筑室内、深海、高空平滑光照渐变）
struct ZoneVolumeComponent {
    bool enabled{true};
    std::string zone_name{"艾尔文林地"};
    i32 priority{0};
    math::Vec3 half_extents{24.0f, 12.0f, 24.0f};
    f32 blend_distance{4.0f};
    bool is_indoor{false};
    bool is_cave{false};
    bool is_underwater{false};
    bool is_high_altitude{false};
    math::Color sky_zenith{0.08f, 0.22f, 0.50f, 1.0f};
    math::Color sky_horizon{0.50f, 0.66f, 0.86f, 1.0f};
    math::Color sky_ground{0.08f, 0.09f, 0.12f, 1.0f};
    math::Color dir_light_color{1.0f, 0.96f, 0.90f, 1.0f};
    f32 dir_light_intensity{2.4f};
    f32 ambient_strength{0.16f};
    f32 env_intensity{0.75f};
    f32 exposure{1.05f};
    math::Color screen_tint{0.0f, 0.0f, 0.0f, 0.0f};
};

// 将引擎内置组件及其核心属性注册到反射注册表
void register_builtin_components(reflect::TypeRegistry& registry = reflect::TypeRegistry::global());

} // namespace vx::engine
