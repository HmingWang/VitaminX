#version 450

layout(push_constant) uniform SkyPC {
    mat4 inv_view_proj;
    vec4 sun_dir_intensity;
    vec4 sky_zenith;
    vec4 sky_horizon;
    vec4 sky_ground;
} pc;

layout(location = 0) out vec3 out_dir;

void main() {
    vec2 pos = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vec4 ndc = vec4(pos * 2.0 - 1.0, 1.0, 1.0);
    vec4 world = pc.inv_view_proj * ndc;
    out_dir = world.xyz / max(abs(world.w), 1e-6);
    gl_Position = vec4(ndc.xy, 0.9999, 1.0);
}
