#version 450

layout(set = 0, binding = 0) uniform sampler2D u_ssao;
layout(set = 0, binding = 1) uniform sampler2D u_depth;

layout(push_constant) uniform BlurPC {
    vec4 params; // x=1/w, y=1/h, z=depth_sharpness
} pc;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_ao;

void main() {
    float center_d = texture(u_depth, in_uv).r;
    if (center_d >= 0.9999) {
        out_ao = vec4(1.0);
        return;
    }

    float sum = 0.0;
    float wsum = 0.0;
    vec2 texel = pc.params.xy;
    float sharp = max(pc.params.z, 1.0);
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            vec2 uv = in_uv + vec2(x, y) * texel;
            float d = texture(u_depth, uv).r;
            float w = exp(-abs(d - center_d) * sharp) * exp(-float(x * x + y * y) * 0.18);
            sum += texture(u_ssao, uv).r * w;
            wsum += w;
        }
    }
    float ao = (wsum > 1e-5) ? (sum / wsum) : 1.0;
    out_ao = vec4(ao, ao, ao, 1.0);
}
