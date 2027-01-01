#version 450

layout(location=0) in vec4 current_clip;
layout(location=1) in vec4 previous_clip;
layout(location=0) out vec4 motion;

void main() {
    // 清屏值表示使用相机重投影。负标记表示新物体或上一帧位于相机背后。
    if (previous_clip.w <= 0.0001 || previous_clip.z < 0.0 || previous_clip.z > previous_clip.w) {
        motion = vec4(0, 0, 0, -1);
        return;
    }
    vec2 delta = 0.5 * (current_clip.xy / current_clip.w - previous_clip.xy / previous_clip.w);
    motion = vec4(clamp(delta, vec2(-2), vec2(2)), min(previous_clip.w, 60000.0), 1.0);
}
