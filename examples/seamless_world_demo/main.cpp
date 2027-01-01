// ============================================================================
// 示例：vx_seamless_world_demo（Phase 30 魔兽世界风格无缝大世界实战演示）
// 功能：在单一连续世界坐标系下零加载无缝漫游：
//       - 跨地块后台流式高度图地形 + 地表洞穴挖洞
//       - 走进双层石炉旅店并沿楼梯登上二楼
//       - 穿过地表洞口斜坡步入地下水晶矿洞
//       - 从沙滩游入无尽之海并下潜海底神殿遗迹（水下滤镜 + 氧气条）
//       - 按 G 开启自由飞行直冲 +42m 云巅浮空岛并安全降落
// ============================================================================
import std;
import vx.core;
import vx.math;
import vx.io;
import vx.ecs;
import vx.physics;
import vx.platform;
import vx.ui;
import vx.engine;
import vx.rhi;

namespace {

struct DemoOptions {
    std::filesystem::path exe_dir{};
    std::string capture{};
    std::string view{"inn"};
    std::string model_path{};
    bool autoplay{false};
    bool headless{false};
    bool use_null{false};
    vx::u64 max_frames{0};
};

class SeamlessWorldDemoApp final : public vx::engine::Application {
public:
    explicit SeamlessWorldDemoApp(DemoOptions opts) : options_(opts) {}

protected:
    vx::Status on_mount_vfs(vx::io::VirtualFileSystem& vfs) override {
        std::error_code ec;
        auto shader_dir = options_.exe_dir / "shaders";
        portable_ = std::filesystem::is_directory(shader_dir, ec);
#if defined(VX_ENGINE_SHADER_DIR)
        if (!portable_) shader_dir = VX_ENGINE_SHADER_DIR;
#endif
        if (std::filesystem::is_directory(shader_dir, ec)) {
            if (auto st = vfs.mount("/shaders", std::make_shared<vx::io::PhysicalMount>(shader_dir, true)); !st) {
                return st;
            }
        }
#if defined(VX_PROJECT_ROOT)
        const std::filesystem::path cache_dir = std::filesystem::path{VX_PROJECT_ROOT} / "build/Cache/Models";
#else
        const std::filesystem::path cache_dir = std::filesystem::path{"Cache/Models"};
#endif
        std::filesystem::create_directories(cache_dir, ec);
        if (!ec) {
            if (auto st = vfs.mount("/cache", std::make_shared<vx::io::PhysicalMount>(cache_dir, false)); st) {
                cache_mounted_ = true;
            }
        }
        return vx::ok();
    }

