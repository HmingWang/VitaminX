module vx.ai;

import std;
import vx.core;
import vx.math;

namespace vx::ai {

namespace {

f32 yaw_from_dir(math::Vec3 dir) noexcept {
    return std::atan2(-dir.x, -dir.z);
}

} // namespace

SteeringOutput steer_seek(math::Vec3 pos, math::Vec3 target, f32 max_speed) noexcept {
    math::Vec3 to = target - pos;
    to.y = 0.0f;
    const f32 dist = math::length(to);
    if (dist <= 1e-4f || max_speed <= 0.0f) {
        return {.linear_velocity = math::Vec3::zero(), .desired_yaw_rad = 0.0f, .arrived = true};
    }
    const math::Vec3 dir = to * (1.0f / dist);
    return {
        .linear_velocity = dir * max_speed,
        .desired_yaw_rad = yaw_from_dir(dir),
        .arrived = false,
    };
}

SteeringOutput steer_flee(math::Vec3 pos, math::Vec3 threat, f32 max_speed) noexcept {
    math::Vec3 away = pos - threat;
    away.y = 0.0f;
    const f32 dist = math::length(away);
    if (dist <= 1e-4f) {
        away = {0.0f, 0.0f, 1.0f};
    } else {
        away = away * (1.0f / dist);
    }
    return {
        .linear_velocity = away * std::max(max_speed, 0.0f),
        .desired_yaw_rad = yaw_from_dir(away),
        .arrived = false,
    };
}

SteeringOutput steer_arrive(
    math::Vec3 pos,
    math::Vec3 target,
    f32 max_speed,
    f32 arrival_radius,
    f32 slow_radius) noexcept {
    math::Vec3 to = target - pos;
    to.y = 0.0f;
    const f32 dist = math::length(to);
    const f32 safe_arr = std::max(arrival_radius, 0.01f);
    if (dist <= safe_arr || max_speed <= 0.0f) {
        return {.linear_velocity = math::Vec3::zero(), .desired_yaw_rad = 0.0f, .arrived = true};
    }
    const f32 safe_slow = std::max(slow_radius, safe_arr);
    const f32 speed = (dist < safe_slow) ? (max_speed * (dist / safe_slow)) : max_speed;
    const math::Vec3 dir = to * (1.0f / dist);
    return {
        .linear_velocity = dir * speed,
        .desired_yaw_rad = yaw_from_dir(dir),
        .arrived = false,
    };
}

SteeringOutput steer_follow_path(
    math::Vec3 pos,
    std::span<const math::Vec3> waypoints,
    usize& current_index,
    f32 max_speed,
    f32 waypoint_radius,
    f32 slow_radius,
    bool looping) noexcept {
    if (waypoints.empty() || max_speed <= 0.0f) {
        return {.linear_velocity = math::Vec3::zero(), .desired_yaw_rad = 0.0f, .arrived = true};
    }
    if (current_index >= waypoints.size()) {
        if (looping) {
            current_index = 0;
        } else {
            return {.linear_velocity = math::Vec3::zero(), .desired_yaw_rad = 0.0f, .arrived = true};
        }
    }

    const f32 safe_rad = std::max(waypoint_radius, 0.05f);
    while (current_index < waypoints.size()) {
        math::Vec3 diff = waypoints[current_index] - pos;
        diff.y = 0.0f;
        if (math::length(diff) <= safe_rad) {
            if (current_index + 1 < waypoints.size()) {
                ++current_index;
            } else if (looping) {
                current_index = 0;
                break;
            } else {
                current_index = waypoints.size();
                return {.linear_velocity = math::Vec3::zero(), .desired_yaw_rad = 0.0f, .arrived = true};
            }
        } else {
            break;
        }
    }

    const bool is_last = (!looping && current_index + 1 == waypoints.size());
    if (is_last) {
        return steer_arrive(pos, waypoints[current_index], max_speed, safe_rad, slow_radius);
    }
    return steer_seek(pos, waypoints[current_index], max_speed);
}

} // namespace vx::ai
