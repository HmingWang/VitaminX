#version 450

layout(set = 0, binding = 0) uniform sampler2D u_tex;

layout(location = 0) in vec2 in_uv;
layout(location = 1) in vec4 in_color;
layout(location = 2) in float in_is_srgb;

layout(location = 0) out vec4 out_frag_color;

vec3 srgb_to_linear(vec3 c) {
    vec3 lo = c / 12.92;
    vec3 hi = pow((c + 0.055) / 1.055, vec3(2.4));
    return mix(lo, hi, step(vec3(0.04045), c));
}

void main() {
    vec4 col = in_color;
    if (in_is_srgb > 0.5) {
        col.rgb = srgb_to_linear(col.rgb);
    }
    vec4 tex = texture(u_tex, in_uv);
    out_frag_color = col * tex;
}
