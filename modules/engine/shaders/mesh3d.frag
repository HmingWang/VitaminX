#version 450

const float PI = 3.14159265359;
const float TWO_PI = 6.28318530718;

struct PointLight {
    vec4 position_range;
    vec4 color_intensity;
};

layout(set = 0, binding = 0) uniform SceneUBO {
    mat4 view_proj;
    mat4 view;
    mat4 light_view_proj[3];
    vec4 cascade_splits;          // x=s0, y=s1, z=s2, w=debug_csm
    vec4 dir_light_dir_intensity;
    vec4 dir_light_color_ambient;
    vec4 camera_pos_light_count;
    vec4 shadow_params;           // x=bias, y=1/atlas_w, z=shadows_active, w=1/atlas_h
    vec4 env_params;              // x=hdr_output, y=env_intensity, z=exposure, w=use_ibl_maps
    vec4 sky_zenith;
    vec4 sky_horizon;
    vec4 sky_ground;
    PointLight point_lights[4];
} u_scene;

layout(set = 0, binding = 1) uniform sampler2D u_albedo;
layout(set = 0, binding = 2) uniform sampler2D u_shadow_map;
layout(set = 0, binding = 3) uniform sampler2D u_normal_map;
layout(set = 0, binding = 4) uniform sampler2D u_mr_map;
layout(set = 0, binding = 5) uniform sampler2D u_emissive_map;
layout(set = 0, binding = 6) uniform sampler2D u_ibl_irradiance;
layout(set = 0, binding = 7) uniform sampler2D u_ibl_prefilter;
layout(set = 0, binding = 8) uniform sampler2D u_ibl_brdf_lut;

layout(location = 0) in vec3 in_world_pos;
layout(location = 1) in vec3 in_world_normal;
layout(location = 2) in vec4 in_color;
layout(location = 3) in vec2 in_uv;
layout(location = 4) in vec4 in_light_clip_pos;
layout(location = 5) in vec4 in_pbr_params;
layout(location = 6) in vec4 in_extra_params;
layout(location = 7) in vec4 in_world_tangent;

layout(location = 0) out vec4 out_frag_color;

float distribution_ggx(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float denom = (NdotH * NdotH * (a2 - 1.0) + 1.0);
    return a2 / max(PI * denom * denom, 1e-6);
}

float geometry_schlick_ggx(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-6);
}

float geometry_smith(vec3 N, vec3 V, vec3 L, float roughness) {
    return geometry_schlick_ggx(max(dot(N, V), 0.0), roughness) *
           geometry_schlick_ggx(max(dot(N, L), 0.0), roughness);
}

vec3 fresnel_schlick(float cos_theta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cos_theta, 0.0, 1.0), 5.0);
}

vec3 fresnel_schlick_roughness(float cos_theta, vec3 F0, float roughness) {
    return F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(clamp(1.0 - cos_theta, 0.0, 1.0), 5.0);
}

vec2 dir_to_equirect_uv(vec3 dir) {
    vec3 n = normalize(dir);
    float u = atan(n.x, -n.z) / TWO_PI + 0.5;
    float v = acos(clamp(n.y, -1.0, 1.0)) / PI;
    return vec2(u, v);
}

vec3 sample_prefiltered_ibl(vec3 R, float roughness) {
    const float bands = 4.0;
    vec2 base_uv = dir_to_equirect_uv(R);
    float v_clamped = clamp(base_uv.y, 0.01, 0.99);
    float f_band = clamp(roughness, 0.0, 1.0) * (bands - 1.0);
    float b0 = floor(f_band);
    float b1 = min(b0 + 1.0, bands - 1.0);
    float t = f_band - b0;
    vec2 uv0 = vec2(base_uv.x, (b0 + v_clamped) / bands);
    vec2 uv1 = vec2(base_uv.x, (b1 + v_clamped) / bands);
    return mix(texture(u_ibl_prefilter, uv0).rgb, texture(u_ibl_prefilter, uv1).rgb, t);
}

vec3 sample_sky_ibl(vec3 dir, vec3 sun_dir) {
    float up = clamp(dir.y, -1.0, 1.0);
    vec3 sky = mix(u_scene.sky_horizon.rgb, u_scene.sky_zenith.rgb, pow(clamp(up, 0.0, 1.0), 0.65));
    vec3 col = (up >= 0.0) ? sky : mix(u_scene.sky_horizon.rgb * 0.72, u_scene.sky_ground.rgb, clamp(-up * 2.5, 0.0, 1.0));
    float sun = max(dot(normalize(dir), normalize(sun_dir)), 0.0);
    col += u_scene.dir_light_color_ambient.rgb * (pow(sun, 48.0) * 1.4 + pow(sun, 8.0) * 0.16);
    return col;
}

