// ============================================================================
// 模块：vx.math（3D/2D 线性代数与几何数学库）
// 功能：采用右手 Y-up 坐标系、列主序矩阵与 Vulkan [0, 1] 深度范围约定，
//       覆盖标量函数、向量/矩阵/四元数、变换、几何求交、色彩空间与确定性随机数。
// 子分区：
//   :scalar    — 常用常量、角度换算、插值/钳制/平滑与 ease 缓动函数
//   :vec       — Vec2i/Vec2u/Vec2/Vec3/Vec4 及点积、叉积、归一化、反射/投影
//   :mat       — 列主序 Mat3/Mat4、look_at_rh 与 Vulkan 透视/反向 Z/正交投影
//   :quat      — Quat（轴角/欧拉/矩阵互转、Shepperd 算法、nlerp/slerp）
//   :transform — TRS Transform（组合、求逆、矩阵转换与插值）
//   :geometry  — Ray/Plane/Aabb/Sphere/Frustum 及射线求交算法
//   :color     — Color（RGBA/Hex 转换、sRGB 与线性空间互转）
//   :random    — 确定性 PCG32 伪随机数生成器 Rng
// 依赖：vx.core
// 用法：
//   import vx.math;
//   using namespace vx::math;
//   Mat4 vp = Mat4::perspective_rh_zo(to_radians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f)
//           * Mat4::look_at_rh({0, 2, 5}, Vec3::zero());
// ============================================================================
export module vx.math;

export import :scalar;
export import :vec;
export import :mat;
export import :quat;
export import :transform;
export import :geometry;
export import :color;
export import :random;
