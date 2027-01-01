// ============================================================================
// 模块分区：vx.engine:renderer（HDR PBR 场景渲染器：IBL / CSM / SSAO / FXAA）
// 功能：通过多 Pass RenderGraph 编排完整现代 3D 渲染管线：
//       1) shadow_map     — 3 级联 PSSM CSM D32_Float 图集（3x3 PCF 软阴影）；
//       2) scene_hdr      — R16G16B16A16_Float HDR 场景（HDR/程序化天空盒 + 多贴图 PBR
//                           + 真实 Split-Sum IBL + 64 骨骼蒙皮 + 叠加发光 3D 粒子）；
//          motion_vectors — 为移动刚体和蒙皮角色记录屏幕位移与上一帧深度；
//       3) ssao / blur    — 半分辨率深度重构 SSAO + 5x5 双边滤波去噪；
//       4) bloom_*        — 半分辨率软阈值亮度提取 + 9-tap 可分离高斯模糊；
//       5) tonemap        — SSAO 调制 + Bloom 叠加 + 曝光 + ACES Filmic 色调映射；
//       6) fxaa           — FXAA 3.11 屏幕空间抗锯齿输出至离屏视口或交换链；
//       7) overlay        — 叠加 DebugDraw 线框、Renderer2D 与 Dear ImGui UI。
// 核心接口：
//   GpuPointLight（32B）, SceneUniformData（592B）, DrawPushConstants（112B）
//   SsaoUniformData（160B）, SkyboxPushConstants（128B）, ShadowPushConstants（64B）
//   PostProcessConfig, RenderStats, SceneRendererConfig, CameraOverride, SceneRenderer
// 依赖：vx.core, vx.math, vx.io, vx.rhi, :components, :assets, :loaders, :ibl,
//       :scene, :debug_draw, :renderer2d, :ui_renderer, :animation, :particles
// 用法：
//   import vx.engine;
//   renderer.load_environment_hdr(device, vfs, "/workspace/editor/assets/studio_sunset.hdr");
//   auto stats = renderer.render_scene(device, assets, scene, cmd, {1280, 720});
// ============================================================================
export module vx.engine:renderer;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.rhi;
import :components;
import :assets;
import :loaders;
import :ibl;
import :scene;
import :debug_draw;
import :renderer2d;
import :ui_renderer;
import :animation;
import :particles;

