#version 450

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

void main() {
    ivec4 j = clamp(ivec4(in_joints + 0.5), ivec4(0), ivec4(255));
    ivec4 h = clamp(ivec4(in_extra + 0.5), ivec4(0), ivec4(255));
    float wsum = dot(in_weights+in_weight2,vec4(1.0));
    mat4 skin = (wsum > 1e-4)
        ? ((u_skin.joints[j.x] * in_weights.x +
            u_skin.joints[j.y] * in_weights.y +
            u_skin.joints[j.z] * in_weights.z +
            u_skin.joints[j.w] * in_weights.w +
            u_skin.joints[h.x] * in_weight2.x +
            u_skin.joints[h.y] * in_weight2.y +
            u_skin.joints[h.z] * in_weight2.z +
            u_skin.joints[h.w] * in_weight2.w) / wsum)
        : mat4(1.0);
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
