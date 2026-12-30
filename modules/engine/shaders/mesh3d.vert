#version 450

struct PointLight {
    vec4 position_range;
    vec4 color_intensity;
};

// Set 0 Binding 0：每帧 PBR 场景 Uniform 缓冲（592B）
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

// 每绘制调用 PBR 推送常量（112B）
layout(push_constant) uniform DrawPC {
    mat4 model;
    vec4 base_color;
    vec4 pbr_params;   // x=metallic, y=roughness, z=ao, w=emissive
    vec4 extra_params; // x=normal_scale
} pc;

layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec4 in_color;
layout(location = 3) in vec2 in_uv;

layout(location = 0) out vec3 out_world_pos;
layout(location = 1) out vec3 out_world_normal;
layout(location = 2) out vec4 out_color;
layout(location = 3) out vec2 out_uv;
layout(location = 4) out vec4 out_light_clip_pos;
layout(location = 5) out vec4 out_pbr_params;
layout(location = 6) out vec4 out_extra_params;

void main() {
    vec4 world_pos = pc.model * vec4(in_pos, 1.0);
    vec3 normal = in_normal;
    vec4 tint = in_color;
    if (pc.extra_params.w > 0.0) {
        // 根部固定在三角面上，风以世界坐标定相，远处逐片收拢。
        float blade = float(gl_VertexIndex / 3);
        int corner = gl_VertexIndex % 3;
        float tip = corner == 2 ? 1.0 : 0.0;
        float side = corner == 0 ? -1.0 : (corner == 1 ? 1.0 : 0.0);
        float phase = in_uv.x * 6.2831853;
        float angle = phase + blade * 2.399963;
        vec2 dir = vec2(cos(angle), sin(angle));
        float dist = length(world_pos.xyz - u_scene.camera_pos_light_count.xyz);
        float limit = pc.extra_params.w - blade * 3.5;
        float fade = 1.0 - smoothstep(limit - 12.0, limit, dist);
        float height = in_uv.y * (1.0 - 0.09 * blade);
        float time = pc.extra_params.z;
        float gust = sin(dot(world_pos.xz, vec2(0.73, 0.45)) - time * 2.1);
        float flutter = sin(phase + time * 4.8 + blade);
        vec2 base = dir * (0.035 * blade) + vec2(-dir.y, dir.x) * side * 0.028;
        vec2 bend = dir * (0.13 + 0.07 * blade) + vec2(1.0, 0.36) * (0.17 + 0.15 * gust + 0.05 * flutter);
        world_pos.xz += (base + bend * height * tip) * fade;
        world_pos.y += (height * tip - dot(base, in_normal.xz) / max(in_normal.y, 0.5) - 0.025) * fade;
        normal = normalize(in_normal + vec3(dir.x, 0.0, dir.y) * 0.42);
        tint.rgb *= mix(vec3(0.43, 0.51, 0.38), vec3(1.42, 1.23, 0.86), tip);
    }
    gl_Position = u_scene.view_proj * world_pos;
    out_world_pos = world_pos.xyz;
    out_world_normal = normalize(mat3(pc.model) * normal);
    out_color = tint * pc.base_color;
    out_uv = in_uv;
    out_light_clip_pos = u_scene.light_view_proj[0] * world_pos;
    out_pbr_params = pc.pbr_params;
    out_extra_params = pc.extra_params;
}
