// ============================================================================
// 模块分区：vx.engine:animation（骨骼蒙皮动画系统）
// 功能：定义 80 字节蒙皮顶点布局、最多 64 骨骼的 Skeleton / AnimationClip
//       数据结构、线性与球面四元数关键帧插值求值器、程序化演示骨骼资产工厂，
//       以及纯 C++23 glTF 2.0 骨骼动画加载器与 AnimatorComponent ECS 组件。
// 核心接口：
//   kMaxSkinJoints (64), SkinnedVertex3D（80B）, Joint, Skeleton
//   AnimationChannel, AnimationClip, SkeletonAsset, GpuSkinnedMesh
//   AnimatorComponent, evaluate_animation(), make_demo_skinned_beacon()
//   create_gpu_skinned_mesh(), destroy_gpu_skinned_mesh(), load_gltf_skinned_asset()
// 依赖：vx.core, vx.math, vx.io, vx.rhi
// 用法：
//   import vx.engine;
//   auto asset = vx::engine::make_demo_skinned_beacon();
//   std::array<vx::math::Mat4, vx::engine::kMaxSkinJoints> palette{};
//   vx::engine::evaluate_animation(asset.skeleton, asset.clips[0], 0.5f, palette);
// ============================================================================
export module vx.engine:animation;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.rhi;

export namespace vx::engine {

inline constexpr usize kMaxSkinJoints = 64;

// GPU 骨骼蒙皮顶点布局：12 + 12 + 16 + 8 + 16 + 16 = 80 字节
struct SkinnedVertex3D {
    math::Vec3 position{math::Vec3::zero()};
    math::Vec3 normal{math::Vec3::up()};
    math::Color color{math::Color::white()};
    math::Vec2 uv{0.0f, 0.0f};
    math::Vec4 joint_indices{0.0f, 0.0f, 0.0f, 0.0f};
    math::Vec4 joint_weights{1.0f, 0.0f, 0.0f, 0.0f};
};

static_assert(std::is_trivially_copyable_v<SkinnedVertex3D> && sizeof(SkinnedVertex3D) == 80);

// 骨骼节点定义
struct Joint {
    std::string name{};
    i32 parent_index{-1};
    math::Transform rest_local{math::Transform::identity()};
    math::Mat4 inverse_bind_matrix{math::Mat4::identity()};
};

// 骨架层级容器
struct Skeleton {
    std::vector<Joint> joints{};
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
    f32 duration{1.0f};
    std::vector<AnimationChannel> channels{};
};

// 完整 CPU 蒙皮资产（网格 + 骨架 + 动画片段）
struct SkeletonAsset {
    std::vector<SkinnedVertex3D> vertices{};
    std::vector<u32> indices{};
    math::Aabb bounds{math::Aabb::empty()};
    Skeleton skeleton{};
    std::vector<AnimationClip> clips{};
};

// GPU 蒙皮网格缓冲资源
struct GpuSkinnedMesh {
    rhi::BufferHandle vertex_buffer{rhi::BufferHandle::invalid()};
    rhi::BufferHandle index_buffer{rhi::BufferHandle::invalid()};
    u32 index_count{0};
    math::Aabb bounds{math::Aabb::empty()};
};

// 骨骼动画播放器 ECS 组件
struct AnimatorComponent {
    std::shared_ptr<SkeletonAsset> asset{};
    std::string asset_path{};           // 可选资产标识（如 "procedural:demo_beacon" 或 glTF VFS 路径）
    GpuSkinnedMesh gpu_mesh{};
    usize clip_index{0};
    f32 time_sec{0.0f};
    f32 speed{1.0f};
    bool playing{true};
    bool looping{true};
    math::Color tint{math::Color::white()};
    f32 metallic{0.45f};
    f32 roughness{0.30f};
    f32 emissive_strength{0.35f};
    std::array<math::Mat4, kMaxSkinJoints> bone_palette{};

    AnimatorComponent() {
        bone_palette.fill(math::Mat4::identity());
    }
};

// 根据动画时间求解骨骼蒙皮矩阵调色板（global * inverse_bind）
void evaluate_animation(
    const Skeleton& skeleton,
    const AnimationClip& clip,
    f32 time_sec,
    std::array<math::Mat4, kMaxSkinJoints>& out_palette);

// 上传 / 释放 GPU 蒙皮网格
Result<GpuSkinnedMesh> create_gpu_skinned_mesh(rhi::IDevice& device, const SkeletonAsset& asset);
void destroy_gpu_skinned_mesh(rhi::IDevice& device, GpuSkinnedMesh& mesh);

// 程序化三节骨骼摆动灯塔（自带柔光顶点与循环摆动动画）
SkeletonAsset make_demo_skinned_beacon();

// 轻量 glTF 2.0 骨骼动画加载器（支持 skins / animations / JOINTS_0 / WEIGHTS_0）
Result<SkeletonAsset> load_gltf_skinned_asset(
    const io::VirtualFileSystem& vfs,
    std::string_view virtual_path);

} // namespace vx::engine
