#version 450

// 推送常量：由 CPU 每帧传入 4x4 旋转投影矩阵
layout(push_constant) uniform PushConstants {
    mat4 transform;
} pc;

layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec3 in_color;

layout(location = 0) out vec3 out_color;

void main() {
    gl_Position = pc.transform * vec4(in_pos, 0.0, 1.0);
    out_color = in_color;
}
