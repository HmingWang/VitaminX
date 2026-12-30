// ============================================================================
// 模块分区：vx.physics:world（物理世界、刚体求解器与碰撞事件）
// 功能：整合空间哈希宽相、窄相检测、半隐式欧拉积分、迭代顺序冲量（含弹性恢复
//       与库仑摩擦）及 Baumgarte 位置修正，提供触发器/碰撞事件派发与射线/AABB 查询。
// 核心接口：
//   CollisionEvent, CollisionEnterEvent, CollisionExitEvent
//   PhysicsWorldConfig, PhysicsStepStats
//   PhysicsWorld（create_body/destroy_body/get_body/apply_force/apply_impulse）
//   PhysicsWorld::step/raycast/overlap_aabb/body_count/clear/set_gravity/config
// 用法：
//   import vx.physics;
//   vx::physics::PhysicsWorld world;
//   vx::event::EventBus bus;
//   world.step(1.0f / 60.0f, &bus);
//   auto hit = world.raycast({{0, 5, 0}, {0, -1, 0}}, 20.0f);
// ============================================================================
export module vx.physics:world;

import std;
import vx.core;
import vx.containers;
import vx.math;
import vx.event;
import vx.ecs;
import :shapes;
import :broadphase;
import :narrowphase;
import :bvh;

export namespace vx::physics {

// 碰撞持续事件
struct CollisionEvent {
    BodyHandle body_a{BodyHandle::invalid()};
    BodyHandle body_b{BodyHandle::invalid()};
    ecs::Entity entity_a{ecs::Entity::invalid()};
    ecs::Entity entity_b{ecs::Entity::invalid()};
    ContactManifold contact{};
    bool is_trigger{false};
};

// 碰撞首次进入事件
struct CollisionEnterEvent {
    BodyHandle body_a{BodyHandle::invalid()};
    BodyHandle body_b{BodyHandle::invalid()};
    ecs::Entity entity_a{ecs::Entity::invalid()};
    ecs::Entity entity_b{ecs::Entity::invalid()};
    ContactManifold contact{};
    bool is_trigger{false};
};

// 碰撞分离退出事件
struct CollisionExitEvent {
    BodyHandle body_a{BodyHandle::invalid()};
    BodyHandle body_b{BodyHandle::invalid()};
    ecs::Entity entity_a{ecs::Entity::invalid()};
    ecs::Entity entity_b{ecs::Entity::invalid()};
    bool is_trigger{false};
};

// 物理世界配置
struct PhysicsWorldConfig {
    math::Vec3 gravity{0.0f, -9.81f, 0.0f};
    f32 broadphase_cell_size{2.5f};
    u32 solver_iterations{6};
    f32 position_correction_percent{0.8f};
    f32 position_slop{0.005f};
};

// 单步物理统计信息
struct PhysicsStepStats {
    u32 body_count{0};
    u32 broadphase_pairs{0};
    u32 active_contacts{0};
    u32 trigger_overlaps{0};
};

// 物理世界容器
class PhysicsWorld : public NonMovable {
public:
    explicit PhysicsWorld(const PhysicsWorldConfig& config = {});

    BodyHandle create_body(const BodyState& initial_state);
    bool destroy_body(BodyHandle handle);
    BodyState* get_body(BodyHandle handle) noexcept;
    const BodyState* get_body(BodyHandle handle) const noexcept;

    void apply_force(BodyHandle handle, const math::Vec3& force) noexcept;
    void apply_impulse(BodyHandle handle, const math::Vec3& impulse) noexcept;

    // 推进一个固定时间步长，并在提供 EventBus 时派发碰撞/触发器事件
    PhysicsStepStats step(f32 dt, event::EventBus* events = nullptr);

    // 空间查询
    std::optional<RaycastHit> raycast(
        const math::Ray& ray,
        f32 max_distance = 100.0f,
        u32 layer_mask = 0xFFFFFFFFu,
        bool include_triggers = false) const;

    // 返回射线命中的全部刚体（按命中距离升序排序）
    std::vector<RaycastHit> raycast_all(
        const math::Ray& ray,
        f32 max_distance = 100.0f,
        u32 layer_mask = 0xFFFFFFFFu,
        bool include_triggers = false) const;

    // 球体窄相重叠检测
    std::vector<BodyHandle> overlap_sphere(
        const math::Vec3& center,
        f32 radius,
        u32 layer_mask = 0xFFFFFFFFu,
        bool include_triggers = true) const;

    std::vector<BodyHandle> overlap_aabb(
        const math::Aabb& query,
        u32 layer_mask = 0xFFFFFFFFu) const;