export namespace vx::engine {

inline constexpr usize kMaxPointLights = 4;

// GPU 点光源数据布局：32B
struct GpuPointLight {
    math::Vec4 position_range{0.0f, 0.0f, 0.0f, 0.0f};
    math::Vec4 color_intensity{1.0f, 1.0f, 1.0f, 0.0f};
};

static_assert(std::is_trivially_copyable_v<GpuPointLight> && sizeof(GpuPointLight) == 32);

// 每帧全局场景 Uniform 布局：64 + 64 + 192 + 16*9 + 128 = 592B
struct SceneUniformData {
    math::Mat4 view_proj{math::Mat4::identity()};
    math::Mat4 view{math::Mat4::identity()};
    std::array<math::Mat4, kMaxShadowCascades> light_view_proj{
        math::Mat4::identity(), math::Mat4::identity(), math::Mat4::identity()};
    math::Vec4 cascade_splits{8.0f, 22.0f, 55.0f, 0.0f};          // x=s0, y=s1, z=s2, w=debug_csm
    math::Vec4 dir_light_dir_intensity{0.45f, 0.82f, 0.35f, 2.4f};
    math::Vec4 dir_light_color_ambient{1.0f, 0.96f, 0.90f, 0.16f};
    math::Vec4 camera_pos_light_count{0.0f, 1.8f, 5.5f, 0.0f};
    math::Vec4 shadow_params{0.002f, 1.0f / 3072.0f, 1.0f, 1.0f / 1024.0f}; // x=bias, y=1/atlas_w, z=active, w=1/atlas_h
    math::Vec4 env_params{1.0f, 0.65f, 1.0f, 0.0f};               // x=hdr_output, y=env_intensity, z=exposure, w=use_ibl_maps
    math::Vec4 sky_zenith{0.08f, 0.22f, 0.50f, 1.0f};
    math::Vec4 sky_horizon{0.50f, 0.66f, 0.86f, 1.0f};
    math::Vec4 sky_ground{0.08f, 0.09f, 0.12f, 1.0f};
    std::array<GpuPointLight, kMaxPointLights> point_lights{};
};

static_assert(std::is_trivially_copyable_v<SceneUniformData> && sizeof(SceneUniformData) == 592);

// SSAO Uniform 布局：64 + 64 + 16 + 16 = 160B
struct SsaoUniformData {
    math::Mat4 proj{math::Mat4::identity()};
    math::Mat4 inv_proj{math::Mat4::identity()};
    math::Vec4 params{0.65f, 0.025f, 1.25f, 1.0f};      // x=radius, y=bias, z=intensity, w=enabled
    math::Vec4 screen_size{640.0f, 360.0f, 1.0f / 640.0f, 1.0f / 360.0f};
};

static_assert(std::is_trivially_copyable_v<SsaoUniformData> && sizeof(SsaoUniformData) == 160);

// 每绘制调用 PBR 推送常量布局：64 + 16 + 16 + 16 = 112B
struct DrawPushConstants {
    math::Mat4 model{math::Mat4::identity()};
    math::Vec4 base_color{1.0f, 1.0f, 1.0f, 1.0f};
    math::Vec4 pbr_params{0.0f, 0.5f, 1.0f, 0.0f};   // x=metallic, y=roughness, z=ao, w=emissive
    math::Vec4 extra_params{1.0f, 0.0f, 0.0f, 0.0f}; // x=normal_scale
};

static_assert(std::is_trivially_copyable_v<DrawPushConstants> && sizeof(DrawPushConstants) == 112);

// 天空盒推送常量布局：64 + 16*4 = 128B
struct SkyboxPushConstants {
    math::Mat4 inv_view_proj{math::Mat4::identity()};
    math::Vec4 sun_dir_intensity{0.45f, 0.82f, 0.35f, 2.4f};
    math::Vec4 sky_zenith{0.08f, 0.22f, 0.50f, 1.0f};
    math::Vec4 sky_horizon{0.50f, 0.66f, 0.86f, 1.0f};
    math::Vec4 sky_ground{0.08f, 0.09f, 0.12f, 0.0f}; // w > 0.5 时采样 HDR 全景贴图

