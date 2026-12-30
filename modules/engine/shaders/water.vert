#version 450

struct PointLight {
    vec4 position_range;
    vec4 color_intensity;
};

// Set 0 Binding 0：与 mesh3d 共享全局 PBR 场景 UBO（592B）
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

// 水体专属推送常量（128B）
layout(push_constant) uniform WaterPC {
    mat4 model;
    vec4 shallow_color;   // rgb=浅水色, a=浅水不透明度
    vec4 deep_color;      // rgb=深水色, a=深水不透明度
    vec4 wave_params;     // x=time_sec, y=wave_amplitude, z=wave_speed, w=surface_y
    vec4 optical_params;  // x=foam_strength, y=fresnel_bias, z=spec_intensity, w=camera_underwater
} pc;

layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec4 in_color; // r=signed_depth_norm([-4,+4]->[0,1]), g=depth_norm([0,12]), b=shore_ref
layout(location = 3) in vec2 in_uv;

layout(location = 0) out vec3 out_world_pos;
layout(location = 1) out vec3 out_wave_normal;
layout(location = 2) out vec4 out_water_data; // x=signed_depth_m, y=depth_norm, z=shore_ref, w=wave_crest
layout(location = 3) out vec2 out_uv;

void add_gerstner_wave(
    vec2 xz,
    float time,
    vec2 dir,
    float wavelength,
    float steepness,
    float amp_scale,
    inout vec3 disp,
    inout vec3 tangent,
    inout vec3 binormal) {
    float k = 6.28318530718 / wavelength;
    float speed = sqrt(9.8 / k);
    vec2 d = normalize(dir);
    float phase = k * (dot(d, xz) - speed * time);
    float a = steepness / k * amp_scale;

    float c = cos(phase);
    float s = sin(phase);

    disp.x += d.x * (a * c);
    disp.y += a * s;
    disp.z += d.y * (a * c);

    float q = steepness * amp_scale;
    tangent += vec3(-d.x * d.x * q * s, d.x * q * c, -d.x * d.y * q * s);
    binormal += vec3(-d.x * d.y * q * s, d.y * q * c, -d.y * d.y * q * s);
}

void main() {
    vec4 base_world = pc.model * vec4(in_pos, 1.0);
    float signed_depth_m = (in_color.r - 0.5) * 8.0;
    float depth_norm = clamp(max(in_color.g, max(signed_depth_m, 0.0) / 12.0), 0.0, 1.0);
    float shore_ref = clamp(in_color.b, 0.0, 1.0);

    // 近岸 <18cm 严格零波幅并随水深平滑放大，避免波浪穿插海岸地面导致锯齿与深度闪烁
    float depth_atten = smoothstep(0.18, 2.20, signed_depth_m);
    float amp_scale = max(pc.wave_params.y, 0.0) * 1.15 * depth_atten;
    float t = pc.wave_params.x * max(pc.wave_params.z, 0.0);

    vec3 disp = vec3(0.0);
    vec3 tangent = vec3(1.0, 0.0, 0.0);
    vec3 binormal = vec3(0.0, 0.0, 1.0);

    // 4 组不同方向与波长的 Gerstner 波叠加
    add_gerstner_wave(base_world.xz, t, vec2( 0.86,  0.51), 22.0, 0.11, amp_scale, disp, tangent, binormal);
    add_gerstner_wave(base_world.xz, t, vec2(-0.54,  0.84), 13.5, 0.10, amp_scale, disp, tangent, binormal);
    add_gerstner_wave(base_world.xz, t, vec2( 0.22, -0.97),  7.8, 0.08, amp_scale, disp, tangent, binormal);
    add_gerstner_wave(base_world.xz, t, vec2(-0.91, -0.41),  4.6, 0.06, amp_scale, disp, tangent, binormal);

    vec3 displaced_pos = base_world.xyz + disp;
    // 叉积保证朝上 (+Y) 法线
    vec3 wave_n = normalize(cross(binormal, tangent));
    float crest = smoothstep(0.04, 0.28, disp.y);

    gl_Position = u_scene.view_proj * vec4(displaced_pos, 1.0);
    out_world_pos = displaced_pos;
    out_wave_normal = wave_n;
    out_water_data = vec4(signed_depth_m, depth_norm, shore_ref, crest);
    out_uv = in_uv;
}
