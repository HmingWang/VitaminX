module vx.physics;

import std;
import vx.core;
import vx.math;

namespace vx::physics {

namespace {

// 射线与 AABB 相交测试（返回进入距离 t_min，支持起点在包围盒内部）
bool ray_aabb_hit(
    const math::Ray& ray,
    const math::Aabb& box,
    f32 max_distance,
    f32& out_t_near) noexcept {
    if (!box.is_valid()) {
        return false;
    }
    f32 t_min = 0.0f;
    f32 t_max = max_distance;
    for (usize i = 0; i < 3; ++i) {
        const f32 orig = ray.origin[i];
        const f32 dir = ray.direction[i];
        if (std::abs(dir) <= 1e-8f) {
            if (orig < box.min[i] || orig > box.max[i]) {
                return false;
            }
        } else {
            const f32 inv_d = 1.0f / dir;
            f32 t1 = (box.min[i] - orig) * inv_d;
            f32 t2 = (box.max[i] - orig) * inv_d;
            if (t1 > t2) {
                std::swap(t1, t2);
            }
            t_min = std::max(t_min, t1);
            t_max = std::min(t_max, t2);
            if (t_min > t_max) {
                return false;
            }
        }
    }
    out_t_near = t_min;
    return t_min <= max_distance;
}

// 双面 Möller–Trumbore 射线与三角形求交
bool ray_triangle_double_sided(
    const math::Ray& ray,
    const Triangle& tri,
    f32 max_distance,
    f32& out_t) noexcept {
    const math::Vec3 e1 = tri.b - tri.a;
    const math::Vec3 e2 = tri.c - tri.a;
    const math::Vec3 h = math::cross(ray.direction, e2);
    const f32 det = math::dot(e1, h);
    if (std::abs(det) <= 1e-8f) {
        return false;
    }
    const f32 inv_det = 1.0f / det;
    const math::Vec3 s = ray.origin - tri.a;
    const f32 u = inv_det * math::dot(s, h);
    if (u < -1e-6f || u > 1.0f + 1e-6f) {
        return false;
    }
    const math::Vec3 q = math::cross(s, e1);
    const f32 v = inv_det * math::dot(ray.direction, q);
    if (v < -1e-6f || (u + v) > 1.0f + 1e-6f) {
        return false;
    }
    const f32 t = inv_det * math::dot(e2, q);
    if (t >= 0.0f && t <= max_distance) {
        out_t = t;
        return true;
    }
    return false;
}

void closest_points_segments_bvh(
    const math::Vec3& p1, const math::Vec3& q1,
    const math::Vec3& p2, const math::Vec3& q2,
    math::Vec3& out_c1, math::Vec3& out_c2) noexcept {
    const math::Vec3 d1 = q1 - p1;
    const math::Vec3 d2 = q2 - p2;
    const math::Vec3 r = p1 - p2;
    const f32 a = math::dot(d1, d1);
    const f32 e = math::dot(d2, d2);
    const f32 f = math::dot(d2, r);

    f32 s = 0.0f;
    f32 t = 0.0f;
    if (a <= 1e-8f && e <= 1e-8f) {
        out_c1 = p1;
        out_c2 = p2;
        return;
    }
    if (a <= 1e-8f) {
        t = math::saturate(f / e);
    } else {
        const f32 c = math::dot(d1, r);
        if (e <= 1e-8f) {
            s = math::saturate(-c / a);
        } else {
            const f32 b = math::dot(d1, d2);
            const f32 denom = a * e - b * b;
            if (denom > 1e-8f) {
                s = math::saturate((b * f - c * e) / denom);
            }
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = math::saturate(-c / a);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = math::saturate((b - c) / a);
            }
        }
    }
    out_c1 = p1 + d1 * s;
    out_c2 = p2 + d2 * t;
}

} // namespace