void build_tangent_basis(
    vec3 world_pos,
    vec3 N,
    vec2 uv,
    vec4 world_tan,
    bool flipped_backface,
    out vec3 out_T,
    out vec3 out_B,
    out bool out_valid) {
    if (abs(world_tan.w) > 0.5 && dot(world_tan.xyz, world_tan.xyz) > 1e-6) {
        vec3 t = world_tan.xyz - N * dot(N, world_tan.xyz);
        float t2 = dot(t, t);
        if (t2 > 1e-10) {
            out_T = t * inversesqrt(t2);
            // 背面法线翻转后同步反转手性符号，保持表面真实的 (+U, +V) 切平面方向不变
            float sign_w = flipped_backface ? -world_tan.w : world_tan.w;
            out_B = normalize(cross(N, out_T) * (sign_w < 0.0 ? -1.0 : 1.0));
            out_valid = true;
            return;
        }
    }

    vec3 q1 = dFdx(world_pos);
    vec3 q2 = dFdy(world_pos);
    vec2 st1 = dFdx(uv);
    vec2 st2 = dFdy(uv);
    float det = st1.x * st2.y - st2.x * st1.y;
    if (abs(det) < 1e-8) {
        out_T = vec3(1.0, 0.0, 0.0);
        out_B = vec3(0.0, 1.0, 0.0);
        out_valid = false;
        return;
    }
    vec3 tangent = (q1 * st2.y - q2 * st1.y) / det;
    vec3 bitangent = (q2 * st1.x - q1 * st2.x) / det;
    tangent -= N * dot(N, tangent);
    if (dot(tangent, tangent) < 1e-12) {
        out_T = vec3(1.0, 0.0, 0.0);
        out_B = vec3(0.0, 1.0, 0.0);
        out_valid = false;
        return;
    }
    out_T = normalize(tangent);
    out_B = cross(N, out_T);
    if (dot(out_B, bitangent) < 0.0) out_B = -out_B;
    out_valid = true;
}

vec3 perturb_normal_with_basis(
    vec3 N,
    vec2 uv,
    float normal_scale,
    vec3 T,
    vec3 B,
    bool basis_valid,
    out float out_micro_shift) {
    vec3 map_n = texture(u_normal_map, uv).xyz * 2.0 - 1.0;
    out_micro_shift = clamp(map_n.x * 0.5 + map_n.y * 0.5, -1.0, 1.0);
    // 有效切线空间法线贴图的 Z 分量应明显朝向表面外侧；若误绑灰度置换/高度图（z≈0 或 <0），直接回退几何法线避免法线翻转
    if (!basis_valid || map_n.z < 0.25 || length(map_n.xy) < 1e-4) {
        return N;
    }
    map_n.xy *= normal_scale;
    mat3 TBN = mat3(T, B, N);
    return normalize(TBN * normalize(map_n));
}

vec3 eval_brdf(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float metallic, float roughness, vec3 F0) {
    vec3 H = normalize(V + L);
    float NDF = distribution_ggx(N, H, roughness);
    float G = geometry_smith(N, V, L, roughness);
    vec3 F = fresnel_schlick(max(dot(H, V), 0.0), F0);

    vec3 numerator = NDF * G * F;
    float denom = max(4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0), 1e-5);
    vec3 specular = numerator / denom;

    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    float NdotL = max(dot(N, L), 0.0);
    return (kD * albedo / PI + specular) * radiance * NdotL;
}