    // 天空位于无穷远，投影前先移除相机平移，避免远处的世界坐标改变采样方向。
    static constexpr math::Mat4 view_projection(math::Mat4 view, const math::Mat4& projection) noexcept {
        view.cols[3] = {0.0f, 0.0f, 0.0f, 1.0f};
        return projection * view;
    }
};

static_assert(std::is_trivially_copyable_v<SkyboxPushConstants> && sizeof(SkyboxPushConstants) == 128);

// 水体渲染推送常量布局：64 + 16*4 = 128B
struct WaterPushConstants {
    math::Mat4 model{math::Mat4::identity()};
    math::Vec4 shallow_color{0.08f, 0.58f, 0.68f, 0.72f};
    math::Vec4 deep_color{0.02f, 0.14f, 0.28f, 0.94f};
    math::Vec4 wave_params{0.0f, 0.24f, 1.25f, 0.0f};      // x=time_sec, y=wave_amplitude, z=wave_speed, w=surface_y
    math::Vec4 optical_params{0.85f, 0.03f, 1.15f, 0.0f};  // x=foam_strength, y=fresnel_bias, z=spec_intensity, w=camera_underwater
};

static_assert(std::is_trivially_copyable_v<WaterPushConstants> && sizeof(WaterPushConstants) == 128);

// 阴影 Pass 推送常量布局：64B
struct ShadowPushConstants {
    math::Mat4 light_mvp{math::Mat4::identity()};
};

static_assert(std::is_trivially_copyable_v<ShadowPushConstants> && sizeof(ShadowPushConstants) == 64);

// 骨骼调色板 Uniform 布局：256 * 64 = 16384B
struct SkinUniformData {
    std::array<math::Mat4, kDrawSkinJoints> joints{};
};

static_assert(std::is_trivially_copyable_v<SkinUniformData> && sizeof(SkinUniformData) == 16384);

// 环境与 HDR 后处理可调参数
struct PostProcessConfig {
    bool enable_hdr{true};
    bool enable_skybox{true};
    bool use_hdr_skybox{false};
    bool enable_bloom{true};
    bool enable_ssao{true};
    bool enable_fxaa{true};
    bool enable_taa{true};
    bool enable_temporal_jitter{true};
    bool enable_water_optics{true};
    bool enable_contact_shadows{true};
    f32 fog_density{0.0045f};
    f32 cloud_cover{0.46f};
    f32 focus_distance{16.0f};
    f32 aperture{0.045f};
    f32 saturation{1.07f};
    f32 vegetation_distance{54.0f};
    f32 vegetation_density{1.0f};
    f32 sun_cycle_seconds{0.0f}; // 零值保留场景设置的日照方向
    bool visualize_csm_cascades{false};
    f32 exposure{1.05f};
    f32 bloom_threshold{0.95f};
    f32 bloom_knee{0.35f};
    f32 bloom_intensity{0.45f};
    f32 env_intensity{0.75f};
    f32 ssao_radius{0.65f};
    f32 ssao_bias{0.025f};
    f32 ssao_intensity{1.25f};
    f32 fxaa_contrast_threshold{0.0312f};
    f32 fxaa_relative_threshold{0.125f};
    f32 fxaa_subpix_quality{0.75f};
    math::Color sky_zenith{0.08f, 0.22f, 0.50f, 1.0f};
    math::Color sky_horizon{0.50f, 0.66f, 0.86f, 1.0f};
    math::Color sky_ground{0.08f, 0.09f, 0.12f, 1.0f};

    // 采样偏移属于视口的后处理设置，切换场景相机时保持不变。
    constexpr math::Vec2 temporal_jitter(u32 frame) const noexcept {
        if (!enable_taa || !enable_temporal_jitter) return {};
        constexpr math::Vec2 samples[]{
            {0, -0.167f}, {-0.25f, 0.167f}, {0.25f, -0.389f}, {-0.375f, -0.056f},
            {0.125f, 0.278f}, {-0.125f, -0.278f}, {0.375f, 0.056f}, {-0.438f, 0.389f},
        };
        return samples[frame % std::size(samples)];
    }
};

// 单帧渲染统计信息
struct RenderStats {
    u32 total_renderables{0};
    u32 visible_draw_calls{0};
    u32 skinned_draw_calls{0};
    u32 motion_draw_calls{0};
    u32 particle_count{0};
    u32 culled_count{0};
    u32 skinned_culled_count{0};
    u32 distance_culled_count{0};
    u32 state_changes_avoided{0};
    u32 triangle_count{0};
    u32 point_light_count{0};
    u32 shadow_draw_calls{0};
    u32 debug_line_count{0};
    u32 sprite_count{0};
    u32 sprite_batch_count{0};
    u32 ui_draw_cmd_count{0};
    u32 ui_vertex_count{0};
    std::vector<std::string> executed_passes{};
};

// 场景渲染器配置
struct SceneRendererConfig {
    math::Color clear_color{0.06f, 0.07f, 0.11f, 1.0f};
    math::Vec3 light_direction{0.45f, 0.82f, 0.35f};
    math::Color dir_light_color{1.0f, 0.96f, 0.90f, 1.0f};
    f32 dir_light_intensity{2.4f};
    f32 ambient_strength{0.16f};
    bool enable_frustum_culling{true};
    bool enable_backface_culling{true};
    bool enable_shadows{true};
    f32 max_draw_distance{0.0f}; // 大于 0 时对中小静态物体启用距离剔除
    u32 shadow_map_size{1024};
    f32 shadow_ortho_extent{10.0f};
    f32 shadow_max_distance{55.0f};
    f32 shadow_bias{0.0018f};
    PostProcessConfig post_process{};
    std::string vertex_shader_path{};
    std::string fragment_shader_path{};
    std::string skinned_vertex_shader_path{};
    std::string motion_vertex_shader_path{};
    std::string skinned_motion_vertex_shader_path{};
    std::string motion_fragment_shader_path{};
    std::string shadow_vertex_shader_path{};
    std::string debug_vertex_shader_path{};
    std::string debug_fragment_shader_path{};
    std::string sprite_vertex_shader_path{};
    std::string sprite_fragment_shader_path{};
    std::string ui_vertex_shader_path{};
    std::string ui_fragment_shader_path{};
    std::string skybox_vertex_shader_path{};
    std::string skybox_fragment_shader_path{};
    std::string fullscreen_vertex_shader_path{};
    std::string post_bright_fragment_shader_path{};
    std::string post_blur_fragment_shader_path{};
    std::string post_ssao_fragment_shader_path{};
    std::string post_ssao_blur_fragment_shader_path{};
    std::string post_tonemap_fragment_shader_path{};
    std::string post_fxaa_fragment_shader_path{};
    std::string particle_vertex_shader_path{};
    std::string particle_fragment_shader_path{};
    std::string water_vertex_shader_path{};
    std::string water_fragment_shader_path{};
};

// 外部相机覆盖（供编辑器自由漫游相机使用）
struct CameraOverride {
    bool active{false};
    math::Mat4 view{math::Mat4::identity()};
    math::Mat4 proj_cull{math::Mat4::identity()};
    math::Mat4 proj_draw{math::Mat4::identity()};
    math::Vec3 position{math::Vec3::zero()};
    f32 fov_y_deg{55.0f};
    f32 near_plane{0.1f};
};

// 现代前向 HDR PBR 场景渲染器（真实 IBL / 3 级联 CSM / SSAO / Bloom / ACES / FXAA）
class SceneRenderer : public NonMovable {
public:
    SceneRenderer() = default;