math::Vec3 closest_point_on_triangle(
    const math::Vec3& p,
    const math::Vec3& a,
    const math::Vec3& b,
    const math::Vec3& c) noexcept {
    // Ericson《Real-Time Collision Detection》第 5.1.5 节
    const math::Vec3 ab = b - a;
    const math::Vec3 ac = c - a;
    const math::Vec3 ap = p - a;
    const f32 d1 = math::dot(ab, ap);
    const f32 d2 = math::dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) {
        return a;
    }

    const math::Vec3 bp = p - b;
    const f32 d3 = math::dot(ab, bp);
    const f32 d4 = math::dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) {
        return b;
    }

    const f32 vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        const f32 v = d1 / (d1 - d3);
        return a + ab * v;
    }

    const math::Vec3 cp = p - c;
    const f32 d5 = math::dot(ab, cp);
    const f32 d6 = math::dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) {
        return c;
    }

    const f32 vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        const f32 w = d2 / (d2 - d6);
        return a + ac * w;
    }

    const f32 va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        const f32 w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return b + (c - b) * w;
    }

    const f32 sum = va + vb + vc;
    if (std::abs(sum) <= 1e-10f) {
        return a;
    }
    const f32 denom = 1.0f / sum;
    const f32 v = vb * denom;
    const f32 w = vc * denom;
    return a + ab * v + ac * w;
}

std::optional<MeshContact> collide_sphere_triangle(
    const math::Vec3& center,
    f32 radius,
    const math::Vec3& a,
    const math::Vec3& b,
    const math::Vec3& c) noexcept {
    const math::Vec3 tri_n = math::normalize_safe(math::cross(b - a, c - a), math::Vec3::up());
    const math::Vec3 q = closest_point_on_triangle(center, a, b, c);
    const math::Vec3 diff = center - q;
    const f32 dist_sq = math::length_sq(diff);
    if (dist_sq >= radius * radius) {
        return std::nullopt;
    }
    const f32 dist = std::sqrt(dist_sq);
    math::Vec3 normal = tri_n;
    if (dist > 1e-5f) {
        normal = diff / dist;
    }
    return MeshContact{
        .normal = normal,
        .penetration = radius - dist,
        .point = q,
        .triangle_index = 0,
    };
}

std::optional<MeshContact> collide_capsule_triangle(
    const math::Vec3& seg_a,
    const math::Vec3& seg_b,
    f32 radius,
    const math::Vec3& a,
    const math::Vec3& b,
    const math::Vec3& c) noexcept {
    const math::Vec3 tri_cross = math::cross(b - a, c - a);
    const f32 tri_area_sq = math::length_sq(tri_cross);
    if (tri_area_sq <= 1e-12f) {
        return std::nullopt;
    }
    const math::Vec3 tri_n = tri_cross * (1.0f / std::sqrt(tri_area_sq));

    math::Vec3 best_seg = seg_a;
    math::Vec3 best_tri = closest_point_on_triangle(seg_a, a, b, c);
    f32 best_dist_sq = math::distance_sq(best_seg, best_tri);

    auto consider_pair = [&](const math::Vec3& sp, const math::Vec3& tp) noexcept {
        const f32 d2 = math::distance_sq(sp, tp);
        if (d2 < best_dist_sq) {
            best_dist_sq = d2;
            best_seg = sp;
            best_tri = tp;
        }
    };

    // 1. 胶囊端点 B 到三角形
    consider_pair(seg_b, closest_point_on_triangle(seg_b, a, b, c));

    // 2. 胶囊中心线段到三角形三条边
    math::Vec3 c1{}, c2{};
    closest_points_segments_bvh(seg_a, seg_b, a, b, c1, c2);
    consider_pair(c1, c2);
    closest_points_segments_bvh(seg_a, seg_b, b, c, c1, c2);
    consider_pair(c1, c2);
    closest_points_segments_bvh(seg_a, seg_b, c, a, c1, c2);
    consider_pair(c1, c2);

    // 3. 检查胶囊中心线段是否直接穿过三角形面片（避免高速穿过薄地板/薄墙）
    const math::Vec3 seg_dir = seg_b - seg_a;
    const f32 seg_len = math::length(seg_dir);
    if (seg_len > 1e-6f) {
        const math::Ray seg_ray{seg_a, seg_dir / seg_len};
        const Triangle tmp{a, b, c, tri_n};
        f32 t_hit = 0.0f;
        if (ray_triangle_double_sided(seg_ray, tmp, seg_len, t_hit)) {
            const math::Vec3 hit_p = seg_ray.at(t_hit);
            // 以离三角形较近的端点方向作为推出法线，防止卡入背面
            const f32 da = math::dot(seg_a - a, tri_n);
            const f32 db = math::dot(seg_b - a, tri_n);
            const bool push_pos = (std::abs(da) >= std::abs(db)) ? (da >= 0.0f) : (db >= 0.0f);
            const math::Vec3 out_n = push_pos ? tri_n : -tri_n;
            const f32 end_dist = push_pos ? std::min(da, db) : std::min(-da, -db);
            const f32 pen = std::max(0.0f, radius - end_dist);
            return MeshContact{
                .normal = out_n,
                .penetration = pen > 1e-5f ? pen : radius,
                .point = hit_p,
                .triangle_index = 0,
            };
        }
    }

    if (best_dist_sq >= radius * radius) {
        return std::nullopt;
    }

    const f32 dist = std::sqrt(best_dist_sq);
    math::Vec3 normal = tri_n;
    if (dist > 1e-5f) {
        normal = (best_seg - best_tri) / dist;
    } else {
        const math::Vec3 seg_mid = (seg_a + seg_b) * 0.5f;
        if (math::dot(seg_mid - best_tri, tri_n) < 0.0f) {
            normal = -tri_n;
        }
    }

    return MeshContact{
        .normal = normal,
        .penetration = radius - dist,
        .point = best_tri,
        .triangle_index = 0,
    };
}