    vx::Status on_init() override {
        if (cache_mounted_) {
            assets().set_model_cache_dir("/cache");
        }
        handles_ = vx::engine::setup_wow_seamless_world(
            scene(), assets(), physics(), seamless_world(), true);

        if (!options_.capture.empty()) {
            if (auto st = renderer().ensure_viewport_target(device(), assets(), 960, 540); !st) return st;
            vx::math::Vec3 eye{-7, 5.4f, 5}, target{-20, 6, -12};
            if (options_.view == "coast") { eye = {30, 4, 11}; target = {50, 0, 19}; }
            if (options_.view == "meadow") { eye = {-4, 4.4f, 7}; target = {-12, 4, 14}; }
            if (options_.view == "reef") { eye = {60, -3, 12}; target = {64, -7, 24}; }
            vx::engine::CameraComponent cam{};
            renderer().set_camera_override({.active = true,
                .view = vx::math::Mat4::look_at_rh(eye, target, vx::math::Vec3::up()),
                .proj_cull = cam.projection_matrix(16.0f / 9.0f),
                .proj_draw = cam.projection_matrix(16.0f / 9.0f, true),
                .position = eye, .fov_y_deg = cam.fov_y_deg, .near_plane = cam.near_plane});
        }

        // 若指定 --model= 或本地存在 bloodelffemale_hd.glb，自动挂载并启用 .vxskin 缓存（否则回退程序化战斗人形）
        auto glb_path = options_.model_path.empty()
            ? (options_.exe_dir / "models/bloodelffemale_hd.glb")
            : std::filesystem::path{options_.model_path};
#if defined(VX_PROJECT_ROOT)
        if (options_.model_path.empty() && !portable_) {
            glb_path = std::filesystem::path{VX_PROJECT_ROOT} / "editor/assets/bloodelffemale_hd.glb";
        }
#endif
        std::error_code ec;
        if (!glb_path.empty() && std::filesystem::exists(glb_path, ec)) {
            const std::string model_name = glb_path.filename().string();
            const std::string vfs_model_path = std::format("/models/{}", model_name);
            if (auto st = vfs().mount("/models", std::make_shared<vx::io::PhysicalMount>(glb_path.parent_path(), true)); st) {
                if (vx::engine::has_gltf_skin(vfs(), vfs_model_path)) {
                    if (auto loaded = vx::engine::load_gltf_skinned_asset_cached(
                            vfs(), vfs_model_path, assets().model_cache_dir())) {
                        auto asset = std::make_shared<vx::engine::SkeletonAsset>(std::move(loaded->asset));
                        if (auto* anim = scene().world().try_get<vx::engine::AnimatorComponent>(handles_.hero)) {
                            anim->asset = asset;
                            anim->asset_path = vfs_model_path;
                            anim->state_machine.states.clear();
                            if (auto* bounds = scene().world().try_get<vx::engine::BoundsComponent>(handles_.hero);
                                bounds && asset->bounds.is_valid()) {
                                bounds->local_bounds = asset->bounds;
                            }
                            if (auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(handles_.hero)) {
                                cc->model_yaw_offset_deg = vx::engine::estimate_model_yaw_offset_deg(*asset);
                                vx::engine::apply_character_rotation(
                                    scene().world().get<vx::engine::TransformComponent>(handles_.hero), *cc);
                                vx::engine::apply_character_locomotion(*anim, *cc);
                            }
                            vx::engine::advance_animator(*anim, 0.0f);
                            active_model_name_ = model_name;
                            vx::log::info("[SeamlessDemo] 已加载角色模型 {} | {} {:.2f} ms | 缓存 {:.2f} MiB | 随包={}",
                                          model_name,
                                          loaded->disk_hit ? "磁盘命中" : "源文件导入",
                                          loaded->load_ms,
                                          static_cast<double>(loaded->cache_bytes) / 1048576.0,
                                          portable_);
                        }
                    }
                }
            }
        }
        // 为主角启用足部贴地 IK、自动眨眼并挂载自动适配风格的右手武器
        if (auto* anim = scene().world().try_get<vx::engine::AnimatorComponent>(handles_.hero); anim && anim->asset) {
            anim->foot_ik.enabled = true;
            anim->facial.auto_blink = true;
            const auto right_pose = vx::engine::resolve_weapon_socket_pose(*anim->asset, false, false);
            const auto sword_data = vx::engine::make_cube(1.0f, {0.32f, 0.92f, 1.0f, 1.0f});
            const auto sword_mesh = *assets().get_or_create_mesh("sw_hero_blade", sword_data);
            const auto weapon_e = scene().spawn("HeroBlade")
                                      .with_scale({0.06f, 0.95f, 0.08f})
                                      .with_mesh(sword_mesh, {0.35f, 0.94f, 1.0f, 1.0f}, true, sword_data.bounds)
                                      .entity();
            scene().world().get<vx::engine::MeshRendererComponent>(weapon_e).material = {
                .metallic = 0.72f, .roughness = 0.18f, .ao = 1.0f, .emissive_strength = 1.6f,
            };
            scene().world().emplace<vx::engine::BoneSocketComponent>(weapon_e, vx::engine::BoneSocketComponent{
                .target_entity = handles_.hero,
                .target_name = "Hero",
                .bone_name = right_pose.bone_name,
                .local_offset = right_pose.local_offset,
                .local_euler_deg = right_pose.local_euler_deg,
                .enabled = true,
                .follow_rotation = true,
            });
            vx::engine::sync_bone_sockets(scene());
        }
        vx::log::info("[SeamlessDemo] 无缝大世界初始化完成: 已预热 {} 个地块, BVH 碰撞体 {} 个",
                      seamless_world().stats().loaded_tiles, physics().static_mesh_count());
        return vx::ok();
    }

    void on_shutdown() override {
        if (options_.capture.empty()) return;
        auto pixels = device().read_rgba8(renderer().viewport_color());
        if (!pixels) { vx::log::error("回读失败：{}", pixels.error().format()); return; }
        auto png = vx::engine::encode_png({960, 540, std::move(*pixels)});
        if (!png) { vx::log::error("截图编码失败"); return; }
        std::ofstream file(options_.capture, std::ios::binary);
        file.write(reinterpret_cast<const char*>(png->data()), static_cast<std::streamsize>(png->size()));
        if (!file) vx::log::error("无法保存截图：{}", options_.capture);
        else captured = true;
    }

public:
    bool captured{false};
protected:

    void on_fixed_update(vx::f64 dt) override {
        auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(handles_.hero);
        auto* tf = scene().world().try_get<vx::engine::TransformComponent>(handles_.hero);
        if (!cc || !tf) return;

        // 实时同步遥测按键
        if (window() && window()->input().is_key_pressed(vx::platform::KeyCode::F4)) {
            show_telemetry_ = !show_telemetry_;
        }

        if (!options_.autoplay) return;

        auto_timer_ += static_cast<vx::f32>(dt);
        // 自动演练：0~1s 陆地奔跑 -> 1~1.6s 传送进洞穴验证低海拔 -> 1.6~2.2s 入海潜水 -> 2.2~3.0s 飞向浮空岛
        if (auto_timer_ < 1.0f) {
            cc->move_input = {0.0f, 1.0f};
            cc->turn_input = 0.0f;
            cc->vertical_input = 0.0f;
        } else if (auto_timer_ < 1.6f) {
            if (!entered_cave_) {
                tf->set_position(vx::engine::WowLandmarkLayout::kCaveMouthCenter + vx::math::Vec3{0.0f, -12.0f, -36.0f});
                cc->velocity = vx::math::Vec3::zero();
                entered_cave_ = true;
            }
            cc->move_input = {0.0f, 0.0f};
        } else if (auto_timer_ < 2.2f) {
            if (!entered_ocean_) {
                tf->set_position(vx::engine::WowLandmarkLayout::kUnderwaterRuinsOrigin + vx::math::Vec3{0.0f, 4.0f, 0.0f});
                cc->velocity = vx::math::Vec3::zero();
                entered_ocean_ = true;
            }
            cc->move_input = {0.0f, 0.4f};
            cc->vertical_input = -0.5f;
        } else {
            if (!entered_flight_) {
                tf->set_position(vx::engine::WowLandmarkLayout::kFloatingIslandOrigin + vx::math::Vec3{0.0f, 2.0f, 0.0f});
                cc->movement_mode = vx::engine::MovementMode::Flying;
                cc->velocity = vx::math::Vec3::zero();
                entered_flight_ = true;
            }
            cc->move_input = {0.0f, 0.0f};
            cc->vertical_input = 0.35f;
        }
    }

    void on_pre_render() override {
        if (!show_spring_physics_) return;
        const auto* tf = scene().world().try_get<vx::engine::TransformComponent>(handles_.hero);
        const auto* anim = scene().world().try_get<vx::engine::AnimatorComponent>(handles_.hero);
        if (tf && anim) {
            vx::engine::draw_animator_spring_debug(*anim, tf->world_matrix, renderer().debug_draw(), true, true);
        }
    }