    Status initialize(
        rhi::IDevice& device,
        AssetManager& assets,
        const SceneRendererConfig& config = {});

    void shutdown(rhi::IDevice& device);

    bool has_pipeline() const noexcept { return pipeline_.is_valid(); }
    bool has_shadow_pipeline() const noexcept { return shadow_pipeline_.is_valid(); }
    bool has_hdr_pipelines() const noexcept {
        return hdr_mesh_pipeline_.is_valid() && bright_pipeline_.is_valid() &&
               blur_pipeline_.is_valid() && tonemap_pipeline_.is_valid();
    }
    bool has_ssao_fxaa_pipelines() const noexcept {
        return ssao_pipeline_.is_valid() && ssao_blur_pipeline_.is_valid() && fxaa_pipeline_.is_valid();
    }
    bool has_ibl_textures() const noexcept {
        return ibl_env_tex_.is_valid() && ibl_irradiance_tex_.is_valid() &&
               ibl_prefilter_tex_.is_valid() && ibl_brdf_lut_tex_.is_valid();
    }
    std::string_view active_hdr_path() const noexcept { return active_hdr_path_; }

    // 重新基于当前程序化天空与太阳参数烘焙 Split-Sum IBL 贴图
    Status rebuild_procedural_ibl(rhi::IDevice& device);

    // 从 VFS 加载 Radiance (.hdr) 全景环境图并实时烘焙真实 IBL
    Status load_environment_hdr(
        rhi::IDevice& device,
        const io::VirtualFileSystem& vfs,
        std::string_view virtual_path);

    const SceneRendererConfig& config() const noexcept { return config_; }
    SceneRendererConfig& mutable_config() noexcept { return config_; }
    PostProcessConfig& post_process() noexcept { return config_.post_process; }
    const PostProcessConfig& post_process() const noexcept { return config_.post_process; }