void TriangleMeshBvh::clear() noexcept {
    triangles_.clear();
    nodes_.clear();
    total_bounds_ = math::Aabb::empty();
}

void TriangleMeshBvh::build(std::span<const math::Vec3> vertices, std::span<const u32> indices) {
    clear();
    if (vertices.empty() || indices.size() < 3u) {
        return;
    }

    const usize raw_tri_count = indices.size() / 3u;
    std::vector<Triangle> raw_tris;
    raw_tris.reserve(raw_tri_count);
    std::vector<math::Aabb> tri_bounds;
    tri_bounds.reserve(raw_tri_count);
    std::vector<math::Vec3> tri_centroids;
    tri_centroids.reserve(raw_tri_count);

    for (usize i = 0; i < raw_tri_count; ++i) {
        const u32 i0 = indices[i * 3u + 0u];
        const u32 i1 = indices[i * 3u + 1u];
        const u32 i2 = indices[i * 3u + 2u];
        if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size()) {
            continue;
        }
        const math::Vec3& a = vertices[i0];
        const math::Vec3& b = vertices[i1];
        const math::Vec3& c = vertices[i2];
        const math::Vec3 cr = math::cross(b - a, c - a);
        const f32 len_sq = math::length_sq(cr);
        if (len_sq <= 1e-12f || !std::isfinite(len_sq)) {
            continue;
        }

        const math::Vec3 n = cr * (1.0f / std::sqrt(len_sq));
        raw_tris.push_back(Triangle{a, b, c, n});

        math::Aabb box = math::Aabb::empty();
        box.expand(a);
        box.expand(b);
        box.expand(c);
        tri_bounds.push_back(box);
        tri_centroids.push_back((a + b + c) * (1.0f / 3.0f));
    }

    if (raw_tris.empty()) {
        return;
    }

    std::vector<u32> order(raw_tris.size());
    for (u32 i = 0; i < static_cast<u32>(raw_tris.size()); ++i) {
        order[i] = i;
    }

    nodes_.reserve(raw_tris.size() * 2u);
    (void)build_node(order, tri_bounds, tri_centroids, 0u, static_cast<u32>(order.size()));

    // 按叶节点连续顺序重排三角形数组，提升查询缓存命中率
    triangles_.reserve(raw_tris.size());
    for (const u32 idx : order) {
        triangles_.push_back(raw_tris[idx]);
    }
    total_bounds_ = nodes_.empty() ? math::Aabb::empty() : nodes_[0].bounds;
}

u32 TriangleMeshBvh::build_node(
    std::vector<u32>& order,
    const std::vector<math::Aabb>& tri_bounds,
    const std::vector<math::Vec3>& tri_centroids,
    u32 start,
    u32 end) {
    math::Aabb box = math::Aabb::empty();
    math::Aabb centroid_box = math::Aabb::empty();
    for (u32 i = start; i < end; ++i) {
        box.merge(tri_bounds[order[i]]);
        centroid_box.expand(tri_centroids[order[i]]);
    }

    const u32 node_idx = static_cast<u32>(nodes_.size());
    nodes_.push_back(Node{.bounds = box});

    const u32 count = end - start;
    if (count <= kMaxLeafTriangles) {
        nodes_[node_idx].left_or_first = start;
        nodes_[node_idx].right_or_count = count;
        nodes_[node_idx].is_leaf = true;
        return node_idx;
    }

    const math::Vec3 ext = centroid_box.size();
    usize axis = 0;
    if (ext.y >= ext.x && ext.y >= ext.z) {
        axis = 1;
    } else if (ext.z >= ext.x && ext.z >= ext.y) {
        axis = 2;
    }

    const f32 split_val = centroid_box.center()[axis];
    u32 mid = start;
    for (u32 i = start; i < end; ++i) {
        if (tri_centroids[order[i]][axis] < split_val) {
            std::swap(order[i], order[mid]);
            ++mid;
        }
    }

    if (mid == start || mid == end) {
        mid = start + count / 2u;
    }

    const u32 left = build_node(order, tri_bounds, tri_centroids, start, mid);
    const u32 right = build_node(order, tri_bounds, tri_centroids, mid, end);
    nodes_[node_idx].left_or_first = left;
    nodes_[node_idx].right_or_count = right;
    nodes_[node_idx].is_leaf = false;
    return node_idx;
}

