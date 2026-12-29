// ============================================================================
// 模块：vx.ai（纯 C++23 寻路、转向与行为树 AI 套件）
// 功能：提供与渲染/平台解耦的通用游戏 AI 与路径规划算法库：
//       1) :nav_grid       — 2D 网格 8 方向 A* 寻路（禁切角、Bresenham 视线拉直平滑）；
//       2) :steering       — Seek/Flee/Arrive/FollowPath 经典转向行为；
//       3) :behavior_tree  — Blackboard 黑板、组合/装饰/叶子节点与 BehaviorTree 执行器。
// 依赖：vx.core, vx.math
// 用法：
//   import vx.ai;
//   vx::ai::NavGrid grid{32, 32, 1.0f};
//   auto path = grid.find_path_world({0, 0, 0}, {8, 0, 8}, true);
// ============================================================================
export module vx.ai;

export import :nav_grid;
export import :steering;
export import :behavior_tree;
