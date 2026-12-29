// ============================================================================
// 模块分区：vx.engine:renderer（HDR PBR 场景渲染器、后处理、天空盒、蒙皮与粒子）
// 功能：通过多 Pass RenderGraph 编排完整现代 3D 渲染管线：
//       1) shadow_map     — 离屏 D32_Float 方向光阴影贴图（3x3 PCF 软阴影）；
//       2) scene_hdr      — R16G16B16A16_Float HDR 场景（程序化天空盒 + 多贴图 PBR
//                           + IBL 近似 + 64 骨骼蒙皮 + 叠加发光 3D 粒子）；
//       3) bloom_*        — 半分辨率软阈值亮度提取 + 9-tap 可分离高斯模糊；
//       4) tonemap        — 曝光 + ACES Filmic 色调映射输出至离屏视口或交换链；
//       5) overlay        — 叠加 DebugDraw 线框、Renderer2D 与 Dear ImGui UI。
//       未配置后处理着色器时自动回退至传统前向 scene_main 路径。
// 核心接口：
//   GpuPointLight（32B）, SceneUniformData（384B）, DrawPushConstants（112B）
//   SkyboxPushConstants（128B）, ShadowPushConstants（64B）, PostProcessConfig
//   RenderStats, SceneRendererConfig, CameraOverride, SceneRenderer
// 依赖：vx.core, vx.math, vx.rhi, :components, :assets, :scene, :debug_draw,
//       :renderer2d, :ui_renderer, :animation, :particles
// 用法：
//   import vx.engine;
//   renderer.post_process().exposure = 1.15f;
//   auto stats = renderer.render_scene(device, assets, scene, cmd, {1280, 720});
// ============================================================================
export module vx.engine:renderer;

import std;
import vx.core;
import vx.math;
import vx.rhi;
import :components;
import :assets;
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

// 每帧全局场景 Uniform 布局：64 + 64 + 16*8 + 128 = 384B
struct SceneUniformData {
    math::Mat4 view_proj{math::Mat4::identity()};
    math::Mat4 light_view_proj{math::Mat4::identity()};
    math::Vec4 dir_light_dir_intensity{0.45f, 0.82f, 0.35f, 2.4f};
    math::Vec4 dir_light_color_ambient{1.0f, 0.96f, 0.90f, 0.16f};
    math::Vec4 camera_pos_light_count{0.0f, 1.8f, 5.5f, 0.0f};
    math::Vec4 shadow_params{0.002f, 1.0f / 1024.0f, 1.0f, 0.0f};
    math::Vec4 env_params{1.0f, 0.65f, 1.0f, 0.0f}; // x=hdr_output, y=env_intensity, z=exposure
    math::Vec4 sky_zenith{0.08f, 0.22f, 0.50f, 1.0f};
    math::Vec4 sky_horizon{0.50f, 0.66f, 0.86f, 1.0f};
    math::Vec4 sky_ground{0.08f, 0.09f, 0.12f, 1.0f};
    std::array<GpuPointLight, kMaxPointLights> point_lights{};
};

static_assert(std::is_trivially_copyable_v<SceneUniformData> && sizeof(SceneUniformData) == 384);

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
    math::Vec4 sky_ground{0.08f, 0.09f, 0.12f, 1.0f};
};

static_assert(std::is_trivially_copyable_v<SkyboxPushConstants> && sizeof(SkyboxPushConstants) == 128);

// 阴影 Pass 推送常量布局：64B
struct ShadowPushConstants {
    math::Mat4 light_mvp{math::Mat4::identity()};
};

static_assert(std::is_trivially_copyable_v<ShadowPushConstants> && sizeof(ShadowPushConstants) == 64);

// 骨骼调色板 Uniform 布局：64 * 64 = 4096B
struct SkinUniformData {
    std::array<math::Mat4, kMaxSkinJoints> joints{};
};

static_assert(std::is_trivially_copyable_v<SkinUniformData> && sizeof(SkinUniformData) == 4096);

