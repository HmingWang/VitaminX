// ============================================================================
// 模块分区：vx.engine:world_streaming（无缝流式大世界、地形挖洞与区域环境混合）
// 功能：提供类似魔兽世界的单一连续坐标系无缝大世界能力，支持：
//       1) 跨地块零裂缝连续高度图地形 + 地表洞穴挖洞（Terrain Holes）；
//       2) 基于 JobSystem 的后台异步网格/BVH 生成、主线程预算化上传与滞回卸载；
//       3) 可进入双层建筑（石炉旅店+楼梯）、无缝地下水晶矿洞、海底遗迹与高空浮空岛；
//       4) WaterVolume 水体查询与 ZoneVolume 多区域光照/天空/屏幕色调平滑过渡。
// 核心接口：
//   TileCoord, TileCoordHash, TerrainHoleRect, TerrainWorldSpec
//   evaluate_terrain_height(), is_terrain_hole(), build_terrain_tile_cpu()
//   StaticLandmarkMesh, build_seamless_inn_mesh(), build_seamless_cave_mesh(),
//   build_underwater_ruins_mesh(), build_floating_island_mesh()
//   SeamlessWorldConfig, WorldZoneState, SeamlessWorldStats, SeamlessWorldManager
//   SeamlessWowWorldHandles, setup_wow_seamless_world()
// 依赖：vx.core, vx.math, vx.async, vx.ecs, vx.physics, :components, :assets,
//       :animation, :character, :combat, :scene, :renderer
// 用法：
//   import vx.engine;
//   auto handles = vx::engine::setup_wow_seamless_world(scene, assets, physics, world_mgr);
//   world_mgr.update(scene, assets, &jobs, &physics, &renderer, hero_pos, cam_pos, dt);
// ============================================================================
export module vx.engine:world_streaming;

import std;
import vx.core;
import vx.math;
import vx.async;
import vx.ecs;
import vx.physics;
import :components;
import :assets;
import :animation;
import :character;
import :combat;
import :scene;
import :renderer;

export namespace vx::engine {

// 流式地形地块二维网格坐标
struct TileCoord {
    i32 x{0};
    i32 z{0};

    bool operator==(const TileCoord&) const noexcept = default;
};

struct TileCoordHash {
    usize operator()(const TileCoord& c) const noexcept {
        const u64 hx = static_cast<u64>(static_cast<u32>(c.x));
        const u64 hz = static_cast<u64>(static_cast<u32>(c.z));
        return static_cast<usize>(hx * 0x9E3779B97F4A7C15ull ^ (hz * 0xBF58476D1CE4E5B9ull + (hx << 6u)));
    }
};

// 世界空间地表洞穴挖洞矩形（挖洞区域内地形渲染与碰撞同时留空）
struct TerrainHoleRect {
    f32 min_x{0.0f};
    f32 max_x{0.0f};
    f32 min_z{0.0f};
    f32 max_z{0.0f};