// 皮肤次表面散射（向阳面与标准 PBR 同亮同色，明暗交界带柔和真皮红移 + 尊重贴图粗糙度的双叶高光）
vec3 eval_skin_brdf(
    vec3 N_high,
    vec3 N_low,
    vec3 V,
    vec3 L,
    vec3 radiance,
    vec3 albedo,
    float metallic,
    float roughness,
    float curvature,
    float shadow_factor) {
    float skin_weight = clamp(1.0 - metallic, 0.0, 1.0);
    vec3 F0 = mix(vec3(0.028), albedo, metallic);
    vec3 H = normalize(V + L);
    vec3 F = fresnel_schlick(max(dot(H, V), 0.0), F0);

    float r1 = clamp(roughness, 0.30, 0.92);
    float r2 = clamp(r1 * 0.62, 0.22, 0.55);
    float nl_high = max(dot(N_high, L), 0.0);
    float nv_high = max(dot(N_high, V), 0.0);
    float denom = max(4.0 * nv_high * nl_high, 1e-5);
    float spec1 = distribution_ggx(N_high, H, r1) * geometry_smith(N_high, V, L, r1);
    float spec2 = distribution_ggx(N_high, H, r2) * geometry_smith(N_high, V, L, r2);
    vec3 specular = ((0.88 * spec1 + 0.12 * spec2) * F) / denom;

    float nl_low = dot(N_low, L);
    float nl_std = max(nl_low, 0.0);
    vec3 wrap = vec3(0.28, 0.15, 0.07) * (0.55 + 0.45 * curvature) * skin_weight;
    vec3 nl_wrap = clamp((vec3(nl_low) + wrap) / (vec3(1.0) + wrap), 0.0, 1.0);
    vec3 diff_lobe = mix(vec3(nl_std), nl_wrap * nl_wrap * (3.0 - 2.0 * nl_wrap), 0.45 * skin_weight);
    float terminator = exp(-abs(nl_low) * 5.8) * (0.40 + 0.60 * curvature) * skin_weight;
    vec3 sss_band = vec3(0.11, 0.032, 0.012) * terminator;

    float sh = clamp(shadow_factor, 0.0, 1.0);
    vec3 sh_sss = mix(vec3(sh), vec3(pow(sh, 0.88), pow(sh, 0.94), sh), skin_weight * 0.6);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    vec3 diffuse_term = kD * (albedo / PI) * (diff_lobe + sss_band) * radiance * sh_sss;
    vec3 spec_term = specular * radiance * nl_high * sh;
    return diffuse_term + spec_term;
}

// 头发各向异性 Kajiya-Kay / Marschner 双移位高光（R 表皮白亮天使环 + TRT 发色内折射宽环）
vec3 eval_hair_brdf(
    vec3 N,
    vec3 strand_dir,
    vec3 V,
    vec3 L,
    vec3 radiance,
    vec3 albedo,
    float roughness,
    float micro_shift) {
    vec3 ts = strand_dir - N * dot(N, strand_dir);
    if (dot(ts, ts) < 1e-8) {
        vec3 up_ref = abs(N.y) < 0.95 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        ts = cross(N, up_ref);
    }
    ts = normalize(ts);

    float nl_raw = dot(N, L);
    float nl_wrap = clamp((nl_raw + 0.28) / (1.28 * 1.28), 0.0, 1.0);
    vec3 H = normalize(V + L);

    vec3 t1 = normalize(ts + N * (-0.14 + micro_shift * 0.14));
    float th1 = clamp(dot(t1, H), -1.0, 1.0);
    float sin_th1 = sqrt(max(0.0, 1.0 - th1 * th1));
    float spec1 = smoothstep(-1.0, 0.0, th1) * pow(sin_th1, mix(128.0, 38.0, roughness)) * 0.105;

    vec3 t2 = normalize(ts + N * (0.10 + micro_shift * 0.22));
    float th2 = clamp(dot(t2, H), -1.0, 1.0);
    float sin_th2 = sqrt(max(0.0, 1.0 - th2 * th2));
    float spec2 = smoothstep(-1.0, 0.0, th2) * pow(sin_th2, mix(44.0, 16.0, roughness)) * 0.145;
    vec3 trt_tint = mix(albedo * 2.1 + vec3(0.065, 0.045, 0.035), vec3(1.0), 0.22);

    float facing = smoothstep(-0.15, 0.25, nl_raw);
    return (albedo / PI * nl_wrap + (vec3(spec1) + trt_tint * spec2) * facing) * radiance;
}

// 织物微绒着色（Charlie NDF + 柔和包裹漫反射 + 丝绒掠射 Sheen）
vec3 eval_cloth_brdf(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float roughness) {
    float r = clamp(roughness, 0.25, 1.0);
    float inv_r = 1.0 / r;
    vec3 H = normalize(V + L);
    float NdotH = clamp(dot(N, H), 0.0, 1.0);
    float sin2h = max(0.0, 1.0 - NdotH * NdotH);
    float d_charlie = ((2.0 + inv_r) * pow(sin2h, inv_r * 0.5)) / (2.0 * PI);
    float NdotV = max(dot(N, V), 0.0);
    float NdotL_raw = dot(N, L);
    float NdotL = max(NdotL_raw, 0.0);
    float nl_soft = clamp((NdotL_raw + 0.25) / 1.25, 0.0, 1.0);
    float nl_wrap = mix(NdotL, nl_soft * nl_soft * (3.0 - 2.0 * nl_soft), 0.35);
    float vis = 1.0 / max(4.0 * (NdotL + NdotV - NdotL * NdotV), 0.12);
    vec3 sheen_color = mix(albedo, vec3(1.0), 0.45);
    vec3 sheen = sheen_color * (d_charlie * vis * 0.18) * NdotL;
    vec3 diff = (albedo / PI) * nl_wrap;
    return (diff + sheen) * radiance;
}

