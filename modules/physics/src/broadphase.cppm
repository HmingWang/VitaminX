// ============================================================================
// 模块分区：vx.physics:broadphase（空间哈希宽相加速）
// 功能：通过均匀三维空间哈希网格快速筛选潜在重叠的 AABB 物体对，自动将覆盖
//       过多单元格的大包围盒（如巨型地面）归入兜底列表以避免内存膨胀，并去重输出。
// 核心接口：
//   BroadphaseEntry{id, bounds}, BroadphasePair{a, b}
//   SpatialHashGrid（clear/insert/compute_pairs/query_aabb/cell_count/set_cell_size）
// 用法：
//   import vx.physics;
//   vx::physics::SpatialHashGrid grid{2.5f};
//   grid.insert(0, box_a);
//   grid.insert(1, box_b);
//   auto pairs = grid.compute_pairs();
// ============================================================================
export module vx.physics:broadphase;

import std;
import vx.core;
import vx.math;

export namespace vx::physics {

struct BroadphaseEntry {
    u32 id{0};
    math::Aabb bounds{math::Aabb::empty()};
};

struct BroadphasePair {
    u32 a{0};
    u32 b{0};

    constexpr bool operator==(const BroadphasePair&) const noexcept = default;
};

// 三维空间哈希网格宽相检测器
class SpatialHashGrid {
public:
    explicit SpatialHashGrid(f32 cell_size = 2.5f) noexcept;

    void set_cell_size(f32 cell_size) noexcept;
    f32 cell_size() const noexcept { return cell_size_; }

    void clear() noexcept;
    void insert(u32 id, const math::Aabb& bounds);

    // 计算全部 AABB 实际重叠且去重的候选对（保证 pair.a < pair.b）
    std::vector<BroadphasePair> compute_pairs() const;

    // 查询与给定 AABB 相交的全部条目 id
    std::vector<u32> query_aabb(const math::Aabb& query) const;

    usize cell_count() const noexcept { return cells_.size(); }
    usize entry_count() const noexcept { return entries_.size(); }

private:
    struct CellCoord {
        i32 x{0};
        i32 y{0};
        i32 z{0};

        constexpr bool operator==(const CellCoord&) const noexcept = default;
    };

    struct CellCoordHash {
        usize operator()(const CellCoord& c) const noexcept {
            const u64 hx = static_cast<u64>(static_cast<u32>(c.x)) * 73856093ull;
            const u64 hy = static_cast<u64>(static_cast<u32>(c.y)) * 19349663ull;
            const u64 hz = static_cast<u64>(static_cast<u32>(c.z)) * 83492791ull;
            return static_cast<usize>(hx ^ hy ^ hz);
        }
    };

    CellCoord to_cell(const math::Vec3& p) const noexcept;

    f32 cell_size_{2.5f};
    f32 inv_cell_size_{0.4f};
    std::vector<BroadphaseEntry> entries_{};
    std::vector<usize> large_entries_{};
    std::unordered_map<CellCoord, std::vector<usize>, CellCoordHash> cells_{};
};

} // namespace vx::physics