    constexpr bool contains(f32 x, f32 z) const noexcept {
        return x >= min_x && x <= max_x && z >= min_z && z <= max_z;
    }
};

// 连续无缝大世界地形规格参数
struct TerrainWorldSpec {
    f32 tile_size{64.0f};
    u32 tile_resolution{32}; // 每地块网格单元数（32x32 单元 => 2m 精度）
    f32 sea_level{0.0f};
    u32 seed{3030u};
    bool enable_wow_landmarks{true};
    std::vector<TerrainHoleRect> holes{};
    bool enable_grass{true};
};

// 单个流式地形地块的纯 CPU 生成产物（线程安全，不含 GPU/ECS 对象）
struct TerrainTileMeshResult {
    u64 generation_id{0};
    TileCoord coord{};
    MeshData mesh_data{};
    std::shared_ptr<physics::TriangleMeshBvh> bvh{};
    std::vector<math::Vec3> tree_positions{};
    std::vector<f32> tree_scales{};
    MeshData grass{};
};

// 程序化地标建筑/洞穴/遗迹/浮空岛统一产物
struct StaticLandmarkMesh {
    MeshData mesh_data{};
    std::shared_ptr<physics::TriangleMeshBvh> bvh{};
};

// 无缝流式大世界运行配置
struct SeamlessWorldConfig {
    bool enabled{false};
    TerrainWorldSpec terrain{};
    i32 active_radius{2};         // 活跃半径（2 => 5x5=25 块 = 320m x 320m）
    i32 unload_radius{3};         // 滞回卸载半径
    u32 max_uploads_per_frame{2}; // 每帧主线程 GPU/物理上传预算
    bool async_generation{true};  // 后台 JobSystem 异步构建
    f32 zone_blend_speed{3.5f};   // 区域环境平滑插值速率
    usize max_tile_memory_bytes{128u * 1024u * 1024u}; // 流式地块内存预算（0 表示不限）
    f32 tree_lod_distance{48.0f}; // 远景树木切换 world:pine_far 阈值（±4m 滞回）
};

// 当前玩家/相机所处无缝区域与混合后的环境状态
struct WorldZoneState {
    std::string active_zone_name{"艾尔文林地"};
    std::string banner_zone_name{};
    f32 banner_timer{0.0f};
    bool in_water{false};
    bool camera_underwater{false};
    bool is_indoor{false};
    bool is_cave{false};
    bool is_underwater{false};
    bool is_high_altitude{false};
    math::Color current_screen_tint{0.0f, 0.0f, 0.0f, 0.0f};
    math::Color sky_zenith{0.08f, 0.22f, 0.50f, 1.0f};
    math::Color sky_horizon{0.50f, 0.66f, 0.86f, 1.0f};
    math::Color sky_ground{0.08f, 0.09f, 0.12f, 1.0f};
    math::Color dir_light_color{1.0f, 0.96f, 0.90f, 1.0f};
    f32 dir_light_intensity{2.4f};
    f32 ambient_strength{0.16f};
    f32 env_intensity{0.75f};
    f32 exposure{1.05f};
};

// 无缝流式世界运行统计
struct SeamlessWorldStats {
    u32 loaded_tiles{0};
    u32 pending_tiles{0};
    u64 total_tiles_streamed{0};
    u64 total_tiles_unloaded{0};
    u64 total_tiles_evicted_by_budget{0};
    usize estimated_memory_bytes{0};
    u32 pine_lod_high_count{0};
    u32 pine_lod_far_count{0};
    TileCoord center_tile{0, 0};
};

// 默认魔兽风格无缝世界地标常量（地形整平与建筑/洞穴严格对齐）
struct WowLandmarkLayout {
    static constexpr math::Vec3 kHeroSpawn{0.0f, 3.6f, 4.0f};
    static constexpr math::Vec3 kInnOrigin{-20.0f, 3.5f, -12.0f};
    static constexpr math::Vec3 kCaveMouthCenter{21.0f, 4.0f, -16.0f};
    static constexpr TerrainHoleRect kCaveHole{17.0f, 25.0f, -24.0f, -16.0f};
    static constexpr math::Vec3 kOceanCenter{104.0f, -6.0f, 104.0f};
    static constexpr math::Vec2 kOceanHalfExtents{180.0f, 180.0f};
    static constexpr math::Vec3 kUnderwaterRuinsOrigin{54.0f, -9.2f, 18.0f};
    static constexpr math::Vec3 kFloatingIslandOrigin{0.0f, 42.0f, -38.0f};
};

// 确定性连续高度图函数（跨地块边界严格一致、无裂缝）
f32 evaluate_terrain_height(const TerrainWorldSpec& spec, f32 world_x, f32 world_z) noexcept;

// 查询某世界坐标是否位于地表洞穴挖洞区域
bool is_terrain_hole(const TerrainWorldSpec& spec, f32 world_x, f32 world_z) noexcept;

// 世界坐标转地块坐标
TileCoord world_to_tile_coord(f32 world_x, f32 world_z, f32 tile_size) noexcept;

// 按距离中心与视向前向优先级收集待加载地块坐标（中心与正前方优先）
std::vector<TileCoord> collect_prioritized_missing_tiles(
    TileCoord center,
    i32 active_radius,
    const math::Vec2& forward_xz,
    const std::function<bool(TileCoord)>& is_present_or_pending);

// 纯 CPU 构建单个流式地形地块（含顶点色、平滑法线、UV、BVH 与树木点缀位点）
TerrainTileMeshResult build_terrain_tile_cpu(
    const TerrainWorldSpec& spec,
    TileCoord coord,
    u64 generation_id = 0);

// 程序化地标网格与精确三角网格 BVH 工厂
StaticLandmarkMesh build_seamless_inn_mesh();
StaticLandmarkMesh build_seamless_cave_mesh();
StaticLandmarkMesh build_underwater_ruins_mesh();
StaticLandmarkMesh build_floating_island_mesh();

// 构建水平细分水深海洋网格（y=0，顶点色编码有符号水深与宏观水深吸收因子）
MeshData build_seamless_ocean_mesh(
    const TerrainWorldSpec& spec,
    math::Vec3 center_xz,
    math::Vec2 half_extents,
    f32 surface_y = 0.0f,
    u32 resolution = 160);

// 无缝流式大世界管理器
class SeamlessWorldManager {
public:
    SeamlessWorldManager() = default;

