// ============================================================================
// 模块分区：vx.engine:scene（层级场景图与 JSON 序列化）
// 功能：封装 ecs::World，提供流式 EntityBuilder、安全父子层级绑定（含环路检测）、
//       递归子树销毁、自顶向下世界矩阵传播以及场景级 JSON 往返序列化/反序列化。
// 核心接口：
//   EntityBuilder（with_transform/position/rotation/scale/parent/camera/mesh/velocity/with）
//   Scene（world/spawn/set_parent/detach_parent/destroy_recursive/find_by_name）
//   Scene::find_primary_camera/update_transforms/to_json/from_json/clear
// 用法：
//   import vx.engine;
//   vx::engine::Scene scene;
//   auto root = scene.spawn("root").with_position({0, 1, 0}).entity();
//   auto child = scene.spawn("child").with_parent(root).with_position({2, 0, 0}).entity();
//   scene.update_transforms();
// ============================================================================
export module vx.engine:scene;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.ecs;
import :components;
import :assets;

export namespace vx::engine {

class Scene;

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

// 场景容器：管理实体层级、世界变换传播与 JSON 持久化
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

    // 序列化当前场景（实体名、局部 TRS、父子索引、相机、速度、网格渲染器、点光源、刚体）为 JSON DOM
    io::JsonValue to_json() const;

    // 清空当前场景并从 JSON DOM 重建实体与层级；传入 assets 时自动按资产标识重建网格与纹理
    Status from_json(const io::JsonValue& root, AssetManager* assets = nullptr);

    void clear();

private:
    bool is_ancestor(ecs::Entity candidate_ancestor, ecs::Entity node) const noexcept;
    void update_subtree(ecs::Entity entity, const math::Mat4& parent_world, bool parent_dirty);
    void collect_subtree(ecs::Entity entity, std::vector<ecs::Entity>& out) const;

    ecs::World world_{};
};

template <typename T, typename... Args>
void EntityBuilder::emplace_custom(Args&&... args) {
    scene_->world().emplace<T>(entity_, std::forward<Args>(args)...);
}

} // namespace vx::engine
