#version 450
#extension GL_GOOGLE_include_directive : require

layout(set=0, binding=0) uniform Scene { mat4 vp; } scene;
layout(set=0, binding=1) uniform Current { mat4 joints[256]; } current_pose;
layout(set=0, binding=2) uniform Previous { mat4 joints[256]; } previous_pose;
layout(push_constant) uniform Motion { mat4 model; mat4 previous_mvp; } pc;
layout(location=0) in vec3 position;
layout(location = 4) in vec4 in_joints;
layout(location = 5) in vec4 in_weights;
layout(location = 6) in vec4 in_extra;
layout(location = 7) in vec4 in_weight2;

layout(location=0) out vec4 current_clip;
layout(location=1) out vec4 previous_clip;
#define VX_BLEND_SKIN blend_current
#define VX_PALETTE current_pose.joints
#include "skin_blend.glsl"
#define VX_BLEND_SKIN blend_previous
#define VX_PALETTE previous_pose.joints
#include "skin_blend.glsl"
invariant gl_Position;

void main() {
    vec4 local = blend_current() * vec4(position, 1.0);
    gl_Position = scene.vp * (pc.model * local);
    current_clip = gl_Position;
    previous_clip = pc.previous_mvp * (blend_previous() * vec4(position, 1.0));
}
