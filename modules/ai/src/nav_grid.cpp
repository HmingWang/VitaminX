module vx.ai;

import std;
import vx.core;
import vx.math;

namespace vx::ai {

namespace {

struct OpenNode {
    GridCoord coord{};
    f32 f_score{0.0f};

    bool operator>(const OpenNode& rhs) const noexcept {
        return f_score > rhs.f_score;
    }
};

f32 octile_heuristic(GridCoord a, GridCoord b) noexcept {
    const f32 dx = static_cast<f32>(std::abs(a.x - b.x));
    const f32 dy = static_cast<f32>(std::abs(a.y - b.y));
    const f32 min_d = std::min(dx, dy);
    const f32 max_d = std::max(dx, dy);
    constexpr f32 kDiag = 1.41421356f;
    return (kDiag - 1.0f) * min_d + max_d;
}

} // namespace

f32 NavPath::total_length() const noexcept {
    f32 sum = 0.0f;
    for (usize i = 1; i < waypoints.size(); ++i) {
        sum += math::length(waypoints[i] - waypoints[i - 1]);
    }
    return sum;
}

NavGrid::NavGrid(u32 width, u32 height, f32 cell_size, math::Vec2 origin_xz) {
    resize(width, height, cell_size, origin_xz);
}

void NavGrid::resize(u32 width, u32 height, f32 cell_size, math::Vec2 origin_xz) {
    width_ = std::max<u32>(width, 1u);
    height_ = std::max<u32>(height, 1u);
    cell_size_ = std::max(cell_size, 0.05f);
    origin_xz_ = origin_xz;
    const usize count = static_cast<usize>(width_) * static_cast<usize>(height_);
    walkable_.assign(count, 1u);
    costs_.assign(count, 1.0f);
}

bool NavGrid::in_bounds(GridCoord c) const noexcept {
    return c.x >= 0 && c.y >= 0 &&
           static_cast<u32>(c.x) < width_ && static_cast<u32>(c.y) < height_;
}

GridCoord NavGrid::world_to_grid(math::Vec3 world_pos) const noexcept {
    const i32 gx = static_cast<i32>(std::floor((world_pos.x - origin_xz_.x) / cell_size_));
    const i32 gy = static_cast<i32>(std::floor((world_pos.z - origin_xz_.y) / cell_size_));
    return {
        std::clamp(gx, 0, static_cast<i32>(width_) - 1),
        std::clamp(gy, 0, static_cast<i32>(height_) - 1),
    };
}

math::Vec3 NavGrid::grid_to_world(GridCoord c, f32 y) const noexcept {
    return {
        origin_xz_.x + (static_cast<f32>(c.x) + 0.5f) * cell_size_,
        y,
        origin_xz_.y + (static_cast<f32>(c.y) + 0.5f) * cell_size_,
    };
}

void NavGrid::set_walkable(GridCoord c, bool walkable) noexcept {
    if (in_bounds(c)) {
        walkable_[index_of(c)] = walkable ? 1u : 0u;
    }
}

bool NavGrid::is_walkable(GridCoord c) const noexcept {
    return in_bounds(c) && walkable_[index_of(c)] != 0u;
}

void NavGrid::set_cost(GridCoord c, f32 move_cost) noexcept {
    if (in_bounds(c)) {
        costs_[index_of(c)] = std::max(move_cost, 0.1f);
    }
}

f32 NavGrid::cost(GridCoord c) const noexcept {
    return in_bounds(c) ? costs_[index_of(c)] : std::numeric_limits<f32>::infinity();
}

void NavGrid::clear_obstacles() noexcept {
    std::fill(walkable_.begin(), walkable_.end(), 1u);
    std::fill(costs_.begin(), costs_.end(), 1.0f);
}

void NavGrid::mark_aabb_obstacle(const math::Aabb& box, f32 padding) noexcept {
    if (!box.is_valid()) return;
    const f32 pad = std::max(padding, 0.0f);
    const i32 min_x = std::clamp(
        static_cast<i32>(std::floor((box.min.x - pad - origin_xz_.x) / cell_size_)),
        0, static_cast<i32>(width_) - 1);
    const i32 max_x = std::clamp(
        static_cast<i32>(std::floor((box.max.x + pad - origin_xz_.x) / cell_size_)),
        0, static_cast<i32>(width_) - 1);
    const i32 min_y = std::clamp(
        static_cast<i32>(std::floor((box.min.z - pad - origin_xz_.y) / cell_size_)),
        0, static_cast<i32>(height_) - 1);
    const i32 max_y = std::clamp(
        static_cast<i32>(std::floor((box.max.z + pad - origin_xz_.y) / cell_size_)),
        0, static_cast<i32>(height_) - 1);

    for (i32 y = min_y; y <= max_y; ++y) {
        for (i32 x = min_x; x <= max_x; ++x) {
            set_walkable({x, y}, false);
        }
    }
}

bool NavGrid::has_line_of_sight(GridCoord a, GridCoord b) const noexcept {
    if (!is_walkable(a) || !is_walkable(b)) {
        return false;
    }
    i32 x = a.x;
    i32 y = a.y;
    const i32 dx = std::abs(b.x - a.x);
    const i32 dy = std::abs(b.y - a.y);
    const i32 sx = (b.x > a.x) ? 1 : ((b.x < a.x) ? -1 : 0);
    const i32 sy = (b.y > a.y) ? 1 : ((b.y < a.y) ? -1 : 0);
    i32 err = dx - dy;

    while (x != b.x || y != b.y) {
        const i32 e2 = err * 2;
        const bool step_x = (e2 > -dy);
        const bool step_y = (e2 < dx);
        if (step_x && step_y) {
            // 超覆盖检查斜角两邻格，防止拉直后擦角穿模
            if (!is_walkable({x + sx, y}) || !is_walkable({x, y + sy})) {
                return false;
            }
        }
        if (step_x) {
            err -= dy;
            x += sx;
        }
        if (step_y) {
            err += dx;
            y += sy;
        }
        if (!is_walkable({x, y})) {
            return false;
        }
    }
    return true;
}

std::optional<GridCoord> NavGrid::find_nearest_walkable(GridCoord origin, i32 max_radius) const noexcept {
    if (is_walkable(origin)) {
        return origin;
    }
    for (i32 r = 1; r <= max_radius; ++r) {
        for (i32 dy = -r; dy <= r; ++dy) {
            for (i32 dx = -r; dx <= r; ++dx) {
                if (std::abs(dx) != r && std::abs(dy) != r) continue;
                const GridCoord c{origin.x + dx, origin.y + dy};
                if (is_walkable(c)) {
                    return c;
                }
            }
        }
    }
    return std::nullopt;
}

std::vector<GridCoord> NavGrid::find_path_grid(GridCoord start, GridCoord goal) const {
    const auto s_opt = find_nearest_walkable(start, 2);
    const auto g_opt = find_nearest_walkable(goal, 2);
    if (!s_opt || !g_opt) {
        return {};
    }
    const GridCoord s = *s_opt;
    const GridCoord g = *g_opt;
    if (s == g) {
        return {s};
    }

    const usize total = static_cast<usize>(width_) * static_cast<usize>(height_);
    constexpr f32 kInf = std::numeric_limits<f32>::infinity();
    std::vector<f32> g_score(total, kInf);
    std::vector<i32> came_from(total, -1);
    std::vector<u8> closed(total, 0u);

    std::priority_queue<OpenNode, std::vector<OpenNode>, std::greater<OpenNode>> open;
    const usize s_idx = index_of(s);
    const usize g_idx = index_of(g);
    g_score[s_idx] = 0.0f;
    open.push({s, octile_heuristic(s, g)});

    static constexpr std::array<std::pair<i32, i32>, 8> kDirs = {{
        {1, 0}, {-1, 0}, {0, 1}, {0, -1},
        {1, 1}, {1, -1}, {-1, 1}, {-1, -1},
    }};
    constexpr f32 kDiag = 1.41421356f;

    while (!open.empty()) {
        const OpenNode cur = open.top();
        open.pop();
        const usize ci = index_of(cur.coord);
        if (closed[ci] != 0u) {
            continue;
        }
        closed[ci] = 1u;

        if (ci == g_idx) {
            std::vector<GridCoord> path;
            i32 trace = static_cast<i32>(g_idx);
            while (trace >= 0) {
                const i32 ty = trace / static_cast<i32>(width_);
                const i32 tx = trace % static_cast<i32>(width_);
                path.push_back({tx, ty});
                trace = came_from[static_cast<usize>(trace)];
            }
            std::reverse(path.begin(), path.end());
            return path;
        }

        for (const auto& [dx, dy] : kDirs) {
            const GridCoord nb{cur.coord.x + dx, cur.coord.y + dy};
            if (!is_walkable(nb)) {
                continue;
            }
            // 严禁斜向切角穿过障碍物
            if (dx != 0 && dy != 0) {
                if (!is_walkable({cur.coord.x + dx, cur.coord.y}) ||
                    !is_walkable({cur.coord.x, cur.coord.y + dy})) {
                    continue;
                }
            }
            const usize ni = index_of(nb);
            if (closed[ni] != 0u) {
                continue;
            }
            const f32 step_dist = (dx != 0 && dy != 0) ? kDiag : 1.0f;
            const f32 tentative_g = g_score[ci] + step_dist * costs_[ni];
            if (tentative_g < g_score[ni]) {
                came_from[ni] = static_cast<i32>(ci);
                g_score[ni] = tentative_g;
                open.push({nb, tentative_g + octile_heuristic(nb, g)});
            }
        }
    }

    return {};
}

NavPath NavGrid::find_path_world(math::Vec3 start, math::Vec3 goal, bool smooth) const {
    NavPath out{};
    const auto grid_path = find_path_grid(world_to_grid(start), world_to_grid(goal));
    if (grid_path.empty()) {
        return out;
    }

    if (!smooth || grid_path.size() <= 2) {
        out.waypoints.reserve(grid_path.size());
        for (const GridCoord c : grid_path) {
            out.waypoints.push_back(grid_to_world(c, start.y));
        }
        return out;
    }

    // 贪心视线字符串拉直（string pulling）
    usize anchor = 0;
    out.waypoints.push_back(grid_to_world(grid_path[0], start.y));
    while (anchor + 1 < grid_path.size()) {
        usize furthest = anchor + 1;
        for (usize probe = grid_path.size() - 1; probe > anchor + 1; --probe) {
            if (has_line_of_sight(grid_path[anchor], grid_path[probe])) {
                furthest = probe;
                break;
            }
        }
        out.waypoints.push_back(grid_to_world(grid_path[furthest], start.y));
        anchor = furthest;
    }
    return out;
}

} // namespace vx::ai
