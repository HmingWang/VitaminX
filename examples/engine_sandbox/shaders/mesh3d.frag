#version 450

const float PI = 3.14159265359;

struct PointLight {
    vec4 position_range;
    vec4 color_intensity;
};

layout(set = 0, binding = 0) uniform SceneUBO {
    mat4 view_proj;
    mat4 light_view_proj;
    vec4 dir_light_dir_intensity;
    vec4 dir_light_color_ambient;
    vec4 camera_pos_light_count;
    vec4 shadow_params;
    vec4 env_params;   // x=hdr_output, y=env_intensity, z=exposure, w=reserved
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

layout(location = 0) in vec3 in_world_pos;
layout(location = 1) in vec3 in_world_normal;
layout(location = 2) in vec4 in_color;
layout(location = 3) in vec2 in_uv;
layout(location = 4) in vec4 in_light_clip_pos;
layout(location = 5) in vec4 in_pbr_params;
layout(location = 6) in vec4 in_extra_params;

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

vec3 sample_sky_ibl(vec3 dir, vec3 sun_dir) {
    float up = clamp(dir.y, -1.0, 1.0);
    vec3 sky = mix(u_scene.sky_horizon.rgb, u_scene.sky_zenith.rgb, pow(clamp(up, 0.0, 1.0), 0.65));
    vec3 col = (up >= 0.0) ? sky : mix(u_scene.sky_horizon.rgb * 0.72, u_scene.sky_ground.rgb, clamp(-up * 2.5, 0.0, 1.0));
    float sun = max(dot(normalize(dir), normalize(sun_dir)), 0.0);
    col += u_scene.dir_light_color_ambient.rgb * (pow(sun, 48.0) * 1.4 + pow(sun, 8.0) * 0.16);
    return col;
}

vec3 perturb_normal(vec3 world_pos, vec3 N, vec2 uv, float normal_scale) {
    vec3 map_n = texture(u_normal_map, uv).xyz * 2.0 - 1.0;
    map_n.xy *= normal_scale;
    if (length(map_n.xy) < 1e-4) {
        return N;
    }
    vec3 q1 = dFdx(world_pos);
    vec3 q2 = dFdy(world_pos);
    vec2 st1 = dFdx(uv);
    vec2 st2 = dFdy(uv);
    float det = st1.x * st2.y - st2.x * st1.y;
    if (abs(det) < 1e-8) {
        return N;
    }
    vec3 T = normalize(q1 * st2.y - q2 * st1.y);
    T = normalize(T - N * dot(N, T));
    vec3 B = normalize(cross(N, T));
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

// 3x3 PCF 软阴影采样
float compute_shadow(vec4 light_clip_pos, vec3 N, vec3 L) {
    if (u_scene.shadow_params.z < 0.5) {
        return 1.0;
    }
    vec3 proj = light_clip_pos.xyz / max(light_clip_pos.w, 1e-6);
    vec2 uv = proj.xy * 0.5 + 0.5;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || proj.z < 0.0 || proj.z > 1.0) {
        return 1.0;
    }
    float bias = max(u_scene.shadow_params.x * (1.0 - dot(N, L)), u_scene.shadow_params.x * 0.35);
    float texel = u_scene.shadow_params.y;
    float lit = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            float closest = texture(u_shadow_map, uv + vec2(x, y) * texel).r;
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

void main() {
    vec4 tex = texture(u_albedo, in_uv);
    vec3 albedo = tex.rgb * in_color.rgb;
    float alpha = tex.a * in_color.a;

    vec4 mr_sample = texture(u_mr_map, in_uv);
    float metallic = clamp(in_pbr_params.x * mr_sample.b, 0.0, 1.0);
    float roughness = clamp(in_pbr_params.y * mr_sample.g, 0.04, 1.0);
    float ao = clamp(in_pbr_params.z, 0.0, 1.0);
    float emissive = max(in_pbr_params.w, 0.0);
    vec3 emissive_col = texture(u_emissive_map, in_uv).rgb * albedo * emissive;

    vec3 geom_n = normalize(in_world_normal);
    vec3 N = perturb_normal(in_world_pos, geom_n, in_uv, in_extra_params.x);
    vec3 V = normalize(u_scene.camera_pos_light_count.xyz - in_world_pos);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);

    // 方向光 + PCF 阴影
    vec3 Ld = normalize(u_scene.dir_light_dir_intensity.xyz);
    vec3 dir_rad = u_scene.dir_light_color_ambient.rgb * u_scene.dir_light_dir_intensity.w;
    float shadow = compute_shadow(in_light_clip_pos, geom_n, Ld);
    vec3 Lo = eval_brdf(N, V, Ld, dir_rad, albedo, metallic, roughness, F0) * shadow;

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
            Lo += eval_brdf(N, V, Lp, rad, albedo, metallic, roughness, F0);
        }
    }

    // 简易天空半球 + 镜面反射 IBL 近似
    float env_strength = max(u_scene.env_params.y, 0.0);
    vec3 R = reflect(-V, N);
    float NdotV = max(dot(N, V), 0.0);
    vec3 F_env = fresnel_schlick_roughness(NdotV, F0, roughness);
    vec3 kD_env = (vec3(1.0) - F_env) * (1.0 - metallic);
    vec3 irradiance = sample_sky_ibl(N, Ld);
    vec3 prefiltered = sample_sky_ibl(R, Ld);
    float spec_fade = clamp(1.0 - roughness * 0.85, 0.12, 1.0);
    vec3 ambient = (kD_env * albedo * (u_scene.dir_light_color_ambient.w + irradiance * env_strength * 0.35) +
                    F_env * prefiltered * env_strength * spec_fade * 0.65) * ao;

    vec3 color = ambient + Lo + emissive_col;
    if (u_scene.env_params.x < 0.5) {
        color = aces_tonemap(color * max(u_scene.env_params.z, 0.1));
    }
    out_frag_color = vec4(color, alpha);
}
