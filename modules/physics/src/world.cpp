module vx.physics;

import std;
import vx.core;
import vx.math;
import vx.event;

namespace vx::physics {

namespace {

math::Vec3 transform_normal_by_inv_transpose(const math::Mat4& inv_m, const math::Vec3& n) noexcept {
    // (inv_m)^T * n
    const math::Vec3 out{
        inv_m[0].x * n.x + inv_m[0].y * n.y + inv_m[0].z * n.z,
        inv_m[1].x * n.x + inv_m[1].y * n.y + inv_m[1].z * n.z,
        inv_m[2].x * n.x + inv_m[2].y * n.y + inv_m[2].z * n.z,
    };
    return math::normalize_safe(out, math::Vec3::up());
}

// 近似获取动态刚体用于静态三角网格碰撞检测的世界空间球体/胶囊参数
f32 approx_body_radius(const ColliderShape& s) noexcept {
    switch (s.type) {
    case ShapeType::Sphere:
        return s.radius;
    case ShapeType::Box:
        return std::min({s.half_extents.x, s.half_extents.y, s.half_extents.z});
    case ShapeType::Capsule:
        return s.radius;
    }
    return 0.5f;
}

} // namespace

PhysicsWorld::PhysicsWorld(const PhysicsWorldConfig& config)
    : config_(config), broadphase_(config.broadphase_cell_size) {}

BodyHandle PhysicsWorld::create_body(const BodyState& initial_state) {
    BodyState state = initial_state;
    state.sync_inv_mass();
    state.force_accum = math::Vec3::zero();
    return bodies_.emplace(state);
}

bool PhysicsWorld::destroy_body(BodyHandle handle) {
    return bodies_.erase(handle);
}

BodyState* PhysicsWorld::get_body(BodyHandle handle) noexcept {
    return bodies_.get(handle);
}

const BodyState* PhysicsWorld::get_body(BodyHandle handle) const noexcept {
    return bodies_.get(handle);
}

void PhysicsWorld::apply_force(BodyHandle handle, const math::Vec3& force) noexcept {
    if (auto* b = bodies_.get(handle); b && b->type == BodyType::Dynamic) {
        b->force_accum += force;
    }
}

void PhysicsWorld::apply_impulse(BodyHandle handle, const math::Vec3& impulse) noexcept {
    if (auto* b = bodies_.get(handle); b && b->type == BodyType::Dynamic) {
        b->linear_velocity += impulse * b->inv_mass;
    }
}

MeshColliderHandle PhysicsWorld::add_static_mesh(
    std::shared_ptr<const TriangleMeshBvh> bvh,
    const math::Mat4& world_matrix,
    u32 layer_mask,
    ecs::Entity user_entity) {
    if (!bvh || bvh->empty()) {
        return MeshColliderHandle::invalid();
    }
    StaticMeshColliderState st{};
    st.bvh = std::move(bvh);
    st.world_matrix = world_matrix;
    st.inv_world_matrix = world_matrix.inverse().value_or(math::Mat4::identity());
    st.world_aabb = st.bvh->bounds().transformed(world_matrix);
    st.layer_mask = layer_mask;
    st.user_entity = user_entity;
    return static_meshes_.emplace(std::move(st));
}

bool PhysicsWorld::remove_static_mesh(MeshColliderHandle handle) {
    return static_meshes_.erase(handle);
}

bool PhysicsWorld::update_static_mesh(
    MeshColliderHandle handle,
    const math::Mat4& world_matrix,
    u32 layer_mask) {
    auto* sm = static_meshes_.get(handle);
    if (!sm || !sm->bvh) {
        return false;
    }
    sm->world_matrix = world_matrix;
    sm->inv_world_matrix = world_matrix.inverse().value_or(math::Mat4::identity());
    sm->world_aabb = sm->bvh->bounds().transformed(world_matrix);
    sm->layer_mask = layer_mask;
    return true;
}

void PhysicsWorld::clear() noexcept {
    bodies_.clear();
    static_meshes_.clear();
    broadphase_.clear();
    previous_pairs_.clear();
}

PhysicsStepStats PhysicsWorld::step(f32 dt, event::EventBus* events) {
    PhysicsStepStats stats{};
    stats.body_count = static_cast<u32>(bodies_.size());
    if (dt <= 0.0f || bodies_.empty()) {
        return stats;
    }

    // 1. 半隐式欧拉积分外力与重力，同时收集宽相条目
    std::vector<BodyHandle> handle_table;
    handle_table.reserve(bodies_.size());
    broadphase_.clear();

    bodies_.for_each([&](BodyHandle handle, BodyState& b) {
        b.sync_inv_mass();
        if (b.type == BodyType::Dynamic) {
            const math::Vec3 accel = config_.gravity * b.gravity_scale + b.force_accum * b.inv_mass;
            b.linear_velocity += accel * dt;
            const f32 damp = std::max(0.0f, 1.0f - b.linear_damping * dt);
            b.linear_velocity *= damp;
            b.position += b.linear_velocity * dt;
        }
        b.force_accum = math::Vec3::zero();

        const auto entry_id = static_cast<u32>(handle_table.size());
        handle_table.push_back(handle);
        broadphase_.insert(entry_id, b.shape.compute_world_aabb(b.position));
    });

    // 2. 空间哈希宽相配对与窄相接触检测
    const auto candidate_pairs = broadphase_.compute_pairs();
    stats.broadphase_pairs = static_cast<u32>(candidate_pairs.size());

    std::vector<ContactRecord> contacts;
    std::unordered_map<PairKey, ActivePairInfo, PairKeyHash> current_pairs;

    for (const auto& pair : candidate_pairs) {
        BodyHandle ha = handle_table[pair.a];
        BodyHandle hb = handle_table[pair.b];
        if (ha.raw() > hb.raw()) {
            std::swap(ha, hb);
        }

        const BodyState* ba = bodies_.get(ha);
        const BodyState* bb = bodies_.get(hb);
        if (!ba || !bb) {
            continue;
        }
        if (ba->type == BodyType::Static && bb->type == BodyType::Static) {
            continue;
        }
        if ((ba->layer_mask & bb->layer_mask) == 0u) {
            continue;
        }

        const auto hit = collide_shapes(ba->shape, ba->position, bb->shape, bb->position);
        if (!hit) {
            continue;
        }

        const bool is_trigger = ba->is_trigger || bb->is_trigger;
        const PairKey key{ha.raw(), hb.raw()};
        current_pairs.emplace(key, ActivePairInfo{
            .entity_a = ba->user_entity,
            .entity_b = bb->user_entity,
            .is_trigger = is_trigger,
        });

        if (is_trigger) {
            ++stats.trigger_overlaps;
        } else {
            contacts.push_back(ContactRecord{ha, hb, *hit});
        }

        if (events) {
            if (!previous_pairs_.contains(key)) {
                events->publish(CollisionEnterEvent{
                    ha, hb, ba->user_entity, bb->user_entity, *hit, is_trigger});
            }
            events->publish(CollisionEvent{
                ha, hb, ba->user_entity, bb->user_entity, *hit, is_trigger});
        }
    }

    if (events) {
        for (const auto& [key, info] : previous_pairs_) {
            if (!current_pairs.contains(key)) {
                events->publish(CollisionExitEvent{
                    BodyHandle::from_raw(key.a),
                    BodyHandle::from_raw(key.b),
                    info.entity_a,
                    info.entity_b,
                    info.is_trigger,
                });
            }
        }
    }
    previous_pairs_ = std::move(current_pairs);
    stats.active_contacts = static_cast<u32>(contacts.size());

    // 3. 迭代顺序冲量求解（法向弹性恢复 + 库仑切向摩擦）
    const u32 iters = std::max<u32>(config_.solver_iterations, 1u);
    for (u32 iter = 0; iter < iters; ++iter) {
        for (const auto& c : contacts) {
            BodyState* ba = bodies_.get(c.a);
            BodyState* bb = bodies_.get(c.b);
            if (!ba || !bb) {
                continue;
            }
            const f32 inv_mass_sum = ba->inv_mass + bb->inv_mass;
            if (inv_mass_sum <= 0.0f) {
                continue;
            }

            const math::Vec3 rel_vel = bb->linear_velocity - ba->linear_velocity;
            const f32 vel_along_normal = math::dot(rel_vel, c.manifold.normal);
            if (vel_along_normal > 0.0f) {
                continue;
            }

            // 低速静置抑制微反弹抖动
            f32 e = std::min(ba->material.restitution, bb->material.restitution);
            if (math::abs_f32(vel_along_normal) < 0.5f) {
                e = 0.0f;
            }

            const f32 j = -(1.0f + e) * vel_along_normal / inv_mass_sum;
            const math::Vec3 impulse = c.manifold.normal * j;
            ba->linear_velocity -= impulse * ba->inv_mass;
            bb->linear_velocity += impulse * bb->inv_mass;

            // 库仑切向摩擦
            const math::Vec3 new_rel_vel = bb->linear_velocity - ba->linear_velocity;
            const math::Vec3 tangent_raw = new_rel_vel - c.manifold.normal * math::dot(new_rel_vel, c.manifold.normal);
            if (math::length_sq(tangent_raw) > math::kEpsilon * math::kEpsilon) {
                const math::Vec3 tangent = math::normalize(tangent_raw);
                const f32 jt = -math::dot(new_rel_vel, tangent) / inv_mass_sum;
                const f32 mu = std::sqrt(std::max(0.0f, ba->material.friction * bb->material.friction));
                const f32 max_friction = j * mu;
                const f32 jt_clamped = math::clamp(jt, -max_friction, max_friction);
                const math::Vec3 f_impulse = tangent * jt_clamped;
                ba->linear_velocity -= f_impulse * ba->inv_mass;
                bb->linear_velocity += f_impulse * bb->inv_mass;
            }
        }
    }

    // 4. Baumgarte 位置修正消除残余穿透
    for (const auto& c : contacts) {
        BodyState* ba = bodies_.get(c.a);
        BodyState* bb = bodies_.get(c.b);
        if (!ba || !bb) {
            continue;
        }
        const f32 inv_mass_sum = ba->inv_mass + bb->inv_mass;
        if (inv_mass_sum <= 0.0f) {
            continue;
        }
        const f32 corr_mag = std::max(c.manifold.penetration - config_.position_slop, 0.0f) /
                             inv_mass_sum * config_.position_correction_percent;
        const math::Vec3 correction = c.manifold.normal * corr_mag;
        ba->position -= correction * ba->inv_mass;
        bb->position += correction * bb->inv_mass;
    }

    // 5. 动态刚体与静态三角网格 BVH 碰撞求解（防止物理球/箱/胶囊掉穿地形或建筑地板）
    if (!static_meshes_.empty()) {
        std::vector<u32> tri_indices;
        tri_indices.reserve(64);
        bodies_.for_each([&](BodyHandle, BodyState& b) {
            if (b.type != BodyType::Dynamic || b.is_trigger) {
                return;
            }
            const math::Aabb body_aabb = b.shape.compute_world_aabb(b.position);
            const f32 radius = approx_body_radius(b.shape);
            static_meshes_.for_each([&](MeshColliderHandle, const StaticMeshColliderState& sm) {
                if (!sm.bvh || (sm.layer_mask & b.layer_mask) == 0u || !sm.world_aabb.intersects(body_aabb)) {
                    return;
                }
                const math::Aabb local_aabb = body_aabb.transformed(sm.inv_world_matrix);
                tri_indices.clear();
                sm.bvh->query_aabb(local_aabb, tri_indices);
                if (tri_indices.empty()) {
                    return;
                }
                const auto tris = sm.bvh->triangles();
                for (const u32 ti : tri_indices) {
                    const auto& t = tris[ti];
                    const math::Vec3 wa = sm.world_matrix.transform_point(t.a);
                    const math::Vec3 wb = sm.world_matrix.transform_point(t.b);
                    const math::Vec3 wc = sm.world_matrix.transform_point(t.c);
                    std::optional<MeshContact> hit;
                    if (b.shape.type == ShapeType::Capsule) {
                        const math::Vec3 c_center = b.position + b.shape.center_offset;
                        hit = collide_capsule_triangle(
                            c_center - math::Vec3{0.0f, b.shape.half_height, 0.0f},
                            c_center + math::Vec3{0.0f, b.shape.half_height, 0.0f},
                            b.shape.radius, wa, wb, wc);
                    } else {
                        hit = collide_sphere_triangle(b.position + b.shape.center_offset, radius, wa, wb, wc);
                    }
                    if (!hit) {
                        continue;
                    }
                    b.position += hit->normal * hit->penetration;
                    const f32 vn = math::dot(b.linear_velocity, hit->normal);
                    if (vn < 0.0f) {
                        const f32 e = std::abs(vn) < 0.5f ? 0.0f : b.material.restitution;
                        b.linear_velocity -= hit->normal * ((1.0f + e) * vn);
                        // 切向阻尼摩擦
                        const math::Vec3 tang = b.linear_velocity - hit->normal * math::dot(b.linear_velocity, hit->normal);
                        b.linear_velocity -= tang * std::min(1.0f, b.material.friction * dt * 8.0f);
                    }
                    ++stats.active_contacts;
                }
            });
        });
    }

    return stats;
}

std::optional<RaycastHit> PhysicsWorld::raycast(
    const math::Ray& ray,
    f32 max_distance,
    u32 layer_mask,
    bool include_triggers) const {
    std::optional<RaycastHit> best;
    bodies_.for_each([&](BodyHandle handle, const BodyState& b) {
        if ((b.layer_mask & layer_mask) == 0u) {
            return;
        }
        if (!include_triggers && b.is_trigger) {
            return;
        }
        const f32 limit = best ? best->distance : max_distance;
        if (auto hit = raycast_shape(ray, limit, b.shape, b.position)) {
            hit->body = handle;
            hit->entity = b.user_entity;
            best = hit;
        }
    });

    const math::Vec3 world_dir = math::normalize_safe(ray.direction, math::Vec3::forward());
    static_meshes_.for_each([&](MeshColliderHandle, const StaticMeshColliderState& sm) {
        if (!sm.bvh || (sm.layer_mask & layer_mask) == 0u) {
            return;
        }
        const f32 limit = best ? best->distance : max_distance;
        if (!math::intersect_ray_aabb({ray.origin, world_dir}, sm.world_aabb).has_value() &&
            !sm.world_aabb.contains(ray.origin)) {
            return;
        }
        const math::Vec3 local_orig = sm.inv_world_matrix.transform_point(ray.origin);
        const math::Vec3 local_dir_raw = sm.inv_world_matrix.transform_vector(world_dir);
        const f32 local_scale = math::length(local_dir_raw);
        if (local_scale <= 1e-8f) {
            return;
        }
        const math::Ray local_ray{local_orig, local_dir_raw / local_scale};
        if (auto mh = sm.bvh->raycast(local_ray, limit * local_scale)) {
            const math::Vec3 hit_world = sm.world_matrix.transform_point(mh->point);
            const f32 dist_world = math::distance(ray.origin, hit_world);
            if (dist_world <= limit) {
                best = RaycastHit{
                    .body = BodyHandle::invalid(),
                    .entity = sm.user_entity,
                    .distance = dist_world,
                    .point = hit_world,
                    .normal = transform_normal_by_inv_transpose(sm.inv_world_matrix, mh->normal),
                };
            }
        }
    });
    return best;
}

std::vector<RaycastHit> PhysicsWorld::raycast_all(
    const math::Ray& ray,
    f32 max_distance,
    u32 layer_mask,
    bool include_triggers) const {
    std::vector<RaycastHit> hits;
    bodies_.for_each([&](BodyHandle handle, const BodyState& b) {
        if ((b.layer_mask & layer_mask) == 0u) {
            return;
        }
        if (!include_triggers && b.is_trigger) {
            return;
        }
        if (auto hit = raycast_shape(ray, max_distance, b.shape, b.position)) {
            hit->body = handle;
            hit->entity = b.user_entity;
            hits.push_back(*hit);
        }
    });

    const math::Vec3 world_dir = math::normalize_safe(ray.direction, math::Vec3::forward());
    static_meshes_.for_each([&](MeshColliderHandle, const StaticMeshColliderState& sm) {
        if (!sm.bvh || (sm.layer_mask & layer_mask) == 0u) {
            return;
        }
        if (!math::intersect_ray_aabb({ray.origin, world_dir}, sm.world_aabb).has_value() &&
            !sm.world_aabb.contains(ray.origin)) {
            return;
        }
        const math::Vec3 local_orig = sm.inv_world_matrix.transform_point(ray.origin);
        const math::Vec3 local_dir_raw = sm.inv_world_matrix.transform_vector(world_dir);
        const f32 local_scale = math::length(local_dir_raw);
        if (local_scale <= 1e-8f) {
            return;
        }
        const math::Ray local_ray{local_orig, local_dir_raw / local_scale};
        if (auto mh = sm.bvh->raycast(local_ray, max_distance * local_scale)) {
            const math::Vec3 hit_world = sm.world_matrix.transform_point(mh->point);
            const f32 dist_world = math::distance(ray.origin, hit_world);
            if (dist_world <= max_distance) {
                hits.push_back(RaycastHit{
                    .body = BodyHandle::invalid(),
                    .entity = sm.user_entity,
                    .distance = dist_world,
                    .point = hit_world,
                    .normal = transform_normal_by_inv_transpose(sm.inv_world_matrix, mh->normal),
                });
            }
        }
    });

    std::sort(hits.begin(), hits.end(), [](const RaycastHit& a, const RaycastHit& b) {
        return a.distance < b.distance;
    });
    return hits;
}

std::vector<BodyHandle> PhysicsWorld::overlap_sphere(
    const math::Vec3& center,
    f32 radius,
    u32 layer_mask,
    bool include_triggers) const {
    std::vector<BodyHandle> result;
    const ColliderShape query_shape = ColliderShape::make_sphere(radius);
    bodies_.for_each([&](BodyHandle handle, const BodyState& b) {
        if ((b.layer_mask & layer_mask) == 0u) {
            return;
        }
        if (!include_triggers && b.is_trigger) {
            return;
        }
        if (collide_shapes(query_shape, center, b.shape, b.position).has_value()) {
            result.push_back(handle);
        }
    });
    return result;
}

std::vector<BodyHandle> PhysicsWorld::overlap_aabb(
    const math::Aabb& query,
    u32 layer_mask) const {
    std::vector<BodyHandle> result;
    bodies_.for_each([&](BodyHandle handle, const BodyState& b) {
        if ((b.layer_mask & layer_mask) == 0u) {
            return;
        }
        if (b.shape.compute_world_aabb(b.position).intersects(query)) {
            result.push_back(handle);
        }
    });
    return result;
}

PhysicsWorld::CharacterMoveResult PhysicsWorld::move_capsule_character(
    const math::Vec3& position,
    const math::Vec3& velocity,
    const math::Vec3& desired_horizontal_vel,
    f32 radius,
    f32 half_height,
    f32 dt,
    u32 solid_layer_mask,
    f32 max_slope_cos,
    ecs::Entity ignore_entity,
    f32 gravity_scale,
    f32 step_height) const {
    CharacterMoveResult out{};
    out.position = position;
    const f32 safe_dt = std::max(dt, 0.0f);
    const f32 ay = config_.gravity.y * gravity_scale;
    const f32 next_vy = velocity.y + ay * safe_dt;
    const f32 avg_vy = 0.5f * (velocity.y + next_vy);
    out.velocity = {
        desired_horizontal_vel.x,
        next_vy,
        desired_horizontal_vel.z,
    };

    const math::Vec3 horiz_delta{desired_horizontal_vel.x * safe_dt, 0.0f, desired_horizontal_vel.z * safe_dt};
    out.position += math::Vec3{horiz_delta.x, avg_vy * safe_dt, horiz_delta.z};

    const ColliderShape cap = ColliderShape::make_capsule(radius, half_height);
    std::vector<u32> tri_indices;
    tri_indices.reserve(64);

    auto resolve_depenetration = [&](math::Vec3& pos,
                                     math::Vec3& vel,
                                     bool& out_grounded,
                                     math::Vec3& out_ground_n,
                                     u32& out_col_count,
                                     bool& out_hit_steep_wall) {
        for (u32 iter = 0; iter < 6u; ++iter) {
            bool any_hit = false;
            bodies_.for_each([&](BodyHandle, const BodyState& b) {
                if (b.is_trigger || (b.layer_mask & solid_layer_mask) == 0u) {
                    return;
                }
                if (ignore_entity.is_valid() && b.user_entity == ignore_entity) {
                    return;
                }
                if (const auto m = collide_shapes(cap, pos, b.shape, b.position)) {
                    const math::Vec3 surf_n = -m->normal;
                    pos += surf_n * m->penetration;
                    ++out_col_count;
                    any_hit = true;

                    const f32 prev_vy = vel.y;
                    const f32 vn = math::dot(vel, surf_n);
                    if (vn < 0.0f) {
                        vel -= surf_n * vn;
                    }
                    if (surf_n.y >= max_slope_cos) {
                        out_grounded = true;
                        out_ground_n = surf_n;
                        if (vel.y < 0.0f) {
                            vel.y = 0.0f;
                        }
                    } else if (surf_n.y < max_slope_cos && surf_n.y > -0.35f) {
                        out_hit_steep_wall = true;
                        // 防止水平撞到台阶棱角或陡坡时速度被反射为向上的弹跳初速
                        if (vel.y > prev_vy) {
                            vel.y = prev_vy;
                        }
                    }
                }
            });

            if (!static_meshes_.empty()) {
                const math::Aabb cap_aabb = cap.compute_world_aabb(pos);
                const math::Vec3 seg_a = pos - math::Vec3{0.0f, half_height, 0.0f};
                const math::Vec3 seg_b = pos + math::Vec3{0.0f, half_height, 0.0f};
                static_meshes_.for_each([&](MeshColliderHandle, const StaticMeshColliderState& sm) {
                    if (!sm.bvh || (sm.layer_mask & solid_layer_mask) == 0u || !sm.world_aabb.intersects(cap_aabb)) {
                        return;
                    }
                    if (ignore_entity.is_valid() && sm.user_entity == ignore_entity) {
                        return;
                    }
                    const math::Aabb local_aabb = cap_aabb.transformed(sm.inv_world_matrix);
                    tri_indices.clear();
                    sm.bvh->query_aabb(local_aabb, tri_indices);
                    if (tri_indices.empty()) {
                        return;
                    }
                    const auto tris = sm.bvh->triangles();
                    std::optional<MeshContact> best_hit;
                    for (const u32 ti : tri_indices) {
                        const auto& t = tris[ti];
                        const math::Vec3 wa = sm.world_matrix.transform_point(t.a);
                        const math::Vec3 wb = sm.world_matrix.transform_point(t.b);
                        const math::Vec3 wc = sm.world_matrix.transform_point(t.c);
                        if (const auto m = collide_capsule_triangle(seg_a, seg_b, radius, wa, wb, wc)) {
                            if (!best_hit.has_value() || m->penetration > best_hit->penetration) {
                                best_hit = m;
                            }
                        }
                    }
                    if (best_hit.has_value()) {
                        const math::Vec3 surf_n = best_hit->normal;
                        pos += surf_n * best_hit->penetration;
                        ++out_col_count;
                        any_hit = true;

                        const f32 prev_vy = vel.y;
                        const f32 vn = math::dot(vel, surf_n);
                        if (vn < 0.0f) {
                            vel -= surf_n * vn;
                        }
                        if (surf_n.y >= max_slope_cos) {
                            out_grounded = true;
                            out_ground_n = surf_n;
                            if (vel.y < 0.0f) {
                                vel.y = 0.0f;
                            }
                        } else if (surf_n.y < max_slope_cos && surf_n.y > -0.35f) {
                            out_hit_steep_wall = true;
                            // 防止水平撞到台阶棱角或陡坡时速度被反射为向上的弹跳初速
                            if (vel.y > prev_vy) {
                                vel.y = prev_vy;
                            }
                        }
                    }
                });
            }

            if (!any_hit) {
                break;
            }
        }
    };

    bool hit_steep_wall = false;
    resolve_depenetration(out.position, out.velocity, out.grounded, out.ground_normal, out.collision_count, hit_steep_wall);

    // 自动上台阶（Step-Up）：遇到不超过 step_height 的台阶且上方净空足够时平滑抬升
    const f32 horiz_dist = std::hypot(horiz_delta.x, horiz_delta.z);
    if (step_height > 0.01f && hit_steep_wall && horiz_dist > 1e-5f && velocity.y <= 0.5f) {
        // 先检查原地向上抬升是否会被天花板阻挡
        bool ceiling_blocked = false;
        const math::Vec3 lift_pos = position + math::Vec3{0.0f, step_height, 0.0f};
        const math::Vec3 top_origin = position + math::Vec3{0.0f, half_height + radius * 0.5f, 0.0f};
        const auto ceil_hits = raycast_all({top_origin, math::Vec3::up()}, step_height + radius * 0.6f, solid_layer_mask, false);
        for (const auto& ch : ceil_hits) {
            if (!ignore_entity.is_valid() || ch.entity != ignore_entity) {
                ceiling_blocked = true;
                break;
            }
        }

        if (!ceiling_blocked) {
            math::Vec3 try_pos = lift_pos + horiz_delta;
            math::Vec3 try_vel{desired_horizontal_vel.x, 0.0f, desired_horizontal_vel.z};
            bool try_grounded = false;
            math::Vec3 try_gn = math::Vec3::up();
            u32 try_cols = 0;
            bool try_wall = false;
            resolve_depenetration(try_pos, try_vel, try_grounded, try_gn, try_cols, try_wall);

            // 向下探测台阶表面落脚点（同时探测胶囊中心与前进方向前沿，避免细线漏过台阶边缘）
            const f32 probe_dist = step_height + radius + 0.10f;
            const math::Vec3 fwd_dir = math::Vec3{horiz_delta.x / horiz_dist, 0.0f, horiz_delta.z / horiz_dist};
            const std::array<math::Vec3, 2> probe_origins{{
                try_pos - math::Vec3{0.0f, half_height, 0.0f},
                try_pos - math::Vec3{0.0f, half_height, 0.0f} + fwd_dir * (radius * 0.95f),
            }};
            std::optional<RaycastHit> floor_hit;
            for (const auto& po : probe_origins) {
                const auto down_hits = raycast_all({po, -math::Vec3::up()}, probe_dist, solid_layer_mask, false);
                for (const auto& dh : down_hits) {
                    if (!ignore_entity.is_valid() || dh.entity != ignore_entity) {
                        if (dh.normal.y >= max_slope_cos) {
                            if (!floor_hit.has_value() || dh.point.y > floor_hit->point.y) {
                                floor_hit = dh;
                            }
                            break;
                        }
                    }
                }
            }

            if (floor_hit.has_value()) {
                const f32 snapped_center_y = floor_hit->point.y + radius + half_height;
                const f32 rise = snapped_center_y - position.y;
                const f32 old_progress = std::hypot(out.position.x - position.x, out.position.z - position.z);
                const f32 new_progress = std::hypot(try_pos.x - position.x, try_pos.z - position.z);
                if (rise > 0.01f && rise <= step_height + 0.03f && new_progress > old_progress + 1e-4f) {
                    out.position = {try_pos.x, snapped_center_y, try_pos.z};
                    out.velocity = {desired_horizontal_vel.x, 0.0f, desired_horizontal_vel.z};
                    out.grounded = true;
                    out.ground_normal = floor_hit->normal;
                }
            }
        }
    }

    // 贴地吸附探针：角色下降或静置且距可站立表面极近时稳定接地，消除斜坡下坡偶数帧 grounded 闪烁
    if (!out.grounded && velocity.y <= 0.1f && out.velocity.y <= 0.1f) {
        const f32 snap_dist = std::clamp(std::max(0.06f, horiz_dist * 1.15f), 0.06f, 0.24f);
        const math::Vec3 foot_ray_origin = out.position - math::Vec3{0.0f, half_height, 0.0f};
        const auto down_hits = raycast_all({foot_ray_origin, -math::Vec3::up()}, radius + snap_dist, solid_layer_mask, false);
        for (const auto& dh : down_hits) {
            if (!ignore_entity.is_valid() || dh.entity != ignore_entity) {
                if (dh.normal.y >= max_slope_cos) {
                    // 斜面上球心到平面的法向距离应为半径，沿竖直方向需除以法线纵分量。
                    const f32 clearance = radius / std::max(dh.normal.y, 0.1f);
                    const f32 target_center_y = dh.point.y + clearance + half_height;
                    if (out.position.y >= target_center_y - 0.02f && out.position.y <= target_center_y + snap_dist) {
                        out.position.y = target_center_y;
                        out.velocity.y = 0.0f;
                        out.grounded = true;
                        out.ground_normal = dh.normal;
                        break;
                    }
                }
            }
        }
    }

    return out;
}

PhysicsWorld::CharacterMoveResult PhysicsWorld::move_capsule_free_3d(
    const math::Vec3& position,
    const math::Vec3& desired_velocity,
    f32 radius,
    f32 half_height,
    f32 dt,
    u32 solid_layer_mask,
    ecs::Entity ignore_entity) const {
    CharacterMoveResult out{};
    const f32 safe_dt = std::max(dt, 0.0f);
    out.position = position + desired_velocity * safe_dt;
    out.velocity = desired_velocity;

    const ColliderShape cap = ColliderShape::make_capsule(radius, half_height);
    std::vector<u32> tri_indices;
    tri_indices.reserve(64);

    for (u32 iter = 0; iter < 6u; ++iter) {
        bool any_hit = false;
        bodies_.for_each([&](BodyHandle, const BodyState& b) {
            if (b.is_trigger || (b.layer_mask & solid_layer_mask) == 0u) {
                return;
            }
            if (ignore_entity.is_valid() && b.user_entity == ignore_entity) {
                return;
            }
            if (const auto m = collide_shapes(cap, out.position, b.shape, b.position)) {
                const math::Vec3 surf_n = -m->normal;
                out.position += surf_n * m->penetration;
                ++out.collision_count;
                any_hit = true;
                const f32 vn = math::dot(out.velocity, surf_n);
                if (vn < 0.0f) {
                    out.velocity -= surf_n * vn;
                }
                if (surf_n.y >= 0.65f) {
                    out.grounded = true;
                    out.ground_normal = surf_n;
                }
            }
        });

        if (!static_meshes_.empty()) {
            const math::Aabb cap_aabb = cap.compute_world_aabb(out.position);
            const math::Vec3 seg_a = out.position - math::Vec3{0.0f, half_height, 0.0f};
            const math::Vec3 seg_b = out.position + math::Vec3{0.0f, half_height, 0.0f};
            static_meshes_.for_each([&](MeshColliderHandle, const StaticMeshColliderState& sm) {
                if (!sm.bvh || (sm.layer_mask & solid_layer_mask) == 0u || !sm.world_aabb.intersects(cap_aabb)) {
                    return;
                }
                if (ignore_entity.is_valid() && sm.user_entity == ignore_entity) {
                    return;
                }
                const math::Aabb local_aabb = cap_aabb.transformed(sm.inv_world_matrix);
                tri_indices.clear();
                sm.bvh->query_aabb(local_aabb, tri_indices);
                if (tri_indices.empty()) {
                    return;
                }
                const auto tris = sm.bvh->triangles();
                std::optional<MeshContact> best_hit;
                for (const u32 ti : tri_indices) {
                    const auto& t = tris[ti];
                    const math::Vec3 wa = sm.world_matrix.transform_point(t.a);
                    const math::Vec3 wb = sm.world_matrix.transform_point(t.b);
                    const math::Vec3 wc = sm.world_matrix.transform_point(t.c);
                    if (const auto m = collide_capsule_triangle(seg_a, seg_b, radius, wa, wb, wc)) {
                        if (!best_hit.has_value() || m->penetration > best_hit->penetration) {
                            best_hit = m;
                        }
                    }
                }
                if (best_hit.has_value()) {
                    const math::Vec3 surf_n = best_hit->normal;
                    out.position += surf_n * best_hit->penetration;
                    ++out.collision_count;
                    any_hit = true;
                    const f32 vn = math::dot(out.velocity, surf_n);
                    if (vn < 0.0f) {
                        out.velocity -= surf_n * vn;
                    }
                    if (surf_n.y >= 0.65f) {
                        out.grounded = true;
                        out.ground_normal = surf_n;
                    }
                }
            });
        }

        if (!any_hit) {
            break;
        }
    }
    return out;
}

} // namespace vx::physics
