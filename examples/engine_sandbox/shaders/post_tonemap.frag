#version 450

layout(set = 0, binding = 0) uniform sampler2D u_hdr;
layout(set = 0, binding = 1) uniform sampler2D u_bloom;

layout(push_constant) uniform TonemapPC {
    vec4 params; // x=exposure, y=bloom_intensity, z=bloom_enabled
} pc;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_frag_color;

vec3 aces_tonemap(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    vec3 hdr = texture(u_hdr, in_uv).rgb;
    if (pc.params.z > 0.5) {
        hdr += texture(u_bloom, in_uv).rgb * pc.params.y;
    }
    vec3 mapped = aces_tonemap(hdr * max(pc.params.x, 0.05));
    out_frag_color = vec4(mapped, 1.0);
}