// 环境与 HDR 后处理可调参数
struct PostProcessConfig {
    bool enable_hdr{true};
    bool enable_skybox{true};
    bool enable_bloom{true};
    f32 exposure{1.05f};
    f32 bloom_threshold{0.95f};
    f32 bloom_knee{0.35f};
    f32 bloom_intensity{0.45f};
    f32 env_intensity{0.65f};
    math::Color sky_zenith{0.08f, 0.22f, 0.50f, 1.0f};
    math::Color sky_horizon{0.50f, 0.66f, 0.86f, 1.0f};
    math::Color sky_ground{0.08f, 0.09f, 0.12f, 1.0f};
};

// 单帧渲染统计信息
struct RenderStats {
    u32 total_renderables{0};
    u32 visible_draw_calls{0};
    u32 skinned_draw_calls{0};
    u32 particle_count{0};
    u32 culled_count{0};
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
    u32 shadow_map_size{1024};
    f32 shadow_ortho_extent{10.0f};
    f32 shadow_bias{0.002f};
    PostProcessConfig post_process{};
    std::string vertex_shader_path{};
    std::string fragment_shader_path{};
    std::string skinned_vertex_shader_path{};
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
    std::string post_tonemap_fragment_shader_path{};
    std::string particle_vertex_shader_path{};
    std::string particle_fragment_shader_path{};
};

// 外部相机覆盖（供编辑器自由漫游相机使用）
struct CameraOverride {
    bool active{false};
    math::Mat4 view{math::Mat4::identity()};
    math::Mat4 proj_cull{math::Mat4::identity()};
    math::Mat4 proj_draw{math::Mat4::identity()};
    math::Vec3 position{math::Vec3::zero()};
};

// 现代前向 HDR PBR 场景渲染器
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
    const SceneRendererConfig& config() const noexcept { return config_; }
    SceneRendererConfig& mutable_config() noexcept { return config_; }
    PostProcessConfig& post_process() noexcept { return config_.post_process; }
    const PostProcessConfig& post_process() const noexcept { return config_.post_process; }

    // 外部相机覆盖（开启后优先替代场景主相机）
    void set_camera_override(const CameraOverride& cam) noexcept { camera_override_ = cam; }
    void clear_camera_override() noexcept { camera_override_.active = false; }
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
    u64 viewport_texture_id() const noexcept { return kViewportTextureId; }
    math::Vec2u viewport_target_size() const noexcept { return offscreen_size_; }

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
    rhi::TextureHandle offscreen_color_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle offscreen_depth_{rhi::TextureHandle::invalid()};
    math::Vec2u offscreen_size_{0, 0};

    // HDR 与半分辨率 Bloom 目标
    rhi::TextureHandle hdr_color_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle hdr_depth_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle bloom_a_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle bloom_b_{rhi::TextureHandle::invalid()};
    math::Vec2u hdr_size_{0, 0};
    math::Vec2u bloom_size_{0, 0};
    rhi::SamplerHandle post_sampler_{rhi::SamplerHandle::invalid()};
    rhi::BindGroupHandle bg_bright_{rhi::BindGroupHandle::invalid()};
    rhi::BindGroupHandle bg_blur_h_{rhi::BindGroupHandle::invalid()};
    rhi::BindGroupHandle bg_blur_v_{rhi::BindGroupHandle::invalid()};
    rhi::BindGroupHandle bg_tonemap_{rhi::BindGroupHandle::invalid()};

    rhi::BufferHandle scene_ubo_{rhi::BufferHandle::invalid()};
    rhi::BufferHandle skin_ubo_{rhi::BufferHandle::invalid()};
    rhi::BindGroupHandle skin_bg_{rhi::BindGroupHandle::invalid()};
    rhi::TextureHandle shadow_texture_{rhi::TextureHandle::invalid()};
    rhi::SamplerHandle shadow_sampler_{rhi::SamplerHandle::invalid()};

    rhi::PipelineHandle shadow_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle hdr_mesh_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle skinned_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle skybox_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle bright_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle blur_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle tonemap_pipeline_{rhi::PipelineHandle::invalid()};
    std::unordered_map<MaterialKey, CachedBindGroup, MaterialKeyHash> bind_group_cache_{};

    DebugDraw debug_draw_{};
    Renderer2D renderer2d_{};
    UiRenderer ui_renderer_{};
    ParticleRenderer particle_renderer_{};
};

} // namespace vx::engine
