module vx.physics;

import std;
import vx.core;
import vx.math;

namespace vx::physics {

namespace {

constexpr usize kMaxCellsPerEntry = 64;

u64 pack_pair(u32 a, u32 b) noexcept {
    if (a > b) {
        std::swap(a, b);
    }
    return (static_cast<u64>(a) << 32u) | static_cast<u64>(b);
}

} // namespace

SpatialHashGrid::SpatialHashGrid(f32 cell_size) noexcept {
    set_cell_size(cell_size);
}

void SpatialHashGrid::set_cell_size(f32 cell_size) noexcept {
    cell_size_ = cell_size > 0.1f ? cell_size : 0.1f;
    inv_cell_size_ = 1.0f / cell_size_;
}

void SpatialHashGrid::clear() noexcept {
    entries_.clear();
    large_entries_.clear();
    cells_.clear();
}

SpatialHashGrid::CellCoord SpatialHashGrid::to_cell(const math::Vec3& p) const noexcept {
    return {
        static_cast<i32>(std::floor(p.x * inv_cell_size_)),
        static_cast<i32>(std::floor(p.y * inv_cell_size_)),
        static_cast<i32>(std::floor(p.z * inv_cell_size_)),
    };
}

void SpatialHashGrid::insert(u32 id, const math::Aabb& bounds) {
    if (!bounds.is_valid()) {
        return;
    }
    const usize idx = entries_.size();
    entries_.push_back({id, bounds});

    const CellCoord mn = to_cell(bounds.min);
    const CellCoord mx = to_cell(bounds.max);

    const i64 dx = static_cast<i64>(mx.x) - static_cast<i64>(mn.x) + 1;
    const i64 dy = static_cast<i64>(mx.y) - static_cast<i64>(mn.y) + 1;
    const i64 dz = static_cast<i64>(mx.z) - static_cast<i64>(mn.z) + 1;
    if (dx <= 0 || dy <= 0 || dz <= 0 || (dx * dy * dz) > static_cast<i64>(kMaxCellsPerEntry)) {
        large_entries_.push_back(idx);
        return;
    }

    for (i32 z = mn.z; z <= mx.z; ++z) {
        for (i32 y = mn.y; y <= mx.y; ++y) {
            for (i32 x = mn.x; x <= mx.x; ++x) {
                cells_[CellCoord{x, y, z}].push_back(idx);
            }
        }
    }
}

std::vector<BroadphasePair> SpatialHashGrid::compute_pairs() const {
    std::unordered_set<u64> seen;
    std::vector<BroadphasePair> pairs;

    auto try_add = [&](usize ia, usize ib) {
        if (ia == ib) {
            return;
        }
        const auto& ea = entries_[ia];
        const auto& eb = entries_[ib];
        if (!ea.bounds.intersects(eb.bounds)) {
            return;
        }
        const u32 a = std::min(ea.id, eb.id);
        const u32 b = std::max(ea.id, eb.id);
        const u64 key = pack_pair(a, b);
        if (seen.insert(key).second) {
            pairs.push_back({a, b});
        }
    };

    // 常规网格单元内配对
    for (const auto& [coord, bucket] : cells_) {
        (void)coord;
        for (usize i = 0; i < bucket.size(); ++i) {
            for (usize j = i + 1; j < bucket.size(); ++j) {
                try_add(bucket[i], bucket[j]);
            }
        }
    }

    // 超大包围盒（如巨型地面）与所有条目配对
    for (usize li : large_entries_) {
        for (usize j = 0; j < entries_.size(); ++j) {
            try_add(li, j);
        }
    }

    return pairs;
}

std::vector<u32> SpatialHashGrid::query_aabb(const math::Aabb& query) const {
    std::vector<u32> results;
    if (!query.is_valid()) {
        return results;
    }

    std::unordered_set<u32> seen;
    auto check_entry = [&](usize idx) {
        const auto& e = entries_[idx];
        if (e.bounds.intersects(query) && seen.insert(e.id).second) {
            results.push_back(e.id);
        }
    };

    for (usize li : large_entries_) {
        check_entry(li);
    }

    const CellCoord mn = to_cell(query.min);
    const CellCoord mx = to_cell(query.max);
    const i64 dx = static_cast<i64>(mx.x) - static_cast<i64>(mn.x) + 1;
    const i64 dy = static_cast<i64>(mx.y) - static_cast<i64>(mn.y) + 1;
    const i64 dz = static_cast<i64>(mx.z) - static_cast<i64>(mn.z) + 1;
    if (dx > 0 && dy > 0 && dz > 0 && (dx * dy * dz) <= 512) {
        for (i32 z = mn.z; z <= mx.z; ++z) {
            for (i32 y = mn.y; y <= mx.y; ++y) {
                for (i32 x = mn.x; x <= mx.x; ++x) {
                    if (const auto it = cells_.find(CellCoord{x, y, z}); it != cells_.end()) {
                        for (usize idx : it->second) {
                            check_entry(idx);
                        }
                    }
                }
            }
        }
    } else {
        for (usize i = 0; i < entries_.size(); ++i) {
            check_entry(i);
        }
    }

    return results;
}

} // namespace vx::physics
