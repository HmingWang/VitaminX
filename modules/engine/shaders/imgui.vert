#version 450

layout(push_constant) uniform ImGuiPC {
    mat4 view_proj;
    vec4 params; // x > 0.5 表示交换链为 sRGB 格式，需将顶点 sRGB 颜色转为 Linear
} pc;

layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_color;

layout(location = 0) out vec2 out_uv;
layout(location = 1) out vec4 out_color;
layout(location = 2) out float out_is_srgb;

void main() {
    gl_Position = pc.view_proj * vec4(in_pos, 0.0, 1.0);
    out_uv = in_uv;
    out_color = in_color;
    out_is_srgb = pc.params.x;
}