    // 外部相机覆盖（开启后优先替代场景主相机）
    void reset_temporal_history() noexcept {
        history_valid_ = false;
        temporal_frame_ = 0;
        motion_history_.clear();
        motion_draws_.clear();
    }
    void set_camera_override(const CameraOverride& cam) noexcept {
        if (cam.active != camera_override_.active) reset_temporal_history();
        camera_override_ = cam;
    }
    void clear_camera_override() noexcept {
        if (camera_override_.active) reset_temporal_history();
        camera_override_.active = false;
    }
    const CameraOverride& camera_override() const noexcept { return camera_override_; }

    // 离屏 3D 视口渲染目标（供编辑器嵌入 ImGui Viewport 窗口）
    Status ensure_viewport_target(
        rhi::IDevice& device,
        AssetManager& assets,
        u32 width,
        u32 height);
    void disable_viewport_target(rhi::IDevice& device);
    bool has_viewport_target() const noexcept {
        return offscreen_color_.is_valid() && offscreen_depth_.is_valid() &&
               offscreen_size_.x > 0 && offscreen_size_.y > 0;
    }
    // 仅无头编辑器截图时提供与输出同尺寸的颜色和深度附件，所有权属于调用者。
    void set_overlay_target(rhi::TextureHandle color, rhi::TextureHandle depth) noexcept {
        overlay_color_ = color;
        overlay_depth_ = depth;
    }
    rhi::TextureHandle viewport_color() const noexcept { return offscreen_color_; }
    u64 viewport_texture_id() const noexcept { return kViewportTextureId; }
    math::Vec2u viewport_target_size() const noexcept { return offscreen_size_; }

    void advance_time(f32 dt) noexcept { elapsed_time_sec_ += std::max(dt, 0.0f); }
    f32 elapsed_time() const noexcept { return elapsed_time_sec_; }

    DebugDraw& debug_draw() noexcept { return debug_draw_; }
    const DebugDraw& debug_draw() const noexcept { return debug_draw_; }
    Renderer2D& renderer2d() noexcept { return renderer2d_; }
    const Renderer2D& renderer2d() const noexcept { return renderer2d_; }
    UiRenderer& ui_renderer() noexcept { return ui_renderer_; }
    const UiRenderer& ui_renderer() const noexcept { return ui_renderer_; }
    ParticleRenderer& particle_renderer() noexcept { return particle_renderer_; }

    Result<RenderStats> render_scene(
        rhi::IDevice& device,
        AssetManager& assets,
        Scene& scene,
        rhi::ICommandList* cmd,
        math::Vec2u viewport_size);

private:
    struct MotionPose {
        rhi::BufferHandle mesh{};
        math::Mat4 model{};
        u32 frame{};
        std::unique_ptr<SkinUniformData> skin{};
    };
    struct MotionSkinSlot {
        rhi::BufferHandle previous{};
        rhi::BindGroupHandle group{};
    };
    struct MotionDraw {
        rhi::BufferHandle vertices{}, indices{};
        u32 count{}, offset{};
        math::Mat4 model{}, previous_mvp{};
        rhi::BindGroupHandle group{};
    };
    // 使用含世代的实体句柄和子网格序号，排序或批次槽位改变不影响历史匹配。
    std::map<std::pair<u64, u32>, MotionPose> motion_history_{};
    std::unordered_map<u64, MotionSkinSlot> motion_skins_{};
    std::vector<MotionDraw> motion_draws_{};
    rhi::PipelineHandle motion_pipeline_{}, skinned_motion_pipeline_{};
    rhi::BindGroupHandle motion_group_{};
    rhi::TextureHandle motion_texture_{};
    Status initialize_motion(rhi::IDevice& device, AssetManager& assets);
    Status track_motion(rhi::IDevice& device, u64 entity, u32 part, MotionDraw draw,
                        rhi::BufferHandle current = {}, const SkinUniformData* skin = nullptr);
    void draw_motion(rhi::ICommandList& cmd) const;

    struct MaterialKey {
        u64 albedo{0};
        u64 normal{0};
        u64 mr{0};
        u64 emissive{0};
        bool operator==(const MaterialKey&) const noexcept = default;
    };

