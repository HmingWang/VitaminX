// ============================================================================
// 模块分区：vx.engine:renderer2d（2D 精灵批渲染器）
// 功能：支持按图层（layer）与纹理自动排序合批的 2D 精灵渲染器，支持旋转、锚点、
//       UV 图集子矩形与 Alpha 混合，适用于 UI 覆盖层、2D 游戏与 HUD 徽标渲染。
// 核心接口：
//   SpriteVertex{position, uv, color}（32 字节平凡可拷贝）
//   SpriteDrawDesc, SpriteBatchStats
//   Renderer2D（begin/draw_sprite/draw_quad/end/stats/clear）
//   Renderer2D::initialize/flush/shutdown/has_pipeline
// 用法：
//   import vx.engine;
//   auto& r2d = renderer.renderer2d();
//   r2d.begin(vx::math::Mat4::ortho_rh_zo(0, 1280, 720, 0, -1, 1));
//   r2d.draw_quad({20, 20}, {120, 32}, {0.2f, 0.7f, 1.0f, 0.85f});
//   r2d.end();
// ============================================================================
export module vx.engine:renderer2d;

import std;
import vx.core;
import vx.math;
import vx.rhi;
import :components;
import :assets;

export namespace vx::engine {

// 2D 精灵顶点布局（位置 8B + UV 8B + 颜色 16B = 32B）
struct SpriteVertex {
    math::Vec2 position{math::Vec2::zero()};
    math::Vec2 uv{math::Vec2::zero()};
    math::Color color{math::Color::white()};
};

static_assert(std::is_trivially_copyable_v<SpriteVertex> && sizeof(SpriteVertex) == 32);

// 单精灵绘制描述
struct SpriteDrawDesc {
    math::Vec2 position{math::Vec2::zero()};
    math::Vec2 size{64.0f, 64.0f};
    f32 rotation_rad{0.0f};
    math::Vec2 pivot{0.0f, 0.0f}; // 默认左上角原点 (0,0)，中心为 (0.5,0.5)
    math::Vec2 uv_min{0.0f, 0.0f};
    math::Vec2 uv_max{1.0f, 1.0f};
    math::Color tint{math::Color::white()};
    TextureAssetHandle texture{TextureAssetHandle::invalid()};
    i32 layer{0};
    bool nearest_filter{false}; // 位图字体与像素风精灵启用最近邻采样
};

// 精灵合批统计
struct SpriteBatchStats {
    u32 sprite_count{0};
    u32 batch_count{0};
    u32 vertex_count{0};
    u32 index_count{0};
};

// 2D 精灵批渲染器
class Renderer2D : public NonMovable {
public:
    Renderer2D() = default;

    // 生成 Vulkan 屏幕空间正交投影：(0, 0) 位于左上角，(width, height) 位于右下角，保证 2D UI 与文字正立
    static math::Mat4 screen_projection(f32 width, f32 height) noexcept {
        return math::Mat4::ortho_rh_zo(
            0.0f, std::max(width, 1.0f),
            0.0f, std::max(height, 1.0f),
            -1.0f, 1.0f);
    }

    void begin(const math::Mat4& view_proj) noexcept;
    void draw_sprite(const SpriteDrawDesc& desc);
    void draw_quad(
        math::Vec2 position,
        math::Vec2 size,
        math::Color color,
        i32 layer = 0);
    // 执行按 (layer, texture) 排序与合批，生成顶点/索引缓冲并统计批次
    void end();

    const SpriteBatchStats& stats() const noexcept { return stats_; }
    bool has_begun() const noexcept { return begun_; }
    void clear() noexcept;

    Status initialize(
        rhi::IDevice& device,
        AssetManager& assets,
        std::string_view vert_path,
        std::string_view frag_path);
    void flush(rhi::IDevice& device, AssetManager& assets, rhi::ICommandList* cmd);
    void shutdown(rhi::IDevice& device);

    bool has_pipeline() const noexcept { return pipeline_.is_valid(); }

private:
    static constexpr usize kFrameSlots = 2;

    struct Batch {
        TextureAssetHandle texture{TextureAssetHandle::invalid()};
        bool nearest_filter{false};
        u32 index_offset{0};
        u32 index_count{0};
    };

    struct BindGroupKey {
        u64 tex_raw{0};
        bool nearest{false};
        bool operator==(const BindGroupKey&) const noexcept = default;
    };

    struct BindGroupKeyHash {
        usize operator()(const BindGroupKey& k) const noexcept {
            return static_cast<usize>(k.tex_raw ^ (k.nearest ? 0x9E3779B97F4A7C15ull : 0ull));
        }
    };

    struct CachedBindGroup {
        rhi::TextureHandle rhi_texture{rhi::TextureHandle::invalid()};
        rhi::BindGroupHandle group{rhi::BindGroupHandle::invalid()};
    };

    Result<rhi::BindGroupHandle> get_or_create_bind_group(
        rhi::IDevice& device,
        AssetManager& assets,
        TextureAssetHandle tex_handle,
        bool nearest_filter);

    math::Mat4 view_proj_{math::Mat4::identity()};
    bool begun_{false};
    std::vector<SpriteDrawDesc> sprites_{};
    std::vector<SpriteVertex> vertices_{};
    std::vector<u32> indices_{};
    std::vector<Batch> batches_{};
    SpriteBatchStats stats_{};

    rhi::PipelineHandle pipeline_{rhi::PipelineHandle::invalid()};
    std::array<rhi::BufferHandle, kFrameSlots> vertex_buffers_{
        rhi::BufferHandle::invalid(), rhi::BufferHandle::invalid()};
    std::array<rhi::BufferHandle, kFrameSlots> index_buffers_{
        rhi::BufferHandle::invalid(), rhi::BufferHandle::invalid()};
    std::array<usize, kFrameSlots> vb_capacity_bytes_{0, 0};
    std::array<usize, kFrameSlots> ib_capacity_bytes_{0, 0};
    usize frame_slot_{0};
    std::unordered_map<BindGroupKey, CachedBindGroup, BindGroupKeyHash> bind_group_cache_{};
};

} // namespace vx::engine
