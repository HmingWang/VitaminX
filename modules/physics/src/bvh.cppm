// ============================================================================
// 模块分区：vx.physics:bvh（静态三角网格 BVH 加速结构与精确几何碰撞）
// 功能：提供面向地形块、建筑 WMO、洞穴通道与导入静态模型的扁平层次包围盒树
//       （BVH），支持双面 Möller–Trumbore 射线求交、AABB 候选三角形查询，以及
//       球体/胶囊体与三角形的精确最近点碰撞推出检测。
// 核心接口：
//   MeshColliderTag, MeshColliderHandle
//   Triangle, MeshRaycastHit, MeshContact
//   TriangleMeshBvh（build/empty/triangle_count/bounds/triangles/raycast/query_aabb）
//   closest_point_on_triangle(), collide_sphere_triangle(), collide_capsule_triangle()
// 用法：
//   import vx.physics;
//   vx::physics::TriangleMeshBvh bvh;
//   bvh.build(verts, indices);
//   auto hit = bvh.raycast({{0, 10, 0}, {0, -1, 0}}, 50.0f);
// ============================================================================
export module vx.physics:bvh;

import std;
import vx.core;
import vx.math;

export namespace vx::physics {

// 强类型静态三角网格碰撞体句柄
struct MeshColliderTag {};
using MeshColliderHandle = Handle<MeshColliderTag>;

// 三角形图元（含预计算单位法线）
struct Triangle {
    math::Vec3 a{math::Vec3::zero()};
    math::Vec3 b{math::Vec3::zero()};
    math::Vec3 c{math::Vec3::zero()};
    math::Vec3 normal{math::Vec3::up()};
};

// 静态三角网格射线命中结果（局部空间）
struct MeshRaycastHit {
    f32 distance{0.0f};
    math::Vec3 point{math::Vec3::zero()};
    math::Vec3 normal{math::Vec3::up()};
    u32 triangle_index{0};
};

// 几何体与三角形接触结果（normal 约定由三角形表面指向外部碰撞体，即推出方向）
struct MeshContact {
    math::Vec3 normal{math::Vec3::up()};
    f32 penetration{0.0f};
    math::Vec3 point{math::Vec3::zero()};
    u32 triangle_index{0};
};

// 计算空间点 P 到三角形 ABC 的最近点（Ericson Voronoi 区域法）
math::Vec3 closest_point_on_triangle(
    const math::Vec3& p,
    const math::Vec3& a,
    const math::Vec3& b,
    const math::Vec3& c) noexcept;

// 球体与单个三角形精确碰撞检测（normal 由三角形指向球心推出方向）
std::optional<MeshContact> collide_sphere_triangle(
    const math::Vec3& center,
    f32 radius,
    const math::Vec3& a,
    const math::Vec3& b,
    const math::Vec3& c) noexcept;

// 胶囊体中心线段 [seg_a, seg_b] 与单个三角形精确碰撞检测（normal 为推出方向）
std::optional<MeshContact> collide_capsule_triangle(
    const math::Vec3& seg_a,
    const math::Vec3& seg_b,
    f32 radius,
    const math::Vec3& a,
    const math::Vec3& b,
    const math::Vec3& c) noexcept;

// 扁平静态三角网格 BVH 加速结构（构建后只读，可跨线程安全共享）
class TriangleMeshBvh {
public:
    TriangleMeshBvh() = default;

    // 从顶点位置数组与三角形索引数组构建 BVH（自动跳过退化三角形）
    void build(std::span<const math::Vec3> vertices, std::span<const u32> indices);

    // 清空树结构与三角形数组
    void clear() noexcept;

    bool empty() const noexcept { return triangles_.empty() || nodes_.empty(); }
    usize triangle_count() const noexcept { return triangles_.size(); }
    usize node_count() const noexcept { return nodes_.size(); }
    const math::Aabb& bounds() const noexcept { return total_bounds_; }
    std::span<const Triangle> triangles() const noexcept { return triangles_; }

    // 局部空间双面射线求交（命中法线自动翻向射线来向，确保单面墙体也能阻挡视线与相机）
    std::optional<MeshRaycastHit> raycast(
        const math::Ray& local_ray,
        f32 max_distance = 1000.0f) const noexcept;

    // 收集与局部空间 AABB 相交的所有候选三角形索引
    void query_aabb(const math::Aabb& local_aabb, std::vector<u32>& out_tri_indices) const;

private:
    struct Node {
        math::Aabb bounds{math::Aabb::empty()};
        u32 left_or_first{0};
        u32 right_or_count{0};
        bool is_leaf{false};
    };

    static constexpr u32 kMaxLeafTriangles = 8;

    u32 build_node(
        std::vector<u32>& order,
        const std::vector<math::Aabb>& tri_bounds,
        const std::vector<math::Vec3>& tri_centroids,
        u32 start,
        u32 end);

    std::vector<Triangle> triangles_{};
    std::vector<Node> nodes_{};
    math::Aabb total_bounds_{math::Aabb::empty()};
};

} // namespace vx::physics