    struct MaterialKeyHash {
        usize operator()(const MaterialKey& k) const noexcept {
            usize h = static_cast<usize>(k.albedo);
            h ^= static_cast<usize>(k.normal) * 0x9E3779B97F4A7C15ull;
            h ^= static_cast<usize>(k.mr) * 0xBF58476D1CE4E5B9ull;
            h ^= static_cast<usize>(k.emissive) * 0x94D049BB133111EBull;
            return h;
        }
    };

    struct CachedBindGroup {
        rhi::TextureHandle albedo_tex{rhi::TextureHandle::invalid()};
        rhi::TextureHandle normal_tex{rhi::TextureHandle::invalid()};
        rhi::TextureHandle mr_tex{rhi::TextureHandle::invalid()};
        rhi::TextureHandle emissive_tex{rhi::TextureHandle::invalid()};
        rhi::BindGroupHandle group{rhi::BindGroupHandle::invalid()};
    };

    struct SkinnedBgKey {
        u64 skin_ubo{0};
        u64 albedo{0};
        u64 normal{0};
        u64 mr{0};
        u64 emissive{0};
        bool operator==(const SkinnedBgKey&) const noexcept = default;
    };

    struct SkinnedBgKeyHash {
        usize operator()(const SkinnedBgKey& k) const noexcept {
            usize h = static_cast<usize>(k.skin_ubo);
            h ^= static_cast<usize>(k.albedo) * 0x9E3779B97F4A7C15ull;
            h ^= static_cast<usize>(k.normal) * 0xBF58476D1CE4E5B9ull;
            h ^= static_cast<usize>(k.mr) * 0x94D049BB133111EBull;
            h ^= static_cast<usize>(k.emissive) * 0xD6E8FEB86659FD93ull;
            return h;
        }
    };

    struct CachedSkinnedBindGroup {
        rhi::TextureHandle albedo_tex{rhi::TextureHandle::invalid()};
        rhi::TextureHandle normal_tex{rhi::TextureHandle::invalid()};
        rhi::TextureHandle mr_tex{rhi::TextureHandle::invalid()};
        rhi::TextureHandle emissive_tex{rhi::TextureHandle::invalid()};
        rhi::BindGroupHandle group{rhi::BindGroupHandle::invalid()};
    };

    Status upload_ibl_data(rhi::IDevice& device, const IblBakedData& baked);
    void destroy_ibl_textures(rhi::IDevice& device);
    void rebuild_skybox_and_skinned_bgs(rhi::IDevice& device, AssetManager& assets);
    rhi::BufferHandle ensure_skin_ubo_slot(rhi::IDevice& device, usize slot_idx);
    Result<rhi::BindGroupHandle> get_or_create_skinned_bind_group(
        rhi::IDevice& device,
        AssetManager& assets,
        rhi::BufferHandle skin_ubo,
        TextureAssetHandle albedo_handle,
        TextureAssetHandle normal_handle,
        TextureAssetHandle mr_handle = TextureAssetHandle::invalid(),
        TextureAssetHandle emissive_handle = TextureAssetHandle::invalid());

    Result<rhi::BindGroupHandle> get_or_create_bind_group(
        rhi::IDevice& device,
        AssetManager& assets,
        TextureAssetHandle albedo_handle,
        TextureAssetHandle normal_handle,
        TextureAssetHandle mr_handle,
        TextureAssetHandle emissive_handle);

    Status ensure_hdr_targets(
        rhi::IDevice& device,
        AssetManager& assets,
        u32 width,
        u32 height);
    void destroy_hdr_targets(rhi::IDevice& device);

    SceneRendererConfig config_{};
    CameraOverride camera_override_{};
    AssetManager* cached_assets_{nullptr};
    rhi::TextureHandle overlay_color_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle overlay_depth_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle offscreen_color_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle offscreen_depth_{rhi::TextureHandle::invalid()};
    math::Vec2u offscreen_size_{0, 0};

