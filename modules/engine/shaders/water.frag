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
    vec4 cascade_splits;
    vec4 dir_light_dir_intensity;
    vec4 dir_light_color_ambient;
    vec4 camera_pos_light_count;
    vec4 shadow_params;
    vec4 env_params;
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

layout(push_constant) uniform WaterPC {
    mat4 model;
    vec4 shallow_color;   // rgb=浅水色, a=浅水不透明度
    vec4 deep_color;      // rgb=深水色, a=深水不透明度
    vec4 wave_params;     // x=time_sec, y=wave_amplitude, z=wave_speed, w=surface_y
    vec4 optical_params;  // x=foam_strength, y=fresnel_bias, z=spec_intensity, w=camera_underwater
} pc;

layout(location = 0) in vec3 in_world_pos;
layout(location = 1) in vec3 in_wave_normal;
layout(location = 2) in vec4 in_water_data; // x=signed_depth_m, y=depth_norm, z=shore_ref, w=wave_crest
layout(location = 3) in vec2 in_uv;

layout(location = 0) out vec4 out_frag_color;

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

vec3 sample_sky_reflection(vec3 dir, vec3 sun_dir) {
    vec3 d = normalize(dir);
    if (u_scene.env_params.w > 0.5) {
        return sample_prefiltered_ibl(d, 0.04) * max(u_scene.env_params.y, 0.35);
    }
    float up = clamp(d.y, -1.0, 1.0);
    vec3 sky = mix(u_scene.sky_horizon.rgb, u_scene.sky_zenith.rgb, pow(clamp(up, 0.0, 1.0), 0.6));
    vec3 col = (up >= 0.0) ? sky : mix(u_scene.sky_horizon.rgb * 0.65, u_scene.sky_ground.rgb, clamp(-up * 2.5, 0.0, 1.0));
    float s = max(dot(d, normalize(sun_dir)), 0.0);
    col += u_scene.dir_light_color_ambient.rgb * (pow(s, 36.0) * 1.1 + pow(s, 6.0) * 0.14);
    return col;
}

