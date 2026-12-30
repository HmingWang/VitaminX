module vx.physics;

import std;
import vx.core;
import vx.math;
import vx.event;

namespace vx::physics {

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

void PhysicsWorld::clear() noexcept {
    bodies_.clear();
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
    f32 gravity_scale) const {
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

    out.position += math::Vec3{desired_horizontal_vel.x, avg_vy, desired_horizontal_vel.z} * safe_dt;

    const ColliderShape cap = ColliderShape::make_capsule(radius, half_height);
    for (u32 iter = 0; iter < 4u; ++iter) {
        bool any_hit = false;
        bodies_.for_each([&](BodyHandle, const BodyState& b) {
            if (b.is_trigger || (b.layer_mask & solid_layer_mask) == 0u) {
                return;
            }
            if (ignore_entity.is_valid() && b.user_entity == ignore_entity) {
                return;
            }
            if (const auto m = collide_shapes(cap, out.position, b.shape, b.position)) {
                // m->normal 由胶囊体指向障碍物 b，因此分离方向为 -m->normal
                const math::Vec3 surf_n = -m->normal;
                out.position += surf_n * m->penetration;
                ++out.collision_count;
                any_hit = true;

                const f32 vn = math::dot(out.velocity, surf_n);
                if (vn < 0.0f) {
                    out.velocity -= surf_n * vn;
                }
                if (surf_n.y >= max_slope_cos) {
                    out.grounded = true;
                    out.ground_normal = surf_n;
                    if (out.velocity.y < 0.0f) {
                        out.velocity.y = 0.0f;
                    }
                }
            }
        });
        if (!any_hit) {
            break;
        }
    }
    return out;
}

} // namespace vx::physics
