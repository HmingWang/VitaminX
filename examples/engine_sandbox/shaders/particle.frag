#version 450

layout(location = 0) in vec2 in_uv;
layout(location = 1) in vec4 in_color;

layout(location = 0) out vec4 out_frag_color;

void main() {
    vec2 p = in_uv * 2.0 - 1.0;
    float d2 = dot(p, p);
    if (d2 >= 1.0) {
        discard;
    }
    float falloff = pow(1.0 - d2, 2.0);
    out_frag_color = vec4(in_color.rgb * falloff, in_color.a * falloff);
}
