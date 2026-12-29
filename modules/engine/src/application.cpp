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
import vx.platform;
import vx.ui;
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
                                         if (src.play_on_start && !src.started && src.clip.is_valid()) {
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
    register_builtin_systems();

    if (auto st = renderer_.initialize(*device_, *assets_, config_.renderer); !st) {
        shutdown();
        return st;
    }

    timer_ = time::FrameTimer(config_.fixed_time_step);
    ui_ = std::make_unique<ui::UiContext>();
    uploaded_ui_font_version_ = 0;
    ui_font_texture_ = TextureAssetHandle::invalid();
    if (config_.enable_ui) {
        if (!config_.ui_font_path.empty()) {
            if (auto st = ui_->font().load_truetype_vfs(vfs_, config_.ui_font_path, 18.0f); !st) {
                if (auto fs_st = ui_->font().load_truetype_file(config_.ui_font_path, 18.0f); !fs_st) {
                    log::warn("[UI] 指定字体加载失败 ({}), 自动回退系统字体", config_.ui_font_path);
                    ui_->font().load_system_default(18.0f);
                }
            }
        } else {
            ui_->font().load_system_default(18.0f);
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

    while (timer_.consume_fixed_step()) {
        on_fixed_update(timer_.fixed_step_seconds());
        schedule_.run_fixed(scene_.world(), timer_.fixed_step_seconds(), jobs_.get());
    }

    on_update(dt);
    schedule_.run_frame(scene_.world(), dt, jobs_.get());

    // 资产热重载节流轮询（通过 VFS 内容哈希检测）
    if (config_.enable_hot_reload) {
        (void)hot_reloader_.poll_if_due(dt, vfs_, *assets_, &scene_.world().events());
    }

    const math::Vec2u vp_size = window_
                                    ? window_->framebuffer_size()
                                    : math::Vec2u{config_.window_width, config_.window_height};
    const math::Vec2u logical_size = window_
                                         ? window_->size()
                                         : math::Vec2u{config_.window_width, config_.window_height};

    // 构建交互式 UI 绘制列表（使用逻辑窗口尺寸以保证 HiDPI 鼠标命中精确一致）
    if (config_.enable_ui && ui_) {
        static const platform::InputState kEmptyInput{};
        const auto& ui_input = window_ ? window_->input() : kEmptyInput;
        ui_->begin_frame(
            ui_input,
            {static_cast<f32>(logical_size.x), static_cast<f32>(logical_size.y)},
            static_cast<f32>(dt));
        on_ui(*ui_);
        ui_->end_frame();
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

    // 在 begin_frame() 之前同步动态字体图集纹理至 GPU，严禁渲染通道内提交上传缓冲
    if (config_.enable_ui && ui_ && !ui_->draw_list().empty()) {
        if (!ui_font_texture_.is_valid() || ui_->font().atlas_version() != uploaded_ui_font_version_) {
            device_->wait_idle();
            if (!ui_font_texture_.is_valid()) {
                auto tex_res = assets_->create_texture(
                    "__vx_ui_font_atlas",
                    ui_->font().width(),
                    ui_->font().height(),
                    ui_->font().rgba8_bytes(),
                    rhi::Format::R8G8B8A8_Unorm);
                if (tex_res) {
                    ui_font_texture_ = *tex_res;
                    uploaded_ui_font_version_ = ui_->font().atlas_version();
                }
            } else if (const auto* gpu_tex = assets_->get_texture(ui_font_texture_)) {
                if (device_->write_texture(gpu_tex->texture, ui_->font().rgba8_bytes())) {
                    uploaded_ui_font_version_ = ui_->font().atlas_version();
                }
            }
        }

        auto& r2d = renderer_.renderer2d();
        if (!r2d.has_begun()) {
            r2d.begin(Renderer2D::screen_projection(
                static_cast<f32>(logical_size.x), static_cast<f32>(logical_size.y)));
        }
        const bool use_nearest = !ui_->font().is_truetype_loaded();
        for (const auto& q : ui_->draw_list()) {
            r2d.draw_sprite({
                .position = {q.rect.x, q.rect.y},
                .size = {q.rect.w, q.rect.h},
                .uv_min = q.uv_min,
                .uv_max = q.uv_max,
                .tint = q.color,
                .texture = q.is_text ? ui_font_texture_ : TextureAssetHandle::invalid(),
                .layer = 1200 + q.layer,
                .nearest_filter = q.is_text ? use_nearest : false,
            });
        }
        r2d.end();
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
        renderer_.shutdown(*device_);
    }

    audio_.reset();
    ui_.reset();
    ui_font_texture_ = TextureAssetHandle::invalid();
    uploaded_ui_font_version_ = 0;
    assets_.reset();
    physics_.reset();
    scene_.clear();
    schedule_.clear();
    device_.reset();
    window_.reset();
    jobs_.reset();
}

} // namespace vx::engine