// 眼球双层着色（虹膜柔和聚光包裹散射 + 几何球面清漆角膜眼神光）
vec3 eval_eye_brdf(vec3 N_cornea, vec3 N_iris, vec3 V, vec3 L, vec3 radiance, vec3 albedo) {
    float nl_iris = clamp((dot(N_iris, L) + 0.30) / (1.30 * 1.30), 0.0, 1.0);
    vec3 H = normalize(V + L);
    vec3 F_c = fresnel_schlick(max(dot(H, V), 0.0), vec3(0.025));
    float ndf_c = distribution_ggx(N_cornea, H, 0.045);
    float vis_c = geometry_smith(N_cornea, V, L, 0.045);
    float nl_c = max(dot(N_cornea, L), 0.0);
    vec3 spec_c = (ndf_c * vis_c * F_c) / max(4.0 * max(dot(N_cornea, V), 0.0) * nl_c, 1e-5) * nl_c * 1.35;
    return ((vec3(1.0) - F_c) * albedo / PI * nl_iris + spec_c) * radiance;
}

// 3 级联 PSSM CSM + 3x3 PCF 软阴影图集采样
float compute_csm_shadow(vec3 world_pos, vec3 N, vec3 L, out int out_cascade) {
    float view_z = -(u_scene.view * vec4(world_pos, 1.0)).z;
    int c = 2;
    if (view_z <= u_scene.cascade_splits.x) {
        c = 0;
    } else if (view_z <= u_scene.cascade_splits.y) {
        c = 1;
    }
    out_cascade = c;

    if (u_scene.shadow_params.z < 0.5) {
        return 1.0;
    }
    vec4 light_clip = u_scene.light_view_proj[c] * vec4(world_pos, 1.0);
    vec3 proj = light_clip.xyz / max(light_clip.w, 1e-6);
    vec2 tile_uv = proj.xy * 0.5 + 0.5;
    if (tile_uv.x < 0.0 || tile_uv.x > 1.0 || tile_uv.y < 0.0 || tile_uv.y > 1.0 || proj.z < 0.0 || proj.z > 1.0) {
        return 1.0;
    }

    vec2 texel = vec2(u_scene.shadow_params.y, u_scene.shadow_params.w);
    float pad = texel.x * 4.5;
    vec2 atlas_uv = vec2((clamp(tile_uv.x, pad, 1.0 - pad) + float(c)) / 3.0,
                         clamp(tile_uv.y, texel.y * 1.5, 1.0 - texel.y * 1.5));

    float base_bias = u_scene.shadow_params.x * (1.0 + 0.55 * float(c));
    float bias = max(base_bias * (1.0 - dot(N, L)), base_bias * 0.35);
    float lit = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            float closest = texture(u_shadow_map, atlas_uv + vec2(x, y) * texel).r;
            lit += (proj.z - bias <= closest) ? 1.0 : 0.0;
        }
    }
    return lit / 9.0;
}

