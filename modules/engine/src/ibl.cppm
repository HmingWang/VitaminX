// ============================================================================
// 模块分区：vx.engine:ibl（真实 Split-Sum HDR IBL 预计算与级联阴影 CSM）
// 功能：提供纯 C++23 等距柱状全景 HDR 天空生成、余弦半球漫反射 Irradiance 卷积、
//       GGX 重要性采样 Prefiltered Specular 粗糙度图集烘焙、Hammersley BRDF LUT
//       积分，以及带光源空间纹素对齐防抖动的 3 级联 PSSM 阴影矩阵计算。
// 核心接口：
//   IblBakedData{env_map, irradiance_map, prefiltered_map, brdf_lut, prefilter_bands}
//   make_procedural_sky_hdr(...)
//   bake_irradiance_map(...), bake_prefiltered_env_map(...), bake_brdf_lut(...)
//   bake_ibl_from_hdr(env)
//   CsmCascade{light_view_proj, split_depth}, kMaxShadowCascades (3)
//   compute_csm_cascades(...)
// 依赖：vx.core, vx.math, :loaders
// 用法：
//   import vx.engine;
//   auto sky = vx::engine::make_procedural_sky_hdr(128, 64, {0.45f, 0.82f, 0.35f}, 2.4f, ...);
//   auto ibl = vx::engine::bake_ibl_from_hdr(sky);
// ============================================================================
export module vx.engine:ibl;

import std;
import vx.core;
import vx.math;
import :loaders;

export namespace vx::engine {

inline constexpr usize kMaxShadowCascades = 3;
inline constexpr u32 kIblPrefilterBands = 4;

// Split-Sum IBL 烘焙结果集（全部为线性 RGBA32F，上传 GPU 时转换为 RGBA16F）
struct IblBakedData {
    HdrImageData env_map{};
    HdrImageData irradiance_map{};
    HdrImageData prefiltered_map{}; // 高度 = height_per_band * prefilter_bands，纵向堆叠 4 个粗糙度档位
    HdrImageData brdf_lut{};
    u32 prefilter_bands{kIblPrefilterBands};
};

// 单级联阴影描述
struct CsmCascade {
    math::Mat4 light_view_proj{math::Mat4::identity()};
    f32 split_depth{10.0f};
};

// 生成与 skybox.frag 风格一致的等距柱状程序化物理天空 HDR 贴图
HdrImageData make_procedural_sky_hdr(
    u32 width,
    u32 height,
    math::Vec3 sun_dir,
    f32 sun_intensity,
    math::Color zenith,
    math::Color horizon,
    math::Color ground);

// 从等距柱状 HDR 贴图预计算漫反射 Irradiance 贴图（余弦加权半球卷积）
HdrImageData bake_irradiance_map(const HdrImageData& env, u32 width = 48, u32 height = 24);

// 从等距柱状 HDR 贴图预计算 4 档粗糙度 GGX Prefiltered Specular 图集
HdrImageData bake_prefiltered_env_map(
    const HdrImageData& env,
    u32 width = 96,
    u32 height_per_band = 48,
    u32 bands = kIblPrefilterBands);

// 预计算 Hammersley + GGX Split-Sum BRDF 积分查找表（x=NdotV, y=roughness -> r=scale, g=bias）
HdrImageData bake_brdf_lut(u32 size = 64);

// 一次性烘焙完整 IBL 数据集
IblBakedData bake_ibl_from_hdr(const HdrImageData& env);

// 计算 3 级联 PSSM 阴影矩阵（带外接球拟合与光源空间纹素对齐，消除镜头移动闪烁）
std::array<CsmCascade, kMaxShadowCascades> compute_csm_cascades(
    const math::Mat4& cam_view,
    f32 fov_y_rad,
    f32 aspect,
    f32 near_plane,
    f32 max_shadow_dist,
    const math::Vec3& light_dir,
    u32 tile_size,
    bool flip_y_for_vulkan);

} // namespace vx::engine
