module vx.physics;

import std;
import vx.core;
import vx.math;

namespace vx::physics {

namespace {

// 反转接触法线方向（将 B->A 转换为 A->B）
std::optional<ContactManifold> flip_contact(std::optional<ContactManifold> c) noexcept {
    if (c) {
        c->normal = -c->normal;
    }
    return c;
}

// 计算点到线段 AB 的最近点
math::Vec3 closest_point_on_segment(
    const math::Vec3& p,
    const math::Vec3& a,
    const math::Vec3& b) noexcept {
    const math::Vec3 ab = b - a;
    const f32 len_sq = math::length_sq(ab);
    if (len_sq <= math::kEpsilon * math::kEpsilon) {
        return a;
    }
    const f32 t = math::saturate(math::dot(p - a, ab) / len_sq);
    return a + ab * t;
}

// 计算两条 3D 线段 P1Q1 与 P2Q2 之间的最近点对（Ericson《Real-Time Collision Detection》）
void closest_points_segments(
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
    if (a <= math::kEpsilon && e <= math::kEpsilon) {
        out_c1 = p1;
        out_c2 = p2;
        return;
    }
    if (a <= math::kEpsilon) {
        t = math::saturate(f / e);
    } else {
        const f32 c = math::dot(d1, r);
        if (e <= math::kEpsilon) {
            s = math::saturate(-c / a);
        } else {
            const f32 b = math::dot(d1, d2);
            const f32 denom = a * e - b * b;
            if (denom > math::kEpsilon) {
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

math::Vec3 closest_point_on_aabb(const math::Vec3& p, const math::Aabb& box) noexcept {
    return math::clamp(p, box.min, box.max);
}

std::optional<ContactManifold> collide_point_radius_sphere(
    const math::Vec3& center_a, f32 radius_a,
    const math::Vec3& center_b, f32 radius_b) noexcept {
    const math::Vec3 delta = center_b - center_a;
    const f32 dist_sq = math::length_sq(delta);
    const f32 r_sum = radius_a + radius_b;
    if (dist_sq >= r_sum * r_sum) {
        return std::nullopt;
    }
    const f32 dist = std::sqrt(dist_sq);
    const math::Vec3 normal = dist > math::kEpsilon ? (delta / dist) : math::Vec3::up();
    return ContactManifold{
        .normal = normal,
        .point = center_a + normal * (radius_a - 0.5f * (r_sum - dist)),
        .penetration = r_sum - dist,
    };
}

} // namespace

std::optional<ContactManifold> collide_sphere_sphere(
    const ColliderShape& a, math::Vec3 pos_a,
    const ColliderShape& b, math::Vec3 pos_b) noexcept {
    return collide_point_radius_sphere(pos_a + a.center_offset, a.radius, pos_b + b.center_offset, b.radius);
}

std::optional<ContactManifold> collide_box_box(
    const ColliderShape& a, math::Vec3 pos_a,
    const ColliderShape& b, math::Vec3 pos_b) noexcept {
    const math::Vec3 ca = pos_a + a.center_offset;
    const math::Vec3 cb = pos_b + b.center_offset;
    const math::Vec3 delta = cb - ca;

    const f32 overlap_x = (a.half_extents.x + b.half_extents.x) - math::abs_f32(delta.x);
    if (overlap_x <= 0.0f) return std::nullopt;
    const f32 overlap_y = (a.half_extents.y + b.half_extents.y) - math::abs_f32(delta.y);
    if (overlap_y <= 0.0f) return std::nullopt;
    const f32 overlap_z = (a.half_extents.z + b.half_extents.z) - math::abs_f32(delta.z);
    if (overlap_z <= 0.0f) return std::nullopt;

    // 选取最小穿透轴作为分离法线（从 A 指向 B）
    ContactManifold m{};
    if (overlap_x <= overlap_y && overlap_x <= overlap_z) {
        const f32 sign = delta.x >= 0.0f ? 1.0f : -1.0f;
        m.normal = {sign, 0.0f, 0.0f};
        m.penetration = overlap_x;
        m.point = {ca.x + sign * a.half_extents.x, (ca.y + cb.y) * 0.5f, (ca.z + cb.z) * 0.5f};
    } else if (overlap_y <= overlap_z) {
        const f32 sign = delta.y >= 0.0f ? 1.0f : -1.0f;
        m.normal = {0.0f, sign, 0.0f};
        m.penetration = overlap_y;
        m.point = {(ca.x + cb.x) * 0.5f, ca.y + sign * a.half_extents.y, (ca.z + cb.z) * 0.5f};
    } else {
        const f32 sign = delta.z >= 0.0f ? 1.0f : -1.0f;
        m.normal = {0.0f, 0.0f, sign};
        m.penetration = overlap_z;
        m.point = {(ca.x + cb.x) * 0.5f, (ca.y + cb.y) * 0.5f, ca.z + sign * a.half_extents.z};
    }
    return m;
}

std::optional<ContactManifold> collide_sphere_box(
    const ColliderShape& sphere, math::Vec3 pos_sphere,
    const ColliderShape& box, math::Vec3 pos_box) noexcept {
    const math::Vec3 sc = pos_sphere + sphere.center_offset;
    const math::Vec3 bc = pos_box + box.center_offset;
    const math::Aabb aabb = math::Aabb::from_center_extents(bc, box.half_extents);
    const math::Vec3 closest = closest_point_on_aabb(sc, aabb);

    const math::Vec3 delta = closest - sc; // 从球指向盒表面
    const f32 dist_sq = math::length_sq(delta);
    if (dist_sq > sphere.radius * sphere.radius) {
        return std::nullopt;
    }

    if (dist_sq > math::kEpsilon * math::kEpsilon) {
        const f32 dist = std::sqrt(dist_sq);
        const math::Vec3 normal = delta / dist;
        return ContactManifold{
            .normal = normal,
            .point = closest,
            .penetration = sphere.radius - dist,
        };
    }

    // 球心位于盒内部：选择距盒面最近轴，返回从球指向盒的法线
    const math::Vec3 local = sc - bc;
    const f32 dx = box.half_extents.x - math::abs_f32(local.x);
    const f32 dy = box.half_extents.y - math::abs_f32(local.y);
    const f32 dz = box.half_extents.z - math::abs_f32(local.z);
    if (dx <= dy && dx <= dz) {
        const f32 s = local.x >= 0.0f ? -1.0f : 1.0f;
        return ContactManifold{{s, 0.0f, 0.0f}, sc, dx + sphere.radius};
    }
    if (dy <= dz) {
        const f32 s = local.y >= 0.0f ? -1.0f : 1.0f;
        return ContactManifold{{0.0f, s, 0.0f}, sc, dy + sphere.radius};
    }
    const f32 s = local.z >= 0.0f ? -1.0f : 1.0f;
    return ContactManifold{{0.0f, 0.0f, s}, sc, dz + sphere.radius};
}

std::optional<ContactManifold> collide_capsule_sphere(
    const ColliderShape& capsule, math::Vec3 pos_capsule,
    const ColliderShape& sphere, math::Vec3 pos_sphere) noexcept {
    const math::Vec3 cc = pos_capsule + capsule.center_offset;
    const math::Vec3 sc = pos_sphere + sphere.center_offset;
    const math::Vec3 a = cc + math::Vec3{0.0f, -capsule.half_height, 0.0f};
    const math::Vec3 b = cc + math::Vec3{0.0f,  capsule.half_height, 0.0f};
    const math::Vec3 closest = closest_point_on_segment(sc, a, b);
    return collide_point_radius_sphere(closest, capsule.radius, sc, sphere.radius);
}

std::optional<ContactManifold> collide_capsule_capsule(
    const ColliderShape& a, math::Vec3 pos_a,
    const ColliderShape& b, math::Vec3 pos_b) noexcept {
    const math::Vec3 ca = pos_a + a.center_offset;
    const math::Vec3 cb = pos_b + b.center_offset;
    const math::Vec3 a0 = ca + math::Vec3{0.0f, -a.half_height, 0.0f};
    const math::Vec3 a1 = ca + math::Vec3{0.0f,  a.half_height, 0.0f};
    const math::Vec3 b0 = cb + math::Vec3{0.0f, -b.half_height, 0.0f};
    const math::Vec3 b1 = cb + math::Vec3{0.0f,  b.half_height, 0.0f};

    math::Vec3 p1{}, p2{};
    closest_points_segments(a0, a1, b0, b1, p1, p2);
    return collide_point_radius_sphere(p1, a.radius, p2, b.radius);
}

std::optional<ContactManifold> collide_capsule_box(
    const ColliderShape& capsule, math::Vec3 pos_capsule,
    const ColliderShape& box, math::Vec3 pos_box) noexcept {
    const math::Vec3 cc = pos_capsule + capsule.center_offset;
    const math::Vec3 bc = pos_box + box.center_offset;
    const math::Vec3 seg_a = cc + math::Vec3{0.0f, -capsule.half_height, 0.0f};
    const math::Vec3 seg_b = cc + math::Vec3{0.0f,  capsule.half_height, 0.0f};
    const math::Aabb aabb = math::Aabb::from_center_extents(bc, box.half_extents);

    // 选取胶囊轴上距 AABB 最近的端点/投影点，简化为等价球体-AABB 检测
    const math::Vec3 box_pt = closest_point_on_aabb(cc, aabb);
    const math::Vec3 seg_pt = closest_point_on_segment(box_pt, seg_a, seg_b);
    const ColliderShape virtual_sphere = ColliderShape::make_sphere(capsule.radius);
    return collide_sphere_box(virtual_sphere, seg_pt, box, pos_box);
}

std::optional<ContactManifold> collide_shapes(
    const ColliderShape& a, math::Vec3 pos_a,
    const ColliderShape& b, math::Vec3 pos_b) noexcept {
    if (a.type == ShapeType::Sphere && b.type == ShapeType::Sphere) {
        return collide_sphere_sphere(a, pos_a, b, pos_b);
    }
    if (a.type == ShapeType::Box && b.type == ShapeType::Box) {
        return collide_box_box(a, pos_a, b, pos_b);
    }
    if (a.type == ShapeType::Sphere && b.type == ShapeType::Box) {
        return collide_sphere_box(a, pos_a, b, pos_b);
    }
    if (a.type == ShapeType::Box && b.type == ShapeType::Sphere) {
        return flip_contact(collide_sphere_box(b, pos_b, a, pos_a));
    }
    if (a.type == ShapeType::Capsule && b.type == ShapeType::Sphere) {
        return collide_capsule_sphere(a, pos_a, b, pos_b);
    }
    if (a.type == ShapeType::Sphere && b.type == ShapeType::Capsule) {
        return flip_contact(collide_capsule_sphere(b, pos_b, a, pos_a));
    }
    if (a.type == ShapeType::Capsule && b.type == ShapeType::Capsule) {
        return collide_capsule_capsule(a, pos_a, b, pos_b);
    }
    if (a.type == ShapeType::Capsule && b.type == ShapeType::Box) {
        return collide_capsule_box(a, pos_a, b, pos_b);
    }
    if (a.type == ShapeType::Box && b.type == ShapeType::Capsule) {
        return flip_contact(collide_capsule_box(b, pos_b, a, pos_a));
    }
    return std::nullopt;
}

std::optional<RaycastHit> raycast_shape(
    const math::Ray& ray,
    f32 max_distance,
    const ColliderShape& shape,
    math::Vec3 world_pos) noexcept {
    const f32 dir_len = math::length(ray.direction);
    if (dir_len <= math::kEpsilon || max_distance < 0.0f) {
        return std::nullopt;
    }
    const math::Ray unit_ray{ray.origin, ray.direction / dir_len};
    const math::Vec3 center = world_pos + shape.center_offset;

    auto make_hit = [&](f32 t, const math::Vec3& normal) -> std::optional<RaycastHit> {
        if (t < 0.0f || t > max_distance) {
            return std::nullopt;
        }
        return RaycastHit{
            .distance = t,
            .point = unit_ray.at(t),
            .normal = math::normalize_safe(normal, math::Vec3::up()),
        };
    };

    if (shape.type == ShapeType::Sphere) {
        const math::Sphere s{center, shape.radius};
        if (auto t = math::intersect_ray_sphere(unit_ray, s)) {
            const math::Vec3 p = unit_ray.at(*t);
            return make_hit(*t, p - center);
        }
        return std::nullopt;
    }

    if (shape.type == ShapeType::Box) {
        const math::Aabb box = math::Aabb::from_center_extents(center, shape.half_extents);
        if (auto t = math::intersect_ray_aabb(unit_ray, box)) {
            const math::Vec3 p = unit_ray.at(*t);
            const math::Vec3 local = p - center;
            const f32 rx = math::abs_f32(local.x) / shape.half_extents.x;
            const f32 ry = math::abs_f32(local.y) / shape.half_extents.y;
            const f32 rz = math::abs_f32(local.z) / shape.half_extents.z;
            math::Vec3 normal{0.0f, 1.0f, 0.0f};
            if (rx >= ry && rx >= rz) {
                normal = {local.x >= 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f};
            } else if (ry >= rz) {
                normal = {0.0f, local.y >= 0.0f ? 1.0f : -1.0f, 0.0f};
            } else {
                normal = {0.0f, 0.0f, local.z >= 0.0f ? 1.0f : -1.0f};
            }
            return make_hit(*t, normal);
        }
        return std::nullopt;
    }

    // Capsule：求无限圆柱侧面 + 上下半球封盖的最近有效交点
    std::optional<RaycastHit> best;
    auto consider = [&](f32 t, const math::Vec3& n) {
        if (auto h = make_hit(t, n)) {
            if (!best || h->distance < best->distance) {
                best = h;
            }
        }
    };

    const math::Vec3 top = center + math::Vec3{0.0f, shape.half_height, 0.0f};
    const math::Vec3 bot = center - math::Vec3{0.0f, shape.half_height, 0.0f};
    if (auto t = math::intersect_ray_sphere(unit_ray, math::Sphere{top, shape.radius})) {
        consider(*t, unit_ray.at(*t) - top);
    }
    if (auto t = math::intersect_ray_sphere(unit_ray, math::Sphere{bot, shape.radius})) {
        consider(*t, unit_ray.at(*t) - bot);
    }

    // XZ 圆柱侧面求交
    const f32 ox = unit_ray.origin.x - center.x;
    const f32 oz = unit_ray.origin.z - center.z;
    const f32 dx = unit_ray.direction.x;
    const f32 dz = unit_ray.direction.z;
    const f32 a = dx * dx + dz * dz;
    if (a > math::kEpsilon) {
        const f32 b = 2.0f * (ox * dx + oz * dz);
        const f32 c = ox * ox + oz * oz - shape.radius * shape.radius;
        const f32 disc = b * b - 4.0f * a * c;
        if (disc >= 0.0f) {
            const f32 sqrt_d = std::sqrt(disc);
            const f32 t0 = (-b - sqrt_d) / (2.0f * a);
            const f32 t1 = (-b + sqrt_d) / (2.0f * a);
            for (f32 t : {t0, t1}) {
                if (t >= 0.0f && t <= max_distance) {
                    const math::Vec3 p = unit_ray.at(t);
                    if (p.y >= bot.y && p.y <= top.y) {
                        consider(t, {p.x - center.x, 0.0f, p.z - center.z});
                    }
                }
            }
        }
    }

    return best;
}

} // namespace vx::physics
