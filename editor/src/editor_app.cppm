// ============================================================================
// 模块：vx.editor.app（VitaminX 可视化引擎编辑器工作台）
// 功能：提供完整四联 Docking 可视化引擎编辑器的应用类与公共状态/辅助接口：
//       离屏 3D 视口、层级树拖拽、射线拾取、3D Gizmo、Undo/Redo 栈、PIE 快照回滚、
//       资产浏览器、Prefab/glTF/音频工作流、环境与后处理面板、性能剖析及独立游戏打包。
// 核心接口：
//   kWinHierarchy..kWinProfiler, kDefaultScenePath, kEditorRootDir, kEditorAssetsDir
//   EditorState, AssetFilter, EditorOptions
//   to_lower_copy(), sanitize_filename(), file_extension_lower(), is_prefab_file(),
//   matches_asset_filter(), asset_badge()
//   VitaminXEditorApp（继承 vx::engine::Application）
// 依赖：vx.core, vx.io, vx.math, vx.ecs, vx.physics, vx.audio, vx.ui, vx.engine
// 用法：
//   import vx.editor.app;
//   vx::editor_app::VitaminXEditorApp app{opts};
//   return app.run(cfg);
// ============================================================================
export module vx.editor.app;

import std;
import vx.core;
import vx.io;
import vx.math;
import vx.rhi;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.ui;
import vx.engine;

export namespace vx::editor_app {

inline constexpr std::string_view kWinHierarchy = "场景层级树";
inline constexpr std::string_view kWinViewport = "3D 视口";
inline constexpr std::string_view kWinInspector = "属性检查器###Inspector";
inline constexpr std::string_view kWinConsole = "控制台";
inline constexpr std::string_view kWinAssets = "资产浏览器###Assets";
inline constexpr std::string_view kWinEnvironment = "环境与后处理";
inline constexpr std::string_view kWinProfiler = "性能剖析";
inline constexpr std::string_view kDefaultScenePath = "/workspace/editor_scene.json";
inline constexpr std::string_view kEditorRootDir = "/workspace/editor";
inline constexpr std::string_view kEditorAssetsDir = "/workspace/editor/assets";
inline constexpr std::string_view kHierarchyPayload = "VX_HIERARCHY_ENTITY";

enum class EditorState : vx::u8 {
    Edit = 0,
    Play,
    Pause,
};

enum class AssetFilter : vx::u8 {
    All = 0,
    Scene,
    Prefab,
    Model,
    Texture,
    Script,
    Audio,
};

struct ProjectAsset {
    std::string guid, source;
    std::vector<std::string> dependencies;
    std::string path() const { return "/project/Content/" + guid + ".glb"; }
};

struct EditorOptions {
    std::filesystem::path blender{"blender"};
    std::filesystem::path project{};
    std::string source{};
    std::string character{};
    bool save_project_scene{false};
    bool package_scene{false};
    bool verify_character{false};
    bool headless{false};
    bool disable_hdr{false};
    bool battle_workspace{false};
    bool start_playing{false};
    std::string capture_ui{};
    std::filesystem::path exe_dir{};
};

bool convert_character(const EditorOptions& opts, const ProjectAsset& asset);

// 字符串与资产筛选辅助工具
std::string to_lower_copy(std::string_view sv);
std::string sanitize_filename(std::string_view raw);
std::string_view file_extension_lower(std::string_view name, std::string& storage);
bool is_prefab_file(std::string_view name);
bool matches_asset_filter(std::string_view name, bool is_dir, AssetFilter filter);
std::pair<std::string_view, vx::math::Color> asset_badge(std::string_view name, bool is_dir);

// VitaminX 可视化编辑器主应用
class VitaminXEditorApp final : public vx::engine::Application {
public:
    explicit VitaminXEditorApp(EditorOptions opts);
    bool verify_world_jump(const std::filesystem::path& output);
    bool capture_ok() const noexcept { return (options_.capture_ui.empty() || captured_) && (!options_.verify_character || action_verified_); }

protected:
    vx::Status on_mount_vfs(vx::io::VirtualFileSystem& vfs) override;
    vx::Status on_init() override;
    void on_update(vx::f64 dt) override;
    void on_ui(vx::ui::UiContext& ui_ctx) override;
    void on_pre_render() override;
    void on_shutdown() override;

private:
    // 核心状态与 Undo / PIE 管理（editor_app.cpp）
    bool is_selected_valid() noexcept;
    void cleanup_animator_gpu_meshes();
    void set_unique_primary_camera(vx::ecs::Entity cam_e);
    vx::ecs::Entity find_first_character_entity();
    std::string entity_label_name(vx::ecs::Entity e);
    void push_scene_undo(std::string label, vx::io::JsonValue before_json);
    void perform_undo();
    void perform_redo();
    void delete_entity_with_undo(vx::ecs::Entity e);
    void reparent_with_undo(vx::ecs::Entity child, vx::ecs::Entity new_parent);
    void enter_play_mode();
    void toggle_pause_mode();
    void stop_play_mode();