    // Split-Sum IBL 纹理资源
    std::string active_hdr_path_{};
    rhi::TextureHandle ibl_env_tex_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle ibl_irradiance_tex_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle ibl_prefilter_tex_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle ibl_brdf_lut_tex_{rhi::TextureHandle::invalid()};
    rhi::SamplerHandle ibl_sampler_{rhi::SamplerHandle::invalid()};
    rhi::SamplerHandle ibl_brdf_sampler_{rhi::SamplerHandle::invalid()};
    rhi::BindGroupHandle bg_skybox_{rhi::BindGroupHandle::invalid()};

    // HDR / Bloom / SSAO / LDR(FXAA) 目标
    rhi::TextureHandle hdr_color_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle hdr_depth_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle bloom_a_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle bloom_b_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle ssao_a_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle ssao_b_{rhi::TextureHandle::invalid()};
    // 历史帧与当前帧交替读写，透明通道记录线性深度。
    math::Mat4 previous_vp_{math::Mat4::identity()};
    std::optional<u64> temporal_camera_;
    u32 temporal_frame_{0};
    bool history_valid_{false};
    rhi::TextureHandle history_color_{rhi::TextureHandle::invalid()};
    rhi::BindGroupHandle history_tonemap_{rhi::BindGroupHandle::invalid()};
    rhi::BindGroupHandle history_fxaa_{rhi::BindGroupHandle::invalid()};
    rhi::TextureHandle ldr_color_{rhi::TextureHandle::invalid()};
    math::Vec2u hdr_size_{0, 0};
    math::Vec2u bloom_size_{0, 0};
    rhi::SamplerHandle post_sampler_{rhi::SamplerHandle::invalid()};
    rhi::BufferHandle ssao_ubo_{rhi::BufferHandle::invalid()};
    rhi::BindGroupHandle bg_bright_{rhi::BindGroupHandle::invalid()};
    rhi::BindGroupHandle bg_blur_h_{rhi::BindGroupHandle::invalid()};
    rhi::BindGroupHandle bg_blur_v_{rhi::BindGroupHandle::invalid()};
    rhi::BindGroupHandle bg_ssao_{rhi::BindGroupHandle::invalid()};
    rhi::BindGroupHandle bg_ssao_blur_{rhi::BindGroupHandle::invalid()};
    rhi::BindGroupHandle bg_tonemap_{rhi::BindGroupHandle::invalid()};
    rhi::BindGroupHandle bg_fxaa_{rhi::BindGroupHandle::invalid()};

    rhi::BufferHandle scene_ubo_{rhi::BufferHandle::invalid()};
    std::vector<rhi::BufferHandle> skin_ubos_{};
    std::unordered_map<SkinnedBgKey, CachedSkinnedBindGroup, SkinnedBgKeyHash> skinned_bg_cache_{};
    rhi::TextureHandle shadow_texture_{rhi::TextureHandle::invalid()};
    rhi::SamplerHandle shadow_sampler_{rhi::SamplerHandle::invalid()};

    rhi::PipelineHandle shadow_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle transparent_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle double_sided_pipeline_{}, hdr_double_sided_pipeline_{};
    rhi::PipelineHandle grass_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle hdr_grass_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle hdr_mesh_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle hdr_transparent_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle water_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle hdr_water_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle skinned_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle hdr_skinned_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle skinned_transparent_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle hdr_skinned_transparent_pipeline_{rhi::PipelineHandle::invalid()};
    f32 elapsed_time_sec_{0.0f};
    rhi::PipelineHandle skybox_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle hdr_skybox_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle bright_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle blur_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle ssao_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle ssao_blur_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle tonemap_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle fxaa_pipeline_{rhi::PipelineHandle::invalid()};
    std::unordered_map<MaterialKey, CachedBindGroup, MaterialKeyHash> bind_group_cache_{};

    DebugDraw debug_draw_{};
    Renderer2D renderer2d_{};
    UiRenderer ui_renderer_{};
    ParticleRenderer particle_renderer_{};
};

// 按统一 VFS 前缀（默认 "/shaders"）填充全部 21 个内置引擎着色器 SPIR-V 路径
void apply_default_shader_paths(SceneRendererConfig& config, std::string_view prefix = "/shaders");

} // namespace vx::engine
