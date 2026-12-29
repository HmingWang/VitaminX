// ============================================================================
// 模块分区：vx.ai:steering（经典转向行为控制器）
// 功能：提供与物理/ECS 解耦的 3D/XZ 平面 Steering 转向计算函数，支持 Seek、
//       Flee、Arrive 减速停靠以及 FollowPath 路径航点跟随与循环巡逻。
// 核心接口：
//   SteeringOutput{linear_velocity, desired_yaw_rad, arrived}
//   steer_seek(), steer_flee(), steer_arrive(), steer_follow_path()
// 依赖：vx.core, vx.math
// 用法：
//   import vx.ai;
//   auto st = vx::ai::steer_arrive(pos, target, 4.0f, 0.25f, 2.0f);
// ============================================================================
export module vx.ai:steering;

import std;
import vx.core;
import vx.math;

export namespace vx::ai {

// 转向行为输出
struct SteeringOutput {
    math::Vec3 linear_velocity{math::Vec3::zero()};
    f32 desired_yaw_rad{0.0f};
    bool arrived{false};
};

// 全速朝向目标移动
SteeringOutput steer_seek(math::Vec3 pos, math::Vec3 target, f32 max_speed) noexcept;

// 远离威胁目标移动
SteeringOutput steer_flee(math::Vec3 pos, math::Vec3 threat, f32 max_speed) noexcept;

// 接近目标时平滑减速并停靠
SteeringOutput steer_arrive(
    math::Vec3 pos,
    math::Vec3 target,
    f32 max_speed,
    f32 arrival_radius = 0.25f,
    f32 slow_radius = 1.5f) noexcept;

// 沿着航点序列前进并自动更新 current_index（支持循环巡逻）
SteeringOutput steer_follow_path(
    math::Vec3 pos,
    std::span<const math::Vec3> waypoints,
    usize& current_index,
    f32 max_speed,
    f32 waypoint_radius = 0.45f,
    f32 slow_radius = 1.2f,
    bool looping = false) noexcept;

} // namespace vx::ai
