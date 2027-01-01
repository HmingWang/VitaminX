// ============================================================================
// 模块分区：vx.engine:editor（可视化编辑器核心组件）
// 功能：提供与具体示例解耦的编辑器基础能力：自由漫游编辑相机（含屏幕射线生成）、
//       场景实体世界 AABB 射线拾取、3D 变换 Gizmo（平移/旋转/缩放投影与拖拽，
//       自动兼容父子层级局部空间换算）、Play-In-Editor 状态快照回滚（PlaySessionSnapshot）、
//       Undo/Redo 命令栈，以及线程安全的内存日志缓冲。
// 核心接口：
//   kAssetDragDropPayload（资产浏览器拖放协议标识）
//   EditorCamera（forward/right/up/view_matrix/projection_matrix/screen_point_to_ray/orbit_pan/focus_on）
//   PickResult, pick_entity_by_ray(scene, ray)
//   GizmoMode（Translate/Rotate/Scale）, GizmoAxis（None/X/Y/Z/Uniform）
//   project_world_to_viewport(), TransformGizmo（draw_and_interact/is_using/is_hovered）
//   PlaySessionSnapshot（capture/restore/active/clear）
//   EditorLogBuffer（attach_to_default_logger/records/clear）
//   UndoAction, UndoStack
// 依赖：vx.core, vx.math, vx.io, vx.ecs, vx.audio, vx.ui, :components, :assets, :scene, :renderer
// 用法：
//   import vx.engine;
//   vx::engine::PlaySessionSnapshot pie;
//   pie.capture(scene, selected, &renderer.post_process());
//   auto restored = pie.restore(scene, &assets, &audio, &vfs, &renderer.post_process());
// ============================================================================
export module vx.engine:editor;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.ecs;
import vx.audio;
import vx.ui;
import :components;
import :assets;
import :scene;
import :renderer;

export namespace vx::engine {

// 资产浏览器与视口/检查器/层级树通用的拖放载荷类型
inline constexpr std::string_view kAssetDragDropPayload = "VX_ASSET_PATH";

// 编辑器自由漫游相机（右手 Y-up，yaw=0/pitch=0 朝向 -Z）
struct EditorCamera {
    math::Vec3 position{0.0f, 3.6f, 8.2f};
    f32 yaw_deg{0.0f};
    f32 pitch_deg{-18.0f};
    f32 fov_y_deg{55.0f};
    f32 near_plane{0.1f};
    f32 far_plane{250.0f};
    f32 move_speed{6.0f};
    f32 look_sensitivity{0.18f};
    f32 pan_sensitivity{0.012f};

    math::Vec3 forward() const noexcept;
    math::Vec3 right() const noexcept;
    math::Vec3 up() const noexcept;

    math::Mat4 view_matrix() const noexcept;
    math::Mat4 projection_matrix(f32 aspect, bool flip_y_for_vulkan) const noexcept;

    // uv=(0,0) 为视口左上角，uv=(1,1) 为视口右下角
    math::Ray screen_point_to_ray(math::Vec2 uv, f32 aspect) const noexcept;

    void rotate(f32 delta_x_px, f32 delta_y_px) noexcept;
    void pan(f32 delta_x_px, f32 delta_y_px) noexcept;
    void zoom(f32 scroll_y) noexcept;
    void move_local(f32 forward_input, f32 right_input, f32 up_input, f32 dt, bool boost = false) noexcept;
    void focus_on(math::Vec3 target, f32 distance = 5.5f) noexcept;
};

// 射线拾取结果
struct PickResult {
    ecs::Entity entity{ecs::Entity::invalid()};
    f32 distance{0.0f};
    math::Vec3 hit_point{math::Vec3::zero()};
};

// 对场景内所有带 Transform 且可见的实体（网格、点光源、蒙皮、粒子或音源）执行世界 AABB 射线拾取
std::optional<PickResult> pick_entity_by_ray(const Scene& scene, const math::Ray& ray);

// Gizmo 变换操作模式与轴向
enum class GizmoMode : u8 {
    Translate = 0,
    Rotate,
    Scale,
};

enum class GizmoAxis : u8 {
    None = 0,
    X,
    Y,
    Z,
    Uniform,
};

inline constexpr f32 kMinEditorScale = 0.00001f;
inline constexpr f32 kMaxEditorScale = 10000.0f;

// 仅影响编辑器新建的模型根节点，原始网格及已保存的场景保持不变。
enum class ModelImportUnit : u8 { Auto, Meter, Centimeter, Millimeter };

inline f32 model_import_scale(const math::Aabb& bounds, ModelImportUnit unit) noexcept {
    if (unit == ModelImportUnit::Centimeter) return 0.01f;
    if (unit == ModelImportUnit::Millimeter) return 0.001f;
    if (unit != ModelImportUnit::Auto || !bounds.is_valid()) return 1.0f;
    const auto size = bounds.max - bounds.min;
    // 只对高度及宽深比例都符合常见厘米制角色的模型推断单位。
    return size.y >= 100 && size.y <= 250 && size.x > 0 && size.z > 0 &&
           size.x <= size.y * 1.25f && size.z <= size.y * 0.65f ? 0.01f : 1.0f;
}

inline f32 editor_scale_magnitude(math::Vec3 s) noexcept {
    return std::max({std::abs(s.x), std::abs(s.y), std::abs(s.z)});
}

// 整体缩放以最长轴为基准，保持原有轴比例和镜像方向。
inline math::Vec3 rescale_proportionally(math::Vec3 s, f32 target) noexcept {
    const f32 current = editor_scale_magnitude(s);
    target = std::clamp(target, kMinEditorScale, kMaxEditorScale);
    if (current == 0) return math::Vec3{target};
    return s * (target / current);
}

// 世界坐标点投影到视口屏幕坐标（vp_mat 需包含 Vulkan Y 翻转；在相机后方时返回 nullopt）
std::optional<math::Vec2> project_world_to_viewport(
    math::Vec3 world_pos,
    const math::Mat4& vp_mat,
    math::Vec2 viewport_origin,
    math::Vec2 viewport_size) noexcept;

// 轻量 3D 变换 Gizmo（渲染与交互均通过 vx.ui 视口叠加层矢量接口完成）
class TransformGizmo {
public:
    TransformGizmo() = default;