    void on_ui(vx::ui::UiContext& ui) override {
        const auto fb = window() ? window()->framebuffer_size() : vx::math::Vec2u{1280, 720};
        const auto lg = window() ? window()->size() : fb;
        const vx::math::Vec2 vp{static_cast<vx::f32>(lg.x), static_cast<vx::f32>(lg.y)};

        const auto& zs = seamless_world().zone_state();
        const auto& st = seamless_world().stats();
        vx::engine::SeamlessWorldHudInfo hud_info{};
        hud_info.enabled = true;
        hud_info.zone_name = zs.active_zone_name;
        hud_info.banner_zone_name = zs.banner_zone_name;
        hud_info.banner_alpha = std::clamp(zs.banner_timer / 1.2f, 0.0f, 1.0f);
        hud_info.loaded_tiles = st.loaded_tiles;
        hud_info.pending_tiles = st.pending_tiles;
        hud_info.screen_tint = zs.current_screen_tint;

        auto* tf = scene().world().try_get<vx::engine::TransformComponent>(handles_.hero);
        auto* cc = scene().world().try_get<vx::engine::CharacterControllerComponent>(handles_.hero);
        if (tf) hud_info.player_pos = tf->local.position;
        if (cc) {
            hud_info.movement_mode = cc->movement_mode;
            hud_info.head_underwater = cc->head_underwater;
            hud_info.breath_ratio = cc->max_breath_sec > 1e-4f ? (cc->breath_remaining_sec / cc->max_breath_sec) : 1.0f;
        }

        (void)vx::engine::render_wow_combat_hud(
            ui, scene(), handles_.hero, combat_state(), {0.0f, 0.0f}, vp, {}, &hud_info);

        if (show_telemetry_ && ui.begin_window("无缝大世界控制台 [F4]", {16.0f, 118.0f}, {280.0f, 290.0f}, &show_telemetry_)) {
            ui.label(std::format("当前区域: {}", zs.active_zone_name), {1.0f, 0.88f, 0.42f, 1.0f});
            ui.label(std::format("流式地块: {} | 排队: {} | 卸载: {}",
                                 st.loaded_tiles, st.pending_tiles, st.total_tiles_unloaded));
            ui.label(std::format("静态 BVH 碰撞体: {}", physics().static_mesh_count()));
            if (tf) {
                const vx::f32 gh = seamless_world().sample_ground_height(tf->local.position.x, tf->local.position.z);
                ui.label(std::format("角色坐标: ({:.1f}, {:.1f}, {:.1f})",
                                     tf->local.position.x, tf->local.position.y, tf->local.position.z));
                ui.label(std::format("当前地表高度: {:.1f} m", gh));
            }
            ui.separator();
            ui.label("快速无缝传送（零加载）：", {0.70f, 0.86f, 1.0f, 1.0f});
            auto teleport = [&](vx::math::Vec3 dst, bool fly = false) {
                if (tf) tf->set_position(dst);
                if (cc) {
                    cc->velocity = vx::math::Vec3::zero();
                    cc->movement_mode = fly ? vx::engine::MovementMode::Flying : vx::engine::MovementMode::Ground;
                }
            };
            if (ui.button("出生广场")) teleport(vx::engine::WowLandmarkLayout::kHeroSpawn);
            ui.same_line();
            if (ui.button("石炉旅店门口")) teleport(vx::engine::WowLandmarkLayout::kInnOrigin + vx::math::Vec3{0.0f, 0.2f, 7.6f});
            if (ui.button("水晶矿洞入口")) teleport(vx::engine::WowLandmarkLayout::kCaveMouthCenter + vx::math::Vec3{0.0f, 0.2f, 2.5f});
            ui.same_line();
            if (ui.button("矿洞溶洞大厅")) teleport(vx::engine::WowLandmarkLayout::kCaveMouthCenter + vx::math::Vec3{0.0f, -12.6f, -36.0f});
            if (ui.button("无尽之海 (水下遗迹)")) teleport(vx::engine::WowLandmarkLayout::kUnderwaterRuinsOrigin + vx::math::Vec3{0.0f, 4.0f, 0.0f});
            if (ui.button("云巅浮空岛 (+42m)")) teleport(vx::engine::WowLandmarkLayout::kFloatingIslandOrigin + vx::math::Vec3{0.0f, 1.2f, 0.0f});
            ui.separator();
            ui.label(std::format("角色模型: {}", active_model_name_.empty() ? "程序化战斗人形" : active_model_name_));
            ui.checkbox("显示物理/胶囊", show_spring_physics_);
            if (auto* anim = scene().world().try_get<vx::engine::AnimatorComponent>(handles_.hero)) {
                ui.checkbox("启用足部 IK", anim->foot_ik.enabled);
            }
            ui.checkbox("启用 TAA", renderer().post_process().enable_taa);
            ui.end_window();
        }
    }

private:
    DemoOptions options_{};
    bool portable_{false};
    bool cache_mounted_{false};
    bool show_spring_physics_{false};
    std::string active_model_name_{};
    vx::engine::SeamlessWowWorldHandles handles_{};
    bool show_telemetry_{true};
    vx::f32 auto_timer_{0.0f};
    bool entered_cave_{false};
    bool entered_ocean_{false};
    bool entered_flight_{false};
};

} // namespace

#if defined(_MSC_VER)
// 使用宽字符入口，支持玩家将演示解压到包含中文的目录。
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    DemoOptions opts{};
    opts.exe_dir = std::filesystem::absolute(argv[0]).parent_path();
    for (int i = 1; i < argc; ++i) {
        const auto arg = std::filesystem::path{argv[i]}.string();
        if (arg.starts_with("--capture=")) opts.capture = arg.substr(10);
        else if (arg.starts_with("--view=")) opts.view = arg.substr(7);
        else if (arg.starts_with("--model=")) opts.model_path = arg.substr(8);
        else if (arg == "--autoplay") opts.autoplay = true;
        else if (arg == "--headless") opts.headless = true;
        else if (arg == "--null") {
            opts.use_null = true;
            opts.headless = true;
        } else if (arg.starts_with("--frames=")) {
            opts.max_frames = static_cast<vx::u64>(std::stoull(std::string{arg.substr(9)}));
        }
    }

    vx::engine::EngineConfig cfg{};
    cfg.app_name = "VitaminX 无缝大世界演示 (Phase 30)";
    cfg.window_width = 1280;
    cfg.window_height = 720;
    if (!opts.capture.empty()) {
        opts.headless = true;
        if (!opts.max_frames) opts.max_frames = 10;
    }
    cfg.headless = opts.headless;
    cfg.max_frames = opts.max_frames;
    cfg.backend = opts.use_null ? vx::engine::RendererBackend::Null : vx::engine::RendererBackend::Auto;
    vx::engine::apply_default_shader_paths(cfg.renderer, "/shaders");

    SeamlessWorldDemoApp app{opts};
    const int code = app.run(cfg);
    return code == 0 && !opts.capture.empty() && !app.captured ? 2 : code;
}
