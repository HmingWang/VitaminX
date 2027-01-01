#version 450
#extension GL_GOOGLE_include_directive : require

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

layout(set = 0, binding = 9) uniform SkinUBO {
    mat4 joints[256];
} u_skin;

layout(push_constant) uniform DrawPC {
    mat4 model;
    vec4 base_color;
    vec4 pbr_params;
    vec4 extra_params;
} pc;

layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec4 in_color;
layout(location = 3) in vec2 in_uv;
layout(location = 4) in vec4 in_joints;
layout(location = 5) in vec4 in_weights;
layout(location = 6) in vec4 in_extra;
layout(location = 7) in vec4 in_weight2;

layout(location = 0) out vec3 out_world_pos;
layout(location = 1) out vec3 out_world_normal;
layout(location = 2) out vec4 out_color;
layout(location = 3) out vec2 out_uv;
layout(location = 4) out vec4 out_light_clip_pos;
layout(location = 5) out vec4 out_pbr_params;
layout(location = 6) out vec4 out_extra_params;

#define VX_BLEND_SKIN blend_current
#define VX_PALETTE u_skin.joints
#include "skin_blend.glsl"
invariant gl_Position;

void main() {
    mat4 skin = blend_current();
    vec4 local_pos = skin * vec4(in_pos, 1.0);
    vec3 local_n = normalize(mat3(skin) * in_normal);
    vec4 world_pos = pc.model * local_pos;
    gl_Position = u_scene.view_proj * world_pos;
    out_world_pos = world_pos.xyz;
    out_world_normal = normalize(mat3(pc.model) * local_n);
    out_color = in_color * pc.base_color;
    out_uv = in_uv;
    out_light_clip_pos = u_scene.light_view_proj[0] * world_pos;
    out_pbr_params = pc.pbr_params;
    out_extra_params = pc.extra_params;
}