    void set_mode(GizmoMode mode) noexcept {
        if (mode != mode_) active_axis_ = hovered_axis_ = GizmoAxis::None;
        mode_ = mode;
    }
    GizmoMode mode() const noexcept { return mode_; }
    GizmoAxis hovered_axis() const noexcept { return hovered_axis_; }
    GizmoAxis active_axis() const noexcept { return active_axis_; }
    bool is_using() const noexcept { return active_axis_ != GizmoAxis::None; }
    bool is_hovered() const noexcept { return hovered_axis_ != GizmoAxis::None; }

    // 在视口窗口内绘制 Gizmo 并处理左键拖拽；当本帧修改了实体变换时返回 true
    bool draw_and_interact(
        ui::UiContext& ui,
        Scene& scene,
        ecs::Entity selected,
        const math::Vec3& camera_pos,
        const math::Mat4& view,
        const math::Mat4& proj_vulkan,
        math::Vec2 viewport_origin,
        math::Vec2 viewport_size);

    // 供单元测试或外部控制直接计算沿世界轴平移的局部增量
    static math::Vec3 world_delta_to_local_delta(
        const Scene& scene,
        ecs::Entity entity,
        math::Vec3 world_delta);

private:
    GizmoMode mode_{GizmoMode::Translate};
    GizmoAxis hovered_axis_{GizmoAxis::None};
    GizmoAxis active_axis_{GizmoAxis::None};
};

// Play-In-Editor 状态快照：在 Play 前保存完整场景、选中实体索引与后处理参数，Stop 时精确回滚
class PlaySessionSnapshot {
public:
    PlaySessionSnapshot() = default;

    Status capture(
        const Scene& scene,
        ecs::Entity selected = ecs::Entity::invalid(),
        const PostProcessConfig* post_process = nullptr);

    Result<ecs::Entity> restore(
        Scene& scene,
        AssetManager* assets = nullptr,
        audio::AudioEngine* audio = nullptr,
        const io::VirtualFileSystem* vfs = nullptr,
        PostProcessConfig* post_process = nullptr);

    bool active() const noexcept { return active_; }
    void clear() noexcept;

private:
    bool active_{false};
    io::JsonValue scene_json_{io::JsonValue::object()};
    i64 selected_index_{-1};
    std::optional<PostProcessConfig> post_process_{std::nullopt};
};

// 编辑器控制台内存日志缓冲（挂载到全局或指定 Logger）
class EditorLogBuffer : public NonMovable {
public:
    explicit EditorLogBuffer(usize max_records = 512);

    void attach_to_default_logger();
    std::vector<log::Record> records() const;
    usize count() const;
    void clear();

private:
    std::shared_ptr<log::MemorySink> sink_{};
    bool attached_{false};
};

// 可撤销/重做操作项
struct UndoAction {
    std::string label{};
    std::function<void()> undo{};
    std::function<void()> redo{};
};

// 编辑器 Undo / Redo 命令栈（默认上限 128 步）
class UndoStack {
public:
    explicit UndoStack(usize max_steps = 128) noexcept : max_steps_(std::max<usize>(max_steps, 1u)) {}

    void push(UndoAction action);
    bool undo();
    bool redo();
    void clear() noexcept;

    bool can_undo() const noexcept { return !undo_stack_.empty(); }
    bool can_redo() const noexcept { return !redo_stack_.empty(); }
    usize undo_count() const noexcept { return undo_stack_.size(); }
    usize redo_count() const noexcept { return redo_stack_.size(); }
    std::string_view last_undo_label() const noexcept {
        return undo_stack_.empty() ? std::string_view{} : std::string_view{undo_stack_.back().label};
    }

private:
    usize max_steps_{128};
    std::vector<UndoAction> undo_stack_{};
    std::vector<UndoAction> redo_stack_{};
};

} // namespace vx::engine
