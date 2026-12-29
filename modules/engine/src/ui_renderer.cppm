// ============================================================================
// 模块分区：vx.engine:ui_renderer（Dear ImGui RHI 原生批渲染器）
// 功能：通过 vx.rhi 跨后端接口渲染 vx.ui 输出的 UiDrawList（20B UiVertex 顶点、
//       32 位索引、逐命令物理像素 Scissor 裁剪），并完整响应 ImGui 1.93 动态纹理
//       的 Create / Update（含自动扩容）/ Destroy 请求，支持双帧并行缓冲与
//       sRGB 交换链颜色准确转换。
// 核心接口：
//   UiRenderStats, UiRenderer（initialize/sync_textures/submit/flush/clear/shutdown）
// 依赖：vx.core, vx.math, vx.rhi, vx.ui, :assets, :renderer2d
// 用法：
//   import vx.engine;
//   ui_renderer.sync_textures(device, assets, ui.take_texture_ops());
//   ui_renderer.submit(ui.draw_data(), fb_size);
//   ui_renderer.flush(device, cmd, fb_size);
// ============================================================================
export module vx.engine:ui_renderer;

import std;
import vx.core;
import vx.math;
import vx.rhi;
import vx.ui;
import :assets;

export namespace vx::engine {

// 外部（如离屏 3D 视口）纹理 ID 保留段，避免与 ImGui 动态图集 ID 冲突
inline constexpr u64 kExternalTextureIdBase = 0x8000'0000'0000'0000ull;
inline constexpr u64 kViewportTextureId = kExternalTextureIdBase + 1ull;

// UI 推送常量布局：64B + 16B = 80B
struct ImGuiPushConstants {
    math::Mat4 view_proj{math::Mat4::identity()};
    math::Vec4 params{0.0f, 0.0f, 0.0f, 0.0f}; // x = 1.0 表示交换链为 sRGB 格式
};

static_assert(std::is_trivially_copyable_v<ImGuiPushConstants> && sizeof(ImGuiPushConstants) == 80);

// UI 渲染统计
struct UiRenderStats {
    u32 draw_cmd_count{0};
    u32 vertex_count{0};
    u32 index_count{0};
    u32 texture_count{0};
};

// Dear ImGui RHI 原生渲染器（双缓冲 + 动态纹理管理 + 逐命令 Scissor 裁剪）
class UiRenderer : public NonMovable {
public:
    UiRenderer() = default;

    Status initialize(
        rhi::IDevice& device,
        AssetManager& assets,
        std::string_view vert_path,
        std::string_view frag_path);

    // 在 begin_frame() 之前调用：同步 ImGui 1.93 动态纹理 Create / Update / Destroy 操作
    void sync_textures(
        rhi::IDevice& device,
        AssetManager& assets,
        std::span<const ui::UiTextureOp> ops);

    // 注册/更新外部 RHI 纹理（仅创建 BindGroup，释放时不销毁外部 TextureHandle）
    Status register_external_texture(
        rhi::IDevice& device,
        AssetManager& assets,
        u64 ext_id,
        rhi::TextureHandle rhi_tex);
    void unregister_external_texture(rhi::IDevice& device, u64 ext_id);

    // 提交本帧 UI 绘制列表并计算物理像素裁剪矩形
    void submit(const ui::UiDrawList& draw_list, math::Vec2u framebuffer_size);

    // 在 overlay 动态渲染 Pass 内录制实际 GPU 绘制命令
    void flush(
        rhi::IDevice& device,
        rhi::ICommandList* cmd,
        math::Vec2u framebuffer_size);

    void clear() noexcept;
    void shutdown(rhi::IDevice& device);

    bool has_pipeline() const noexcept { return pipeline_.is_valid(); }
    const UiRenderStats& stats() const noexcept { return stats_; }

private:
    static constexpr usize kFrameSlots = 2;

    struct CachedTexture {
        u32 width{0};
        u32 height{0};
        rhi::TextureHandle texture{rhi::TextureHandle::invalid()};
        rhi::BindGroupHandle bind_group{rhi::BindGroupHandle::invalid()};
        bool owns_texture{true};
    };

    struct SubmittedCmd {
        rhi::Rect2D scissor{};
        u64 texture_id{0};
        u32 elem_count{0};
        u32 idx_offset{0};
        i32 vtx_offset{0};
    };

    math::Mat4 view_proj_{math::Mat4::identity()};
    std::vector<ui::UiVertex> vertices_{};
    std::vector<u32> indices_{};
    std::vector<SubmittedCmd> commands_{};
    UiRenderStats stats_{};

    rhi::PipelineHandle pipeline_{rhi::PipelineHandle::invalid()};
    std::unordered_map<u64, CachedTexture> textures_{};
    std::array<rhi::BufferHandle, kFrameSlots> vertex_buffers_{
        rhi::BufferHandle::invalid(), rhi::BufferHandle::invalid()};
    std::array<rhi::BufferHandle, kFrameSlots> index_buffers_{
        rhi::BufferHandle::invalid(), rhi::BufferHandle::invalid()};
    std::array<usize, kFrameSlots> vb_capacity_bytes_{0, 0};
    std::array<usize, kFrameSlots> ib_capacity_bytes_{0, 0};
    usize frame_slot_{0};
};

} // namespace vx::engine
