// ============================================================================
// 模块分区：vx.ai:nav_grid（2D 网格 A* 寻路与路径平滑）
// 功能：维护可配置权重与障碍的 XZ 平面导航网格，提供 AABB 障碍自动烘焙、
//       8 方向防切角 A* 最短路径搜索、起点/终点受阻自动吸附最近可行走格，
//       以及基于 Bresenham 超覆盖视线检测的贪心字符串拉直平滑算法。
// 核心接口：
//   GridCoord{x, y}, NavPath{waypoints, empty, total_length}
//   NavGrid（resize/set_walkable/is_walkable/set_cost/cost/mark_aabb_obstacle）
//   NavGrid::has_line_of_sight/find_path_grid/find_path_world
// 依赖：vx.core, vx.math
// 用法：
//   import vx.ai;
//   vx::ai::NavGrid grid{24, 24, 0.75f, {-9.0f, -9.0f}};
//   grid.mark_aabb_obstacle(box, 0.4f);
//   auto path = grid.find_path_world({-5, 0, 4}, {5, 0, -4}, true);
// ============================================================================
export module vx.ai:nav_grid;

import std;
import vx.core;
import vx.math;

export namespace vx::ai {

// 网格整型坐标（对应世界 XZ 平面）
struct GridCoord {
    i32 x{0};
    i32 y{0};

    constexpr bool operator==(const GridCoord&) const noexcept = default;
};

// 寻路结果路径（世界坐标航点列表）
struct NavPath {
    std::vector<math::Vec3> waypoints{};

    bool empty() const noexcept { return waypoints.empty(); }
    f32 total_length() const noexcept;
};

// XZ 平面 2D 导航网格（支持 A* 与视线平滑）
class NavGrid {
public:
    NavGrid(
        u32 width = 32,
        u32 height = 32,
        f32 cell_size = 1.0f,
        math::Vec2 origin_xz = {-16.0f, -16.0f});

    void resize(u32 width, u32 height, f32 cell_size, math::Vec2 origin_xz);

    u32 width() const noexcept { return width_; }
    u32 height() const noexcept { return height_; }
    f32 cell_size() const noexcept { return cell_size_; }
    math::Vec2 origin_xz() const noexcept { return origin_xz_; }

    bool in_bounds(GridCoord c) const noexcept;
    GridCoord world_to_grid(math::Vec3 world_pos) const noexcept;
    math::Vec3 grid_to_world(GridCoord c, f32 y = 0.0f) const noexcept;

    void set_walkable(GridCoord c, bool walkable) noexcept;
    bool is_walkable(GridCoord c) const noexcept;
    void set_cost(GridCoord c, f32 move_cost) noexcept;
    f32 cost(GridCoord c) const noexcept;
    void clear_obstacles() noexcept;

    // 将世界 AABB 投影至 XZ 网格并按 padding 膨胀标记为不可通行障碍
    void mark_aabb_obstacle(const math::Aabb& box, f32 padding = 0.0f) noexcept;

    // Bresenham 超覆盖视线检测（确保斜向拉直路径不穿过障碍角点）
    bool has_line_of_sight(GridCoord a, GridCoord b) const noexcept;

    // 在网格坐标上执行 8 方向防切角 A* 搜索
    std::vector<GridCoord> find_path_grid(GridCoord start, GridCoord goal) const;

    // 在世界坐标上规划路径（smooth=true 时执行贪心视线拉直）
    NavPath find_path_world(math::Vec3 start, math::Vec3 goal, bool smooth = true) const;

private:
    usize index_of(GridCoord c) const noexcept {
        return static_cast<usize>(c.y) * static_cast<usize>(width_) + static_cast<usize>(c.x);
    }
    std::optional<GridCoord> find_nearest_walkable(GridCoord origin, i32 max_radius = 2) const noexcept;

    u32 width_{32};
    u32 height_{32};
    f32 cell_size_{1.0f};
    math::Vec2 origin_xz_{-16.0f, -16.0f};
    std::vector<u8> walkable_{};
    std::vector<f32> costs_{};
};

} // namespace vx::ai
