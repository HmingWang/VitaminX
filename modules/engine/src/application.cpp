module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.async;
import vx.event;
import vx.ecs;
import vx.physics;
import vx.platform;
import vx.rhi;

namespace vx::engine {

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
                                 // 1) 清理对应实体已销毁的孤儿刚体
                                 std::vector<physics::BodyHandle> orphans;
                                 physics_->for_each_body([&](physics::BodyHandle h, const physics::BodyState& b) {
                                     if (b.user_entity.is_valid() && !ctx.world.alive(b.user_entity)) {
                                         orphans.push_back(h);
                                     }
                                 });
                                 for (auto h : orphans) {
                                     (void)physics_->destroy_body(h);
                                 }

                                 // 2) 自动创建未绑定句柄的刚体，并把静态/运动学实体位置同步进物理世界
                                 ctx.world.view<TransformComponent, RigidBodyComponent>().each(
                                     [this](ecs::Entity e, TransformComponent& tf, RigidBodyComponent& rb) {
                                         auto* existing = rb.handle.is_valid() ? physics_->get_body(rb.handle) : nullptr;
                                         if (!existing) {
                                             physics::BodyState st{};
                                             st.type = rb.body_type;
                                             st.shape = rb.shape;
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
                                         existing->type = rb.body_type;
                                         existing->shape = rb.shape;
                                         existing->material = rb.material;
                                         existing->mass = rb.mass;
                                         existing->linear_damping = rb.linear_damping;
                                         existing->gravity_scale = rb.gravity_scale;
                                         existing->layer_mask = rb.layer_mask;
                                         existing->is_trigger = rb.is_trigger;
                                         existing->sync_inv_mass();
                                         if (rb.body_type != physics::BodyType::Dynamic) {
                                             existing->position = tf.local.position;
                                         }
                                     });

                                 // 3) 推进物理仿真并派发碰撞/触发器事件
                                 (void)physics_->step(static_cast<f32>(ctx.dt), &ctx.world.events());

                                 // 4) 将动态刚体位置回写到 ECS 变换组件
                                 ctx.world.view<TransformComponent, RigidBodyComponent>().each(
                                     [this](TransformComponent& tf, RigidBodyComponent& rb) {
                                         if (rb.body_type != physics::BodyType::Dynamic || !rb.handle.is_valid()) {
                                             return;
                                         }
                                         if (const auto* body = physics_->get_body(rb.handle)) {
                                             tf.set_position(body->position);
                                         }
                                     });
                             })
            .exclusive();
    }

    // 后置变换传播系统：在逻辑更新后统一刷新世界矩阵
    schedule_.add_system(ecs::Stage::PostUpdate, "engine.propagate_transforms",
                         [this](ecs::SystemContext&) {
                             scene_.update_transforms();
                         })
        .exclusive();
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
            .vulkan_compatible = (config_.backend != RendererBackend::Null),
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

    // 6. 重置物理世界并创建资产管理器与场景渲染器
    physics_ = std::make_unique<physics::PhysicsWorld>(config_.physics);
    assets_ = std::make_unique<AssetManager>(*device_, vfs_);
    register_builtin_systems();

    if (auto st = renderer_.initialize(*device_, *assets_, config_.renderer); !st) {
        shutdown();
        return st;
    }

    timer_ = time::FrameTimer(config_.fixed_time_step);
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

    while (timer_.consume_fixed_step()) {
        on_fixed_update(timer_.fixed_step_seconds());
        schedule_.run_fixed(scene_.world(), timer_.fixed_step_seconds(), jobs_.get());
    }

    on_update(dt);
    schedule_.run_frame(scene_.world(), dt, jobs_.get());

    const math::Vec2u vp_size = window_
                                    ? window_->framebuffer_size()
                                    : math::Vec2u{config_.window_width, config_.window_height};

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

    if (device_) {
        device_->wait_idle();
        renderer_.shutdown(*device_);
    }

    assets_.reset();
    physics_.reset();
    scene_.clear();
    schedule_.clear();
    device_.reset();
    window_.reset();
    jobs_.reset();
}

} // namespace vx::engine