std::optional<MeshRaycastHit> TriangleMeshBvh::raycast(
    const math::Ray& local_ray,
    f32 max_distance) const noexcept {
    if (empty() || max_distance <= 0.0f) {
        return std::nullopt;
    }

    f32 root_t = 0.0f;
    if (!ray_aabb_hit(local_ray, nodes_[0].bounds, max_distance, root_t)) {
        return std::nullopt;
    }

    std::optional<MeshRaycastHit> best;
    f32 best_t = max_distance;

    // 显式栈遍历（深度通常 < 32，预留 128 彻底避免堆分配）
    std::array<u32, 128> stack{};
    usize sp = 0;
    stack[sp++] = 0u;

    while (sp > 0u) {
        const u32 idx = stack[--sp];
        const Node& node = nodes_[idx];

        f32 t_box = 0.0f;
        if (!ray_aabb_hit(local_ray, node.bounds, best_t, t_box)) {
            continue;
        }

        if (node.is_leaf) {
            const u32 first = node.left_or_first;
            const u32 end = first + node.right_or_count;
            for (u32 ti = first; ti < end; ++ti) {
                f32 t_hit = 0.0f;
                if (ray_triangle_double_sided(local_ray, triangles_[ti], best_t, t_hit)) {
                    best_t = t_hit;
                    math::Vec3 n = triangles_[ti].normal;
                    if (math::dot(n, local_ray.direction) > 0.0f) {
                        n = -n;
                    }
                    best = MeshRaycastHit{
                        .distance = t_hit,
                        .point = local_ray.at(t_hit),
                        .normal = n,
                        .triangle_index = ti,
                    };
                }
            }
        } else {
            const u32 l = node.left_or_first;
            const u32 r = node.right_or_count;
            f32 tl = 0.0f;
            f32 tr = 0.0f;
            const bool hl = ray_aabb_hit(local_ray, nodes_[l].bounds, best_t, tl);
            const bool hr = ray_aabb_hit(local_ray, nodes_[r].bounds, best_t, tr);
            if (hl && hr) {
                // 近子树后入栈以先访问，更快收紧 best_t
                if (tl < tr) {
                    if (sp < stack.size()) stack[sp++] = r;
                    if (sp < stack.size()) stack[sp++] = l;
                } else {
                    if (sp < stack.size()) stack[sp++] = l;
                    if (sp < stack.size()) stack[sp++] = r;
                }
            } else if (hl) {
                if (sp < stack.size()) stack[sp++] = l;
            } else if (hr) {
                if (sp < stack.size()) stack[sp++] = r;
            }
        }
    }

    return best;
}

void TriangleMeshBvh::query_aabb(const math::Aabb& local_aabb, std::vector<u32>& out_tri_indices) const {
    if (empty() || !local_aabb.is_valid() || !nodes_[0].bounds.intersects(local_aabb)) {
        return;
    }

    std::array<u32, 128> stack{};
    usize sp = 0;
    stack[sp++] = 0u;

    while (sp > 0u) {
        const Node& node = nodes_[stack[--sp]];
        if (!node.bounds.intersects(local_aabb)) {
            continue;
        }
        if (node.is_leaf) {
            const u32 first = node.left_or_first;
            const u32 end = first + node.right_or_count;
            for (u32 ti = first; ti < end; ++ti) {
                out_tri_indices.push_back(ti);
            }
        } else {
            if (sp + 2u <= stack.size()) {
                stack[sp++] = node.left_or_first;
                stack[sp++] = node.right_or_count;
            }
        }
    }
}

} // namespace vx::physics
