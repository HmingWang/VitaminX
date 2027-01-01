module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.async;
import vx.event;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.ai;
import vx.platform;
import vx.ui;
import vx.script;
import vx.rhi;

namespace vx::engine {

namespace {

// 按实体局部缩放变换碰撞体几何尺寸，与 ColliderShape::compute_world_aabb 语义保持一致
physics::ColliderShape scale_collider_shape(
    const physics::ColliderShape& local_shape,
    const math::Vec3& scale) noexcept {
    const math::Vec3 abs_scale{
        std::max(0.001f, math::abs_f32(scale.x)),
        std::max(0.001f, math::abs_f32(scale.y)),
        std::max(0.001f, math::abs_f32(scale.z)),
    };
    const math::Vec3 offset = local_shape.center_offset * abs_scale;
    switch (local_shape.type) {
    case physics::ShapeType::Sphere: {
        const f32 max_s = std::max({abs_scale.x, abs_scale.y, abs_scale.z});
        return physics::ColliderShape::make_sphere(local_shape.radius * max_s, offset);
    }
    case physics::ShapeType::Box:
        return physics::ColliderShape::make_box(local_shape.half_extents * abs_scale, offset);
    case physics::ShapeType::Capsule: {
        const f32 r = local_shape.radius * std::max(abs_scale.x, abs_scale.z);
        const f32 hh = local_shape.half_height * abs_scale.y;
        return physics::ColliderShape::make_capsule(r, hh, offset);
    }
    }
    return local_shape;
}

} // namespace

bool has_vulkan_backend() noexcept {
    return detail::has_vulkan_backend_impl();
}

Application::~Application() {
    shutdown();
}

void Application::register_builtin_systems() {
    schedule_.clear();

    // 固定步长运动学积分系统：更新位置与欧拉角旋转
    schedule_.add_system(ecs::Stage::FixedUpdate, "engine.integrate_velocity",
                         [](ecs::SystemContext& ctx) {
                             const f32 dt = static_cast<f32>(ctx.dt);
                             ctx.world.view<TransformComponent, VelocityComponent>().each(
                                 [dt](TransformComponent& tf, VelocityComponent& vel) {
                                     if (math::length_sq(vel.linear) > 0.0f) {
                                         tf.local.position += vel.linear * dt;
                                         tf.dirty = true;
                                     }
                                     if (math::length_sq(vel.angular_euler) > 0.0f) {
                                         const math::Quat dq = math::Quat::from_euler_xyz(vel.angular_euler * dt);
                                         tf.local.rotation = (dq * tf.local.rotation).normalize();
                                         tf.dirty = true;
                                     }
                                 });
                         })
        .reads<VelocityComponent>()
        .writes<TransformComponent>();

    // 物理步进与 ECS 双向同步系统（仅在 enable_physics 开启时生效）
    if (config_.enable_physics) {
        schedule_.add_system(ecs::Stage::FixedUpdate, "engine.physics_step",
                             [this](ecs::SystemContext& ctx) {
                                 // 1) 清理对应实体已销毁的孤儿刚体与静态三角网格碰撞体
                                 std::vector<physics::BodyHandle> orphans;
                                 physics_->for_each_body([&](physics::BodyHandle h, const physics::BodyState& b) {
                                     if (b.user_entity.is_valid() && !ctx.world.alive(b.user_entity)) {
                                         orphans.push_back(h);
                                     }
                                 });
                                 for (auto h : orphans) {
                                     (void)physics_->destroy_body(h);
                                 }

                                 std::vector<physics::MeshColliderHandle> mesh_orphans;
                                 physics_->for_each_static_mesh([&](physics::MeshColliderHandle h, const auto& sm) {
                                     if (sm.user_entity.is_valid() && !ctx.world.alive(sm.user_entity)) {
                                         mesh_orphans.push_back(h);
                                     }
                                 });
                                 for (auto h : mesh_orphans) {
                                     (void)physics_->remove_static_mesh(h);
                                 }

                                 // 1b) 同步静态三角网格 BVH 碰撞组件
                                 ctx.world.view<TransformComponent, MeshColliderComponent>().each(
                                     [this](ecs::Entity e, TransformComponent& tf, MeshColliderComponent& mc) {
                                         if (!mc.enabled || !mc.bvh || mc.bvh->empty()) {
                                             if (mc.handle.is_valid()) {
                                                 (void)physics_->remove_static_mesh(mc.handle);
                                                 mc.handle = physics::MeshColliderHandle::invalid();
                                             }
                                             return;
                                         }
                                         const bool exists_in_physics =
                                             mc.handle.is_valid() && physics_->has_static_mesh(mc.handle);
                                         if (!exists_in_physics) {
                                             const math::Mat4 wm = tf.dirty ? tf.local.to_mat4() : tf.world_matrix;
                                             mc.handle = physics_->add_static_mesh(mc.bvh, wm, mc.layer_mask, e);
                                             mc.dirty = false;
                                         } else if (mc.dirty || tf.dirty) {
                                             const math::Mat4 wm = tf.dirty ? tf.local.to_mat4() : tf.world_matrix;
                                             (void)physics_->update_static_mesh(mc.handle, wm, mc.layer_mask);
                                             mc.dirty = false;
                                         }
                                     });

                                 // 2) 自动创建未绑定句柄的刚体，并把静态/运动学实体位置同步进物理世界（应用 TransformComponent::local.scale）
                                 ctx.world.view<TransformComponent, RigidBodyComponent>().each(
                                     [this, &ctx](ecs::Entity e, TransformComponent& tf, RigidBodyComponent& rb) {
                                         const auto* cc = ctx.world.try_get<CharacterControllerComponent>(e);
                                         const bool driven_by_cc = (cc != nullptr && cc->enabled);
                                         const physics::BodyType effective_type =
                                             driven_by_cc ? physics::BodyType::Kinematic : rb.body_type;
                                         const physics::ColliderShape world_shape =
                                             scale_collider_shape(rb.shape, tf.local.scale);

                                         auto* existing = rb.handle.is_valid() ? physics_->get_body(rb.handle) : nullptr;
                                         if (!existing) {
                                             physics::BodyState st{};
                                             st.type = effective_type;
                                             st.shape = world_shape;
                                             st.material = rb.material;
                                             st.position = tf.local.position;
                                             st.mass = rb.mass;
                                             st.linear_damping = rb.linear_damping;
                                             st.gravity_scale = rb.gravity_scale;
                                             st.layer_mask = rb.layer_mask;
                                             st.is_trigger = rb.is_trigger;
                                             st.user_entity = e;
                                             rb.handle = physics_->create_body(st);
                                             return;
                                         }
                                         existing->type = effective_type;
                                         existing->shape = world_shape;
                                         existing->material = rb.material;
                                         existing->mass = rb.mass;
                                         existing->linear_damping = rb.linear_damping;
                                         existing->gravity_scale = rb.gravity_scale;
                                         existing->layer_mask = rb.layer_mask;
                                         existing->is_trigger = rb.is_trigger;
                                         existing->sync_inv_mass();
                                         if (effective_type != physics::BodyType::Dynamic) {
                                             existing->position = tf.local.position;
                                         }
                                     });

                                 // 3) 推进物理仿真并派发碰撞/触发器事件
                                 (void)physics_->step(static_cast<f32>(ctx.dt), &ctx.world.events());

                                 // 4) 将动态刚体位置回写到 ECS 变换组件（跳过由 CharacterController 驱动的实体）
                                 ctx.world.view<TransformComponent, RigidBodyComponent>().each(
                                     [this, &ctx](ecs::Entity e, TransformComponent& tf, RigidBodyComponent& rb) {
                                         if (rb.body_type != physics::BodyType::Dynamic || !rb.handle.is_valid()) {
                                             return;
                                         }
                                         if (const auto* cc = ctx.world.try_get<CharacterControllerComponent>(e);
                                             cc != nullptr && cc->enabled) {
                                             return;
                                         }
                                         if (const auto* body = physics_->get_body(rb.handle)) {
                                             tf.set_position(body->position);
                                         }
                                     });
                             })
            .exclusive();

        // 第三人称胶囊体角色控制器步进系统（在物理步进后执行）
        schedule_.add_system(ecs::Stage::FixedUpdate, "engine.character_controller_step",
                             [this](ecs::SystemContext& ctx) {
                                 const f32 dt = static_cast<f32>(ctx.dt);
                                 const bool allow_input = window_ != nullptr && !(ui_ && ui_->wants_text_input());
                                 const bool allow_mouse = allow_input &&
                                                          (gameplay_mouse_allowed_override_ || !(ui_ && ui_->wants_capture_mouse()));
                                 ctx.world.view<TransformComponent, CharacterControllerComponent>().each(
                                     [this, &ctx, dt, allow_input, allow_mouse](ecs::Entity e, TransformComponent& tf, CharacterControllerComponent& cc) {
                                         if (!cc.enabled) return;
                                         if (cc.accept_input && allow_input) {
                                             const auto& input = window_->input();
                                             if (cc.control_mode == CharacterControlMode::WowMmo) {
                                                 const bool lmb = allow_mouse && input.is_mouse_down(platform::MouseButton::Left);
                                                 const bool rmb = allow_mouse && input.is_mouse_down(platform::MouseButton::Right);
                                                 f32 fwd = actions_.axis_value(input, "MoveY");
                                                 if (lmb && rmb) {
                                                     fwd = 1.0f;
                                                 }
                                                 if (fwd < -0.1f) {
                                                     cc.auto_run = false;
                                                 }
                                                 const f32 ad = actions_.axis_value(input, "MoveX");
                                                 const f32 qe = (input.is_key_down(platform::KeyCode::E) ? 1.0f : 0.0f) -
                                                                (input.is_key_down(platform::KeyCode::Q) ? 1.0f : 0.0f);
                                                 cc.move_input = {0.0f, fwd};
                                                 cc.sprint_requested = actions_.is_action_down(input, "Sprint");
                                                 if (rmb) {
                                                     cc.mouse_steer_active = true;
                                                     cc.turn_input = 0.0f;
                                                     cc.strafe_input = std::clamp(ad + qe, -1.0f, 1.0f);
                                                 } else {
                                                     cc.mouse_steer_active = false;
                                                     cc.turn_input = -ad;
                                                     cc.strafe_input = qe;
                                                 }
                                             } else {
                                                 cc.move_input = actions_.axis_2d(input, "MoveX", "MoveY");
                                                 cc.turn_input = 0.0f;
                                                 cc.strafe_input = 0.0f;
                                                 cc.mouse_steer_active = false;
                                                 cc.sprint_requested = actions_.is_action_down(input, "Sprint");
                                             }
                                             const f32 up_in = input.is_key_down(platform::KeyCode::Space) ? 1.0f : 0.0f;
                                             const f32 down_in = (input.is_key_down(platform::KeyCode::X) ||
                                                                  input.is_key_down(platform::KeyCode::LeftCtrl))
                                                                     ? 1.0f
                                                                     : 0.0f;
                                             cc.vertical_input = up_in - down_in;
                                         }
                                         auto* anim = ctx.world.try_get<AnimatorComponent>(e);
                                         const auto water_sample = seamless_world_.query_water_at(scene_, tf.local.position);
                                         const auto from = tf.local.position;
                                         const bool grounded = cc.grounded;
                                         if (const auto* fighter = ctx.world.try_get<CombatantComponent>(e);
                                             fighter && fighter->action.dodge_left > 0 && cc.movement_mode == MovementMode::Ground) {
                                             // 通过原角色碰撞解算后撤，不能穿墙。
                                             const f32 yaw = cc.facing_yaw_rad;
                                             cc.velocity.x = -std::sin(yaw) * 11.0f;
                                             cc.velocity.z = -std::cos(yaw) * 11.0f;
                                         }
                                         step_character_controller(tf, cc, anim, *physics_, dt, e, &water_sample);
                                         cc.sample_height(from.y, tf.local.position.y, grounded && cc.grounded, dt);
                                         cc.sample_horizontal(from, tf.local.position);
                                     });
                             })
            .exclusive();
    }

    // 后置变换传播系统：在逻辑更新后统一刷新世界矩阵
    schedule_.add_system(ecs::Stage::PostUpdate, "engine.propagate_transforms",
                         [this](ecs::SystemContext&) {
                             scene_.update_render_transforms(static_cast<f32>(timer_.interpolation_alpha()));
                         })
        .exclusive();

    // 弹簧臂防穿墙相机同步系统（依赖最新目标世界矩阵）
    schedule_.add_system(ecs::Stage::PostUpdate, "engine.spring_arm_camera_sync",
                         [this](ecs::SystemContext& ctx) {
                             if (!physics_) return;
                             const f32 dt = static_cast<f32>(ctx.dt);
                             const bool allow_text = window_ != nullptr && !(ui_ && ui_->wants_text_input());
                             const bool allow_mouse = allow_text &&
                                                      (gameplay_mouse_allowed_override_ || !(ui_ && ui_->wants_capture_mouse()));
                             ctx.world.view<TransformComponent, SpringArmCameraComponent>().each(
                                 [this, dt, allow_text, allow_mouse](
                                     ecs::Entity e, TransformComponent& tf, SpringArmCameraComponent& arm) {
                                     if (!arm.enabled) return;
                                     arm.steer_dragging = false;
                                     arm.orbit_dragging = false;
                                     if (arm.accept_input && allow_text) {
                                         const auto& input = window_->input();
                                         const f32 look_x = actions_.axis_value(input, "LookX");
                                         const f32 look_y = actions_.axis_value(input, "LookY");
                                         if (std::abs(look_x) > 1e-4f || std::abs(look_y) > 1e-4f) {
                                             arm.add_look_delta(
                                                 -look_x * arm.gamepad_look_speed_deg * dt,
                                                 look_y * arm.gamepad_look_speed_deg * dt);
                                         }
                                         if (allow_mouse) {
                                             const bool lmb = input.is_mouse_down(platform::MouseButton::Left);
                                             const bool rmb = input.is_mouse_down(platform::MouseButton::Right);
                                             if (arm.wow_camera_mode) {
                                                 arm.steer_dragging = rmb;
                                                 arm.orbit_dragging = lmb && !rmb;
                                                 if (lmb || rmb) {
                                                     const auto md = input.mouse_delta();
                                                     arm.add_look_delta(
                                                         -md.x * arm.mouse_sensitivity,
                                                         -md.y * arm.mouse_sensitivity);
                                                 }
                                             } else if (rmb) {
                                                 const auto md = input.mouse_delta();
                                                 arm.add_look_delta(
                                                     -md.x * arm.mouse_sensitivity,
                                                     -md.y * arm.mouse_sensitivity);
                                             }
                                             const f32 wheel = input.scroll_delta().y;
                                             if (std::abs(wheel) > 1e-4f) {
                                                 arm.add_zoom_delta(wheel);
                                             }
                                         }
                                     }
                                     if (const auto* target_cc = scene_.world().try_get<CharacterControllerComponent>(arm.target_entity)) {
                                         if (target_cc->landing_impact > 0.35f) {
                                             arm.camera_shake_trauma = std::max(arm.camera_shake_trauma, target_cc->landing_impact * 0.32f);
                                         }
                                     }
                                     arm.camera_shake_trauma = std::max(arm.camera_shake_trauma, combat_state_.camera_shake_trauma);
                                     step_spring_arm_camera(scene_.world(), *physics_, e, tf, arm, dt);
                                 });
                         })
        .exclusive();

    // 无缝流式大世界更新与多区域环境光照平滑过渡（置于弹簧臂相机同步之后，确保与渲染器读取同帧最新相机位置）
    schedule_.add_system(ecs::Stage::PostUpdate, "engine.seamless_world_update",
                         [this](ecs::SystemContext& ctx) {
                             math::Vec3 focus_pos = math::Vec3::zero();
                             bool has_focus = false;
                             ctx.world.view<TransformComponent, CharacterControllerComponent>().each(
                                 [&](const TransformComponent& tf, const CharacterControllerComponent& cc) {
                                     if (!has_focus && cc.enabled) {
                                         focus_pos = tf.local.position;
                                         has_focus = true;
                                     }
                                 });
                             math::Vec3 cam_pos = focus_pos;
                             if (renderer_.camera_override().active) {
                                 cam_pos = renderer_.camera_override().position;
                                 if (!has_focus) {
                                     focus_pos = cam_pos;
                                     has_focus = true;
                                 }
                             } else if (const auto cam_e = scene_.find_primary_camera()) {
                                 if (const auto* ctf = ctx.world.try_get<TransformComponent>(*cam_e)) {
                                     cam_pos = ctf->world_matrix.cols[3].xyz();
                                     if (!has_focus) {
                                         focus_pos = cam_pos;
                                         has_focus = true;
                                     }
                                 }
                             }
                             if (!has_focus) return;
                             seamless_world_.update(
                                 scene_,
                                 *assets_,
                                 jobs_.get(),
                                 physics_.get(),
                                 &renderer_,
                                 focus_pos,
                                 cam_pos,
                                 static_cast<f32>(ctx.dt));
                         })
        .exclusive();

    // 战斗系统推进（技能冷却、施法读条、弹道投射物、AI 敌怪闭环、VFX 与飘字）
    schedule_.add_system(ecs::Stage::Update, "engine.combat_update",
                         [this](ecs::SystemContext& ctx) {
                             step_combat_system(scene_, combat_state_, static_cast<f32>(ctx.dt), audio_.get(), physics_.get());
                             step_rpg_system(scene_, rpg_items_, static_cast<f32>(ctx.dt), rpg_rng_, &combat_state_);
                         })
        .exclusive();

    // 骨骼动画推进系统（含距离分级 LOD 节流、交叉融合、状态机转移、动态面部表情与时间轴事件）
    schedule_.add_system(ecs::Stage::Update, "engine.animation_update",
                         [this](ecs::SystemContext& ctx) {
                             const f32 dt = static_cast<f32>(ctx.dt);
                             bool has_cam = false;
                             math::Vec3 cam_pos = math::Vec3::zero();
                             if (const auto cam_e = scene_.find_primary_camera(); cam_e && ctx.world.alive(*cam_e)) {
                                 if (const auto* cam_tf = ctx.world.try_get<TransformComponent>(*cam_e)) {
                                     cam_pos = cam_tf->world_matrix.cols[3].xyz();
                                     has_cam = true;
                                 }
                             }
                             ctx.world.view<TransformComponent, AnimatorComponent>().each(
                                 [this, &ctx, dt, has_cam, cam_pos](ecs::Entity e, const TransformComponent& tf, AnimatorComponent& anim) {
                                     const f32 anim_dt = ctx.world.has<CombatantComponent>(e)
                                                             ? (dt * combat_state_.effective_time_scale())
                                                             : dt;
                                     const auto* cc = ctx.world.try_get<CharacterControllerComponent>(e);
                                     const f32 dist = has_cam ? math::length(tf.world_matrix.cols[3].xyz() - cam_pos) : 0.0f;
                                     const auto lod_dec = evaluate_animation_lod(anim, dist, anim_dt, !has_cam || cc != nullptr);

                                     bool grounded = true;
                                     f32 landing_drop = 0.0f;
                                     if (cc != nullptr) {
                                         grounded = cc->grounded;
                                         landing_drop = cc->landing_impact * 0.14f;
                                         if (lod_dec.run_spring_physics) {
                                             inject_spring_motion_and_wind(
                                                 anim,
                                                 tf.world_matrix,
                                                 cc->velocity,
                                                 cc->movement_mode == MovementMode::Swimming,
                                                 dt);
                                             if (cc->landing_impact > 0.35f) {
                                                 add_spring_impulse(anim, tf.world_matrix, {0.0f, -cc->landing_impact * 6.0f, 0.0f});
                                             }
                                         }
                                     }
                                     if (const auto* combat = ctx.world.try_get<CombatantComponent>(e)) {
                                         if (combat->action.flash > 0.01f) {
                                             trigger_animator_hit_flash(
                                                 anim,
                                                 {1.0f, 0.36f, 0.28f, 1.0f},
                                                 std::min(1.0f, combat->action.flash * 5.0f));
                                             if (anim.facial.auto_combat_expression) {
                                                 set_facial_preset(anim.facial, FacialPreset::Pain, 0.45f);
                                             }
                                         } else if (anim.facial.auto_combat_expression &&
                                                    anim.facial.expression_hold_timer <= 0.0f &&
                                                    (combat->is_casting ||
                                                     combat->action.move == BattleMove::Light ||
                                                     combat->action.move == BattleMove::Heavy)) {
                                             set_facial_preset(anim.facial, FacialPreset::Focused, 0.30f);
                                         }
                                     }
                                     if (!lod_dec.should_evaluate) {
                                         return;
                                     }
                                     advance_animator(anim, lod_dec.eval_dt);
                                     if (lod_dec.run_ik) {
                                         apply_character_ik(anim, tf, physics_.get(), lod_dec.eval_dt, e, grounded, landing_drop);
                                     }
                                     if (audio_ != nullptr && !anim.fired_events.empty()) {
                                         for (const auto& ev : anim.fired_events) {
                                             std::string lower_ev;
                                             lower_ev.reserve(ev.size());
                                             for (char ch : ev) {
                                                 lower_ev.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
                                             }
                                             if (lower_ev.find("footstep") == std::string::npos) continue;
                                             const bool is_land = (lower_ev.find("land") != std::string::npos);
                                             const std::string_view key = is_land ? "vx_footstep_land" : "vx_footstep_step";
                                             audio::AudioClipHandle clip = audio_->find_clip(key);
                                             if (!clip.is_valid()) {
                                                 clip = audio_->register_clip(
                                                     std::string{key},
                                                     audio::make_impact_sfx(is_land ? 0.13f : 0.065f, 48000, is_land ? 115.0f : 165.0f));
                                             }
                                             if (clip.is_valid()) {
                                                 (void)audio_->play(clip, {
                                                     .bus = audio::AudioBus::Sfx,
                                                     .volume = is_land ? 0.42f : 0.22f,
                                                     .spatial = true,
                                                     .position = tf.world_matrix.cols[3].xyz(),
                                                 });
                                             }
                                         }
                                     }
                                 });
                             ctx.world.view<AnimatorComponent>().each(
                                 [this, &ctx, dt](ecs::Entity e, AnimatorComponent& anim) {
                                     if (!ctx.world.has<TransformComponent>(e)) {
                                         const f32 anim_dt = ctx.world.has<CombatantComponent>(e)
                                                                 ? (dt * combat_state_.effective_time_scale())
                                                                 : dt;
                                         advance_animator(anim, anim_dt);
                                     }
                                 });
                         })
        .exclusive();

    // 骨骼挂点同步系统（将 Socket 实体吸附到目标骨骼节点）
    schedule_.add_system(ecs::Stage::PostUpdate, "engine.bone_socket_sync",
                         [this](ecs::SystemContext&) {
                             sync_bone_sockets(scene_);
                         })
        .exclusive();

    // AI A* 寻路与航点跟随系统
    schedule_.add_system(ecs::Stage::Update, "engine.nav_agent_update",
                         [this](ecs::SystemContext& ctx) {
                             const f32 dt = static_cast<f32>(ctx.dt);
                             ctx.world.view<TransformComponent, NavAgentComponent>().each(
                                 [this, dt](TransformComponent& tf, NavAgentComponent& nav) {
                                     if (!nav.enabled) return;
                                     if (!nav.has_start_saved) {
                                         nav.start_position = tf.local.position;
                                         nav.has_start_saved = true;
                                     }
                                     if (nav.repath_requested || nav.path.empty()) {
                                         auto forward_path = scene_.nav_grid().find_path_world(
                                             tf.local.position, nav.target_position, true);
                                         if (nav.loop_patrol && forward_path.waypoints.size() >= 2) {
                                             auto back_path = scene_.nav_grid().find_path_world(
                                                 nav.target_position, nav.start_position, true);
                                             for (usize i = 1; i < back_path.waypoints.size(); ++i) {
                                                 forward_path.waypoints.push_back(back_path.waypoints[i]);
                                             }
                                         }
                                         nav.path = std::move(forward_path);
                                         nav.current_waypoint = 0;
                                         nav.repath_requested = false;
                                     }
                                     if (nav.path.empty()) return;
                                     const auto st = ai::steer_follow_path(
                                         tf.local.position,
                                         nav.path.waypoints,
                                         nav.current_waypoint,
                                         nav.move_speed,
                                         nav.arrival_radius,
                                         std::max(nav.arrival_radius * 2.5f, 1.0f),
                                         nav.loop_patrol);
                                     if (!st.arrived) {
                                         tf.set_position(tf.local.position + st.linear_velocity * dt);
                                         tf.set_rotation(math::Quat::from_axis_angle(math::Vec3::up(), st.desired_yaw_rad));
                                     }
                                 });
                         })
        .exclusive();

    // 3D 粒子发射与运动系统
    schedule_.add_system(ecs::Stage::Update, "engine.particle_update",
                         [](ecs::SystemContext& ctx) {
                             const f32 dt = static_cast<f32>(ctx.dt);
                             ctx.world.view<TransformComponent, ParticleEmitterComponent>().each(
                                 [dt](const TransformComponent& tf, ParticleEmitterComponent& em) {
                                     update_particle_emitter(em, tf.world_matrix.cols[3].xyz(), dt);
                                 });
                         })
        .reads<TransformComponent>()
        .writes<ParticleEmitterComponent>();

    // Lua 5.4 脚本热重载与 on_update 回调系统
    schedule_.add_system(ecs::Stage::Update, "engine.script_update",
                         [this](ecs::SystemContext& ctx) {
                             if (!scripts_ || !scripts_->is_initialized()) return;
                             const f64 dt = ctx.dt;
                             ctx.world.view<ScriptComponent>().each([this, dt](ecs::Entity e, ScriptComponent& sc) {
                                 if (!sc.enabled || sc.script_path.empty()) return;
                                 if (auto rel = scripts_->reload_if_changed(vfs_, sc.script_path)) {
                                     sc.loaded_hash = scripts_->script_hash(sc.script_path);
                                 }
                                 if (scripts_->has_global("on_update")) {
                                     const std::array<script::ScriptValue, 2> args = {
                                         script::ScriptValue{static_cast<f64>(e.raw())},
                                         script::ScriptValue{dt},
                                     };
                                     (void)scripts_->call_global("on_update", args);
                                 }
                             });
                         })
        .exclusive();

    // 音频空间同步系统：在世界矩阵刷新后同步听者姿态与音频源位置
    if (config_.enable_audio) {
        schedule_.add_system(ecs::Stage::PostUpdate, "engine.audio_sync",
                             [this](ecs::SystemContext& ctx) {
                                 if (!audio_ || !audio_->is_initialized()) {
                                     return;
                                 }

                                 // 1) 优先查找主 AudioListenerComponent，否则回退至主 CameraComponent
                                 bool found_listener = false;
                                 math::Mat4 listener_world = math::Mat4::identity();
                                 ctx.world.view<TransformComponent, AudioListenerComponent>().each(
                                     [&](const TransformComponent& tf, const AudioListenerComponent& listener) {
                                         if (!found_listener && listener.primary) {
                                             listener_world = tf.world_matrix;
                                             found_listener = true;
                                         }
                                     });
                                 if (!found_listener) {
                                     ctx.world.view<TransformComponent, CameraComponent>().each(
                                         [&](const TransformComponent& tf, const CameraComponent& cam) {
                                             if (!found_listener && cam.primary) {
                                                 listener_world = tf.world_matrix;
                                                 found_listener = true;
                                             }
                                         });
                                 }
                                 if (found_listener) {
                                     const math::Vec3 pos{
                                         listener_world.cols[3].x,
                                         listener_world.cols[3].y,
                                         listener_world.cols[3].z,
                                     };
                                     const math::Vec3 raw_fwd{
                                         -listener_world.cols[2].x,
                                         -listener_world.cols[2].y,
                                         -listener_world.cols[2].z,
                                     };
                                     const math::Vec3 raw_up{
                                         listener_world.cols[1].x,
                                         listener_world.cols[1].y,
                                         listener_world.cols[1].z,
                                     };
                                     audio_->set_listener({
                                         .position = pos,
                                         .forward = math::normalize_safe(raw_fwd, math::Vec3::forward()),
                                         .up = math::normalize_safe(raw_up, math::Vec3::up()),
                                     });
                                 }

                                 // 2) 自动启动 play_on_start 音频源并实时同步空间位置与音量
                                 ctx.world.view<TransformComponent, AudioSourceComponent>().each(
                                     [this](const TransformComponent& tf, AudioSourceComponent& src) {
                                         const math::Vec3 world_pos{
                                             tf.world_matrix.cols[3].x,
                                             tf.world_matrix.cols[3].y,
                                             tf.world_matrix.cols[3].z,
                                         };
                                         if (src.play_on_start && !src.started) {
                                             if (!src.clip.is_valid() && !src.clip_asset.empty()) {
                                                 src.clip = resolve_audio_clip(*audio_, &vfs_, src.clip_asset);
                                             }
                                             if (src.clip.is_valid()) {
                                                 src.active_voice = audio_->play(src.clip, {
                                                     .bus = src.bus,
                                                     .volume = src.volume,
                                                     .pitch = src.pitch,
                                                     .looping = src.looping,
                                                     .spatial = src.spatial,
                                                     .position = world_pos,
                                                     .min_distance = src.min_distance,
                                                     .max_distance = src.max_distance,
                                                 });
                                                 src.started = true;
                                                 return;
                                             }
                                         }
                                         if (src.active_voice.is_valid()) {
                                             if (audio_->is_playing(src.active_voice)) {
                                                 (void)audio_->set_voice_position(src.active_voice, world_pos);
                                                 (void)audio_->set_voice_volume(src.active_voice, src.volume);
                                             } else {
                                                 src.active_voice = audio::VoiceHandle::invalid();
                                             }
                                         }
                                     });
                             })
            .exclusive();
    }
}

Status Application::initialize(const EngineConfig& config) {
    if (initialized_) {
        return ok();
    }

    config_ = config;
    quit_requested_ = false;
    frame_index_ = 0;
    last_stats_ = {};

    register_builtin_components();

    // 1. 启动工作窃取任务系统
    jobs_ = std::make_unique<async::JobSystem>(config_.job_threads);

    // 2. 允许派生类在创建渲染管线前挂载 VFS 目录
    if (auto st = on_mount_vfs(vfs_); !st) {
        shutdown();
        return st;
    }

    // 3. 按需创建窗口（无头模式跳过窗口创建）
    if (!config_.headless) {
        auto win_res = platform::create_window({
            .title = config_.app_name,
            .width = config_.window_width,
            .height = config_.window_height,
            .resizable = config_.resizable,
            .fullscreen = config_.fullscreen,
            .vulkan_compatible = (config_.backend != RendererBackend::Null),
            .dark_title_bar = config_.dark_title_bar,
        });
        if (!win_res) {
            shutdown();
            return std::unexpected(win_res.error());
        }
        window_ = std::move(*win_res);
    }

    // 4. 创建 RHI 渲染设备
    bool use_vulkan = false;
    if (config_.backend == RendererBackend::Vulkan) {
        use_vulkan = true;
    } else if (config_.backend == RendererBackend::Auto) {
        use_vulkan = has_vulkan_backend();
    }

    if (use_vulkan) {
        auto dev_res = detail::create_vulkan_backend_device(
            config_.app_name,
            window_.get(),
            config_.enable_validation,
            config_.vsync);
        if (!dev_res) {
            if (config_.backend == RendererBackend::Vulkan) {
                shutdown();
                return std::unexpected(dev_res.error());
            }
            log::warn("[Engine] Vulkan 设备不可用，自动回退到 Null 后端: {}", dev_res.error().format());
            device_ = rhi::create_null_device("VitaminX Null Fallback");
        } else {
            device_ = std::move(*dev_res);
        }
    } else {
        device_ = rhi::create_null_device("VitaminX Null Adapter");
    }

    // 5. 监听窗口尺寸变化并通知 RHI 重建交换链
    if (window_) {
        resize_conn_ = window_->events().subscribe_scoped<platform::WindowResizeEvent>(
            [this](const platform::WindowResizeEvent& e) {
                if (device_) {
                    device_->on_resize(e.framebuffer_width, e.framebuffer_height);
                }
            });
    }

    // 6. 重置物理世界、音频引擎并创建资产管理器与场景渲染器
    physics_ = std::make_unique<physics::PhysicsWorld>(config_.physics);
    audio_ = std::make_unique<audio::AudioEngine>();
    audio::AudioConfig audio_cfg = config_.audio;
    // 禁用音频或无头模式下使用 Auto 时强制切换至 Null，避免 CI/测试触碰硬件声卡
    if (!config_.enable_audio ||
        (config_.headless && audio_cfg.backend == audio::AudioBackend::Auto)) {
        audio_cfg.backend = audio::AudioBackend::Null;
    }
    if (auto st = audio_->initialize(audio_cfg); !st) {
        shutdown();
        return st;
    }
    assets_ = std::make_unique<AssetManager>(*device_, vfs_);
    async_loader_ = std::make_unique<AsyncAssetLoader>(*jobs_, vfs_, *assets_);
    if (actions_.is_empty()) {
        actions_.register_default_bindings();
    }
    scripts_ = std::make_unique<script::ScriptEngine>();
    if (auto st = scripts_->initialize(); st) {
        if (auto bind_st = bind_engine_script_api(*scripts_, ScriptApiContext{
                .scene = &scene_,
                .physics = physics_.get(),
                .audio = audio_.get(),
                .vfs = &vfs_,
                .assets = assets_.get(),
                .window = window_.get(),
                .script_events = &script_events_,
                .actions = &actions_,
                .combat = &combat_state_,
                .seamless_world = &seamless_world_,
                .registry = &reflect::TypeRegistry::global(),
            });
            !bind_st) {
            log::warn("[Script] 绑定引擎脚本 API 失败: {}", bind_st.error().format());
        }
    }
    register_builtin_systems();

    if (auto st = renderer_.initialize(*device_, *assets_, config_.renderer); !st) {
        shutdown();
        return st;
    }

    timer_ = time::FrameTimer(config_.fixed_time_step);
    ui_ = std::make_unique<ui::UiContext>();
    if (config_.enable_ui) {
        if (auto st = ui_->initialize(config_.ui_font_size, config_.ui_font_path); !st) {
            log::warn("[UI] ImGui 初始化失败: {}", st.error().format());
        }
    }
    overlay_.set_config(config_.overlay);
    overlay_.reset();
    hot_reloader_.set_poll_interval(config_.hot_reload_interval_sec);
    last_overlay_stats_ = {};
    initialized_ = true;

    if (auto st = on_init(); !st) {
        shutdown();
        return st;
    }

    scene_.update_transforms();
    return ok();
}

bool Application::should_quit() const noexcept {
    if (quit_requested_) {
        return true;
    }
    if (window_ && window_->should_close()) {
        return true;
    }
    if (config_.max_frames > 0 && frame_index_ >= config_.max_frames) {
        return true;
    }
    return false;
}

Status Application::step_frame() {
    if (!initialized_) {
        return err(ErrorCode::InternalError, "Application 尚未初始化");
    }

    time::ScopedProfile frame_prof("engine_frame");

    if (window_) {
        window_->poll_events();
        if (window_->should_close()) {
            quit_requested_ = true;
            return ok();
        }
    }

    // 使用 ceil 防止 1/60s 等循环小数转纳秒时向下截断（如 16666666ns < 1/60s）导致无头模式漏掉固定步进
    const i64 headless_step_ns = std::max<i64>(
        1, static_cast<i64>(std::ceil(config_.fixed_time_step * 1'000'000'000.0)));
    const f64 dt = config_.headless
                       ? timer_.advance(time::Duration::from_nanoseconds(headless_step_ns))
                       : timer_.tick();

    // 逐帧捕获跳跃/攻击/步行切换/自动奔跑瞬时边沿，避免高刷帧漏键或多固定步重复触发
    if (!simulation_paused_ && window_ != nullptr && !(ui_ && ui_->wants_text_input())) {
        const auto& input = window_->input();
        const bool allow_mouse = gameplay_mouse_allowed_override_ || !(ui_ && ui_->wants_capture_mouse());
        const bool jump_pressed = actions_.is_action_pressed(input, "Jump");
        const bool attack_pressed = actions_.is_action_pressed(input, "Attack");
        const bool walk_toggle_pressed =
            input.is_key_pressed(platform::KeyCode::LeftAlt) ||
            input.is_key_pressed(platform::KeyCode::Z);
        const bool auto_run_pressed =
            input.is_key_pressed(platform::KeyCode::R) ||
            (allow_mouse && input.is_mouse_pressed(platform::MouseButton::Middle));
        const bool tab_pressed = input.is_key_pressed(platform::KeyCode::Tab);
        const bool esc_pressed = input.is_key_pressed(platform::KeyCode::Escape);
        const bool flight_toggle_pressed = input.is_key_pressed(platform::KeyCode::G);
        i32 skill_slot_pressed = -1;
        if (input.is_key_pressed(platform::KeyCode::Num1)) skill_slot_pressed = 0;
        else if (input.is_key_pressed(platform::KeyCode::Num2)) skill_slot_pressed = 1;
        else if (input.is_key_pressed(platform::KeyCode::Num3)) skill_slot_pressed = 2;
        else if (input.is_key_pressed(platform::KeyCode::Num4)) skill_slot_pressed = 3;

        else if (input.is_key_pressed(platform::KeyCode::Num5)) skill_slot_pressed = 4;
        else if (input.is_key_pressed(platform::KeyCode::Num6)) skill_slot_pressed = 5;
        else if (input.is_key_pressed(platform::KeyCode::Num7)) skill_slot_pressed = 6;
        else if (input.is_key_pressed(platform::KeyCode::Num8)) skill_slot_pressed = 7;
        else if (input.is_key_pressed(platform::KeyCode::Num9)) skill_slot_pressed = 8;

        scene_.world().view<CharacterControllerComponent, CombatantComponent>().each(
            [&](const CharacterControllerComponent& ctrl, CombatantComponent& fighter) {
                if (!ctrl.enabled || !ctrl.accept_input || !fighter.battle.enabled) return;
                auto& keys = fighter.action.input;
                keys.pressed = {input.is_key_pressed(platform::KeyCode::J), input.is_key_pressed(platform::KeyCode::K),
                                input.is_key_pressed(platform::KeyCode::I), input.is_key_pressed(platform::KeyCode::L),
                                input.is_key_pressed(platform::KeyCode::U)};
                keys.guard_down = input.is_key_down(platform::KeyCode::L);
                keys.heavy_down = input.is_key_down(platform::KeyCode::K);
            });
        if (jump_pressed || attack_pressed || walk_toggle_pressed || auto_run_pressed ||
            tab_pressed || esc_pressed || flight_toggle_pressed || skill_slot_pressed >= 0) {
            std::vector<ecs::Entity> pending_attack_cast_entities;
            std::vector<std::pair<ecs::Entity, usize>> pending_skill_casts;
            scene_.world().view<CharacterControllerComponent>().each(
                [&](ecs::Entity e, CharacterControllerComponent& cc) {
                    if (!cc.enabled || !cc.accept_input) return;
                    if (jump_pressed) cc.jump_requested = true;
                    if (walk_toggle_pressed) cc.walk_toggle = !cc.walk_toggle;
                    if (auto_run_pressed) cc.auto_run = !cc.auto_run;
                    if (flight_toggle_pressed) cc.flight_toggle_requested = true;
                    if (tab_pressed) {
                        (void)cycle_combat_target(scene_.world(), e);
                    }
                    if (esc_pressed) {
                        clear_combat_target(scene_.world(), e);
                    }
                    if (skill_slot_pressed >= 0) {
                        pending_skill_casts.emplace_back(e, static_cast<usize>(skill_slot_pressed));
                    }
                    if (attack_pressed) {
                        if (const auto* combat = scene_.world().try_get<CombatantComponent>(e);
                            combat != nullptr && !combat->skills.empty()) {
                            pending_attack_cast_entities.push_back(e);
                        } else {
                            cc.attack_requested = true;
                        }
                    }
                });
            for (const auto& [e, slot] : pending_skill_casts) {
                if (const auto* fighter = scene_.world().try_get<CombatantComponent>(e))
                    (void)try_cast_skill(scene_, e, fighter->resolve_slot(slot), &combat_state_, audio_.get());
            }
            for (const ecs::Entity e : pending_attack_cast_entities) {
                if (!try_cast_skill(scene_, e, 0, &combat_state_, audio_.get())) {
                    if (auto* cc = scene_.world().try_get<CharacterControllerComponent>(e)) {
                        cc->attack_requested = true;
                    }
                }
            }
        }
    }

    while (timer_.consume_fixed_step()) {
        if (!simulation_paused_) {
            on_fixed_update(timer_.fixed_step_seconds());
            schedule_.run_fixed(scene_.world(), timer_.fixed_step_seconds(), jobs_.get());
        }
    }

    on_update(dt);
    if (!simulation_paused_) {
        schedule_.run_frame(scene_.world(), dt, jobs_.get());
    } else {
        scene_.update_transforms();
    }

    // 资产热重载节流轮询与异步资产主线程上传
    if (config_.enable_hot_reload) {
        (void)hot_reloader_.poll_if_due(dt, vfs_, *assets_, &scene_.world().events());
    }
    if (async_loader_) {
        (void)async_loader_->poll_uploads(4);
    }

    const math::Vec2u vp_size = window_
                                    ? window_->framebuffer_size()
                                    : math::Vec2u{config_.window_width, config_.window_height};
    const math::Vec2u logical_size = window_
                                         ? window_->size()
                                         : math::Vec2u{config_.window_width, config_.window_height};

    // 构建交互式 UI 绘制列表（逻辑坐标布局 + 物理 DPI 字体光栅化）
    if (config_.enable_ui && ui_) {
        static const platform::InputState kEmptyInput{};
        const auto& ui_input = window_ ? window_->input() : kEmptyInput;
        const f32 dpi_scale = logical_size.x > 0
                                  ? std::clamp(static_cast<f32>(vp_size.x) / static_cast<f32>(logical_size.x), 1.0f, 3.0f)
                                  : 1.0f;
        ui_->begin_frame(
            ui_input,
            {static_cast<f32>(logical_size.x), static_cast<f32>(logical_size.y)},
            static_cast<f32>(dt),
            dpi_scale);
        on_ui(*ui_);
        ui_->end_frame();
        if (window_) {
            // 仅在编辑文本框时启用系统输入法，平时保持物理按键直通
            window_->set_text_input_enabled(ui_->wants_text_input());
        }
        if (simulation_paused_) {
            scene_.update_transforms();
        }
    }

    on_pre_render();

    // 若存在挥砍刀光拖尾则自动提交渲染
    if (!combat_state_.slash_trails.empty()) {
        draw_combat_slash_trails(renderer_.debug_draw(), combat_state_);
    }

    // 记录帧耗时并按需绘制内置调试覆盖层（性能/Profiler/反射检查器）
    overlay_.record_frame_time_ms(static_cast<f32>(dt * 1000.0));
    if (overlay_.config().show_perf_hud || overlay_.config().show_inspector_hud) {
        last_overlay_stats_ = overlay_.render(
            renderer_.renderer2d(),
            *assets_,
            vp_size,
            last_stats_,
            timer_,
            time::Profiler::global(),
            scene_,
            inspected_entity_,
            physics_ ? physics_->body_count() : 0,
            audio_ ? audio_->stats().active_voices : 0);
    }

    // 推进水面等持续环境着色器时间（编辑态与运行态均保持海浪自然流动）
    renderer_.advance_time(static_cast<f32>(std::clamp(dt, 0.0, 0.1)));

    // 在 begin_frame() 之前同步 ImGui 1.93 动态纹理并提交本帧绘制列表
    if (config_.enable_ui && ui_) {
        const auto tex_ops = ui_->take_texture_ops();
        if (!tex_ops.empty()) {
            renderer_.ui_renderer().sync_textures(*device_, *assets_, tex_ops);
        }
        if (!ui_->draw_data().empty()) {
            renderer_.ui_renderer().submit(ui_->draw_data(), vp_size);
        }
    }

    auto cmd_res = device_->begin_frame();
    if (!cmd_res) {
        if (cmd_res.error().code == ErrorCode::Timeout) {
            return ok();
        }
        return std::unexpected(cmd_res.error());
    }

    auto stats_res = renderer_.render_scene(*device_, *assets_, scene_, *cmd_res, vp_size);
    if (!stats_res) {
        (void)device_->end_frame();
        return std::unexpected(stats_res.error());
    }
    last_stats_ = std::move(*stats_res);

    if (auto st = device_->end_frame(); !st) {
        return std::unexpected(st.error());
    }

    ++frame_index_;
    return ok();
}

int Application::run(const EngineConfig& config) {
    if (auto st = initialize(config); !st) {
        log::error("[Engine] 初始化失败: {}", st.error().format());
        return 1;
    }

    while (!should_quit()) {
        if (auto st = step_frame(); !st) {
            log::error("[Engine] 帧执行失败: {}", st.error().format());
            shutdown();
            return 1;
        }
    }

    shutdown();
    return 0;
}

void Application::shutdown() {
    if (initialized_) {
        on_shutdown();
        initialized_ = false;
    }

    resize_conn_.disconnect();
    hot_reloader_.clear();
    overlay_.reset();
    inspected_entity_ = ecs::Entity::invalid();
    last_overlay_stats_ = {};

    if (device_) {
        device_->wait_idle();
        seamless_world_.reset(scene_, assets_.get(), physics_.get());
        scene_.world().view<AnimatorComponent>().each([this](AnimatorComponent& anim) {
            destroy_gpu_skinned_mesh(*device_, anim.gpu_mesh);
        });
        renderer_.shutdown(*device_);
    } else {
        seamless_world_.reset(scene_, nullptr, physics_.get());
    }

    audio_.reset();
    ui_.reset();
    scripts_.reset();
    script_events_.clear();
    combat_state_.clear();
    async_loader_.reset();
    assets_.reset();
    physics_.reset();
    scene_.clear();
    schedule_.clear();
    device_.reset();
    window_.reset();
    jobs_.reset();
}

} // namespace vx::engine
