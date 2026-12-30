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
    gl_Position = u_scene.view_proj * world_pos;
    out_world_pos = world_pos.xyz;
    out_world_normal = normalize(mat3(pc.model) * in_normal);
    out_color = in_color * pc.base_color;
    out_uv = in_uv;
    out_light_clip_pos = u_scene.light_view_proj[0] * world_pos;
    out_pbr_params = pc.pbr_params;
    out_extra_params = pc.extra_params;
}