    // 胶囊体角色控制器移动结果
    struct CharacterMoveResult {
        math::Vec3 position{math::Vec3::zero()};
        math::Vec3 velocity{math::Vec3::zero()};
        bool grounded{false};
        math::Vec3 ground_normal{math::Vec3::up()};
        u32 collision_count{0};
    };

    // 基于 Y 轴胶囊体的角色碰撞滑动、贴地检测与可选自动上台阶（忽略触发器及可选 ignore_entity 自身刚体）
    CharacterMoveResult move_capsule_character(
        const math::Vec3& position,
        const math::Vec3& velocity,
        const math::Vec3& desired_horizontal_vel,
        f32 radius,
        f32 half_height,
        f32 dt,
        u32 solid_layer_mask = 0xFFFFFFFFu,
        f32 max_slope_cos = 0.65f,
        ecs::Entity ignore_entity = ecs::Entity::invalid(),
        f32 gravity_scale = 1.0f,
        f32 step_height = 0.0f) const;

    // 3D 无重力胶囊体自由移动碰撞滑动（供游泳潜水与自由飞行使用）
    CharacterMoveResult move_capsule_free_3d(
        const math::Vec3& position,
        const math::Vec3& desired_velocity,
        f32 radius,
        f32 half_height,
        f32 dt,
        u32 solid_layer_mask = 0xFFFFFFFFu,
        ecs::Entity ignore_entity = ecs::Entity::invalid(),
        std::optional<f32> swim_floor_cos = std::nullopt) const;

    // 静态三角网格 BVH 碰撞体管理（地形块、建筑、洞穴、浮空岛）
    MeshColliderHandle add_static_mesh(
        std::shared_ptr<const TriangleMeshBvh> bvh,
        const math::Mat4& world_matrix = math::Mat4::identity(),
        u32 layer_mask = 0xFFFFFFFFu,
        ecs::Entity user_entity = ecs::Entity::invalid());
    bool remove_static_mesh(MeshColliderHandle handle);
    bool update_static_mesh(
        MeshColliderHandle handle,
        const math::Mat4& world_matrix,
        u32 layer_mask = 0xFFFFFFFFu);
    bool has_static_mesh(MeshColliderHandle handle) const noexcept {
        return static_meshes_.get(handle) != nullptr;
    }
    usize static_mesh_count() const noexcept { return static_meshes_.size(); }

    usize body_count() const noexcept { return bodies_.size(); }
    void clear() noexcept;

    void set_gravity(const math::Vec3& g) noexcept { config_.gravity = g; }
    const PhysicsWorldConfig& config() const noexcept { return config_; }

    // 内部遍历全部存活刚体与静态网格碰撞体（供引擎 ECS 同步系统清理孤儿句柄）
    template <typename Fn>
    void for_each_body(Fn&& fn) {
        bodies_.for_each(std::forward<Fn>(fn));
    }

    template <typename Fn>
    void for_each_static_mesh(Fn&& fn) {
        static_meshes_.for_each(std::forward<Fn>(fn));
    }

private:
    struct PairKey {
        u64 a{0};
        u64 b{0};
        bool operator==(const PairKey&) const noexcept = default;
    };

    struct PairKeyHash {
        usize operator()(const PairKey& k) const noexcept {
            return static_cast<usize>(k.a ^ (k.b * 0x9E3779B97F4A7C15ull + 0x9E3779B9u + (k.a << 6u) + (k.a >> 2u)));
        }
    };

    struct ActivePairInfo {
        ecs::Entity entity_a{ecs::Entity::invalid()};
        ecs::Entity entity_b{ecs::Entity::invalid()};
        bool is_trigger{false};
    };

    struct ContactRecord {
        BodyHandle a{BodyHandle::invalid()};
        BodyHandle b{BodyHandle::invalid()};
        ContactManifold manifold{};
    };

    struct StaticMeshColliderState {
        std::shared_ptr<const TriangleMeshBvh> bvh{};
        math::Mat4 world_matrix{math::Mat4::identity()};
        math::Mat4 inv_world_matrix{math::Mat4::identity()};
        math::Aabb world_aabb{math::Aabb::empty()};
        u32 layer_mask{0xFFFFFFFFu};
        ecs::Entity user_entity{ecs::Entity::invalid()};
    };

    PhysicsWorldConfig config_{};
    SlotMap<BodyState, BodyHandleTag> bodies_{};
    SlotMap<StaticMeshColliderState, MeshColliderTag> static_meshes_{};
    SpatialHashGrid broadphase_{};
    std::unordered_map<PairKey, ActivePairInfo, PairKeyHash> previous_pairs_{};
};

} // namespace vx::physics
