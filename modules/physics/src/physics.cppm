// ============================================================================
// 模块：vx.physics（纯 C++23 轻量物理与碰撞模块）
// 功能：零第三方依赖提供 3D/2D 常用物理与碰撞能力，包含球/盒/胶囊碰撞体、
//       空间哈希宽相加速、6 组形状窄相接触检测与射线拾取、迭代顺序冲量与摩擦
//       求解器、触发器检测以及基于 vx.event::EventBus 的碰撞进入/持续/退出事件。
// 子分区：
//   :shapes      — BodyHandle、ShapeType、ColliderShape、BodyType、PhysicsMaterial、BodyState
//   :broadphase  — SpatialHashGrid 空间哈希宽相加速（支持大包围盒兜底列表）
//   :narrowphase — ContactManifold、RaycastHit、6 组形状碰撞与射线求交
//   :bvh         — TriangleMeshBvh 静态三角网格加速结构与球/胶囊精确碰撞
//   :world       — Collision*Event、PhysicsWorldConfig 与 PhysicsWorld 刚体世界
// 依赖：vx.core, vx.containers, vx.math, vx.event, vx.reflect, vx.ecs
// 用法：
//   import vx.physics;
//   vx::physics::PhysicsWorld world;
//   auto ball = world.create_body({
//       .type = vx::physics::BodyType::Dynamic,
//       .shape = vx::physics::ColliderShape::make_sphere(0.5f),
//       .position = {0.0f, 3.0f, 0.0f},
//   });
//   world.step(1.0f / 60.0f);
// ============================================================================
export module vx.physics;

export import :shapes;
export import :broadphase;
export import :narrowphase;
export import :bvh;
export import :world;
