#version 450

layout(set=0, binding=0) uniform Scene { mat4 vp; } scene;
layout(push_constant) uniform Motion { mat4 model; mat4 previous_mvp; } pc;
layout(location=0) in vec3 position;
layout(location=0) out vec4 current_clip;
layout(location=1) out vec4 previous_clip;
invariant gl_Position;

void main() {
    vec4 local = vec4(position, 1.0);
    gl_Position = scene.vp * (pc.model * local);
    current_clip = gl_Position;
    previous_clip = pc.previous_mvp * local;
}
