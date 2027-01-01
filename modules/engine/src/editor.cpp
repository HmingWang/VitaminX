module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.ecs;
import vx.audio;
import vx.ui;

namespace vx::engine {

namespace {

f32 point_to_segment_distance(math::Vec2 p, math::Vec2 a, math::Vec2 b) noexcept {
    const math::Vec2 ab = b - a;
    const f32 len_sq = math::length_sq(ab);
    if (len_sq <= 1e-6f) {
        return math::length(p - a);
    }
    const f32 t = math::saturate(math::dot(p - a, ab) / len_sq);
    return math::length(p - (a + ab * t));
}

math::Vec3 axis_unit_vector(GizmoAxis axis) noexcept {
    switch (axis) {
    case GizmoAxis::X: return {1.0f, 0.0f, 0.0f};
    case GizmoAxis::Y: return {0.0f, 1.0f, 0.0f};
    case GizmoAxis::Z: return {0.0f, 0.0f, 1.0f};
    case GizmoAxis::Uniform:
    case GizmoAxis::None: return math::Vec3::zero();
    }
    return math::Vec3::zero();
}

math::Color axis_color(GizmoAxis axis, bool highlight) noexcept {
    if (highlight) {
        return {1.0f, 0.92f, 0.24f, 1.0f};
    }
    switch (axis) {
    case GizmoAxis::X: return {0.96f, 0.28f, 0.26f, 0.96f};
    case GizmoAxis::Y: return {0.30f, 0.90f, 0.36f, 0.96f};
    case GizmoAxis::Z: return {0.26f, 0.58f, 1.00f, 0.96f};
    case GizmoAxis::Uniform:
    case GizmoAxis::None: return math::Color::white();
    }
    return math::Color::white();
}

std::string_view axis_label(GizmoAxis axis) noexcept {
    switch (axis) {
    case GizmoAxis::X: return "X";
    case GizmoAxis::Y: return "Y";
    case GizmoAxis::Z: return "Z";
    case GizmoAxis::Uniform:
    case GizmoAxis::None: return "";
    }
    return "";
}

} // namespace

math::Vec3 EditorCamera::forward() const noexcept {
    const f32 yaw = math::to_radians(yaw_deg);
    const f32 pitch = math::to_radians(pitch_deg);
    const f32 cp = std::cos(pitch);
    return math::normalize_safe(
        {-std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp},
        math::Vec3::forward());
}

math::Vec3 EditorCamera::right() const noexcept {
    return math::normalize_safe(math::cross(forward(), math::Vec3::up()), math::Vec3::right());
}

math::Vec3 EditorCamera::up() const noexcept {
    return math::normalize_safe(math::cross(right(), forward()), math::Vec3::up());
}

math::Mat4 EditorCamera::view_matrix() const noexcept {
    return math::Mat4::look_at_rh(position, position + forward(), up());
}

math::Mat4 EditorCamera::projection_matrix(f32 aspect, bool flip_y_for_vulkan) const noexcept {
    const f32 safe_aspect = aspect > 0.01f ? aspect : 16.0f / 9.0f;
    math::Mat4 proj = math::Mat4::perspective_rh_zo(
        math::to_radians(std::clamp(fov_y_deg, 15.0f, 120.0f)),
        safe_aspect,
        std::max(0.01f, near_plane),
        std::max(near_plane + 1.0f, far_plane));
    if (flip_y_for_vulkan) {
        proj[1].y = -proj[1].y;
    }
    return proj;
}

math::Ray EditorCamera::screen_point_to_ray(math::Vec2 uv, f32 aspect) const noexcept {
    const f32 safe_aspect = aspect > 0.01f ? aspect : 16.0f / 9.0f;
    const f32 ndc_x = uv.x * 2.0f - 1.0f;
    const f32 ndc_y = 1.0f - uv.y * 2.0f;
    const f32 half_h = std::tan(math::to_radians(std::clamp(fov_y_deg, 15.0f, 120.0f)) * 0.5f);
    const f32 half_w = half_h * safe_aspect;

    const math::Vec3 fwd = forward();
    const math::Vec3 r = right();
    const math::Vec3 u = up();
    const math::Vec3 dir = math::normalize_safe(fwd + r * (ndc_x * half_w) + u * (ndc_y * half_h), fwd);
    return math::Ray{position, dir};
}

void EditorCamera::rotate(f32 delta_x_px, f32 delta_y_px) noexcept {
    yaw_deg -= delta_x_px * look_sensitivity;
    pitch_deg = std::clamp(pitch_deg - delta_y_px * look_sensitivity, -89.0f, 89.0f);
}

void EditorCamera::pan(f32 delta_x_px, f32 delta_y_px) noexcept {
    position += right() * (-delta_x_px * pan_sensitivity) + up() * (delta_y_px * pan_sensitivity);
}

void EditorCamera::zoom(f32 scroll_y) noexcept {
    position += forward() * (scroll_y * 0.85f);
}

void EditorCamera::move_local(f32 forward_input, f32 right_input, f32 up_input, f32 dt, bool boost) noexcept {
    const f32 speed = move_speed * (boost ? 2.4f : 1.0f) * dt;
    position += forward() * (forward_input * speed);
    position += right() * (right_input * speed);
    position += math::Vec3::up() * (up_input * speed);
}

void EditorCamera::focus_on(math::Vec3 target, f32 distance) noexcept {
    position = target - forward() * std::max(1.5f, distance);
}

std::optional<PickResult> pick_entity_by_ray(const Scene& scene, const math::Ray& ray) {
    const auto& world = scene.world();
    const auto* tf_pool = world.find_pool<TransformComponent>();
    if (!tf_pool) {
        return std::nullopt;
    }

    std::optional<PickResult> best;
    const auto indices = tf_pool->dense_indices();
    for (u32 idx : indices) {
        const ecs::Entity e = world.entity_from_index(idx);
        if (!e.is_valid() || !world.alive(e)) {
            continue;
        }
        const auto* mr = world.try_get<MeshRendererComponent>(e);
        const auto* pl = world.try_get<PointLightComponent>(e);
        const auto* anim = world.try_get<AnimatorComponent>(e);
        const auto* pe = world.try_get<ParticleEmitterComponent>(e);
        const auto* as = world.try_get<AudioSourceComponent>(e);
        if (!mr && !pl && !anim && !pe && !as) {
            continue;
        }
        if (mr && !mr->visible) {
            continue;
        }

        const auto& tf = world.get<TransformComponent>(e);
        math::Aabb local_bounds = math::Aabb::from_center_extents(math::Vec3::zero(), {0.4f, 0.4f, 0.4f});
        if (mr) {
            if (const auto* bc = world.try_get<BoundsComponent>(e); bc && bc->local_bounds.is_valid()) {
                local_bounds = bc->local_bounds;
            } else {
                local_bounds = math::Aabb::from_center_extents(math::Vec3::zero(), {0.5f, 0.5f, 0.5f});
            }
        }
        const math::Aabb world_bounds = local_bounds.transformed(tf.world_matrix);
        if (const auto t = math::intersect_ray_aabb(ray, world_bounds); t.has_value() && *t >= 0.0f) {
            if (!best.has_value() || *t < best->distance) {
                best = PickResult{
                    .entity = e,
                    .distance = *t,
                    .hit_point = ray.at(*t),
                };
            }
        }
    }
    return best;
}

std::optional<math::Vec2> project_world_to_viewport(
    math::Vec3 world_pos,
    const math::Mat4& vp_mat,
    math::Vec2 viewport_origin,
    math::Vec2 viewport_size) noexcept {
    const math::Vec4 clip = vp_mat * math::Vec4{world_pos.x, world_pos.y, world_pos.z, 1.0f};
    if (clip.w <= 0.001f) {
        return std::nullopt;
    }
    const f32 inv_w = 1.0f / clip.w;
    const f32 ndc_x = clip.x * inv_w;
    const f32 ndc_y = clip.y * inv_w;
    return math::Vec2{
        viewport_origin.x + (ndc_x * 0.5f + 0.5f) * viewport_size.x,
        viewport_origin.y + (ndc_y * 0.5f + 0.5f) * viewport_size.y,
    };
}

math::Vec3 TransformGizmo::world_delta_to_local_delta(
    const Scene& scene,
    ecs::Entity entity,
    math::Vec3 world_delta) {
    const auto* h = scene.world().try_get<HierarchyComponent>(entity);
    if (!h || !h->parent.is_valid() || !scene.world().alive(h->parent)) {
        return world_delta;
    }
    const auto* parent_tf = scene.world().try_get<TransformComponent>(h->parent);
    if (!parent_tf) {
        return world_delta;
    }
    auto inv_res = parent_tf->world_matrix.inverse();
    if (!inv_res) {
        return world_delta;
    }
    return inv_res->transform_vector(world_delta);
}

bool TransformGizmo::draw_and_interact(
    ui::UiContext& ui,
    Scene& scene,
    ecs::Entity selected,
    const math::Vec3& camera_pos,
    const math::Mat4& view,
    const math::Mat4& proj_vulkan,
    math::Vec2 viewport_origin,
    math::Vec2 viewport_size) {
    hovered_axis_ = GizmoAxis::None;
    if (!selected.is_valid() || !scene.world().alive(selected)) {
        active_axis_ = GizmoAxis::None;
        return false;
    }
    auto* tf = scene.world().try_get<TransformComponent>(selected);
    if (!tf) {
        active_axis_ = GizmoAxis::None;
        return false;
    }

    const math::Mat4 vp = proj_vulkan * view;
    const math::Vec3 origin_w = tf->world_matrix.cols[3].xyz();
    const auto origin_2d = project_world_to_viewport(origin_w, vp, viewport_origin, viewport_size);
    if (!origin_2d.has_value()) {
        if (!ui.is_mouse_down(0)) {
            active_axis_ = GizmoAxis::None;
        }
        return false;
    }

    // 根据相机距离动态缩放 Gizmo 长度，保证屏幕像素尺寸基本恒定
    const f32 cam_dist = std::max(1.0f, math::length(origin_w - camera_pos));
    const f32 gizmo_len = cam_dist * 0.16f;
    const math::Vec2 mpos = ui.mouse_pos();
    const bool in_viewport = mpos.x >= viewport_origin.x && mpos.x <= viewport_origin.x + viewport_size.x &&
                             mpos.y >= viewport_origin.y && mpos.y <= viewport_origin.y + viewport_size.y;

    constexpr std::array<GizmoAxis, 3> kAxes = {GizmoAxis::X, GizmoAxis::Y, GizmoAxis::Z};
    std::array<std::optional<math::Vec2>, 3> ends_2d{};
    std::array<f32, 3> hit_dists{1e9f, 1e9f, 1e9f};

    if (mode_ == GizmoMode::Translate || mode_ == GizmoMode::Scale) {
        for (usize i = 0; i < 3; ++i) {
            const math::Vec3 end_w = origin_w + axis_unit_vector(kAxes[i]) * gizmo_len;
            ends_2d[i] = project_world_to_viewport(end_w, vp, viewport_origin, viewport_size);
            if (ends_2d[i].has_value()) {
                hit_dists[i] = point_to_segment_distance(mpos, *origin_2d, *ends_2d[i]);
            }
        }
    } else {
        // Rotate 模式：采样每个世界轴垂直平面上的圆环屏幕距离
        constexpr i32 kSegments = 36;
        for (usize i = 0; i < 3; ++i) {
            const math::Vec3 n = axis_unit_vector(kAxes[i]);
            const math::Vec3 u = axis_unit_vector(kAxes[(i + 1) % 3]);
            const math::Vec3 v = math::cross(n, u);
            std::optional<math::Vec2> prev;
            for (i32 s = 0; s <= kSegments; ++s) {
                const f32 ang = (static_cast<f32>(s) / static_cast<f32>(kSegments)) * math::kTwoPi;
                const math::Vec3 pt = origin_w + (u * std::cos(ang) + v * std::sin(ang)) * gizmo_len;
                const auto cur = project_world_to_viewport(pt, vp, viewport_origin, viewport_size);
                if (prev.has_value() && cur.has_value()) {
                    hit_dists[i] = std::min(hit_dists[i], point_to_segment_distance(mpos, *prev, *cur));
                }
                prev = cur;
            }
        }
    }

    if (active_axis_ == GizmoAxis::None && in_viewport) {
        f32 best_d = 12.0f;
        for (usize i = 0; i < 3; ++i) {
            if (hit_dists[i] < best_d) {
                best_d = hit_dists[i];
                hovered_axis_ = kAxes[i];
            }
        }
        if (mode_ == GizmoMode::Scale && math::length(mpos - *origin_2d) <= 9.0f)
            hovered_axis_ = GizmoAxis::Uniform;
        if (hovered_axis_ != GizmoAxis::None && ui.is_mouse_clicked(0)) {
            active_axis_ = hovered_axis_;
        }
    }

    if (active_axis_ != GizmoAxis::None && !ui.is_mouse_down(0)) {
        active_axis_ = GizmoAxis::None;
    }

    // 处理左键拖拽修改局部 Transform
    bool modified = false;
    // 按下瞬间的鼠标位移来自悬停阶段，下一帧再开始拖动。
    if (active_axis_ != GizmoAxis::None && ui.is_mouse_down(0) && !ui.is_mouse_clicked(0)) {
        const math::Vec2 delta_px = ui.mouse_delta();
        if (math::length_sq(delta_px) > 1e-6f) {
            const usize ai = static_cast<usize>(active_axis_) - 1u;
            if (mode_ == GizmoMode::Translate) {
                if (ends_2d[ai].has_value()) {
                    const math::Vec2 axis_2d = *ends_2d[ai] - *origin_2d;
                    const f32 axis_len_px = std::max(8.0f, math::length(axis_2d));
                    const math::Vec2 dir_2d = axis_2d * (1.0f / axis_len_px);
                    const f32 world_step = math::dot(delta_px, dir_2d) * (gizmo_len / axis_len_px);
                    const math::Vec3 local_delta = world_delta_to_local_delta(
                        scene, selected, axis_unit_vector(active_axis_) * world_step);
                    tf->set_position(tf->local.position + local_delta);
                    modified = true;
                }
            } else if (mode_ == GizmoMode::Scale) {
                auto ns = tf->local.scale;
                if (active_axis_ == GizmoAxis::Uniform) {
                    const f32 factor = std::exp((delta_px.x - delta_px.y) * 0.01f);
                    tf->set_scale(rescale_proportionally(ns, editor_scale_magnitude(ns) * factor));
                    modified = true;
                } else if (ends_2d[ai].has_value()) {
                    const math::Vec2 axis_2d = *ends_2d[ai] - *origin_2d;
                    const math::Vec2 dir = axis_2d * (1.0f / std::max(8.0f, math::length(axis_2d)));
                    const f32 factor = std::exp(math::dot(delta_px, dir) * 0.012f);
                    ns[ai] = std::copysign(std::clamp(std::abs(ns[ai]) * factor,
                        kMinEditorScale, kMaxEditorScale), ns[ai]);
                    tf->set_scale(ns);
                    modified = true;
                }
            } else if (mode_ == GizmoMode::Rotate) {
                const f32 angle_rad = (delta_px.x - delta_px.y) * 0.012f;
                const math::Quat dq = math::Quat::from_axis_angle(axis_unit_vector(active_axis_), angle_rad);
                tf->set_rotation((dq * tf->local.rotation).normalize());
                modified = true;
            }
        }
    }

    // 绘制 Gizmo 叠加矢量几何
    if (mode_ == GizmoMode::Translate || mode_ == GizmoMode::Scale) {
        for (usize i = 0; i < 3; ++i) {
            if (!ends_2d[i].has_value()) {
                continue;
            }
            const bool hi = (active_axis_ == kAxes[i]) || (active_axis_ == GizmoAxis::None && hovered_axis_ == kAxes[i]);
            const math::Color col = axis_color(kAxes[i], hi);
            const f32 thick = hi ? 3.8f : 2.6f;
            ui.draw_line(*origin_2d, *ends_2d[i], col, thick);

            const math::Vec2 dir = math::normalize_safe(*ends_2d[i] - *origin_2d, {1.0f, 0.0f});
            const math::Vec2 perp{-dir.y, dir.x};
            if (mode_ == GizmoMode::Translate) {
                const math::Vec2 tip = *ends_2d[i] + dir * 10.0f;
                const math::Vec2 b1 = *ends_2d[i] - dir * 2.0f + perp * 5.0f;
                const math::Vec2 b2 = *ends_2d[i] - dir * 2.0f - perp * 5.0f;
                ui.draw_triangle_filled(tip, b1, b2, col);
            } else {
                ui.draw_circle_filled(*ends_2d[i], hi ? 6.0f : 4.8f, col, 12);
            }
            ui.draw_text_at(*ends_2d[i] + dir * 13.0f - math::Vec2{4.0f, 7.0f}, axis_label(kAxes[i]), col);
        }
        const bool uniform = active_axis_ == GizmoAxis::Uniform || hovered_axis_ == GizmoAxis::Uniform;
        ui.draw_circle_filled(*origin_2d, mode_ == GizmoMode::Scale ? 8.0f : 4.5f,
                              axis_color(GizmoAxis::Uniform, uniform), 16);
        if (uniform) ui.draw_text_at(*origin_2d + math::Vec2{12, 12}, "等比缩放", axis_color(GizmoAxis::Uniform, true));
    } else {
        constexpr i32 kSegments = 40;
        for (usize i = 0; i < 3; ++i) {
            const bool hi = (active_axis_ == kAxes[i]) || (active_axis_ == GizmoAxis::None && hovered_axis_ == kAxes[i]);
            const math::Color col = axis_color(kAxes[i], hi);
            const f32 thick = hi ? 3.4f : 2.0f;
            const math::Vec3 n = axis_unit_vector(kAxes[i]);
            const math::Vec3 u = axis_unit_vector(kAxes[(i + 1) % 3]);
            const math::Vec3 v = math::cross(n, u);
            std::optional<math::Vec2> prev;
            for (i32 s = 0; s <= kSegments; ++s) {
                const f32 ang = (static_cast<f32>(s) / static_cast<f32>(kSegments)) * math::kTwoPi;
                const math::Vec3 pt = origin_w + (u * std::cos(ang) + v * std::sin(ang)) * gizmo_len;
                const auto cur = project_world_to_viewport(pt, vp, viewport_origin, viewport_size);
                if (prev.has_value() && cur.has_value()) {
                    ui.draw_line(*prev, *cur, col, thick);
                }
                prev = cur;
            }
        }
    }

    return modified;
}

Status PlaySessionSnapshot::capture(
    const Scene& scene,
    ecs::Entity selected,
    const PostProcessConfig* post_process) {
    scene_json_ = scene.to_json();
    selected_index_ = -1;
    if (selected.is_valid() && scene.world().alive(selected)) {
        if (const auto* tf_pool = scene.world().find_pool<TransformComponent>()) {
            const auto indices = tf_pool->dense_indices();
            i64 order = 0;
            for (u32 idx : indices) {
                const ecs::Entity e = scene.world().entity_from_index(idx);
                if (!e.is_valid()) continue;
                if (e == selected) {
                    selected_index_ = order;
                    break;
                }
                ++order;
            }
        }
    }
    if (post_process != nullptr) {
        post_process_ = *post_process;
    } else {
        post_process_.reset();
    }
    active_ = true;
    return ok();
}

Result<ecs::Entity> PlaySessionSnapshot::restore(
    Scene& scene,
    AssetManager* assets,
    audio::AudioEngine* audio,
    const io::VirtualFileSystem* vfs,
    PostProcessConfig* post_process) {
    if (!active_) {
        return err(ErrorCode::NotFound, "当前没有激活的 PIE 运行态快照");
    }
    if (auto st = scene.from_json(scene_json_, assets, audio, vfs); !st) {
        return std::unexpected(st.error());
    }
    if (post_process != nullptr && post_process_.has_value()) {
        *post_process = *post_process_;
    }

    ecs::Entity restored_selected = ecs::Entity::invalid();
    if (selected_index_ >= 0) {
        if (const auto* tf_pool = scene.world().find_pool<TransformComponent>()) {
            const auto indices = tf_pool->dense_indices();
            i64 order = 0;
            for (u32 idx : indices) {
                const ecs::Entity e = scene.world().entity_from_index(idx);
                if (!e.is_valid()) continue;
                if (order == selected_index_) {
                    restored_selected = e;
                    break;
                }
                ++order;
            }
        }
    }
    clear();
    return restored_selected;
}

void PlaySessionSnapshot::clear() noexcept {
    active_ = false;
    scene_json_ = io::JsonValue::object();
    selected_index_ = -1;
    post_process_.reset();
}

EditorLogBuffer::EditorLogBuffer(usize max_records)
    : sink_(std::make_shared<log::MemorySink>(max_records)) {}

void EditorLogBuffer::attach_to_default_logger() {
    if (!attached_ && sink_) {
        log::default_logger().add_sink(sink_);
        attached_ = true;
    }
}

std::vector<log::Record> EditorLogBuffer::records() const {
    return sink_ ? sink_->records() : std::vector<log::Record>{};
}

usize EditorLogBuffer::count() const {
    return sink_ ? sink_->count() : 0;
}

void EditorLogBuffer::clear() {
    if (sink_) {
        sink_->clear();
    }
}

void UndoStack::push(UndoAction action) {
    redo_stack_.clear();
    undo_stack_.push_back(std::move(action));
    if (undo_stack_.size() > max_steps_) {
        undo_stack_.erase(undo_stack_.begin());
    }
}

bool UndoStack::undo() {
    if (undo_stack_.empty()) {
        return false;
    }
    UndoAction act = std::move(undo_stack_.back());
    undo_stack_.pop_back();
    if (act.undo) {
        act.undo();
    }
    redo_stack_.push_back(std::move(act));
    return true;
}

bool UndoStack::redo() {
    if (redo_stack_.empty()) {
        return false;
    }
    UndoAction act = std::move(redo_stack_.back());
    redo_stack_.pop_back();
    if (act.redo) {
        act.redo();
    }
    undo_stack_.push_back(std::move(act));
    return true;
}

void UndoStack::clear() noexcept {
    undo_stack_.clear();
    redo_stack_.clear();
}

} // namespace vx::engine
