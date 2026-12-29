#version 450

layout(push_constant) uniform SkyPC {
    mat4 inv_view_proj;
    vec4 sun_dir_intensity;
    vec4 sky_zenith;
    vec4 sky_horizon;
    vec4 sky_ground;
} pc;

layout(location = 0) in vec3 in_dir;
layout(location = 0) out vec4 out_frag_color;

void main() {
    vec3 d = normalize(in_dir);
    vec3 sun = normalize(pc.sun_dir_intensity.xyz);
    float up = clamp(d.y, -1.0, 1.0);

    vec3 sky = mix(pc.sky_horizon.rgb, pc.sky_zenith.rgb, pow(clamp(up, 0.0, 1.0), 0.55));
    vec3 ground = mix(pc.sky_horizon.rgb * 0.55, pc.sky_ground.rgb, clamp(-up * 3.0, 0.0, 1.0));
    vec3 col = (up >= 0.0) ? sky : ground;

    float s = max(dot(d, sun), 0.0);
    float glow = pow(s, 10.0) * 0.25 + pow(s, 256.0) * 6.0;
    col += vec3(1.0, 0.92, 0.78) * glow * max(pc.sun_dir_intensity.w * 0.35, 0.0);

    out_frag_color = vec4(col, 1.0);
}