    void configure(const SeamlessWorldConfig& cfg);
    const SeamlessWorldConfig& config() const noexcept { return config_; }
    bool is_enabled() const noexcept { return config_.enabled; }

    // 清空已加载流式地块并递增代次以丢弃过期后台任务
    void reset(Scene& scene, AssetManager* assets = nullptr, physics::PhysicsWorld* physics = nullptr);

    // 同步预热指定焦点周边 active_radius 内的全部地块（保证开局首帧脚下碰撞就绪）
    void preload_tiles_sync(
        Scene& scene,
        AssetManager& assets,
        physics::PhysicsWorld* physics,
        const math::Vec3& focus_pos);

    // 每帧推进流式地块加载/上传/卸载与多区域环境光照平滑过渡
    void update(
        Scene& scene,
        AssetManager& assets,
        async::JobSystem* jobs,
        physics::PhysicsWorld* physics,
        SceneRenderer* renderer,
        const math::Vec3& focus_pos,
        const math::Vec3& camera_pos,
        f32 dt);

    // 查询世界坐标处的水体信息
    CharacterWaterSample query_water_at(const Scene& scene, const math::Vec3& world_pos) const noexcept;

    f32 sample_ground_height(f32 world_x, f32 world_z) const noexcept {
        return evaluate_terrain_height(config_.terrain, world_x, world_z);
    }
    bool is_hole_at(f32 world_x, f32 world_z) const noexcept {
        return is_terrain_hole(config_.terrain, world_x, world_z);
    }

    const WorldZoneState& zone_state() const noexcept { return zone_state_; }
    const SeamlessWorldStats& stats() const noexcept { return stats_; }

private:
    struct LoadedTileRecord {
        ecs::Entity entity{ecs::Entity::invalid()};
        MeshHandle mesh{MeshHandle::invalid()};
        std::string mesh_key{};
        MeshHandle grass{MeshHandle::invalid()};
        usize memory_bytes{0};
        std::vector<ecs::Entity> tree_entities{};
    };

    void upload_tile(
        Scene& scene,
        AssetManager& assets,
        physics::PhysicsWorld* physics,
        TerrainTileMeshResult&& tile);
    void unload_tile(
        Scene& scene,
        AssetManager* assets,
        physics::PhysicsWorld* physics,
        const LoadedTileRecord& rec);
    void update_zone_environment(
        Scene& scene,
        SceneRenderer* renderer,
        const math::Vec3& focus_pos,
        const math::Vec3& camera_pos,
        f32 dt);

    SeamlessWorldConfig config_{};
    u64 generation_id_{1};
    std::unordered_map<TileCoord, LoadedTileRecord, TileCoordHash> loaded_tiles_{};
    std::unordered_set<TileCoord, TileCoordHash> pending_coords_{};
    std::shared_ptr<std::mutex> queue_mutex_{std::make_shared<std::mutex>()};
    std::shared_ptr<std::deque<TerrainTileMeshResult>> completed_queue_{
        std::make_shared<std::deque<TerrainTileMeshResult>>()};
    WorldZoneState zone_state_{};
    SeamlessWorldStats stats_{};
};

// 一键构建的无缝大世界关键实体句柄
struct SeamlessWowWorldHandles {
    ecs::Entity hero{ecs::Entity::invalid()};
    ecs::Entity camera{ecs::Entity::invalid()};
    ecs::Entity inn{ecs::Entity::invalid()};
    ecs::Entity cave{ecs::Entity::invalid()};
    ecs::Entity ocean{ecs::Entity::invalid()};
    ecs::Entity floating_island{ecs::Entity::invalid()};
    std::vector<ecs::Entity> enemies{};
};

// 一键搭建可上天、入地、下海、进双层建筑与地下洞穴的魔兽风格无缝大世界场景
SeamlessWowWorldHandles setup_wow_seamless_world(
    Scene& scene,
    AssetManager& assets,
    physics::PhysicsWorld& physics,
    SeamlessWorldManager& world_mgr,
    bool load_initial_tiles_sync = true);

} // namespace vx::engine