    // 默认纹理、场景模板与实体创建（editor_scenes.cpp）
    enum class SceneTemplate { Basic, Empty, Showcase, ThirdPerson, SeamlessWorld };
    std::optional<SceneTemplate> pending_scene_{};
    void draw_new_scene_dialog(vx::ui::UiContext& ui_ctx);
    void create_scene(SceneTemplate scene_template);
    void build_basic_scene();
    vx::engine::TextureAssetHandle make_default_checker();
    vx::engine::TextureAssetHandle make_floor_normal();
    void build_showcase_scene();
    void build_third_person_scene();
    void build_seamless_world_scene();
    void spawn_combat_enemy(vx::math::Vec3 pos);
    void spawn_third_person_character(vx::math::Vec3 pos);
    void spawn_spring_arm_camera(vx::ecs::Entity target = vx::ecs::Entity::invalid());
    void setup_entity_as_third_person_hero(vx::ecs::Entity e);
    vx::ecs::Entity spawn_primitive(
        std::string name,
        std::string_view mesh_key,
        vx::engine::TextureAssetHandle tex,
        vx::math::Vec3 pos,
        vx::math::Vec3 scale,
        vx::math::Color tint,
        vx::f32 metallic,
        vx::f32 roughness,
        vx::f32 emissive,
        bool add_rb,
        vx::physics::BodyType body_type,
        vx::ecs::Entity parent = vx::ecs::Entity::invalid());

    // 场景 IO、预制体、glTF/音频/资产绑定与独立发布打包（editor_assets.cpp）
    void save_scene(std::string_view vfs_path);
    void load_scene(std::string_view vfs_path);
    void save_selected_as_prefab(vx::ecs::Entity entity);
    void instantiate_prefab_from_vfs(
        std::string_view vfs_path,
        vx::ecs::Entity parent = vx::ecs::Entity::invalid(),
        std::optional<vx::math::Vec3> pos_override = std::nullopt);
    void spawn_gltf_from_vfs(
        std::string_view vfs_path,
        vx::ecs::Entity parent = vx::ecs::Entity::invalid(),
        vx::math::Vec3 pos = {0.0f, 0.0f, 0.0f});
    void audition_audio_from_vfs(std::string_view vfs_path);
    void apply_asset_to_entity(std::string_view vfs_path, vx::ecs::Entity target);
    vx::math::Vec3 compute_viewport_drop_position(vx::math::Vec2 uv, vx::f32 aspect) const;
    void refresh_asset_entries();
    vx::engine::ProjectPackageConfig build_editor_package_config(
        std::string_view stage_scene_vfs_path,
        std::string_view project_name);
    std::string build_rewritten_scene_json();
    bool pack_editor_project_pak();
    void export_standalone_game();

    // Docking 菜单与各工作台面板绘制（editor_panels.cpp）
    void draw_main_menu_bar(vx::ui::UiContext& ui_ctx);
    void draw_hierarchy_node(vx::ui::UiContext& ui_ctx, vx::ecs::Entity e);
    void draw_hierarchy_panel(vx::ui::UiContext& ui_ctx);
    void draw_viewport_tools(vx::ui::UiContext& ui_ctx);
    void draw_viewport_panel(vx::ui::UiContext& ui_ctx);
    void draw_inspector_panel(vx::ui::UiContext& ui_ctx);
    void draw_environment_panel(vx::ui::UiContext& ui_ctx);
    void draw_profiler_panel(vx::ui::UiContext& ui_ctx);
    void draw_console_panel(vx::ui::UiContext& ui_ctx);
    void draw_assets_panel(vx::ui::UiContext& ui_ctx);

