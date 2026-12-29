// ============================================================================
// 模块分区：vx.engine:renderer（PBR 阴影、调试线框与 2D 叠加场景渲染器）
// 功能：通过 3-Pass RenderGraph（shadow_map -> scene_main -> overlay）编排完整渲染流程：
//       1) 离屏 D32_Float 方向光阴影贴图（支持无头 Vulkan 真实提交验证）；
//       2) 前向 PBR（金属度/粗糙度/AO/自发光、3x3 PCF 软阴影与最多 4 盏点光源）；
//       3) 叠加 DebugDraw 3D 线框与 Renderer2D 2D 精灵批渲染。
// 核心接口：
//   GpuPointLight（32B）, SceneUniformData（320B）, DrawPushConstants（96B）, ShadowPushConstants（64B）
//   RenderStats, SceneRendererConfig
//   SceneRenderer（initialize/shutdown/render_scene/debug_draw/renderer2d）
// 用法：
//   import vx.engine;
//   vx::engine::SceneRenderer renderer;
//   renderer.initialize(device, assets, cfg);
//   renderer.debug_draw().axes(vx::math::Transform::identity(), 1.5f);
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

export namespace vx::engine {

inline constexpr usize kMaxPointLights = 4;

// GPU 点光源数据布局：32B
struct GpuPointLight {
    math::Vec4 position_range{0.0f, 0.0f, 0.0f, 0.0f};
    math::Vec4 color_intensity{1.0f, 1.0f, 1.0f, 0.0f};
};

static_assert(std::is_trivially_copyable_v<GpuPointLight> && sizeof(GpuPointLight) == 32);

// 每帧全局场景 Uniform 布局：64 + 64 + 16*4 + 128 = 320B
struct SceneUniformData {
    math::Mat4 view_proj{math::Mat4::identity()};
    math::Mat4 light_view_proj{math::Mat4::identity()};
    math::Vec4 dir_light_dir_intensity{0.45f, 0.82f, 0.35f, 2.2f};
    math::Vec4 dir_light_color_ambient{1.0f, 0.96f, 0.90f, 0.16f};
    math::Vec4 camera_pos_light_count{0.0f, 1.8f, 5.5f, 0.0f};
    math::Vec4 shadow_params{0.002f, 1.0f / 1024.0f, 1.0f, 0.0f}; // x=bias, y=inv_size, z=enabled
    std::array<GpuPointLight, kMaxPointLights> point_lights{};
};

static_assert(std::is_trivially_copyable_v<SceneUniformData> && sizeof(SceneUniformData) == 320);

// 每绘制调用 PBR 推送常量布局：64B + 16B + 16B = 96B
struct DrawPushConstants {
    math::Mat4 model{math::Mat4::identity()};
    math::Vec4 base_color{1.0f, 1.0f, 1.0f, 1.0f};
    math::Vec4 pbr_params{0.0f, 0.5f, 1.0f, 0.0f}; // x=metallic, y=roughness, z=ao, w=emissive
};

static_assert(std::is_trivially_copyable_v<DrawPushConstants> && sizeof(DrawPushConstants) == 96);

// 阴影 Pass 推送常量布局：64B
struct ShadowPushConstants {
    math::Mat4 light_mvp{math::Mat4::identity()};
};

static_assert(std::is_trivially_copyable_v<ShadowPushConstants> && sizeof(ShadowPushConstants) == 64);

// 单帧渲染统计信息
struct RenderStats {
    u32 total_renderables{0};
    u32 visible_draw_calls{0};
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
    std::string vertex_shader_path{};
    std::string fragment_shader_path{};
    std::string shadow_vertex_shader_path{};
    std::string debug_vertex_shader_path{};
    std::string debug_fragment_shader_path{};
    std::string sprite_vertex_shader_path{};
    std::string sprite_fragment_shader_path{};
    std::string ui_vertex_shader_path{};
    std::string ui_fragment_shader_path{};
};

// 外部相机覆盖（供编辑器自由漫游相机使用）
struct CameraOverride {
    bool active{false};
    math::Mat4 view{math::Mat4::identity()};
    math::Mat4 proj_cull{math::Mat4::identity()};
    math::Mat4 proj_draw{math::Mat4::identity()};
    math::Vec3 position{math::Vec3::zero()};
};

// 前向 PBR 场景渲染器：阴影贴图 + 多点光源 + 离屏视口 + DebugDraw + Renderer2D + 3-Pass RenderGraph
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
    const SceneRendererConfig& config() const noexcept { return config_; }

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

    Result<RenderStats> render_scene(
        rhi::IDevice& device,
        AssetManager& assets,
        Scene& scene,
        rhi::ICommandList* cmd,
        math::Vec2u viewport_size);

private:
    struct CachedBindGroup {
        rhi::TextureHandle rhi_texture{rhi::TextureHandle::invalid()};
        rhi::BindGroupHandle group{rhi::BindGroupHandle::invalid()};
    };

    Result<rhi::BindGroupHandle> get_or_create_bind_group(
        rhi::IDevice& device,
        AssetManager& assets,
        TextureAssetHandle tex_handle);

    SceneRendererConfig config_{};
    CameraOverride camera_override_{};
    rhi::TextureHandle offscreen_color_{rhi::TextureHandle::invalid()};
    rhi::TextureHandle offscreen_depth_{rhi::TextureHandle::invalid()};
    math::Vec2u offscreen_size_{0, 0};
    rhi::BufferHandle scene_ubo_{rhi::BufferHandle::invalid()};
    rhi::TextureHandle shadow_texture_{rhi::TextureHandle::invalid()};
    rhi::SamplerHandle shadow_sampler_{rhi::SamplerHandle::invalid()};
    rhi::PipelineHandle shadow_pipeline_{rhi::PipelineHandle::invalid()};
    rhi::PipelineHandle pipeline_{rhi::PipelineHandle::invalid()};
    std::unordered_map<u64, CachedBindGroup> bind_group_cache_{};

    DebugDraw debug_draw_{};
    Renderer2D renderer2d_{};
    UiRenderer ui_renderer_{};
};

} // namespace vx::engine
