// ============================================================================
// 模块分区：vx.engine:scene（层级场景图、完整 JSON v2 序列化与 Prefab 系统）
// 功能：封装 ecs::World，提供流式 EntityBuilder、安全父子层级绑定（含环路检测）、
//       递归子树销毁、自顶向下世界矩阵传播、全内置组件 JSON 往返序列化/反序列化，
//       以及可复用预制体（.vxprefab.json）导出与实例化能力。
// 核心接口：
//   EntityBuilder（with_transform/position/rotation/scale/parent/camera/mesh/velocity/with）
//   Scene（world/spawn/set_parent/detach_parent/destroy_recursive/find_by_name）
//   Scene::find_primary_camera/update_transforms/to_json/from_json/clear
//   Scene::export_prefab/instantiate_prefab
//   resolve_audio_clip(audio, vfs, clip_asset)
// 依赖：vx.core, vx.math, vx.io, vx.ecs, vx.audio, :components, :assets, :animation, :particles
// 用法：
//   import vx.engine;
//   vx::engine::Scene scene;
//   auto root = scene.spawn("root").with_position({0, 1, 0}).entity();
//   auto prefab = scene.export_prefab(root);
//   auto inst = scene.instantiate_prefab(*prefab, &assets, &audio, &vfs);
// ============================================================================
export module vx.engine:scene;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.ecs;
import vx.audio;
import vx.ai;
import :components;
import :assets;
import :animation;
import :character;
import :particles;

export namespace vx::engine {

class Scene;

// 根据音频资产标识解析/缓存音频片段（支持 VFS .wav 与 procedural:chime/impact/sine）
audio::AudioClipHandle resolve_audio_clip(
    audio::AudioEngine& audio,
    const io::VirtualFileSystem* vfs,
    std::string_view clip_asset);

// 同步场景内全部 BoneSocketComponent 实体的位姿至目标骨骼节点
void sync_bone_sockets(Scene& scene);

// 实体流式构造器，用于以链式调用快速装配内置与自定义组件
class EntityBuilder {
public:
    EntityBuilder(Scene& scene, ecs::Entity entity) noexcept
        : scene_(&scene), entity_(entity) {}

    EntityBuilder& with_transform(const math::Transform& local);
    EntityBuilder& with_position(math::Vec3 pos);
    EntityBuilder& with_rotation(math::Quat rot);
    EntityBuilder& with_scale(math::Vec3 scale);
    EntityBuilder& with_parent(ecs::Entity parent);
    EntityBuilder& with_camera(const CameraComponent& camera);
    EntityBuilder& with_mesh(
        MeshHandle mesh,
        math::Color tint = math::Color::white(),
        bool visible = true,
        const math::Aabb& local_bounds = math::Aabb::empty());
    EntityBuilder& with_velocity(const VelocityComponent& velocity);

    template <typename T, typename... Args>
    EntityBuilder& with(Args&&... args) {
        emplace_custom<T>(std::forward<Args>(args)...);
        return *this;
    }

    ecs::Entity entity() const noexcept { return entity_; }
    operator ecs::Entity() const noexcept { return entity_; }

private:
    template <typename T, typename... Args>
    void emplace_custom(Args&&... args);

    Scene* scene_{nullptr};
    ecs::Entity entity_{ecs::Entity::invalid()};
};

// 场景容器：管理实体层级、世界变换传播、全组件 JSON 持久化与 Prefab 复用
class Scene : public NonMovable {
public:
    Scene() = default;

    ecs::World& world() noexcept { return world_; }
    const ecs::World& world() const noexcept { return world_; }

    // 创建实体并挂载 NameComponent 与 TransformComponent
    EntityBuilder spawn(
        std::string name = {},
        const math::Transform& local = math::Transform::identity());

    // 建立父子关系（自动检查存活与祖先环路）
    Status set_parent(ecs::Entity child, ecs::Entity parent);

    // 解除子实体与父实体的关联
    void detach_parent(ecs::Entity child);

    // 递归销毁实体及其全部后代节点
    bool destroy_recursive(ecs::Entity entity);

    // 按名称查找首个匹配的存活实体（未找到返回 invalid）
    ecs::Entity find_by_name(std::string_view name) const;

    // 查找标记为 primary 的主相机实体
    std::optional<ecs::Entity> find_primary_camera() const;

    // 自顶向下计算全部实体（含无 HierarchyComponent 的独立实体）的 world_matrix
    void update_transforms();
    // 先采样角色显示位置，再将同一帧的偏移传给所有子部件。
    void update_render_transforms(f32 alpha);

    // 序列化当前场景全部内置组件与层级为 JSON v2 DOM
    io::JsonValue to_json() const;

    // 清空当前场景并从 JSON DOM 重建实体与层级；按需自动恢复网格、纹理、骨骼动画与音频句柄
    Status from_json(
        const io::JsonValue& root,
        AssetManager* assets = nullptr,
        audio::AudioEngine* audio = nullptr,
        const io::VirtualFileSystem* vfs = nullptr);

    // 将指定实体及其全部后代子树导出为可复用预制体 JSON DOM
    Result<io::JsonValue> export_prefab(ecs::Entity root_entity) const;

    // 将预制体 JSON DOM 实例化进当前场景（不清空现有实体），返回新建的预制体根实体
    Result<ecs::Entity> instantiate_prefab(
        const io::JsonValue& prefab_root,
        AssetManager* assets = nullptr,
        audio::AudioEngine* audio = nullptr,
        const io::VirtualFileSystem* vfs = nullptr,
        ecs::Entity parent = ecs::Entity::invalid(),
        std::optional<math::Vec3> position_override = std::nullopt);

    void clear();

    // AI 导航网格访问与基于静态刚体的自动障碍烘焙
    ai::NavGrid& nav_grid() noexcept { return nav_grid_; }
    const ai::NavGrid& nav_grid() const noexcept { return nav_grid_; }
    void rebuild_nav_grid_from_static_bodies(f32 agent_radius = 0.35f);

private:
    bool is_ancestor(ecs::Entity candidate_ancestor, ecs::Entity node) const noexcept;
    void update_subtree(ecs::Entity entity, const math::Mat4& parent_world, bool parent_dirty,
                        math::Vec3 parent_offset);
    void collect_subtree(ecs::Entity entity, std::vector<ecs::Entity>& out) const;

    ecs::World world_{};
    ai::NavGrid nav_grid_{24, 24, 0.75f, {-9.0f, -9.0f}};
};

template <typename T, typename... Args>
void EntityBuilder::emplace_custom(Args&&... args) {
    scene_->world().emplace<T>(entity_, std::forward<Args>(args)...);
}

} // namespace vx::engine