    EditorOptions options_{};
    EditorState editor_state_{EditorState::Edit};
    vx::engine::EditorCamera editor_cam_{};
    vx::engine::TransformGizmo gizmo_{};
    vx::engine::EditorLogBuffer log_buffer_{512};
    vx::engine::UndoStack undo_stack_{128};
    vx::engine::PlaySessionSnapshot play_snapshot_{};
    std::unordered_map<std::string, std::shared_ptr<vx::engine::SkeletonAsset>> skinned_asset_cache_{};

    vx::ecs::Entity selected_{vx::ecs::Entity::invalid()};
    vx::ecs::Entity gizmo_entity_{vx::ecs::Entity::invalid()};
    vx::math::Transform gizmo_before_tf_{vx::math::Transform::identity()};
    bool gizmo_dirty_{false};
    vx::audio::VoiceHandle preview_voice_{vx::audio::VoiceHandle::invalid()};

    vx::math::Vec2u desired_vp_size_{960, 540};
    bool native_viewport_{true};
    bool viewport_hovered_{false};
    bool rmb_navigating_{false};
    bool mmb_panning_{false};
    bool pie_mouse_dragging_{false};
    vx::math::Vec2 pie_lmb_down_pos_{0.0f, 0.0f};

    std::array<vx::f32, 60> fps_history_{};
    vx::usize fps_cursor_{0};

    vx::rhi::TextureHandle ui_color_{vx::rhi::TextureHandle::invalid()};
    vx::rhi::TextureHandle ui_depth_{vx::rhi::TextureHandle::invalid()};
    bool captured_{false};
    bool action_verified_{false};
    bool show_skeleton_{false};
    bool show_spring_physics_{false};
    bool reset_layout_{false};
    int workspace_{0};
    int skill_selection_{0};
    bool drag_bar_{false};
    int widget_selection_{-1};
    bool drag_widget_{false};
    bool edit_greatsword_{false};
    bool hud_capture_{false};
    int dragging_marker_{-1};
    int preview_hit_{0};
    float preview_frame_{0};
    bool preview_pose_{false};
    void draw_battle_inspector(vx::ui::UiContext& ui);
    void draw_action_tracks(vx::ui::UiContext& ui);
    std::string hierarchy_search_{};
    bool hierarchy_default_open_{true};
    bool hierarchy_reset_pending_{false};
    bool show_hierarchy_{true};
    bool show_viewport_{true};
    bool show_inspector_{true};
    bool show_environment_{false};
    bool show_profiler_{false};
    bool show_console_{true};
    bool show_assets_{true};
    bool show_grid_{true};
    bool show_imgui_demo_{false};

    bool console_show_info_{true};
    bool console_show_warn_{true};
    bool console_show_error_{true};
    std::string console_filter_{};

    std::unordered_map<std::string,std::vector<vx::byte>> thumbnails_{};
    std::vector<std::string> import_queue_{};
    std::future<bool> converter_{};
    std::string import_status_{};
    void process_imports();
    void draw_character_import(vx::ui::UiContext& ui);
    std::string settings_id_{};
    vx::io::JsonValue settings_{};
    std::vector<ProjectAsset> catalog_{};
    std::string active_character_{};
    vx::Status open_project();
    vx::Result<ProjectAsset> register_model(std::string source);
    std::string_view scene_path() const {
        return options_.project.empty() ? kDefaultScenePath : "/project/Content/main.json";
    }
    std::string asset_dir_{std::string{kEditorRootDir}};
    AssetFilter asset_filter_{AssetFilter::All};
    vx::engine::ModelImportUnit model_unit_{vx::engine::ModelImportUnit::Auto};
    std::string asset_search_{};
    std::vector<std::string> asset_entries_{};
};

} // namespace vx::editor_app
