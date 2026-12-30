#version 450

// 纯深度阴影 Pass：仅写入光空间深度
layout(push_constant) uniform ShadowPC {
    mat4 light_mvp;
} pc;

layout(location = 0) in vec3 in_pos;

void main() {
    gl_Position = pc.light_mvp * vec4(in_pos, 1.0);
}
