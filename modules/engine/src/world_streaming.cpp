module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.async;
import vx.ecs;
import vx.physics;
import vx.rhi;

namespace vx::engine {

namespace {

f32 hash2d_01(i32 ix, i32 iz, u32 seed) noexcept {
    u32 h = static_cast<u32>(ix) * 374761393u + static_cast<u32>(iz) * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h = h ^ (h >> 16u);
    return static_cast<f32>(h & 0x00FFFFFFu) / static_cast<f32>(0x01000000u);
}

f32 smoothstep01(f32 t) noexcept {
    t = math::saturate(t);
    return t * t * (3.0f - 2.0f * t);
}

f32 smoothstep_range(f32 edge0, f32 edge1, f32 x) noexcept {
    if (std::abs(edge1 - edge0) < 1e-6f) {
        return x >= edge1 ? 1.0f : 0.0f;
    }
    return smoothstep01((x - edge0) / (edge1 - edge0));
}

// 四象限可平铺地表图集。颜色图的透明通道存粗糙度，法线图的透明通道存微遮蔽。
struct GroundAtlas {
    static constexpr u32 side = 512;
    std::vector<u8> color, normal;
    GroundAtlas() {
        constexpr i32 n = side / 2;
        color.resize(side * side * 4);
        normal.resize(color.size());
        const auto pack = [](f32 v) { return static_cast<u8>(math::saturate(v) * 255.0f + 0.5f); };
        constexpr math::Vec3 palette[]{{0.125f,0.24f,0.044f}, {0.21f,0.113f,0.054f},
                                      {0.28f,0.265f,0.24f}, {0.63f,0.48f,0.285f}};
        for (u32 layer = 0; layer < 4; ++layer) {
            std::vector<f32> height(n*n);
            const auto at = [&](i32 x, i32 y) -> f32& { return height[((y+n)%n)*n + (x+n)%n]; };
            for (i32 y = 0; y < n; ++y) for (i32 x = 0; x < n; ++x) {
                f32 value = 0.0f;
                for (i32 step = 1; step <= 32; step *= 2) {
                    const i32 w = layer == 0 ? std::min(step * 4, 64) : step;
                    const auto h = [&](i32 i, i32 j) {
                        return hash2d_01(i % (n / step), j % (n / w), layer*739u + static_cast<u32>(step));
                    };
                    const f32 u = smoothstep01(static_cast<f32>(x%step) / static_cast<f32>(step));
                    const f32 v = smoothstep01(static_cast<f32>(y%w) / static_cast<f32>(w));
                    const i32 i = x/step, j = y/w;
                    const f32 a = math::lerp(h(i,j), h(i+1,j), u);
                    const f32 b = math::lerp(h(i,j+1), h(i+1,j+1), u);
                    value += (math::lerp(a,b,v) - 0.5f) * (layer == 2 && step >= 8 ? 0.32f : 0.18f);
                }
                if (layer == 2) value -= 0.19f * (1.0f - smoothstep_range(0.0f,0.038f,std::abs(value)));
                if (layer == 3) value = 0.38f * value + 0.045f * std::sin(static_cast<f32>(y)*0.392699f + value);
                at(x,y) = value;
            }
            for (i32 y = 0; y < n; ++y) for (i32 x = 0; x < n; ++x) {
                const auto k = ((static_cast<u32>(y)+layer/2*n)*side + static_cast<u32>(x)+layer%2*n)*4;
                const f32 h = at(x,y);
                const auto c = palette[layer] * (1.0f + h * 1.65f);
                const auto d = math::normalize_safe({at(x-1,y)-at(x+1,y),0.58f,at(x,y-1)-at(x,y+1)},math::Vec3::up());
                color[k]=pack(c.x); color[k+1]=pack(c.y); color[k+2]=pack(c.z);
                color[k+3]=pack((layer == 2 ? 0.69f : 0.87f) - h * 0.35f);
                normal[k]=pack(0.5f+0.5f*d.x); normal[k+1]=pack(0.5f+0.5f*d.z);
                normal[k+2]=pack(d.y); normal[k+3]=pack(0.95f+h*0.55f);
            }
        }
    }
};

f32 value_noise2d(f32 x, f32 z, u32 seed) noexcept {
    const f32 fx = std::floor(x);
    const f32 fz = std::floor(z);
    const i32 ix = static_cast<i32>(fx);
    const i32 iz = static_cast<i32>(fz);
    const f32 u = smoothstep01(x - fx);
    const f32 v = smoothstep01(z - fz);
    const f32 a = hash2d_01(ix, iz, seed);
    const f32 b = hash2d_01(ix + 1, iz, seed);
    const f32 c = hash2d_01(ix, iz + 1, seed);
    const f32 d = hash2d_01(ix + 1, iz + 1, seed);
    return math::lerp(math::lerp(a, b, u), math::lerp(c, d, u), v);
}

f32 fbm2d(f32 x, f32 z, u32 seed) noexcept {
    f32 sum = 0.0f;
    f32 amp = 0.5f;
    f32 freq = 1.0f;
    for (u32 i = 0; i < 4u; ++i) {
        sum += (value_noise2d(x * freq, z * freq, seed + i * 97u) * 2.0f - 1.0f) * amp;
        freq *= 2.03f;
        amp *= 0.48f;
    }
    return sum;
}

math::Color lerp_color(math::Color a, math::Color b, f32 t) noexcept {
    return {
        math::lerp(a.r, b.r, t),
        math::lerp(a.g, b.g, t),
        math::lerp(a.b, b.b, t),
        math::lerp(a.a, b.a, t),
    };
}

std::shared_ptr<physics::TriangleMeshBvh> build_bvh_from_mesh_data(const MeshData& md) {
    std::vector<math::Vec3> positions;
    positions.reserve(md.vertices.size());
    for (const auto& v : md.vertices) {
        positions.push_back(v.position);
    }
    auto bvh = std::make_shared<physics::TriangleMeshBvh>();
    bvh->build(positions, md.indices);
    return bvh;
}

// 树干和五层错开的枝裙共享网格。根部下沉，避免斜坡上露出树底。
MeshData make_world_pine(u32 sides) {
    MeshData md{};
    for (u32 layer = 0; layer <= 5; ++layer) {
        const bool trunk = layer == 0;
        const f32 t = static_cast<f32>(layer);
        const f32 radius = trunk ? 0.22f : 1.95f - 0.24f * t;
        const f32 bottom = trunk ? -0.6f : 0.52f + t * 0.72f;
        const f32 height = trunk ? 5.4f : 2.75f - t * 0.17f;
        const auto start = static_cast<u32>(md.vertices.size());
        for (u32 i = 0; i < sides; ++i) {
            const f32 angle = 6.2831853f * static_cast<f32>(i) / static_cast<f32>(sides) + t * 0.71f;
            const f32 x = std::cos(angle), z = std::sin(angle);
            const f32 noise = hash2d_01(static_cast<i32>(i), static_cast<i32>(layer), 231u);
            const f32 reach = trunk ? 1.0f : (i % 2 ? 0.62f : 0.88f) + noise * 0.2f;
            const f32 shade = 0.48f + t * 0.075f + noise * 0.25f;
            const math::Color edge = trunk ? math::Color{0.17f, 0.09f, 0.042f, 1.0f}
                : math::Color{0.073f * shade, 0.23f * shade, 0.107f * shade, 1.0f};
            const math::Vec3 normal = math::normalize_safe({x, radius / height, z}, math::Vec3::up());
            md.vertices.push_back(Vertex3D{{x * radius * reach, bottom + (1.0f - reach), z * radius * reach},
                                           normal, edge, {}});
            const f32 tip = trunk ? 0.075f : 0.0f;
            md.vertices.push_back(Vertex3D{{x * tip, bottom + height, z * tip}, normal,
                trunk ? edge : math::Color{0.12f, 0.29f, 0.11f, 1.0f}, {}});
        }
        const auto center = static_cast<u32>(md.vertices.size());
        md.vertices.push_back(Vertex3D{{0, bottom + 0.32f, 0}, {0, -1, 0}, {0.028f, 0.062f, 0.031f, 1}, {}});
        for (u32 i = 0; i < sides; ++i) {
            const u32 a = start + i * 2, b = start + ((i + 1) % sides) * 2;
            md.indices.insert(md.indices.end(), {a, a + 1, b, center, a, b});
            if (trunk) md.indices.insert(md.indices.end(), {b, a + 1, b + 1});
        }
    }
    md.recompute_bounds();
    md.bounds.min -= math::Vec3{0.14f, 0.0f, 0.14f};
    md.bounds.max += math::Vec3{0.14f, 0.0f, 0.14f};
    return md;
}

// 向 MeshData 追加一个实体轴对齐盒子（带法线与 UV，正面 CCW）
void append_box(
    MeshData& md,
    math::Vec3 min_p,
    math::Vec3 max_p,
    math::Color color) {
    struct Face {
        math::Vec3 n;
        std::array<math::Vec3, 4> p;
    };
    const std::array<Face, 6> faces{{
        {{ 0,  0,  1}, {{{min_p.x, min_p.y, max_p.z}, {max_p.x, min_p.y, max_p.z}, {max_p.x, max_p.y, max_p.z}, {min_p.x, max_p.y, max_p.z}}}},
        {{ 0,  0, -1}, {{{max_p.x, min_p.y, min_p.z}, {min_p.x, min_p.y, min_p.z}, {min_p.x, max_p.y, min_p.z}, {max_p.x, max_p.y, min_p.z}}}},
        {{ 1,  0,  0}, {{{max_p.x, min_p.y, max_p.z}, {max_p.x, min_p.y, min_p.z}, {max_p.x, max_p.y, min_p.z}, {max_p.x, max_p.y, max_p.z}}}},
        {{-1,  0,  0}, {{{min_p.x, min_p.y, min_p.z}, {min_p.x, min_p.y, max_p.z}, {min_p.x, max_p.y, max_p.z}, {min_p.x, max_p.y, min_p.z}}}},
        {{ 0,  1,  0}, {{{min_p.x, max_p.y, max_p.z}, {max_p.x, max_p.y, max_p.z}, {max_p.x, max_p.y, min_p.z}, {min_p.x, max_p.y, min_p.z}}}},
        {{ 0, -1,  0}, {{{min_p.x, min_p.y, min_p.z}, {max_p.x, min_p.y, min_p.z}, {max_p.x, min_p.y, max_p.z}, {min_p.x, min_p.y, max_p.z}}}},
    }};
    const std::array<math::Vec2, 4> uvs{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
    for (const auto& f : faces) {
        const auto base = static_cast<u32>(md.vertices.size());
        for (usize i = 0; i < 4; ++i) {
            md.vertices.push_back(Vertex3D{f.p[i], f.n, color, uvs[i]});
        }
        md.indices.push_back(base + 0u);
        md.indices.push_back(base + 1u);
        md.indices.push_back(base + 2u);
        md.indices.push_back(base + 0u);
        md.indices.push_back(base + 2u);
        md.indices.push_back(base + 3u);
    }
}

void append_quad(
    MeshData& md,
    math::Vec3 p0,
    math::Vec3 p1,
    math::Vec3 p2,
    math::Vec3 p3,
    math::Color color,
    bool double_sided = true) {
    const math::Vec3 n = math::normalize_safe(math::cross(p1 - p0, p2 - p0), math::Vec3::up());
    const auto base = static_cast<u32>(md.vertices.size());
    md.vertices.push_back({p0, n, color, {0, 0}});
    md.vertices.push_back({p1, n, color, {1, 0}});
    md.vertices.push_back({p2, n, color, {1, 1}});
    md.vertices.push_back({p3, n, color, {0, 1}});
    md.indices.push_back(base + 0u);
    md.indices.push_back(base + 1u);
    md.indices.push_back(base + 2u);
    md.indices.push_back(base + 0u);
    md.indices.push_back(base + 2u);
    md.indices.push_back(base + 3u);
    if (double_sided) {
        const auto back = static_cast<u32>(md.vertices.size());
        md.vertices.push_back({p0, -n, color, {0, 0}});
        md.vertices.push_back({p3, -n, color, {0, 1}});
        md.vertices.push_back({p2, -n, color, {1, 1}});
        md.vertices.push_back({p1, -n, color, {1, 0}});
        md.indices.push_back(back + 0u);
        md.indices.push_back(back + 1u);
        md.indices.push_back(back + 2u);
        md.indices.push_back(back + 0u);
        md.indices.push_back(back + 2u);
        md.indices.push_back(back + 3u);
    }
}

void append_box_center(MeshData& md, math::Vec3 center, math::Vec3 half_ext, math::Color color) {
    append_box(md, center - half_ext, center + half_ext, color);
}

// 由 4 个顶面顶点与厚度生成封闭 6 面实体斜板，避免双面重合四边形产生的 Z-fighting
void append_sloped_slab(
    MeshData& md,
    math::Vec3 p0,
    math::Vec3 p1,
    math::Vec3 p2,
    math::Vec3 p3,
    f32 thickness,
    math::Color color) {
    const math::Vec3 n_top = math::normalize_safe(math::cross(p1 - p0, p2 - p0), math::Vec3::up());
    const math::Vec3 off = -n_top * thickness;
    const math::Vec3 b0 = p0 + off;
    const math::Vec3 b1 = p1 + off;
    const math::Vec3 b2 = p2 + off;
    const math::Vec3 b3 = p3 + off;
    // 顶面、底面与 4 个封边侧面均为单面朝外 CCW
    append_quad(md, p0, p1, p2, p3, color, false);
    append_quad(md, b0, b3, b2, b1, color, false);
    append_quad(md, b0, b1, p1, p0, color, false);
    append_quad(md, b1, b2, p2, p1, color, false);
    append_quad(md, b2, b3, p3, p2, color, false);
    append_quad(md, b3, b0, p0, p3, color, false);
}

math::Color biome_vertex_color(f32 height, f32 sea_level, f32 normal_y) noexcept {
    const f32 rel = height - sea_level;
    const math::Color deep_sand{0.14f, 0.22f, 0.27f, 1.0f};
    const math::Color shallow_sand{0.30f, 0.42f, 0.40f, 1.0f};
    const math::Color wet_beach{0.52f, 0.46f, 0.32f, 1.0f};
    const math::Color beach{0.78f, 0.72f, 0.52f, 1.0f};
    const math::Color grass_low{0.26f, 0.52f, 0.24f, 1.0f};
    const math::Color grass_high{0.34f, 0.58f, 0.28f, 1.0f};
    const math::Color rock{0.42f, 0.41f, 0.39f, 1.0f};
    const math::Color snow{0.88f, 0.92f, 0.96f, 1.0f};

    math::Color base = grass_low;
    if (rel < -3.5f) {
        base = deep_sand;
    } else if (rel < -0.55f) {
        base = lerp_color(deep_sand, shallow_sand, smoothstep_range(-3.5f, -0.55f, rel));
    } else if (rel < 0.45f) {
        base = lerp_color(shallow_sand, wet_beach, smoothstep_range(-0.55f, 0.45f, rel));
    } else if (rel < 1.8f) {
        base = lerp_color(wet_beach, beach, smoothstep_range(0.45f, 1.8f, rel));
    } else if (rel < 3.2f) {
        base = lerp_color(beach, grass_low, smoothstep_range(1.8f, 3.2f, rel));
    } else if (rel < 12.0f) {
        base = lerp_color(grass_low, grass_high, smoothstep_range(3.2f, 12.0f, rel));
    } else if (rel < 20.0f) {
        base = lerp_color(grass_high, rock, smoothstep_range(12.0f, 20.0f, rel));
    } else {
        base = lerp_color(rock, snow, smoothstep_range(20.0f, 28.0f, rel));
    }

    // 陡坡自动混入岩石色
    const f32 slope_rock = 1.0f - smoothstep_range(0.66f, 0.88f, normal_y);
    return lerp_color(base, rock, slope_rock * 0.78f);
}

f32 signed_distance_to_box(const math::Vec3& p, const math::Vec3& center, const math::Vec3& half_ext) noexcept {
    const math::Vec3 q{
        std::abs(p.x - center.x) - half_ext.x,
        std::abs(p.y - center.y) - half_ext.y,
        std::abs(p.z - center.z) - half_ext.z,
    };
    const math::Vec3 outside{std::max(q.x, 0.0f), std::max(q.y, 0.0f), std::max(q.z, 0.0f)};
    return math::length(outside) + std::min(std::max({q.x, q.y, q.z}), 0.0f);
}

bool is_in_seamless_cave_dry_footprint(const TerrainWorldSpec& spec, f32 wx, f32 wz) noexcept {
    if (!spec.enable_wow_landmarks) return false;
    // 精确覆盖矿洞坡道与地下水晶溶洞大厅，避免海面网格横切矿洞内部或误挖周边海域
    const bool in_ramp = (wx >= 16.5f && wx <= 25.5f && wz >= -42.5f && wz <= -15.0f);
    const bool in_hall = (wx >= 9.0f && wx <= 33.0f && wz >= -65.0f && wz <= -41.5f);
    return in_ramp || in_hall;
}

} // namespace

f32 evaluate_terrain_height(const TerrainWorldSpec& spec, f32 world_x, f32 world_z) noexcept {
    const f32 macro = fbm2d(world_x * 0.009f, world_z * 0.009f, spec.seed);
    const f32 detail = fbm2d(world_x * 0.032f, world_z * 0.032f, spec.seed + 511u);
    f32 h = spec.sea_level + 3.5f + macro * 11.0f + detail * 2.1f;

    if (!spec.enable_wow_landmarks) {
        return h;
    }

    // 1. 远方高山环脉（凸显高空飞行视角层次）
    const f32 dist_origin = std::hypot(world_x, world_z);
    if (dist_origin > 95.0f && world_x < 45.0f && world_z < 45.0f) {
        const f32 m_w = smoothstep_range(95.0f, 185.0f, dist_origin);
        h += m_w * (14.0f + std::max(0.0f, macro) * 20.0f);
    }

    // 2. 东侧与东南侧平缓下降至无尽之海海底（北侧避开地下矿洞丘陵，深海约 -11.5m）
    const f32 north_cave_shift = 16.0f * smoothstep_range(4.0f, -14.0f, world_z);
    const f32 ocean_x = smoothstep_range(22.0f + north_cave_shift, 58.0f + north_cave_shift, world_x);
    const f32 ocean_z = smoothstep_range(24.0f, 60.0f, world_z);
    const f32 ocean_blend = std::max(ocean_x, ocean_z * smoothstep_range(-20.0f, 25.0f, world_x));
    const f32 seabed = spec.sea_level - 11.5f + detail * 0.9f;
    h = math::lerp(h, seabed, ocean_blend);

    // 3. 中央出生广场平滑草坪
    const f32 spawn_dist = std::hypot(world_x - WowLandmarkLayout::kHeroSpawn.x, world_z - WowLandmarkLayout::kHeroSpawn.z);
    const f32 spawn_flat = 1.0f - smoothstep_range(9.0f, 22.0f, spawn_dist);
    h = math::lerp(h, 3.5f, spawn_flat);

    // 4. 双层石炉旅店地基整平区（外围广场 y = 3.36f，地基正下方下沉至 y = 3.28f，与一楼地板顶面 y = 3.50f 拉开 22cm 消除共面闪烁）
    const f32 inn_dx = std::max(0.0f, std::abs(world_x - WowLandmarkLayout::kInnOrigin.x) - 8.5f);
    const f32 inn_dz = std::max(0.0f, std::abs(world_z - WowLandmarkLayout::kInnOrigin.z) - 8.0f);
    const f32 inn_flat = 1.0f - smoothstep_range(0.0f, 7.5f, std::hypot(inn_dx, inn_dz));
    const f32 inn_inner_dx = std::max(0.0f, std::abs(world_x - WowLandmarkLayout::kInnOrigin.x) - 6.6f);
    const f32 inn_inner_dz = std::max(0.0f, std::abs(world_z - WowLandmarkLayout::kInnOrigin.z) - 5.6f);
    const f32 inn_basin = 1.0f - smoothstep_range(0.0f, 1.4f, std::hypot(inn_inner_dx, inn_inner_dz));
    const f32 inn_target_y = math::lerp(
        WowLandmarkLayout::kInnOrigin.y - 0.14f,
        WowLandmarkLayout::kInnOrigin.y - 0.22f,
        inn_basin);
    h = math::lerp(h, inn_target_y, inn_flat);

    // 5a. 地下矿洞通道与溶洞大厅覆土丘陵（确保溶洞正上方地表始终高于海平面与顶棚）
    const f32 hall_dx = std::max(0.0f, std::abs(world_x - 21.0f) - 13.0f);
    const f32 hall_dz = std::max(0.0f, std::abs(world_z - (-45.0f)) - 21.0f);
    const f32 hall_hill = 1.0f - smoothstep_range(0.0f, 10.0f, std::hypot(hall_dx, hall_dz));
    h = math::lerp(h, std::max(h, 4.5f), hall_hill);

    // 5. 地下水晶矿洞入口四周整平区（严格锚定 y = 4.0f）
    const f32 cave_dx = std::max(0.0f, std::abs(world_x - 21.0f) - 7.5f);
    const f32 cave_dz = std::max(0.0f, std::abs(world_z - (-18.0f)) - 7.0f);
    const f32 cave_flat = 1.0f - smoothstep_range(0.0f, 8.0f, std::hypot(cave_dx, cave_dz));
    h = math::lerp(h, WowLandmarkLayout::kCaveMouthCenter.y, cave_flat);

    // 6. 海底遗迹周边平坦海床
    const f32 ruin_dist = std::hypot(
        world_x - WowLandmarkLayout::kUnderwaterRuinsOrigin.x,
        world_z - WowLandmarkLayout::kUnderwaterRuinsOrigin.z);
    const f32 ruin_flat = 1.0f - smoothstep_range(9.0f, 18.0f, ruin_dist);
    h = math::lerp(h, WowLandmarkLayout::kUnderwaterRuinsOrigin.y, ruin_flat);

    return h;
}

bool is_terrain_hole(const TerrainWorldSpec& spec, f32 world_x, f32 world_z) noexcept {
    for (const auto& r : spec.holes) {
        if (r.contains(world_x, world_z)) {
            return true;
        }
    }
    return false;
}

TileCoord world_to_tile_coord(f32 world_x, f32 world_z, f32 tile_size) noexcept {
    const f32 s = std::max(tile_size, 1.0f);
    return TileCoord{
        static_cast<i32>(std::floor(world_x / s)),
        static_cast<i32>(std::floor(world_z / s)),
    };
}

TerrainTileMeshResult build_terrain_tile_cpu(
    const TerrainWorldSpec& spec,
    TileCoord coord,
    u64 generation_id) {
    TerrainTileMeshResult out{};
    out.generation_id = generation_id;
    out.coord = coord;

    const u32 res = std::max<u32>(4u, spec.tile_resolution);
    const u32 stride = res + 1u;
    const f32 tile_sz = std::max(spec.tile_size, 4.0f);
    const f32 cell_sz = tile_sz / static_cast<f32>(res);
    const f32 origin_x = static_cast<f32>(coord.x) * tile_sz;
    const f32 origin_z = static_cast<f32>(coord.z) * tile_sz;

    out.mesh_data.vertices.reserve(static_cast<usize>(stride) * stride);
    out.mesh_data.indices.reserve(static_cast<usize>(res) * res * 6u);

    const f32 eps = std::min(cell_sz * 0.5f, 1.0f);
    for (u32 gz = 0; gz < stride; ++gz) {
        const f32 wz = origin_z + static_cast<f32>(gz) * cell_sz;
        for (u32 gx = 0; gx < stride; ++gx) {
            const f32 wx = origin_x + static_cast<f32>(gx) * cell_sz;
            const f32 wy = evaluate_terrain_height(spec, wx, wz);

            const f32 hl = evaluate_terrain_height(spec, wx - eps, wz);
            const f32 hr = evaluate_terrain_height(spec, wx + eps, wz);
            const f32 hd = evaluate_terrain_height(spec, wx, wz - eps);
            const f32 hu = evaluate_terrain_height(spec, wx, wz + eps);
            const math::Vec3 n = math::normalize_safe({hl - hr, 2.0f * eps, hd - hu}, math::Vec3::up());

            out.mesh_data.vertices.push_back(Vertex3D{
                .position = {wx, wy, wz},
                .normal = n,
                .color = biome_vertex_color(wy, spec.sea_level, n.y),
                .uv = {wx * 0.08f, wz * 0.08f},
            });
        }
    }

    for (u32 gz = 0; gz < res; ++gz) {
        for (u32 gx = 0; gx < res; ++gx) {
            const f32 cx = origin_x + (static_cast<f32>(gx) + 0.5f) * cell_sz;
            const f32 cz = origin_z + (static_cast<f32>(gz) + 0.5f) * cell_sz;
            if (is_terrain_hole(spec, cx, cz)) {
                continue; // 地表洞穴挖洞：同时跳过渲染与 BVH 碰撞三角形
            }

            const u32 i00 = gz * stride + gx;
            const u32 i10 = i00 + 1u;
            const u32 i01 = i00 + stride;
            const u32 i11 = i01 + 1u;

            // CCW 正面法线朝 +Y
            out.mesh_data.indices.push_back(i00);
            out.mesh_data.indices.push_back(i01);
            out.mesh_data.indices.push_back(i10);

            out.mesh_data.indices.push_back(i10);
            out.mesh_data.indices.push_back(i01);
            out.mesh_data.indices.push_back(i11);
        }
    }

    out.mesh_data.recompute_bounds();
    out.bvh = build_bvh_from_mesh_data(out.mesh_data);

    // 每个实例只存一条根部数据。按实际网格对角线插值，避免解析高度与渲染面不一致。
    if (spec.enable_grass) {
        const u32 side = static_cast<u32>(std::min(128.0f, std::ceil(tile_sz * 2.0f)));
        auto& grass = out.grass;
        for (u32 z = 0; z < side; ++z) {
            for (u32 x = 0; x < side; ++x) {
                const i32 ix = static_cast<i32>(x), iz = static_cast<i32>(z);
                const u32 seed = spec.seed + static_cast<u32>(coord.x) * 7919u + static_cast<u32>(coord.z) * 104729u;
                const f32 count = static_cast<f32>(res);
                const f32 u = (static_cast<f32>(x) + hash2d_01(ix, iz, seed)) * count / static_cast<f32>(side);
                const f32 v = (static_cast<f32>(z) + hash2d_01(ix, iz, seed + 1u)) * count / static_cast<f32>(side);
                const u32 gx = std::min(static_cast<u32>(u), res - 1u);
                const u32 gz = std::min(static_cast<u32>(v), res - 1u);
                const f32 fx = u - static_cast<f32>(gx), fz = v - static_cast<f32>(gz);
                const u32 base = gz * stride + gx;
                const auto& verts = out.mesh_data.vertices;
                const auto& a = verts[base];
                const auto& b = verts[base + 1];
                const auto& c = verts[base + stride];
                const auto& d = verts[base + stride + 1];
                const bool lower = fx + fz <= 1.0f;
                const auto& p = lower ? a.position : d.position;
                const auto dx = (lower ? b.position : c.position) - p;
                const auto dz = (lower ? c.position : b.position) - p;
                const auto root = p + dx * (lower ? fx : 1.0f - fx) + dz * (lower ? fz : 1.0f - fz);
                if (root.y < spec.sea_level + 2.45f || root.y > spec.sea_level + 15.0f) continue;
                const auto n = math::normalize_safe(math::cross(dz, dx), math::Vec3::up());
                if (n.y < 0.82f || is_terrain_hole(spec, root.x, root.z) ||
                    is_terrain_hole(spec, a.position.x + cell_sz * 0.5f, a.position.z + cell_sz * 0.5f)) continue;
                if (spec.enable_wow_landmarks) {
                    const auto inn = root - WowLandmarkLayout::kInnOrigin;
                    const auto cave = root - WowLandmarkLayout::kCaveMouthCenter;
                    const auto spawn = root - WowLandmarkLayout::kHeroSpawn;
                    if ((std::abs(inn.x) < 6.6f && std::abs(inn.z) < 7.5f) ||
                        std::hypot(cave.x, cave.z) < 6.0f || std::hypot(spawn.x, spawn.z) < 2.0f) continue;
                }
                const f32 patch = value_noise2d(root.x * 0.22f, root.z * 0.22f, spec.seed);
                if (hash2d_01(ix, iz, seed + 2u) > patch * 1.45f) continue;
                const f32 phase = hash2d_01(ix, iz, seed + 3u);
                const f32 height = 0.13f + 0.19f * patch + 0.12f * phase;
                grass.vertices.push_back(Vertex3D{root, n,
                    {0.10f + 0.18f * phase, 0.26f + 0.19f * patch, 0.055f + 0.07f * phase, 1.0f},
                    {phase, height}});
            }
        }
        if (!grass.vertices.empty()) {
            // 每丛最多十二个双面三角形，按距离缩减提交的索引数量。
            for (u32 i = 0; i < 36; ++i) grass.indices.push_back(i);
            // 打散行序，使按预算提交的任意前缀仍覆盖整个地块。
            u32 state = spec.seed ^ 0x9e3779b9u;
            for (usize i = grass.vertices.size(); i > 1; --i) {
                state = state * 1664525u + 1013904223u;
                const usize j = static_cast<usize>((static_cast<u64>(state) * i) >> 32u);
                std::swap(grass.vertices[i-1], grass.vertices[j]);
            }
            grass.recompute_bounds();
            grass.bounds.min -= math::Vec3{0.85f, 0.44f, 0.85f};
            grass.bounds.max += math::Vec3{0.85f, 1.30f, 0.85f};
        }
    }

    // 确定性点缀树木坐标（避开海面、陡坡、洞口、旅店与出生广场）
    for (u32 tz = 0; tz < 4u; ++tz) {
        for (u32 tx = 0; tx < 4u; ++tx) {
            const f32 rx = hash2d_01(coord.x * 4 + static_cast<i32>(tx), coord.z * 4 + static_cast<i32>(tz), spec.seed + 777u);
            const f32 rz = hash2d_01(coord.x * 4 + static_cast<i32>(tx) + 19, coord.z * 4 + static_cast<i32>(tz) + 31, spec.seed + 999u);
            const f32 wx = origin_x + (static_cast<f32>(tx) + 0.2f + rx * 0.6f) * (tile_sz * 0.25f);
            const f32 wz = origin_z + (static_cast<f32>(tz) + 0.2f + rz * 0.6f) * (tile_sz * 0.25f);
            if (is_terrain_hole(spec, wx, wz)) continue;
            const f32 wy = evaluate_terrain_height(spec, wx, wz);
            if (wy < spec.sea_level + 1.8f || wy > spec.sea_level + 16.0f) continue;
            if (spec.enable_wow_landmarks) {
                if (std::hypot(wx - WowLandmarkLayout::kHeroSpawn.x, wz - WowLandmarkLayout::kHeroSpawn.z) < 10.5f) continue;
                if (std::hypot(wx - WowLandmarkLayout::kInnOrigin.x, wz - WowLandmarkLayout::kInnOrigin.z) < 12.5f) continue;
                if (std::hypot(wx + 7.0f, wz + 6.0f) < 3.0f || std::hypot(wx - 12.0f, wz - 8.0f) < 3.0f) continue;
                if (std::hypot(wx - 21.0f, wz - (-19.0f)) < 11.5f) continue;
            }
            if (std::abs(evaluate_terrain_height(spec, wx + 1.0f, wz) - wy) > 0.65f ||
                std::abs(evaluate_terrain_height(spec, wx, wz + 1.0f) - wy) > 0.65f) continue;
            out.tree_positions.push_back({wx, wy, wz});
            out.tree_scales.push_back(0.85f + rx * 0.55f);
        }
    }

    return out;
}

StaticLandmarkMesh build_seamless_inn_mesh() {
    // 双层石炉旅店（局部原点在地板中心 y = 0，大门朝 +Z；所有墙体/楼板/门框/屋顶严格错开零共面）
    StaticLandmarkMesh out{};
    const math::Color stone{0.46f, 0.44f, 0.40f, 1.0f};
    const math::Color wood{0.44f, 0.28f, 0.16f, 1.0f};
    const math::Color plaster{0.78f, 0.72f, 0.60f, 1.0f};
    const math::Color roof{0.52f, 0.18f, 0.14f, 1.0f};

    // 一楼石板地板（略下沉嵌入地基防悬空，顶面严格 y = 0.0f）
    append_box(out.mesh_data, {-6.2f, -0.48f, -5.2f}, {6.2f, 0.0f, 5.2f}, stone);
    // 门廊迎宾台阶（两级矮台阶，完全不与地板南面 z = 5.2 共面）
    append_box(out.mesh_data, {-2.35f, -0.36f, 5.205f}, {2.35f, -0.05f, 6.20f}, stone);
    append_box(out.mesh_data, {-2.55f, -0.36f, 6.205f}, {2.55f, -0.14f, 7.05f}, stone);

    // 一楼外墙（净高 y ∈ [0.004, 3.394]，四角严格错开、与地板/二楼楼板零共面）
    append_box(out.mesh_data, {-6.2f, 0.004f, -5.2f}, {6.2f, 3.394f, -4.8f}, plaster);   // 北墙
    append_box(out.mesh_data, {-6.2f, 0.004f, -4.796f}, {-5.8f, 3.394f, 4.796f}, plaster); // 西墙
    append_box(out.mesh_data, { 5.8f, 0.004f, -4.796f}, { 6.2f, 3.394f, 4.796f}, plaster); // 东墙
    append_box(out.mesh_data, {-6.2f, 0.004f,  4.8f}, {-1.8f, 3.394f, 5.2f}, plaster);    // 南墙左
    append_box(out.mesh_data, { 1.8f, 0.004f,  4.8f}, { 6.2f, 3.394f, 5.2f}, plaster);    // 南墙右

    // 独立突出木质门框与门楣（前后各突出墙面 5-6cm 避免共面，净高 3.18m、净宽 3.24m）
    append_box(out.mesh_data, {-1.80f, 0.004f, 4.74f}, {-1.62f, 3.18f, 5.26f}, wood);   // 左门柱
    append_box(out.mesh_data, { 1.62f, 0.004f, 4.74f}, { 1.80f, 3.18f, 5.26f}, wood);   // 右门柱
    append_box(out.mesh_data, {-1.82f, 3.184f, 4.73f}, { 1.82f, 3.392f, 5.27f}, wood);  // 门楣

    // 室内木柱装饰
    append_box(out.mesh_data, {-3.4f, 0.004f, 1.4f}, {-2.9f, 3.394f, 1.9f}, wood);
    append_box(out.mesh_data, { 2.9f, 0.004f, 1.4f}, { 3.4f, 3.394f, 1.9f}, wood);

    // 二楼楼板（整层位于 y ∈ [3.40, 3.60]，外沿 6cm 木挑檐与上下灰泥墙错开，顶面严格 y = 3.60f）
    append_box(out.mesh_data, {-6.26f, 3.40f, -2.20f}, {6.26f, 3.60f, 5.26f}, wood);      // 南侧大平台
    append_box(out.mesh_data, {-6.26f, 3.40f, -5.26f}, {-3.804f, 3.60f, -2.204f}, wood);  // 西北平台
    append_box(out.mesh_data, { 2.204f, 3.40f, -5.26f}, {6.26f, 3.60f, -2.204f}, wood);   // 东北落地平台
    append_box(out.mesh_data, {-3.80f, 3.40f, -5.26f}, {2.20f, 3.60f, -4.78f}, wood);     // 北侧墙托梁

    // 二楼外墙与南向观景阳台护栏（净高 y ∈ [3.604, 6.96]，四角严格错开零共面）
    append_box(out.mesh_data, {-6.2f, 3.604f, -5.2f}, {6.2f, 6.96f, -4.8f}, plaster);
    append_box(out.mesh_data, {-6.2f, 3.604f, -4.796f}, {-5.8f, 6.96f, 4.796f}, plaster);
    append_box(out.mesh_data, { 5.8f, 3.604f, -4.796f}, { 6.2f, 6.96f, 4.796f}, plaster);
    // 二楼开放式观景前窗矮墙
    append_box(out.mesh_data, {-6.2f, 3.604f,  4.8f}, {6.2f, 4.55f, 5.2f}, wood);
    // 楼梯井防坠护栏（南侧沿 z=-2.18）
    append_box(out.mesh_data, {-3.80f, 3.604f, -2.18f}, {2.20f, 4.45f, -1.98f}, wood);

    // 双坡实体屋顶（厚度 0.28m 封闭斜板，在屋脊处错开 1cm 并覆盖横木脊梁，零双面纸片 Z-fighting）
    append_sloped_slab(
        out.mesh_data,
        {-6.85f, 7.04f, 5.85f},
        { 6.85f, 7.04f, 5.85f},
        { 6.85f, 9.75f, 0.02f},
        {-6.85f, 9.75f, 0.02f},
        0.28f, roof);
    append_sloped_slab(
        out.mesh_data,
        {-6.85f, 9.75f, -0.02f},
        { 6.85f, 9.75f, -0.02f},
        { 6.85f, 7.04f, -5.85f},
        {-6.85f, 7.04f, -5.85f},
        0.28f, roof);
    append_box(out.mesh_data, {-6.92f, 9.48f, -0.22f}, {6.92f, 9.88f, 0.22f}, wood); // 屋脊横梁

    // 楼梯碰撞使用实心楔体，坡面穿过各级踏步中点，避免胶囊反复撞击立面。
    MeshData collision = out.mesh_data;
    const auto first = collision.vertices.size();
    append_box(collision, {-4.05f, -0.10f, -4.74f}, {1.95f, 3.60f, -2.24f}, wood);
    for (usize i = first; i < collision.vertices.size(); ++i) {
        auto& p = collision.vertices[i].position;
        if (p.x < 0.0f && p.y > 0.0f) p.y = 0.0f;
    }
    // 补齐最后半级至二楼平台，避免下楼第一步踩空。
    append_box(collision, {1.95f, 0.004f, -4.74f}, {2.204f, 3.60f, -2.24f}, wood);
    out.bvh = build_bvh_from_mesh_data(collision);
    // 外立面装饰不改变门洞、楼梯与平台碰撞。
    const math::Color oak{0.115f,0.052f,0.024f,1};
    const math::Color glass{0.94f,0.49f,0.12f,1};
    const math::Color slate{0.28f,0.26f,0.235f,1};
    auto trim = [&](f32 x, f32 y, f32 z, f32 w, f32 h, f32 d, math::Color col) {
        append_box(out.mesh_data, {x-w,y-h,z-d}, {x+w,y+h,z+d}, col);
    };
    for (const f32 sign : {-1.0f,1.0f}) {
        for (const f32 x : {1.78f,3.95f,6.13f}) {
            trim(sign*x,3.45f,5.23f,0.105f,3.46f,0.145f,oak);
            trim(sign*x,0.35f,5.23f,0.19f,0.36f,0.205f,slate);
        }
        for (const f32 y : {0.18f,3.52f,6.88f}) {
            trim(6.22f*sign,y,0,0.10f,0.125f,5.29f,oak);
            trim(4.01f*sign,y,5.21f,2.199f,0.12f,0.108f,oak);
        }
        for (const f32 y : {1.9f,5.25f}) {
            for (const f32 z : {-3.45f,0.0f,3.45f}) {
                trim(6.22f*sign,y,z,0.07f,0.94f,0.76f,oak);
                trim(6.31f*sign,y-0.95f,z,0.18f,0.072f,0.89f,slate);
                for (const f32 u : {-0.32f,0.32f}) for (const f32 v : {-0.39f,0.39f})
                    trim(6.296f*sign,y+v,z+u,0.014f,0.345f,0.277f,glass);
            }
        }
        for (const f32 x : {2.83f,5.0f}) {
            trim(x*sign,1.85f,5.25f,0.75f,0.92f,0.08f,oak);
            trim(x*sign,0.92f,5.32f,0.88f,0.07f,0.19f,slate);
            for (const f32 u : {-0.32f,0.32f}) for (const f32 v : {-0.39f,0.39f})
                trim(x*sign+u,1.85f+v,5.34f,0.27f,0.35f,0.019f,glass);
        }
        for (i32 i = 0; i < 12; ++i)
            trim(sign*(0.25f+0.5f*static_cast<f32>(i)),4.29f,5.32f,0.048f,0.62f,0.075f,oak);
        const f32 gable = sign*6.13f;
        append_quad(out.mesh_data,{gable,6.95f,-5.18f},{gable,6.95f,5.18f},
                    {gable,9.49f,0.04f},{gable,9.49f,-0.04f},plaster);
        trim(sign*6.16f,8.1f,0,0.07f,1.22f,0.085f,oak);
        // 山墙斜撑。
        for (const f32 end : {-1.0f,1.0f}) {
            const f32 x = sign*6.24f;
            append_quad(out.mesh_data,{x,7.0f,4.78f*end},{x,7.0f,4.42f*end},
                        {x,9.18f,0.0f},{x,9.36f,0.0f},oak);
        }
    }
    trim(0,4.9f,5.32f,6.32f,0.085f,0.105f,oak);
    trim(0,6.9f,5.31f,6.65f,0.145f,0.145f,oak);
    trim(-3.68f,9.1f,-1.45f,0.56f,1.6f,0.5f,slate);
    trim(-3.68f,10.68f,-1.45f,0.68f,0.13f,0.62f,oak);
    for (i32 row = 0; row < 14; ++row) {
        const f32 z = (static_cast<f32>(row)+0.5f)*0.415f;
        trim(0,9.76f-z*0.465f,z,6.86f,0.036f,0.06f,oak);
    }
    for (i32 s = 0; s < 12; ++s) {
        const f32 x0 = -3.80f + static_cast<f32>(s) * 0.50f;
        const f32 y_top = static_cast<f32>(s + 1) * 0.30f;
        append_box(out.mesh_data, {x0, 0.004f, -4.74f}, {x0 + 0.494f, y_top, -2.24f}, wood);
    }
    out.mesh_data.recompute_bounds();
    return out;
}

StaticLandmarkMesh build_seamless_cave_mesh() {
    // 局部原点在洞口底部中央 (0, 0, 0)，对齐世界坐标 (21, 4.0, -16)
    // 沿 -Z 倾斜下降进入地下水晶溶洞大厅（坡度约 26.5°，全封闭实体岩板零共面闪烁）
    StaticLandmarkMesh out{};
    const math::Color rock_dark{0.24f, 0.23f, 0.26f, 1.0f};
    const math::Color rock_mid{0.34f, 0.32f, 0.36f, 1.0f};
    const math::Color crystal{0.22f, 0.78f, 1.00f, 1.0f};

    // 洞口岩石拱门框（左右石柱顶部止于 3.595f，顶梁自 3.60f 开始，避免重叠共面）
    append_box(out.mesh_data, {-4.6f, -0.5f, -0.8f}, {-3.2f, 3.595f, 0.8f}, rock_mid);
    append_box(out.mesh_data, { 3.2f, -0.5f, -0.8f}, { 4.6f, 3.595f, 0.8f}, rock_mid);
    append_box(out.mesh_data, {-4.62f, 3.60f, -1.2f}, { 4.62f, 5.20f, 1.0f}, rock_mid);

    // 宽敞下行坡道隧道（z: 0 -> -26, y: 0 -> -13, 宽 7.0m, 净高 4.8m）
    const f32 half_w = 3.5f;
    const f32 len = 26.0f;
    const f32 drop = 13.0f;
    const f32 ceil_h = 4.8f;

    // 坡道底板、顶棚、左右岩壁（使用 0.45m 厚度实体斜板替代双面重合四边形）
    append_sloped_slab(
        out.mesh_data,
        {-half_w, 0.0f, 0.0f}, {half_w, 0.0f, 0.0f}, {half_w, -drop, -len}, {-half_w, -drop, -len},
        0.45f, rock_dark);
    append_sloped_slab(
        out.mesh_data,
        {-half_w, ceil_h, 0.0f}, {-half_w, ceil_h - drop, -len}, {half_w, ceil_h - drop, -len}, {half_w, ceil_h, 0.0f},
        0.45f, rock_mid);
    append_sloped_slab(
        out.mesh_data,
        {-half_w, 0.0f, 0.0f}, {-half_w, -drop, -len}, {-half_w, ceil_h - drop, -len}, {-half_w, ceil_h, 0.0f},
        0.45f, rock_mid);
    append_sloped_slab(
        out.mesh_data,
        {half_w, 0.0f, 0.0f}, {half_w, ceil_h, 0.0f}, {half_w, ceil_h - drop, -len}, {half_w, -drop, -len},
        0.45f, rock_mid);

    // 地下溶洞大厅（z: -26 -> -48, x: -11 -> +11, 地面 y = -13.0f, 穹顶 y = -4.0f）
    const f32 hall_y = -drop;
    const f32 hall_ceil = hall_y + 9.0f;
    const f32 hall_z0 = -len;
    const f32 hall_z1 = -len - 22.0f;
    const f32 hx = 11.0f;

    append_box(out.mesh_data, {-hx, hall_y - 0.6f, hall_z1}, {hx, hall_y, hall_z0}, rock_dark);           // 地面
    append_box(out.mesh_data, {-hx, hall_ceil, hall_z1}, {hx, hall_ceil + 0.8f, hall_z0}, rock_mid);       // 顶棚
    append_box(out.mesh_data, {-hx - 0.8f, hall_y + 0.004f, hall_z1 + 0.004f}, {-hx, hall_ceil - 0.004f, hall_z0 - 0.004f}, rock_mid); // 西壁
    append_box(out.mesh_data, {hx, hall_y + 0.004f, hall_z1 + 0.004f}, {hx + 0.8f, hall_ceil - 0.004f, hall_z0 - 0.004f}, rock_mid);   // 东壁
    append_box(out.mesh_data, {-hx, hall_y + 0.004f, hall_z1 - 0.8f}, {hx, hall_ceil - 0.004f, hall_z1}, rock_mid);                    // 北壁
    // 南壁（预留中间隧道开口 [-half_w, half_w]）
    append_box(out.mesh_data, {-hx, hall_y + 0.004f, hall_z0 - 0.6f}, {-half_w, hall_ceil - 0.004f, hall_z0 + 0.2f}, rock_mid);
    append_box(out.mesh_data, {half_w, hall_y + 0.004f, hall_z0 - 0.6f}, {hx, hall_ceil - 0.004f, hall_z0 + 0.2f}, rock_mid);
    append_box(out.mesh_data, {-half_w + 0.004f, hall_y + ceil_h, hall_z0 - 0.6f}, {half_w - 0.004f, hall_ceil - 0.004f, hall_z0 + 0.2f}, rock_mid);

    // 溶洞内部发光水晶簇
    append_box_center(out.mesh_data, {-6.5f, hall_y + 1.804f, hall_z0 - 11.0f}, {0.6f, 1.8f, 0.6f}, crystal);
    append_box_center(out.mesh_data, { 6.5f, hall_y + 2.204f, hall_z0 - 12.0f}, {0.7f, 2.2f, 0.7f}, crystal);
    append_box_center(out.mesh_data, { 0.0f, hall_y + 2.404f, hall_z1 + 3.5f},  {0.9f, 2.4f, 0.9f}, crystal);

    out.mesh_data.recompute_bounds();
    out.bvh = build_bvh_from_mesh_data(out.mesh_data);
    return out;
}

StaticLandmarkMesh build_underwater_ruins_mesh() {
    StaticLandmarkMesh out{};
    const math::Color marble{0.58f, 0.66f, 0.68f, 1.0f};
    const math::Color pearl{0.25f, 0.96f, 0.88f, 1.0f};

    // 海底石台与四柱拱门
    append_box(out.mesh_data, {-7.0f, -0.5f, -7.0f}, {7.0f, 0.25f, 7.0f}, marble);
    append_box(out.mesh_data, {-5.2f, 0.25f, -5.2f}, {-3.8f, 6.2f, -3.8f}, marble);
    append_box(out.mesh_data, { 3.8f, 0.25f, -5.2f}, { 5.2f, 6.2f, -3.8f}, marble);
    append_box(out.mesh_data, {-5.2f, 0.25f,  3.8f}, {-3.8f, 6.2f,  5.2f}, marble);
    append_box(out.mesh_data, { 3.8f, 0.25f,  3.8f}, { 5.2f, 6.2f,  5.2f}, marble);
    // 顶部横梁拱门
    append_box(out.mesh_data, {-5.6f, 6.2f, -5.4f}, {5.6f, 7.2f, -3.6f}, marble);
    append_box(out.mesh_data, {-5.6f, 6.2f,  3.6f}, {5.6f, 7.2f,  5.4f}, marble);
    // 柱脚、柱冠及环箍，保留中央通道。
    for (const f32 x : {-4.5f,4.5f}) for (const f32 z : {-4.5f,4.5f}) {
        for (const f32 y : {0.41f,5.99f})
            append_box_center(out.mesh_data,{x,y,z},{1.02f,0.153f,1.02f},marble);
        for (const f32 y : {0.7f,1.02f,5.42f,5.71f})
            append_box_center(out.mesh_data,{x,y,z},{0.83f,0.085f,0.83f}, {0.28f,0.46f,0.41f,1.0f});
        for (const f32 s : {-1.0f,1.0f})
            append_box_center(out.mesh_data,{x+s*0.71f,3.24f,z},{0.024f,2.08f,0.09f},pearl);
    }
    // 祭坛与珍珠
    append_box_center(out.mesh_data, {0.0f, 0.85f, 0.0f}, {1.2f, 0.6f, 1.2f}, marble);
    append_box_center(out.mesh_data, {0.0f, 2.0f, 0.0f}, {0.55f, 0.55f, 0.55f}, pearl);

    out.mesh_data.recompute_bounds();
    out.bvh = build_bvh_from_mesh_data(out.mesh_data);
    return out;
}

StaticLandmarkMesh build_floating_island_mesh() {
    StaticLandmarkMesh out{};
    const math::Color grass{0.28f, 0.64f, 0.34f, 1.0f};
    const math::Color rock{0.46f, 0.42f, 0.38f, 1.0f};
    const math::Color arcane{0.40f, 0.72f, 1.00f, 1.0f};

    // 平坦顶台（顶面 y = 0.0，直径约 24m）
    append_box(out.mesh_data, {-12.0f, -1.2f, -12.0f}, {12.0f, 0.0f, 12.0f}, grass);
    // 底部倒金字塔岩锥层叠
    append_box(out.mesh_data, {-9.0f, -4.0f, -9.0f}, {9.0f, -1.2f, 9.0f}, rock);
    append_box(out.mesh_data, {-5.5f, -8.0f, -5.5f}, {5.5f, -4.0f, 5.5f}, rock);
    append_box(out.mesh_data, {-2.5f, -12.5f, -2.5f}, {2.5f, -8.0f, 2.5f}, rock);

    // 岛顶奥术圆环石柱
    append_box(out.mesh_data, {-5.0f, 0.0f, -4.0f}, {-3.8f, 5.0f, -2.8f}, arcane);
    append_box(out.mesh_data, { 3.8f, 0.0f, -4.0f}, { 5.0f, 5.0f, -2.8f}, arcane);
    append_box(out.mesh_data, {-5.2f, 5.0f, -4.2f}, { 5.2f, 5.9f, -2.6f}, arcane);

    out.mesh_data.recompute_bounds();
    out.bvh = build_bvh_from_mesh_data(out.mesh_data);
    return out;
}

MeshData build_seamless_ocean_mesh(
    const TerrainWorldSpec& spec,
    math::Vec3 center_xz,
    math::Vec2 half_extents,
    f32 surface_y,
    u32 resolution) {
    const u32 res = std::max<u32>(8u, resolution);
    const f32 width = half_extents.x * 2.0f;
    const f32 depth_z = half_extents.y * 2.0f;
    MeshData mesh = make_water_grid(width, depth_z, res, res, {1.0f, 1.0f, 1.0f, 1.0f});
    for (auto& v : mesh.vertices) {
        const f32 wx = center_xz.x + v.position.x;
        const f32 wz = center_xz.z + v.position.z;
        const f32 terrain_h = evaluate_terrain_height(spec, wx, wz);
        const f32 signed_depth = surface_y - terrain_h; // >0 水下，<0 陆地
        const f32 depth_pos = std::max(0.0f, signed_depth);
        v.color = {
            math::saturate(signed_depth / 8.0f + 0.5f), // r: 近岸有符号水深 [-4m, +4m] -> [0, 1]，0.5 精确对应海岸线
            math::saturate(depth_pos / 12.0f),          // g: 宏观水深吸收 [0m, 12m]
            math::saturate(depth_pos / 2.8f),           // b: 浅滩泡沫参考
            1.0f,
        };
        v.uv = {wx * 0.02f, wz * 0.02f};
    }
    // 剔除位于水晶矿洞地下通道/溶洞大厅以及深埋干陆地内部的海面三角形
    std::vector<u32> filtered_indices;
    filtered_indices.reserve(mesh.indices.size());
    for (usize i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const u32 i0 = mesh.indices[i];
        const u32 i1 = mesh.indices[i + 1];
        const u32 i2 = mesh.indices[i + 2];
        const auto in_cave = [&](u32 idx) {
            const auto& p = mesh.vertices[idx].position;
            return is_in_seamless_cave_dry_footprint(spec, center_xz.x + p.x, center_xz.z + p.z);
        };
        if (in_cave(i0) || in_cave(i1) || in_cave(i2)) continue;

        const auto h_at = [&](u32 idx) {
            const auto& p = mesh.vertices[idx].position;
            return evaluate_terrain_height(spec, center_xz.x + p.x, center_xz.z + p.z);
        };
        if (h_at(i0) > surface_y + 0.85f &&
            h_at(i1) > surface_y + 0.85f &&
            h_at(i2) > surface_y + 0.85f) {
            continue;
        }
        filtered_indices.push_back(i0);
        filtered_indices.push_back(i1);
        filtered_indices.push_back(i2);
    }
    mesh.indices = std::move(filtered_indices);
    mesh.recompute_bounds();
    // 扩展 Y 轴视锥安全包络，防止水下平视时整片海面被视锥剔除导致闪烁
    mesh.bounds.min.y = -1.5f;
    mesh.bounds.max.y = 1.5f;
    return mesh;
}

void SeamlessWorldManager::configure(const SeamlessWorldConfig& cfg) {
    config_ = cfg;
    stats_.loaded_tiles = static_cast<u32>(loaded_tiles_.size());
    stats_.pending_tiles = static_cast<u32>(pending_coords_.size());
}

std::vector<TileCoord> collect_prioritized_missing_tiles(
    TileCoord center,
    i32 active_radius,
    const math::Vec2& forward_xz,
    const std::function<bool(TileCoord)>& is_present_or_pending) {
    struct Entry {
        TileCoord coord{};
        i32 dist_sq{0};
        f32 forward_dot{0.0f};
    };
    const f32 fwd_len = std::hypot(forward_xz.x, forward_xz.y);
    const math::Vec2 fwd = fwd_len > 1e-4f
                               ? math::Vec2{forward_xz.x / fwd_len, forward_xz.y / fwd_len}
                               : math::Vec2{0.0f, 0.0f};
    const i32 r = std::max(0, active_radius);
    std::vector<Entry> entries;
    entries.reserve(static_cast<usize>((2 * r + 1) * (2 * r + 1)));
    for (i32 dz = -r; dz <= r; ++dz) {
        for (i32 dx = -r; dx <= r; ++dx) {
            const TileCoord c{center.x + dx, center.z + dz};
            if (is_present_or_pending && is_present_or_pending(c)) continue;
            const i32 d2 = dx * dx + dz * dz;
            const f32 len = std::hypot(static_cast<f32>(dx), static_cast<f32>(dz));
            const f32 dot_f = (len > 1e-4f && fwd_len > 1e-4f)
                                  ? ((static_cast<f32>(dx) * fwd.x + static_cast<f32>(dz) * fwd.y) / len)
                                  : 0.0f;
            entries.push_back(Entry{.coord = c, .dist_sq = d2, .forward_dot = dot_f});
        }
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        if (a.dist_sq != b.dist_sq) return a.dist_sq < b.dist_sq;
        return a.forward_dot > b.forward_dot;
    });
    std::vector<TileCoord> out;
    out.reserve(entries.size());
    for (const auto& e : entries) {
        out.push_back(e.coord);
    }
    return out;
}

void SeamlessWorldManager::unload_tile(
    Scene& scene,
    AssetManager* assets,
    physics::PhysicsWorld* physics,
    const LoadedTileRecord& rec) {
    if (rec.entity.is_valid() && scene.world().alive(rec.entity)) {
        if (physics) {
            if (auto* mc = scene.world().try_get<MeshColliderComponent>(rec.entity); mc && mc->handle.is_valid()) {
                (void)physics->remove_static_mesh(mc->handle);
                mc->handle = physics::MeshColliderHandle::invalid();
            }
        }
        (void)scene.destroy_recursive(rec.entity);
    }
    if (assets && rec.mesh.is_valid()) {
        (void)assets->destroy_mesh(rec.mesh);
    }
    if (assets && rec.grass.is_valid()) (void)assets->destroy_mesh(rec.grass);
    stats_.estimated_memory_bytes = stats_.estimated_memory_bytes > rec.memory_bytes
                                        ? stats_.estimated_memory_bytes - rec.memory_bytes
                                        : 0u;
}

void SeamlessWorldManager::reset(
    Scene& scene,
    AssetManager* assets,
    physics::PhysicsWorld* physics) {
    ++generation_id_;
    for (const auto& [coord, rec] : loaded_tiles_) {
        (void)coord;
        unload_tile(scene, assets, physics, rec);
    }
    loaded_tiles_.clear();
    pending_coords_.clear();
    if (queue_mutex_ && completed_queue_) {
        std::lock_guard<std::mutex> lock(*queue_mutex_);
        completed_queue_->clear();
    }
    zone_state_ = {};
    stats_ = {};
}

void SeamlessWorldManager::upload_tile(
    Scene& scene,
    AssetManager& assets,
    physics::PhysicsWorld* physics,
    TerrainTileMeshResult&& tile) {
    if (loaded_tiles_.contains(tile.coord)) {
        return;
    }

    const std::string mesh_key = std::format("terrain_tile_{}_{}", tile.coord.x, tile.coord.z);
    auto mesh_res = assets.create_mesh(mesh_key, tile.mesh_data);
    if (!mesh_res) {
        log::warn("[SeamlessWorld] 上传地形地块 ({}, {}) 失败: {}",
                  tile.coord.x, tile.coord.z, mesh_res.error().format());
        return;
    }

    static const GroundAtlas atlas{};
    const auto albedo = assets.get_or_create_texture("world:surface_color_rough", atlas.side, atlas.side,
        std::as_bytes(std::span{atlas.color}), rhi::Format::R8G8B8A8_Unorm);
    const auto normal = assets.get_or_create_normal("world:surface_normal_ao", atlas.side, atlas.side,
        std::as_bytes(std::span{atlas.normal}));
    const ecs::Entity e = scene.spawn(std::format("地形块 ({},{})", tile.coord.x, tile.coord.z)).entity();
    scene.world().emplace<MeshRendererComponent>(e, MeshRendererComponent{
        .mesh = *mesh_res,
        .texture = albedo && normal ? *albedo : TextureAssetHandle::invalid(),
        .normal_texture = albedo && normal ? *normal : TextureAssetHandle::invalid(),
        .mesh_asset = mesh_key,
        .tint = math::Color::white(),
        .visible = true,
        .material = {
            .base_color = math::Color::white(),
            .metallic = 0.02f,
            .roughness = 0.88f,
            .ao = 1.0f,
            .emissive_strength = 0.0f,
            .terrain_sea_level = config_.terrain.sea_level,
        },
    });
    scene.world().emplace<BoundsComponent>(e, BoundsComponent{
        .local_bounds = tile.mesh_data.bounds,
    });

    MeshColliderComponent mc{};
    mc.enabled = true;
    mc.mesh_asset = mesh_key;
    mc.bvh = tile.bvh;
    mc.dirty = false;
    if (physics && mc.bvh && !mc.bvh->empty()) {
        mc.handle = physics->add_static_mesh(mc.bvh, math::Mat4::identity(), mc.layer_mask, e);
    }
    scene.world().emplace<MeshColliderComponent>(e, std::move(mc));

    // 生成轻量树木点缀作为地块子实体（卸载地块时自动连带清理，并跟踪句柄以支持动态距离 LOD）
    std::vector<ecs::Entity> tree_entities;
    if (!tile.tree_positions.empty()) {
        static const MeshData pine = make_world_pine(32);
        static const MeshData distant = make_world_pine(8);
        (void)assets.get_or_create_mesh("world:pine_far", distant);
        if (auto mesh = assets.get_or_create_mesh("world:pine", pine)) {
            tree_entities.reserve(tile.tree_positions.size());
            for (usize i = 0; i < tile.tree_positions.size(); ++i) {
                const auto pos = tile.tree_positions[i];
                const f32 sc = tile.tree_scales[i];
                const f32 width = 0.85f + 0.15f * std::sin(pos.x + pos.z);
                const ecs::Entity tree_e = scene.spawn("松树")
                    .with_position(pos)
                    .with_scale({width * sc, sc, width * sc})
                    .with_parent(e)
                    .with_mesh(*mesh, math::Color::white(), true, pine.bounds)
                    .entity();
                tree_entities.push_back(tree_e);
            }
        }
    }

    MeshHandle grass = MeshHandle::invalid();
    usize grass_bytes = 0u;
    if (!tile.grass.vertices.empty()) {
        const auto key = std::format("grass_tile_{}_{}", tile.coord.x, tile.coord.z);
        grass_bytes = tile.grass.vertices.size() * sizeof(Vertex3D) + tile.grass.indices.size() * sizeof(u32);
        if (auto result = assets.create_mesh(key, tile.grass, true)) {
            grass = *result;
            const auto child = scene.spawn("草丛").with_parent(e).entity();
            scene.world().emplace<MeshRendererComponent>(child, MeshRendererComponent{
                .mesh = grass, .mesh_asset = key, .material = {.roughness = 0.92f}});
        } else {
            log::warn("草丛上传失败：{}", result.error().format());
            grass_bytes = 0u;
        }
    }
    const usize mesh_bytes =
        tile.mesh_data.vertices.size() * sizeof(Vertex3D) + tile.mesh_data.indices.size() * sizeof(u32);
    const usize bvh_bytes = tile.bvh ? (tile.mesh_data.indices.size() / 3u) * 64u : 0u;
    const usize total_bytes = mesh_bytes + bvh_bytes + grass_bytes;
    loaded_tiles_.emplace(
        tile.coord,
        LoadedTileRecord{e, *mesh_res, mesh_key, grass, total_bytes, std::move(tree_entities)});
    stats_.estimated_memory_bytes += total_bytes;
    ++stats_.total_tiles_streamed;
    stats_.loaded_tiles = static_cast<u32>(loaded_tiles_.size());
}

void SeamlessWorldManager::preload_tiles_sync(
    Scene& scene,
    AssetManager& assets,
    physics::PhysicsWorld* physics,
    const math::Vec3& focus_pos) {
    if (!config_.enabled) {
        return;
    }
    const TileCoord center = world_to_tile_coord(focus_pos.x, focus_pos.z, config_.terrain.tile_size);
    stats_.center_tile = center;
    const i32 r = std::max(0, config_.active_radius);
    for (i32 dz = -r; dz <= r; ++dz) {
        for (i32 dx = -r; dx <= r; ++dx) {
            const TileCoord c{center.x + dx, center.z + dz};
            if (!loaded_tiles_.contains(c)) {
                auto tile = build_terrain_tile_cpu(config_.terrain, c, generation_id_);
                upload_tile(scene, assets, physics, std::move(tile));
            }
        }
    }
    stats_.loaded_tiles = static_cast<u32>(loaded_tiles_.size());
    stats_.pending_tiles = static_cast<u32>(pending_coords_.size());
}

void SeamlessWorldManager::update(
    Scene& scene,
    AssetManager& assets,
    async::JobSystem* jobs,
    physics::PhysicsWorld* physics,
    SceneRenderer* renderer,
    const math::Vec3& focus_pos,
    const math::Vec3& camera_pos,
    f32 dt) {
    if (config_.enabled) {
        const TileCoord center = world_to_tile_coord(focus_pos.x, focus_pos.z, config_.terrain.tile_size);
        stats_.center_tile = center;

        // 1. 按中心距离与相机前向优先级派发缺失地块生成任务
        const math::Vec2 forward_xz{focus_pos.x - camera_pos.x, focus_pos.z - camera_pos.z};
        const auto missing_coords = collect_prioritized_missing_tiles(
            center,
            config_.active_radius,
            forward_xz,
            [this](TileCoord c) { return loaded_tiles_.contains(c) || pending_coords_.contains(c); });
        for (const TileCoord c : missing_coords) {
            if (config_.async_generation && jobs != nullptr) {
                pending_coords_.insert(c);
                const TerrainWorldSpec spec_copy = config_.terrain;
                const u64 gen_id = generation_id_;
                auto q_mtx = queue_mutex_;
                auto q_ptr = completed_queue_;
                jobs->submit([spec_copy, c, gen_id, q_mtx, q_ptr]() {
                    auto res = build_terrain_tile_cpu(spec_copy, c, gen_id);
                    std::lock_guard<std::mutex> lock(*q_mtx);
                    q_ptr->push_back(std::move(res));
                });
            } else {
                auto res = build_terrain_tile_cpu(config_.terrain, c, generation_id_);
                upload_tile(scene, assets, physics, std::move(res));
            }
        }

        // 2. 主线程按每帧上传预算消费已完成的异步地块
        u32 uploaded = 0;
        const u32 budget = std::max<u32>(1u, config_.max_uploads_per_frame);
        while (uploaded < budget) {
            std::optional<TerrainTileMeshResult> next_tile;
            {
                std::lock_guard<std::mutex> lock(*queue_mutex_);
                if (!completed_queue_->empty()) {
                    next_tile = std::move(completed_queue_->front());
                    completed_queue_->pop_front();
                }
            }
            if (!next_tile) {
                break;
            }
            if (next_tile->generation_id != generation_id_) {
                continue; // 丢弃旧场景遗留任务结果
            }
            pending_coords_.erase(next_tile->coord);
            const i32 dist = std::max(
                std::abs(next_tile->coord.x - center.x),
                std::abs(next_tile->coord.z - center.z));
            if (dist <= std::max(config_.unload_radius, config_.active_radius)) {
                upload_tile(scene, assets, physics, std::move(*next_tile));
                ++uploaded;
            }
        }

        // 3. 滞回卸载远离焦点的地块
        const i32 unload_r = std::max(config_.unload_radius, config_.active_radius + 1);
        std::vector<TileCoord> to_unload;
        for (const auto& [c, rec] : loaded_tiles_) {
            (void)rec;
            const i32 dist = std::max(std::abs(c.x - center.x), std::abs(c.z - center.z));
            if (dist > unload_r) {
                to_unload.push_back(c);
            }
        }
        for (const auto& c : to_unload) {
            auto it = loaded_tiles_.find(c);
            if (it != loaded_tiles_.end()) {
                unload_tile(scene, &assets, physics, it->second);
                loaded_tiles_.erase(it);
                ++stats_.total_tiles_unloaded;
            }
        }

        // 4. 内存预算驱逐：超预算时优先淘汰距离中心最远且在 3x3 核心区以外的地块
        if (config_.max_tile_memory_bytes > 0u) {
            while (stats_.estimated_memory_bytes > config_.max_tile_memory_bytes) {
                auto farthest = loaded_tiles_.end();
                i32 best_d2 = -1;
                for (auto it = loaded_tiles_.begin(); it != loaded_tiles_.end(); ++it) {
                    const i32 dx = it->first.x - center.x;
                    const i32 dz = it->first.z - center.z;
                    const i32 cheb = std::max(std::abs(dx), std::abs(dz));
                    if (cheb <= 1) continue; // 保护玩家周边 3x3 核心区域
                    const i32 d2 = dx * dx + dz * dz;
                    if (d2 > best_d2) {
                        best_d2 = d2;
                        farthest = it;
                    }
                }
                if (farthest == loaded_tiles_.end()) break;
                unload_tile(scene, &assets, physics, farthest->second);
                loaded_tiles_.erase(farthest);
                ++stats_.total_tiles_unloaded;
                ++stats_.total_tiles_evicted_by_budget;
            }
        }

        // 5. 松树距离 LOD 动态切换（带 ±4m 滞回，消除边界闪烁）
        const MeshHandle pine_high = assets.find_mesh("world:pine");
        const MeshHandle pine_far = assets.find_mesh("world:pine_far");
        u32 high_cnt = 0u;
        u32 far_cnt = 0u;
        if (pine_high.is_valid() && pine_far.is_valid()) {
            const f32 far_thresh = std::max(8.0f, config_.tree_lod_distance + 4.0f);
            const f32 near_thresh = std::max(4.0f, config_.tree_lod_distance - 4.0f);
            auto& world = scene.world();
            for (const auto& [coord, rec] : loaded_tiles_) {
                (void)coord;
                for (const ecs::Entity tree_e : rec.tree_entities) {
                    if (!world.alive(tree_e)) continue;
                    const auto* tf = world.try_get<TransformComponent>(tree_e);
                    auto* mr = world.try_get<MeshRendererComponent>(tree_e);
                    if (!tf || !mr) continue;
                    const f32 d_xz = std::hypot(tf->local.position.x - camera_pos.x,
                                                tf->local.position.z - camera_pos.z);
                    if (mr->mesh == pine_high && d_xz > far_thresh) {
                        mr->mesh = pine_far;
                        mr->mesh_asset = "world:pine_far";
                    } else if (mr->mesh == pine_far && d_xz < near_thresh) {
                        mr->mesh = pine_high;
                        mr->mesh_asset = "world:pine";
                    }
                    if (mr->mesh == pine_far) ++far_cnt;
                    else ++high_cnt;
                }
            }
        }
        stats_.pine_lod_high_count = high_cnt;
        stats_.pine_lod_far_count = far_cnt;

        stats_.loaded_tiles = static_cast<u32>(loaded_tiles_.size());
        stats_.pending_tiles = static_cast<u32>(pending_coords_.size());
    }

    update_zone_environment(scene, renderer, focus_pos, camera_pos, dt);
}

CharacterWaterSample SeamlessWorldManager::query_water_at(
    const Scene& scene,
    const math::Vec3& world_pos) const noexcept {
    CharacterWaterSample best{};
    auto& world = const_cast<Scene&>(scene).world();

    // 室内与地下洞穴区域隔离海洋水体判定，避免大范围海洋包围盒误覆盖干爽室内/矿洞
    bool in_dry_interior = false;
    world.view<TransformComponent, ZoneVolumeComponent>().each(
        [&](const TransformComponent& tf, const ZoneVolumeComponent& z) {
            if (!z.enabled || (!z.is_cave && !z.is_indoor)) return;
            if (signed_distance_to_box(world_pos, tf.local.position, z.half_extents) <= 0.0f) {
                in_dry_interior = true;
            }
        });

    world.view<TransformComponent, WaterVolumeComponent>().each(
        [&](const TransformComponent& tf, const WaterVolumeComponent& w) {
            if (!w.enabled) return;
            const math::Vec3 center = tf.local.position;
            if (!w.contains_xz(center, world_pos.x, world_pos.z)) return;
            if (world_pos.y > w.surface_y + 2.0f || world_pos.y < w.floor_y - 2.0f) return;
            if (w.is_ocean) {
                if (in_dry_interior) return;
                if (config_.enabled && is_in_seamless_cave_dry_footprint(config_.terrain, world_pos.x, world_pos.z)) {
                    return;
                }
                if (config_.enabled &&
                    evaluate_terrain_height(config_.terrain, world_pos.x, world_pos.z) >= w.surface_y + 0.65f) {
                    return;
                }
            }
            const f32 depth = w.surface_y - world_pos.y;
            if (!best.in_water || w.surface_y > best.water_surface_y) {
                best.in_water = true;
                best.water_surface_y = w.surface_y;
                best.submerge_depth = depth;
                best.water_zone_name = w.zone_name;
            }
        });
    return best;
}

void SeamlessWorldManager::update_zone_environment(
    Scene& scene,
    SceneRenderer* renderer,
    const math::Vec3& focus_pos,
    const math::Vec3& camera_pos,
    f32 dt) {
    // 默认室外晴朗环境
    math::Color t_zenith{0.08f, 0.22f, 0.50f, 1.0f};
    math::Color t_horizon{0.50f, 0.66f, 0.86f, 1.0f};
    math::Color t_ground{0.08f, 0.09f, 0.12f, 1.0f};
    math::Color t_dir_color{1.0f, 0.96f, 0.90f, 1.0f};
    f32 t_dir_intensity = 2.4f;
    f32 t_ambient = 0.18f;
    f32 t_env = 0.78f;
    f32 t_exposure = 1.05f;
    math::Color t_tint{0.0f, 0.0f, 0.0f, 0.0f};
    std::string chosen_name = "艾尔文林地";
    i32 best_prio = std::numeric_limits<i32>::min();
    bool is_indoor = false;
    bool is_cave = false;
    bool is_underwater = false;
    bool is_high_alt = false;

    scene.world().view<TransformComponent, ZoneVolumeComponent>().each(
        [&](const TransformComponent& tf, const ZoneVolumeComponent& z) {
            if (!z.enabled) return;
            const f32 sd = signed_distance_to_box(focus_pos, tf.local.position, z.half_extents);
            if (sd > std::max(0.01f, z.blend_distance)) {
                return;
            }
            const f32 w = (sd <= 0.0f) ? 1.0f : (1.0f - sd / std::max(0.01f, z.blend_distance));
            if (z.priority > best_prio || (z.priority == best_prio && w > 0.5f)) {
                best_prio = z.priority;
                chosen_name = z.zone_name;
                is_indoor = z.is_indoor;
                is_cave = z.is_cave;
                is_underwater = z.is_underwater;
                is_high_alt = z.is_high_altitude;
            }
            if (w > 0.0f) {
                t_zenith = lerp_color(t_zenith, z.sky_zenith, w);
                t_horizon = lerp_color(t_horizon, z.sky_horizon, w);
                t_ground = lerp_color(t_ground, z.sky_ground, w);
                t_dir_color = lerp_color(t_dir_color, z.dir_light_color, w);
                t_dir_intensity = math::lerp(t_dir_intensity, z.dir_light_intensity, w);
                t_ambient = math::lerp(t_ambient, z.ambient_strength, w);
                t_env = math::lerp(t_env, z.env_intensity, w);
                t_exposure = math::lerp(t_exposure, z.exposure, w);
                t_tint = lerp_color(t_tint, z.screen_tint, w);
            }
        });

    const auto cam_water = query_water_at(scene, camera_pos);
    // 相机水下状态加入 ±14cm 滞回，防止水面附近轻微起伏导致横幅与状态高频闪烁
    bool cam_under = zone_state_.camera_underwater;
    if (!cam_water.in_water) {
        cam_under = false;
    } else if (!cam_under && camera_pos.y < cam_water.water_surface_y - 0.14f) {
        cam_under = true;
    } else if (cam_under && camera_pos.y > cam_water.water_surface_y + 0.14f) {
        cam_under = false;
    }
    const auto focus_water = query_water_at(scene, focus_pos);
    zone_state_.in_water = focus_water.in_water && (focus_water.submerge_depth > 0.25f);
    zone_state_.camera_underwater = cam_under;
    if (cam_under) {
        chosen_name = std::string{cam_water.water_zone_name.empty() ? "无尽之海" : cam_water.water_zone_name};
        is_underwater = true;
    }
    // 连续平滑混合水下环境光照与屏幕滤镜，消除临界跳变闪烁
    const f32 under_w = cam_water.in_water
                            ? smoothstep_range(0.18f, -0.32f, camera_pos.y - cam_water.water_surface_y)
                            : 0.0f;
    if (under_w > 0.001f) {
        t_tint = lerp_color(t_tint, {0.04f, 0.26f, 0.42f, 0.34f}, under_w);
        t_zenith = lerp_color(t_zenith, {0.02f, 0.16f, 0.28f, 1.0f}, under_w);
        t_horizon = lerp_color(t_horizon, {0.04f, 0.28f, 0.42f, 1.0f}, under_w);
        t_dir_intensity = math::lerp(t_dir_intensity, 1.0f, under_w);
        t_exposure = math::lerp(t_exposure, 0.92f, under_w);
    }

    if (chosen_name != zone_state_.active_zone_name) {
        zone_state_.active_zone_name = chosen_name;
        zone_state_.banner_zone_name = chosen_name;
        zone_state_.banner_timer = 3.2f;
    } else if (zone_state_.banner_timer > 0.0f) {
        zone_state_.banner_timer = std::max(0.0f, zone_state_.banner_timer - std::max(dt, 0.0f));
    }

    zone_state_.is_indoor = is_indoor;
    zone_state_.is_cave = is_cave;
    zone_state_.is_underwater = is_underwater;
    zone_state_.is_high_altitude = is_high_alt;

    const f32 alpha = (dt <= 0.0f) ? 1.0f : (1.0f - std::exp(-std::max(config_.zone_blend_speed, 0.1f) * dt));
    zone_state_.sky_zenith = lerp_color(zone_state_.sky_zenith, t_zenith, alpha);
    zone_state_.sky_horizon = lerp_color(zone_state_.sky_horizon, t_horizon, alpha);
    zone_state_.sky_ground = lerp_color(zone_state_.sky_ground, t_ground, alpha);
    zone_state_.dir_light_color = lerp_color(zone_state_.dir_light_color, t_dir_color, alpha);
    zone_state_.dir_light_intensity = math::lerp(zone_state_.dir_light_intensity, t_dir_intensity, alpha);
    zone_state_.ambient_strength = math::lerp(zone_state_.ambient_strength, t_ambient, alpha);
    zone_state_.env_intensity = math::lerp(zone_state_.env_intensity, t_env, alpha);
    zone_state_.exposure = math::lerp(zone_state_.exposure, t_exposure, alpha);
    zone_state_.current_screen_tint = lerp_color(zone_state_.current_screen_tint, t_tint, alpha);

    if (renderer != nullptr) {
        auto& rc = renderer->mutable_config();
        rc.dir_light_color = zone_state_.dir_light_color;
        rc.dir_light_intensity = zone_state_.dir_light_intensity;
        rc.ambient_strength = zone_state_.ambient_strength;
        rc.post_process.sky_zenith = zone_state_.sky_zenith;
        rc.post_process.sky_horizon = zone_state_.sky_horizon;
        rc.post_process.sky_ground = zone_state_.sky_ground;
        rc.post_process.env_intensity = zone_state_.env_intensity;
        rc.post_process.exposure = zone_state_.exposure;
    }
}

SeamlessWowWorldHandles setup_wow_seamless_world(
    Scene& scene,
    AssetManager& assets,
    physics::PhysicsWorld& physics,
    SeamlessWorldManager& world_mgr,
    bool load_initial_tiles_sync) {
    SeamlessWowWorldHandles out{};

    SeamlessWorldConfig cfg{};
    cfg.enabled = true;
    cfg.active_radius = 2; // 5x5 = 25 块 = 320m x 320m 常驻
    cfg.unload_radius = 3;
    cfg.max_uploads_per_frame = 2;
    cfg.async_generation = true;
    cfg.terrain.tile_size = 64.0f;
    cfg.terrain.tile_resolution = 32;
    cfg.terrain.sea_level = 0.0f;
    cfg.terrain.enable_wow_landmarks = true;
    cfg.terrain.holes = {WowLandmarkLayout::kCaveHole};
    world_mgr.configure(cfg);

    if (load_initial_tiles_sync) {
        world_mgr.preload_tiles_sync(scene, assets, &physics, WowLandmarkLayout::kHeroSpawn);
    }

    auto add_landmark_entity = [&](std::string name,
                                   const std::string& mesh_key,
                                   const StaticLandmarkMesh& lm,
                                   math::Vec3 pos,
                                   f32 roughness = 0.78f,
                                   f32 emissive = 0.0f) -> ecs::Entity {
        const ecs::Entity e = scene.spawn(std::move(name)).with_position(pos).entity();
        if (auto m = assets.get_or_create_mesh(mesh_key, lm.mesh_data)) {
            scene.world().emplace<MeshRendererComponent>(e, MeshRendererComponent{
                .mesh = *m,
                .mesh_asset = mesh_key,
                .tint = math::Color::white(),
                .visible = true,
                .material = {math::Color::white(), 0.05f, roughness, 1.0f, emissive},
            });
        }
        scene.world().emplace<BoundsComponent>(e, BoundsComponent{lm.mesh_data.bounds});
        MeshColliderComponent mc{};
        mc.enabled = true;
        mc.mesh_asset = mesh_key;
        mc.bvh = lm.bvh;
        mc.dirty = false;
        const math::Mat4 wm = math::Transform{.position = pos}.to_mat4();
        mc.handle = physics.add_static_mesh(mc.bvh, wm, mc.layer_mask, e);
        scene.world().emplace<MeshColliderComponent>(e, std::move(mc));
        return e;
    };

    // 1. 双层石炉旅店（可进入 + 可走上楼梯到二楼）
    out.inn = add_landmark_entity(
        "石炉旅店 (Inn WMO)", "landmark:seamless_inn",
        build_seamless_inn_mesh(), WowLandmarkLayout::kInnOrigin, 0.76f);
    scene.spawn("旅店暖光壁炉").with_position(WowLandmarkLayout::kInnOrigin + math::Vec3{0.0f, 2.5f, 0.0f})
        .with<PointLightComponent>(PointLightComponent{{1.0f, 0.78f, 0.44f, 1.0f}, 9.5f, 16.0f, true});
    scene.spawn("石炉旅店区域").with_position(WowLandmarkLayout::kInnOrigin + math::Vec3{0.0f, 3.6f, 0.0f})
        .with<ZoneVolumeComponent>(ZoneVolumeComponent{
            .enabled = true,
            .zone_name = "石炉旅店",
            .priority = 30,
            .half_extents = {6.0f, 4.0f, 5.0f},
            .blend_distance = 2.0f,
            .is_indoor = true,
            .sky_zenith = {0.10f, 0.08f, 0.06f, 1.0f},
            .sky_horizon = {0.22f, 0.16f, 0.10f, 1.0f},
            .dir_light_color = {1.0f, 0.86f, 0.65f, 1.0f},
            .dir_light_intensity = 0.85f,
            .ambient_strength = 0.34f,
            .env_intensity = 0.55f,
            .exposure = 1.18f,
        });

    // 2. 无缝地下水晶矿洞（从地表洞口顺坡步入地下 -9m 溶洞大厅）
    out.cave = add_landmark_entity(
        "水晶矿洞 (Cave WMO)", "landmark:seamless_cave",
        build_seamless_cave_mesh(), WowLandmarkLayout::kCaveMouthCenter, 0.84f);
    scene.spawn("矿洞水晶主光").with_position(WowLandmarkLayout::kCaveMouthCenter + math::Vec3{0.0f, -9.0f, -36.0f})
        .with<PointLightComponent>(PointLightComponent{{0.28f, 0.76f, 1.0f, 1.0f}, 12.0f, 24.0f, true});
    scene.spawn("水晶矿洞区域").with_position(WowLandmarkLayout::kCaveMouthCenter + math::Vec3{0.0f, -8.5f, -36.0f})
        .with<ZoneVolumeComponent>(ZoneVolumeComponent{
            .enabled = true,
            .zone_name = "幽暗水晶矿洞",
            .priority = 25,
            .half_extents = {13.0f, 6.5f, 14.0f},
            .blend_distance = 5.0f,
            .is_cave = true,
            .sky_zenith = {0.02f, 0.04f, 0.08f, 1.0f},
            .sky_horizon = {0.04f, 0.08f, 0.14f, 1.0f},
            .dir_light_color = {0.42f, 0.68f, 1.0f, 1.0f},
            .dir_light_intensity = 0.35f,
            .ambient_strength = 0.22f,
            .env_intensity = 0.32f,
            .exposure = 1.12f,
            .screen_tint = {0.02f, 0.06f, 0.12f, 0.12f},
        });

    // 3. 无尽之海（水平细分水深网格 + 动态 Gerstner 波浪着色器 + WaterVolumeComponent）与海底遗迹
    const math::Vec2 ocean_half = WowLandmarkLayout::kOceanHalfExtents;
    const math::Vec3 ocean_pos{WowLandmarkLayout::kOceanCenter.x, cfg.terrain.sea_level, WowLandmarkLayout::kOceanCenter.z};
    out.ocean = scene.spawn("无尽之海 (Ocean)").with_position(ocean_pos).entity();
    MeshData ocean_data = build_seamless_ocean_mesh(
        cfg.terrain, WowLandmarkLayout::kOceanCenter, ocean_half, cfg.terrain.sea_level, 160);
    if (auto water_m = assets.get_or_create_mesh("landmark:seamless_ocean", ocean_data)) {
        scene.world().emplace<MeshRendererComponent>(out.ocean, MeshRendererComponent{
            .mesh = *water_m,
            .mesh_asset = "landmark:seamless_ocean",
            .tint = math::Color::white(),
            .visible = true,
            .material = {{0.08f, 0.58f, 0.68f, 0.72f}, 0.08f, 0.08f, 1.0f, 0.0f},
        });
        scene.world().emplace<BoundsComponent>(out.ocean, BoundsComponent{ocean_data.bounds});
    }
    scene.world().emplace<WaterVolumeComponent>(out.ocean, WaterVolumeComponent{
        .enabled = true,
        .is_ocean = true,
        .half_extents = {ocean_half.x, 14.0f, ocean_half.y},
        .surface_y = cfg.terrain.sea_level,
        .floor_y = -20.0f,
        .buoyancy = 1.0f,
        .wave_amplitude = 0.24f,
        .wave_speed = 1.25f,
        .shallow_color = {0.08f, 0.58f, 0.68f, 0.72f},
        .deep_color = {0.02f, 0.14f, 0.28f, 0.94f},
        .zone_name = "无尽之海",
    });

    (void)add_landmark_entity(
        "海底神殿遗迹 (Ruins)", "landmark:underwater_ruins",
        build_underwater_ruins_mesh(), WowLandmarkLayout::kUnderwaterRuinsOrigin, 0.55f, 0.25f);
    scene.spawn("海底珍珠祭坛光").with_position(WowLandmarkLayout::kUnderwaterRuinsOrigin + math::Vec3{0.0f, 2.4f, 0.0f})
        .with<PointLightComponent>(PointLightComponent{{0.18f, 0.96f, 0.88f, 1.0f}, 11.0f, 20.0f, true});

    // 4. 云巅浮空岛（+42m 高空飞行目的地）
    out.floating_island = add_landmark_entity(
        "云巅浮空岛 (Sky Island)", "landmark:floating_island",
        build_floating_island_mesh(), WowLandmarkLayout::kFloatingIslandOrigin, 0.74f);
    scene.spawn("云巅浮空岛区域").with_position(WowLandmarkLayout::kFloatingIslandOrigin + math::Vec3{0.0f, 6.0f, 0.0f})
        .with<ZoneVolumeComponent>(ZoneVolumeComponent{
            .enabled = true,
            .zone_name = "云巅浮空岛",
            .priority = 15,
            .half_extents = {20.0f, 18.0f, 20.0f},
            .blend_distance = 10.0f,
            .is_high_altitude = true,
            .sky_zenith = {0.06f, 0.28f, 0.72f, 1.0f},
            .sky_horizon = {0.66f, 0.82f, 0.98f, 1.0f},
            .dir_light_color = {1.0f, 0.99f, 0.95f, 1.0f},
            .dir_light_intensity = 2.85f,
            .ambient_strength = 0.22f,
            .env_intensity = 0.95f,
            .exposure = 1.10f,
        });

    // 5. 主角（启用 WoW 战斗技能 + 三态游泳/飞行/自动台阶）
    auto hero_asset = std::make_shared<SkeletonAsset>(make_demo_combat_humanoid());
    out.hero = scene.spawn("Hero").with_position(WowLandmarkLayout::kHeroSpawn).entity();
    AnimatorComponent hero_anim{};
    hero_anim.asset = hero_asset;
    hero_anim.asset_path = "procedural:demo_combat_humanoid";
    CharacterControllerComponent cc{};
    apply_wow_character_preset(cc);
    cc.can_fly = true;
    cc.step_height = 0.42f;
    cc.model_yaw_offset_deg = estimate_model_yaw_offset_deg(*hero_asset);
    cc.facing_yaw_rad = math::kPi; // 初始朝 -Z 看向旅店与矿洞方向
    apply_character_rotation(scene.world().get<TransformComponent>(out.hero), cc);
    apply_character_locomotion(hero_anim, cc);
    advance_animator(hero_anim, 0.0f);
    scene.world().emplace<AnimatorComponent>(out.hero, std::move(hero_anim));
    scene.world().emplace<CharacterControllerComponent>(out.hero, std::move(cc));
    scene.world().emplace<BoundsComponent>(out.hero, BoundsComponent{hero_asset->bounds});
    scene.world().emplace<RigidBodyComponent>(out.hero, RigidBodyComponent{
        .body_type = physics::BodyType::Kinematic,
        .shape = physics::ColliderShape::make_capsule(0.35f, 0.55f, {0.0f, 0.90f, 0.0f}),
        .gravity_scale = 0.0f,
    });
    scene.world().emplace<CombatantComponent>(out.hero, CombatantComponent{
        .faction = CombatFaction::Player,
        .level = 60,
        .hp = 1200.0f,
        .max_hp = 1200.0f,
        .resource = 100.0f,
        .max_resource = 100.0f,
        .resource_regen = 16.0f,
        .armor = 220.0f,
        .crit_chance = 0.25f,
        .skills = make_default_wow_skills(),
    });

    // 6. 第三人称弹簧臂主相机（far_plane = 600m 俯瞰无缝大世界）
    out.camera = scene.spawn("MainCamera").with_position({0.0f, 7.0f, 11.0f}).entity();
    scene.world().emplace<CameraComponent>(out.camera, CameraComponent{
        .fov_y_deg = 58.0f,
        .near_plane = 0.15f,
        .far_plane = 600.0f,
        .primary = true,
    });
    SpringArmCameraComponent arm{};
    apply_wow_camera_preset(arm);
    arm.target_entity = out.hero;
    arm.target_name = "Hero";
    arm.yaw_deg = 0.0f;
    arm.pitch_deg = -16.0f;
    arm.arm_length = 7.8f;
    scene.world().emplace<SpringArmCameraComponent>(out.camera, std::move(arm));

    // 7. 野外/海岸/矿洞口 3 只巡逻敌怪（初始坐标与巡逻点均严格贴合地形高度）
    struct EnemySpawnSpec {
        std::string name{};
        f32 x{0.0f}, z{0.0f};
        f32 px{0.0f}, pz{0.0f};
    };
    const std::array<EnemySpawnSpec, 3> enemy_spawns{{
        {"森林狼人", -7.0f, -6.0f, -3.0f, -4.0f},
        {"矿洞哨兵", 16.0f, -13.0f, 20.0f, -11.0f},
        {"海岸鱼人", 12.0f, 8.0f, 16.0f, 10.0f},
    }};
    for (const auto& es : enemy_spawns) {
        const math::Vec3 epos{es.x, evaluate_terrain_height(cfg.terrain, es.x, es.z), es.z};
        const math::Vec3 ppos{es.px, evaluate_terrain_height(cfg.terrain, es.px, es.pz), es.pz};
        auto enemy_asset = std::make_shared<SkeletonAsset>(make_demo_combat_humanoid({0.78f, 0.22f, 0.20f, 1.0f}));
        const ecs::Entity enemy = scene.spawn(es.name).with_position(epos).entity();
        AnimatorComponent ea{};
        ea.asset = enemy_asset;
        ea.asset_path = "procedural:demo_combat_humanoid";
        ea.tint = {0.92f, 0.55f, 0.52f, 1.0f};
        auto binds = resolve_locomotion_clips(*enemy_asset);
        configure_locomotion_state_machine(ea, binds);
        advance_animator(ea, 0.0f);
        scene.world().emplace<AnimatorComponent>(enemy, std::move(ea));
        scene.world().emplace<BoundsComponent>(enemy, BoundsComponent{enemy_asset->bounds});
        scene.world().emplace<RigidBodyComponent>(enemy, RigidBodyComponent{
            .body_type = physics::BodyType::Kinematic,
            .shape = physics::ColliderShape::make_capsule(0.38f, 0.55f, {0.0f, 0.93f, 0.0f}),
            .gravity_scale = 0.0f,
        });
        scene.world().emplace<CombatantComponent>(enemy, CombatantComponent{
            .faction = CombatFaction::Enemy,
            .level = 58,
            .hp = 480.0f,
            .max_hp = 480.0f,
            .armor = 90.0f,
            .skills = make_default_enemy_skills(),
            .allow_respawn = true,
            .respawn_delay_sec = 8.0f,
        });
        scene.world().emplace<CombatEnemyAiComponent>(enemy, CombatEnemyAiComponent{
            .enabled = true,
            .aggro_radius = 10.0f,
            .leash_radius = 22.0f,
            .attack_range = 2.6f,
            .patrol_points = {epos, ppos},
        });
        out.enemies.push_back(enemy);
    }

    scene.update_transforms();
    return out;
}

} // namespace vx::engine
