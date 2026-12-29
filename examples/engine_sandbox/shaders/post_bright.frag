#version 450

layout(set = 0, binding = 0) uniform sampler2D u_hdr;

layout(push_constant) uniform BrightPC {
    vec4 params; // x=threshold, y=knee
} pc;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_frag_color;

void main() {
    vec3 col = texture(u_hdr, in_uv).rgb;
    float luma = dot(col, vec3(0.2126, 0.7152, 0.0722));
    float threshold = pc.params.x;
    float knee = max(pc.params.y, 0.001);
    float soft = clamp(luma - threshold + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / (4.0 * knee);
    float contrib = max(soft, luma - threshold) / max(luma, 1e-4);
    out_frag_color = vec4(col * clamp(contrib, 0.0, 4.0), 1.0);
}