vec3 aces_tonemap(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

// 共用世界坐标，地块边界不重置纹理相位。按像素覆盖范围衰减高频细节。
float ground_noise(vec2 p, float footprint) {
    vec2 cell = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    vec4 h = vec4(cell.x, cell.x + 1.0, cell.x, cell.x + 1.0) * 0.1031
           + vec4(cell.y, cell.y, cell.y + 1.0, cell.y + 1.0) * 0.13787;
    h = fract(h);
    h *= h + 33.33;
    h = fract(h * (h + h));
    return (mix(mix(h.x, h.y, f.x), mix(h.z, h.w, f.x), f.y) - 0.5)
         * (1.0 - smoothstep(0.25, 0.85, footprint));
}

void shade_ground(vec3 p, float sea, inout vec3 color, inout float rough, inout vec3 n) {
    vec3 dx = dFdx(p), dy = dFdy(p);
    float span = max(length(dx), length(dy));
    vec2 q = p.xz + p.y * vec2(0.37, -0.63);
    float patchiness = ground_noise(q * 0.15, span * 0.15);
    vec2 r = mat2(0.8, 0.6, -0.6, 0.8) * q;
    float clump = ground_noise(r * 1.6, span * 1.6);
    float grit = ground_noise(q * 9.0, span * 9.0);
    float grain = ground_noise(r * 42.0, span * 42.0);
    float h = p.y - sea;
    float edge = patchiness + 0.55 * clump + 0.22 * grit;
    float rock = 1.0 - smoothstep(0.68, 0.92, n.y + edge * 0.18);
    float meadow = smoothstep(1.7, 3.4, h + edge) * (1.0 - smoothstep(12.0, 18.0, h));
    float wet = (1.0 - smoothstep(0.1, 1.05, h + clump * 0.25)) * (1.0 - rock);
    vec3 grass = color * mix(vec3(0.42, 0.56, 0.37), vec3(1.04, 0.86, 0.46), 0.5 + patchiness);
    grass = mix(grass, vec3(0.24, 0.155, 0.083), smoothstep(0.24, 0.55, edge));
    color = mix(color, grass, meadow);
    color = mix(color, vec3(0.29, 0.265, 0.235), rock);
    color *= (1.0 - wet * 0.32) * (1.0 + 0.28 * edge + 0.34 * grit + 0.29 * grain);
    rough = mix(clamp(rough - rock * 0.16 + grit * 0.16, 0.4, 0.98), 0.31, wet);

    // 从毫米级高度变化计算表面梯度，在掠射角和远景抑制法线闪烁。
    float bump = (0.023 * clump + 0.009 * grit + 0.002 * grain) * (1.0 + rock - 0.7 * wet);
    vec3 a = cross(dy, n), b = cross(n, dx);
    float det = dot(dx, a);
    vec3 slope = (a * dFdx(bump) + b * dFdy(bump)) * sign(det) / max(abs(det), 1e-10);
    n = normalize(n - slope * (1.0 - smoothstep(0.08, 0.45, span)) / max(1.0, length(slope) * 2.0));
}

// 在世界空间混合草、土、岩和砂，按屏幕覆盖范围滤掉图集高频。
void sample_ground(vec3 p, float sea, inout vec3 color, inout float rough, inout float ao, inout vec3 n) {
    vec2 q = p.xz + vec2(0.38, -0.6) * p.y;
    vec2 uv = fract(q * 0.28) * (255.0 / 512.0) + vec2(0.5 / 512.0);
    float footprint = length(fwidth(q));
    float detail = 1.0 - smoothstep(0.018, 0.105, footprint);
    float h = p.y - sea;
    float patches = ground_noise(q * 0.36, footprint * 0.36) + 0.45 * ground_noise(q * 2.7, footprint * 2.7);
    float rock = max(1.0 - smoothstep(0.70, 0.92, n.y + 0.19 * patches), smoothstep(12.0, 18.0, h));
    float sand = 1.0 - smoothstep(1.6, 3.5, h + patches);
    float earth = smoothstep(0.04, 0.47, patches);
    vec4 weights = vec4((1.0-earth)*(1.0-sand),earth*(1.0-sand),0.0,sand) * (1.0-rock);
    weights.z = rock;
    vec4 base = vec4(0), surface = vec4(0);
    for (int i=0; i<4; ++i) {
        vec2 t = uv + vec2(i%2,i/2) * 0.5;
        base += texture(u_albedo,t) * weights[i];
        surface += texture(u_normal_map,t) * weights[i];
    }
    float fade = detail * (1.0 - smoothstep(18.0, 23.0, h));
    vec3 grad = vec3(surface.r*2.0-1.0,0.0,surface.g*2.0-1.0);
    n = normalize(n + (grad - n*dot(n,grad))*fade);
    ao *= mix(1.0,surface.w,fade);
    color = mix(color,base.rgb * (0.76 + 0.24*smoothstep(0.0,1.15,h)),fade*0.74);
    rough = mix(rough,base.a,fade*smoothstep(0.15,1.2,h)*0.8);
}

void main() {
    vec4 tex = in_extra_params.y > 1.5 ? vec4(1) : texture(u_albedo, in_uv);
    vec3 albedo = tex.rgb * in_color.rgb;
    float alpha = tex.a * in_color.a;
    // 透明边缘与致密区域使用互斥覆盖，避免相同发丝二次上色。
    bool core = in_extra_params.y < -1.5 && in_extra_params.y > -2.5;
    bool fringe = in_extra_params.y <= -2.5;
    bool is_skin  = abs(in_extra_params.w - (-4.0)) < 0.25;
    bool is_hair  = (abs(in_extra_params.w - (-5.0)) < 0.25) || core || fringe;
    bool is_eye   = abs(in_extra_params.w - (-6.0)) < 0.25;
    bool is_cloth = abs(in_extra_params.w - (-7.0)) < 0.25;
    bool masked = in_extra_params.y <= 0.5 &&
                  (in_extra_params.w == 0.0 || in_extra_params.w <= -4.0) &&
                  in_extra_params.z > 0.0;
    const float solid = 0.90;
    float cutoff = masked ? in_extra_params.z : 0.02;
    if (masked && is_hair) {
        // 发丝半透明过渡窄带内使用低差异 IGN 亚像素微抖动，与 TAA 协同柔化硬裁剪锯齿
        float frame_phase = (u_scene.env_params.x > 0.5) ? fract(u_scene.sky_zenith.w * 60.0) * 5.588238 : 0.0;
        float ign = fract(52.9829189 * fract(dot(gl_FragCoord.xy + frame_phase, vec2(0.06711056, 0.00583715))));
        cutoff = clamp(cutoff + (ign - 0.5) * 0.14, 0.05, 0.92);
    }
    if (alpha < cutoff || (core && alpha < solid) || (fringe && alpha >= solid)) discard;
    if (masked || core) alpha = 1.0;
    if (fringe) alpha = mix(alpha, 1.0, smoothstep(0.72, solid, alpha));

    vec4 mr_sample = texture(u_mr_map, in_uv);
    float metallic = clamp(in_pbr_params.x * mr_sample.b, 0.0, 1.0);
    float roughness = clamp(in_pbr_params.y * mr_sample.g, 0.04, 1.0);
    if (is_eye) {
        metallic = 0.0;
        roughness = min(roughness, 0.08);
    }
    // 薄片的高光随视角急剧变化，限制过亮的针状反射。
    if (core || fringe) roughness = max(roughness, 0.52);
    float ao = clamp(in_pbr_params.z, 0.0, 1.0);
    float emissive = max(in_pbr_params.w, 0.0);
    vec3 emissive_col = texture(u_emissive_map, in_uv).rgb * albedo * emissive;

    vec3 geom_n = normalize(in_world_normal);
    bool flipped_backface = (in_extra_params.y < -0.5 && !gl_FrontFacing);
    if (flipped_backface) geom_n = -geom_n;
    vec3 T_basis = vec3(1.0, 0.0, 0.0);
    vec3 B_basis = vec3(0.0, 1.0, 0.0);
    bool basis_valid = false;
    float micro_shift = 0.0;
    vec3 N = geom_n;
    if (in_extra_params.y <= 1.5) {
        build_tangent_basis(in_world_pos, geom_n, in_uv, in_world_tangent, flipped_backface, T_basis, B_basis, basis_valid);
        N = perturb_normal_with_basis(geom_n, in_uv, in_extra_params.x, T_basis, B_basis, basis_valid, micro_shift);
    }
    if (in_extra_params.y > 0.5) {
        shade_ground(in_world_pos, in_extra_params.z, albedo, roughness, N);
        if (in_extra_params.y > 1.5) sample_ground(in_world_pos, in_extra_params.z, albedo, roughness, ao, N);
    }
    // 旅店木纹、石灰抹面与屋瓦按表面方向投射。
    if (in_extra_params.w == -2.0) {
        vec3 p = in_world_pos;
        vec2 q = abs(N.x)>0.7 ? p.zy : p.xy;
        if (abs(N.y)>0.7) q = p.xz;
        float footprint = length(fwidth(q));
        float grain = ground_noise(q*vec2(23.0,2.1),footprint*12.0);
        float plaster = ground_noise(q*6.0,footprint*6.0);
        if (albedo.r > 0.9) {
            float gleam = 0.5+0.5*sin(q.x*1.7+q.y*2.6);
            roughness = 0.21;
            albedo = mix(vec3(0.085,0.135,0.165),vec3(0.27,0.35,0.41),gleam);
            emissive_col += vec3(1.0,0.51,0.15)*(0.21+0.46*gleam);
        } else if (albedo.g < 0.19 && albedo.r > 0.3 && abs(N.y)>0.75) {
            float row = floor(q.y*2.4);
            vec2 tile = fract(vec2(q.x*3.5+row*0.5,q.y*2.4));
            albedo *= 0.64 + 0.32*smoothstep(0.0,0.095,min(tile.x,tile.y)) + 0.18*plaster;
        } else if (albedo.r > albedo.g*1.24) {
            albedo *= 0.83 + 0.55*grain + 0.22*plaster;
        } else {
            albedo *= 0.90 + 0.24*plaster + 0.15*grain;
        }
    }
    vec3 V = normalize(u_scene.camera_pos_light_count.xyz - in_world_pos);
    float base_f0 = is_skin ? 0.028 : (is_eye ? 0.025 : 0.04);
    vec3 F0 = mix(vec3(base_f0), albedo, metallic);
    vec3 N_low = is_skin ? normalize(mix(N, geom_n, 0.35)) : N;
    float skin_curvature = is_skin
        ? clamp(length(fwidth(geom_n)) / max(length(fwidth(in_world_pos)), 1e-4) * 0.012, 0.0, 1.0)
        : 0.0;

    // 方向光 + 3 级联 CSM PCF 软阴影
    vec3 Ld = normalize(u_scene.dir_light_dir_intensity.xyz);
    vec3 dir_rad = u_scene.dir_light_color_ambient.rgb * u_scene.dir_light_dir_intensity.w;
    int cascade_idx = 0;
    float shadow = compute_csm_shadow(in_world_pos, geom_n, Ld, cascade_idx);
    vec3 Lo;
    if (is_skin) {
        Lo = eval_skin_brdf(N, N_low, V, Ld, dir_rad, albedo, metallic, roughness, skin_curvature, shadow);
    } else if (is_hair) {
        Lo = eval_hair_brdf(N, B_basis, V, Ld, dir_rad, albedo, roughness, micro_shift) * shadow;
    } else if (is_eye) {
        Lo = eval_eye_brdf(geom_n, N, V, Ld, dir_rad, albedo) * shadow;
    } else if (is_cloth) {
        Lo = eval_cloth_brdf(N, V, Ld, dir_rad, albedo, roughness) * shadow;
    } else {
        Lo = eval_brdf(N, V, Ld, dir_rad, albedo, metallic, roughness, F0) * shadow;
    }

    // 最多 4 盏距离衰减点光源
    int light_count = int(u_scene.camera_pos_light_count.w + 0.5);
    for (int i = 0; i < 4; ++i) {
        if (i >= light_count) {
            break;
        }
        vec3 to_light = u_scene.point_lights[i].position_range.xyz - in_world_pos;
        float dist = length(to_light);
        float range = max(u_scene.point_lights[i].position_range.w, 0.001);
        if (dist < range) {
            vec3 Lp = to_light / max(dist, 1e-5);
            float att = clamp(1.0 - (dist / range), 0.0, 1.0);
            att = (att * att) / max(dist * dist * 0.25 + 1.0, 0.1);
            vec3 rad = u_scene.point_lights[i].color_intensity.rgb *
                       u_scene.point_lights[i].color_intensity.w * att;
            if (is_skin) {
                Lo += eval_skin_brdf(N, N_low, V, Lp, rad, albedo, metallic, roughness, skin_curvature, 1.0);
            } else if (is_hair) {
                Lo += eval_hair_brdf(N, B_basis, V, Lp, rad, albedo, roughness, micro_shift);
            } else if (is_eye) {
                Lo += eval_eye_brdf(geom_n, N, V, Lp, rad, albedo);
            } else if (is_cloth) {
                Lo += eval_cloth_brdf(N, V, Lp, rad, albedo, roughness);
            } else {
                Lo += eval_brdf(N, V, Lp, rad, albedo, metallic, roughness, F0);
            }
        }
    }

    // 真实 Split-Sum IBL（未启用时回退解析天空半球）
    float env_strength = max(u_scene.env_params.y, 0.0);
    vec3 N_env = is_eye ? geom_n : N;
    float rough_env = is_eye ? 0.045 : roughness;
    vec3 R = reflect(-V, N_env);
    float NdotV = max(dot(N_env, V), 0.0);
    vec3 F_env = fresnel_schlick_roughness(NdotV, F0, rough_env);
    vec3 kD_env = (vec3(1.0) - F_env) * (1.0 - metallic);
    vec3 env_albedo = albedo;

    vec3 ambient;
    vec3 ground_bounce = u_scene.dir_light_color_ambient.rgb *
                         (0.14 * max(Ld.y, 0.0) * env_strength * (0.55 - 0.45 * N_env.y));
    if (u_scene.env_params.w > 0.5) {
        vec3 irradiance = texture(u_ibl_irradiance, dir_to_equirect_uv(is_skin ? N_low : N_env)).rgb;
        if (is_skin) {
            float irr_luma = dot(irradiance, vec3(0.2126, 0.7152, 0.0722));
            irradiance = mix(irradiance, vec3(irr_luma) * vec3(1.04, 0.99, 0.94), 0.32 * (1.0 - metallic));
        }
        vec3 prefiltered = sample_prefiltered_ibl(R, rough_env);
        vec2 brdf = texture(u_ibl_brdf_lut, vec2(NdotV, rough_env)).rg;
        vec3 diffuse = (irradiance * (0.58 * env_strength) + ground_bounce) * env_albedo;
        vec3 specular = prefiltered * (F_env * brdf.x + brdf.y) * (is_hair ? 0.65 : (is_eye ? 1.25 : 1.0));
        ambient = (kD_env * diffuse + specular * env_strength +
                   kD_env * env_albedo * u_scene.dir_light_color_ambient.w * 0.35) * ao;
    } else {
        vec3 irradiance = sample_sky_ibl(is_skin ? N_low : N_env, Ld);
        if (is_skin) {
            float irr_luma = dot(irradiance, vec3(0.2126, 0.7152, 0.0722));
            irradiance = mix(irradiance, vec3(irr_luma) * vec3(1.04, 0.99, 0.94), 0.32 * (1.0 - metallic));
        }
        vec3 prefiltered = sample_sky_ibl(R, Ld);
        float spec_fade = clamp(1.0 - rough_env * 0.85, 0.12, 1.0) * (is_hair ? 0.65 : (is_eye ? 1.25 : 1.0));
        ambient = (kD_env * env_albedo * (u_scene.dir_light_color_ambient.w + irradiance * env_strength * 0.45 + ground_bounce) +
                   F_env * prefiltered * env_strength * spec_fade * 0.65) * ao;
    }

    // 角色轻量逆光菲涅耳轮廓（严格使用归一化光源色、阴影遮挡与昼夜衰减，避免过曝与阴影内凭空发光）
    if (is_skin || is_hair || is_cloth) {
        float day_factor = smoothstep(-0.10, 0.25, Ld.y);
        float rim_f = pow(clamp(1.0 - NdotV, 0.0, 1.0), is_cloth ? 2.8 : 3.6);
        float back_grazing = smoothstep(-0.15, 0.75, dot(-V, Ld)) * smoothstep(-0.35, 0.35, dot(N, Ld));
        vec3 light_col = u_scene.dir_light_color_ambient.rgb;
        vec3 rim_tint = mix(albedo, light_col, is_cloth ? 0.35 : 0.45);
        float rim_gain = is_hair ? 0.10 : (is_cloth ? 0.12 : 0.04);
        Lo += rim_tint * dir_rad * (rim_f * back_grazing * rim_gain * shadow * day_factor);
    }

    // 林间透光及窄叶背光。昼夜变化同步衰减间接光。
    if (in_extra_params.w > 0.0)
        Lo += albedo * dir_rad * 0.15 * pow(max(dot(-V,Ld),0.0),3.0) * shadow;
    vec3 color = ambient * mix(0.22,1.0,smoothstep(-0.16,0.25,Ld.y)) + Lo + emissive_col;
    if ((in_extra_params.y > 0.5 || in_extra_params.w == -3.0) && in_world_pos.y < in_extra_params.z) {
        float depth = in_extra_params.z - in_world_pos.y;
        vec2 q = (in_world_pos.xz + Ld.xz * depth) * 3.7;
        float t = u_scene.sky_zenith.w;
        q += 0.93*sin(q.yx*0.29+t*0.4) + 1.33*cos(q.xy*0.19-t*0.55);
        float a = sin(q.x + sin(q.y + t)) + cos(q.y * 1.36 - t);
        float b = sin(q.x * 1.52 - q.y + t * 0.7) + cos(q.x + q.y * 0.65 + t);
        float caustic = exp(-13.0 * abs(a*b)) * smoothstep(0.0,0.6,depth) * exp(-0.12*depth);
        color *= exp(-vec3(0.18,0.065,0.028)*depth);
        color += vec3(0.24,0.55,0.48) * caustic * shadow * max(Ld.y,0.0);
    }
    if (u_scene.cascade_splits.w > 0.5) {
        vec3 tint = (cascade_idx == 0) ? vec3(0.2, 1.0, 0.3)
                  : (cascade_idx == 1) ? vec3(1.0, 0.9, 0.2)
                                       : vec3(1.0, 0.3, 0.2);
        color = mix(color, color * tint * 1.4, 0.25);
    }

    if (u_scene.env_params.x < 0.5) {
        color = aces_tonemap(color * max(u_scene.env_params.z, 0.1));
    }
    out_frag_color = vec4(color, alpha);
}