// 轻量 2D 值噪声用于打破拍岸泡沫与焦散规律感
float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float noise2(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

// 3 层程序化滚动波纹法线梯度（零额外纹理依赖、近看无重复感）
vec2 ripple_gradient(vec2 xz, float t) {
    vec2 g = vec2(0.0);

    vec2 p1 = xz * 0.58 + vec2(t * 0.62, -t * 0.44);
    vec2 d1 = vec2(0.81, -0.58);
    float w1 = sin(dot(p1, d1) * 1.7 + noise2(p1 * 0.45) * 1.6);
    g += d1 * cos(dot(p1, d1) * 1.7 + noise2(p1 * 0.45) * 1.6) * 0.065;

    vec2 p2 = xz * 1.18 + vec2(-t * 0.85, t * 0.51);
    vec2 d2 = vec2(-0.63, 0.77);
    g += d2 * cos(dot(p2, d2) * 1.9 + w1 * 0.45) * 0.050;

    vec2 p3 = xz * 2.35 + vec2(t * 1.10, t * 0.92);
    vec2 d3 = vec2(0.32, 0.95);
    g += d3 * cos(dot(p3, d3) * 2.1 + noise2(p3 * 0.65) * 1.8) * 0.035;

    return g;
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
    float signed_depth_m = in_water_data.x;
    float depth_norm = clamp(in_water_data.y, 0.0, 1.0);
    float wave_crest = clamp(in_water_data.w, 0.0, 1.0);

    // 干岸外侧裁剪，且水线 0.0 ~ 0.65m 平滑羽化过渡
    if (signed_depth_m < -0.10) {
        discard;
    }
    float edge_feather = smoothstep(0.0, 0.65, signed_depth_m);
    if (edge_feather < 0.002) {
        discard;
    }

    float t = pc.wave_params.x * max(pc.wave_params.z, 0.0);
    float depth_m = max(signed_depth_m, depth_norm * 12.0);

    vec2 rg = ripple_gradient(in_world_pos.xz, t);
    vec3 geom_n = normalize(in_wave_normal);
    vec3 N = normalize(vec3(geom_n.x - rg.x, geom_n.y, geom_n.z - rg.y));

    vec3 to_cam = u_scene.camera_pos_light_count.xyz - in_world_pos;
    float cam_dist = length(to_cam);
    vec3 V = to_cam / max(cam_dist, 1e-4);
    vec3 L = normalize(u_scene.dir_light_dir_intensity.xyz);
    vec3 sun_color = u_scene.dir_light_color_ambient.rgb * u_scene.dir_light_dir_intensity.w;

    // 基于相机相对局部波面高度做连续过渡，彻底消除 !gl_FrontFacing 与硬阈值切换闪烁
    float cam_above = u_scene.camera_pos_light_count.y - in_world_pos.y;
    float under_blend = 1.0 - smoothstep(-0.22, 0.22, cam_above);

    vec3 above_col = vec3(0.0);
    float above_alpha = 0.0;
    if (under_blend < 0.999) {
        // 1. 俯视水面：指数水深吸收 + 浅滩焦散微光
        float absorb = 1.0 - exp(-depth_m * 0.35);
        vec3 water_col = mix(pc.shallow_color.rgb, pc.deep_color.rgb, absorb);

        float caustic_fade = (1.0 - smoothstep(0.15, 0.65, depth_norm)) * smoothstep(0.08, 0.45, signed_depth_m);
        if (caustic_fade > 0.001) {
            float c1 = noise2(in_world_pos.xz * 1.45 + vec2(t * 0.55, -t * 0.35));
            float c2 = noise2(in_world_pos.xz * 2.10 + vec2(-t * 0.42, t * 0.62));
            float caustic = pow(clamp(1.0 - abs(c1 - c2) * 2.1, 0.0, 1.0), 4.0);
            water_col += vec3(0.16, 0.58, 0.64) * caustic * caustic_fade * 0.45;
        }

        // 2. 物理 Schlick 菲涅尔反射 + 天空/太阳反射
        float NdotV = clamp(dot(N, V), 0.0, 1.0);
        float f0 = clamp(pc.optical_params.y, 0.02, 0.12);
        float fresnel = f0 + (1.0 - f0) * pow(1.0 - NdotV, 5.0);
        vec3 R = reflect(-V, N);
        R.y = max(R.y, 0.02);
        vec3 sky_refl = sample_sky_reflection(R, L);

        // 3. 次表面散射（背光波峰透出祖母绿亮色）
        float sss_view = pow(clamp(dot(V, -L + N * 0.45), 0.0, 1.0), 3.0);
        vec3 sss = vec3(0.08, 0.58, 0.52) * sss_view * (0.28 + 0.72 * wave_crest) * max(u_scene.dir_light_dir_intensity.w * 0.38, 0.25);

        // 4. 双瓣太阳高光（宽瓣柔光 + 锐利碎金波光，联动 HDR Bloom）
        vec3 H = normalize(V + L);
        float NdotH = max(dot(N, H), 0.0);
        float spec_broad = pow(NdotH, 48.0) * 0.35;
        float spec_sharp = pow(NdotH, 320.0) * 3.8;
        vec3 specular = sun_color * (spec_broad + spec_sharp) * max(pc.optical_params.z, 0.0);

        // 5. 基于有符号水深的柔和拍岸浪花 + 波峰白帽（贴岸处柔和淡出零锯齿）
        float foam_noise = noise2(in_world_pos.xz * 2.2 + vec2(t * 0.25, -t * 0.18)) * 0.65 +
                           noise2(in_world_pos.xz * 5.6 + vec2(-t * 0.45, t * 0.35)) * 0.35;
        float shore_env = smoothstep(0.03, 0.20, signed_depth_m) * (1.0 - smoothstep(0.45, 1.65, signed_depth_m));
        float surf_wave = sin(signed_depth_m * 7.2 - t * 2.4 + foam_noise * 2.4) * 0.5 + 0.5;
        float shore_foam = smoothstep(0.38, 0.78, shore_env * (0.72 + 0.52 * surf_wave) + (foam_noise - 0.5) * 0.35 * shore_env);
        shore_foam *= smoothstep(0.02, 0.14, signed_depth_m);
        float crest_foam = smoothstep(0.58, 0.92, wave_crest + (foam_noise - 0.5) * 0.35) * 0.55;
        float foam = clamp((shore_foam + crest_foam) * max(pc.optical_params.x, 0.0), 0.0, 1.0);
        vec3 foam_col = mix(vec3(0.76, 0.86, 0.90), vec3(1.0, 0.99, 0.96), clamp(u_scene.dir_light_dir_intensity.w * 0.45, 0.2, 1.0));

        above_col = mix(water_col, sky_refl, clamp(fresnel * 0.88, 0.0, 0.92)) + sss + specular;
        above_col = mix(above_col, foam_col, foam * 0.86);

        float shallow_alpha = min(pc.shallow_color.a, 0.22);
        float base_alpha = mix(shallow_alpha, pc.deep_color.a, absorb);
        above_alpha = clamp(max(base_alpha, max(fresnel * 0.86, foam * 0.88)) * edge_feather, 0.0, 0.96);

        float horizon_fade = smoothstep(140.0, 260.0, cam_dist);
        above_col = mix(above_col, u_scene.sky_horizon.rgb, horizon_fade * 0.82);
    }

    vec3 below_col = vec3(0.0);
    float below_alpha = 0.0;
    if (under_blend > 0.001) {
        // 6. 水下仰望（斯涅尔窗口 + 全内反射深海青蓝色）
        vec3 N_down = -N;
        float cos_t = clamp(dot(N_down, V), 0.0, 1.0);
        float snell_window = smoothstep(0.56, 0.80, cos_t);
        vec3 refr_dir = vec3(-V.x * 1.15, max(V.y, 0.15), -V.z * 1.15);
        vec3 sky_above = sample_sky_reflection(normalize(refr_dir), L);
        vec3 tir_col = pc.deep_color.rgb * vec3(0.45, 0.88, 1.10) + vec3(0.02, 0.12, 0.18);
        below_col = mix(tir_col, sky_above * vec3(0.62, 0.90, 1.08), snell_window);

        float spec = pow(max(dot(reflect(-L, N_down), V), 0.0), 64.0) * 0.6;
        below_col += sun_color * spec * snell_window;

        float dist_fog = smoothstep(45.0, 130.0, cam_dist);
        below_col = mix(below_col, vec3(0.03, 0.18, 0.30), dist_fog);
        below_alpha = mix(0.82, 0.52, snell_window) * edge_feather;
    }

    vec3 col = mix(above_col, below_col, under_blend);
    float alpha = mix(above_alpha, below_alpha, under_blend);

    if (u_scene.env_params.x < 0.5) {
        col = aces_tonemap(col * max(u_scene.env_params.z, 0.1));
    }
    out_frag_color = vec4(col, alpha);
}
