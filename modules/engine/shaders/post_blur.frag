#version 450

layout(set = 0, binding = 0) uniform sampler2D u_tex;

layout(push_constant) uniform BlurPC {
    vec4 dir_step; // xy = texel step direction
} pc;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_frag_color;

void main() {
    const float w[5] = float[](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    vec3 sum = texture(u_tex, in_uv).rgb * w[0];
    for (int i = 1; i < 5; ++i) {
        vec2 off = pc.dir_step.xy * float(i);
        sum += texture(u_tex, in_uv + off).rgb * w[i];
        sum += texture(u_tex, in_uv - off).rgb * w[i];
    }
    out_frag_color = vec4(sum, 1.0);
}
