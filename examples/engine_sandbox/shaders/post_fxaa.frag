#version 450

layout(set = 0, binding = 0) uniform sampler2D u_ldr;

layout(push_constant) uniform FxaaPC {
    vec4 p0; // x=1/w, y=1/h, z=fxaa_enabled
    vec4 p1; // x=contrast_threshold, y=relative_threshold, z=subpix_quality
} pc;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_frag_color;

float luma(vec3 c) {
    return dot(sqrt(max(c, vec3(0.0))), vec3(0.299, 0.587, 0.114));
}

void main() {
    vec3 c_m = texture(u_ldr, in_uv).rgb;
    if (pc.p0.z < 0.5) {
        out_frag_color = vec4(c_m, 1.0);
        return;
    }

    vec2 rcp = pc.p0.xy;
    float l_m = luma(c_m);
    float l_n = luma(texture(u_ldr, in_uv + vec2(0.0, -rcp.y)).rgb);
    float l_s = luma(texture(u_ldr, in_uv + vec2(0.0,  rcp.y)).rgb);
    float l_e = luma(texture(u_ldr, in_uv + vec2( rcp.x, 0.0)).rgb);
    float l_w = luma(texture(u_ldr, in_uv + vec2(-rcp.x, 0.0)).rgb);

    float l_min = min(l_m, min(min(l_n, l_s), min(l_e, l_w)));
    float l_max = max(l_m, max(max(l_n, l_s), max(l_e, l_w)));
    float l_range = l_max - l_min;

    if (l_range < max(pc.p1.x, l_max * pc.p1.y)) {
        out_frag_color = vec4(c_m, 1.0);
        return;
    }

    float l_nw = luma(texture(u_ldr, in_uv + vec2(-rcp.x, -rcp.y)).rgb);
    float l_ne = luma(texture(u_ldr, in_uv + vec2( rcp.x, -rcp.y)).rgb);
    float l_sw = luma(texture(u_ldr, in_uv + vec2(-rcp.x,  rcp.y)).rgb);
    float l_se = luma(texture(u_ldr, in_uv + vec2( rcp.x,  rcp.y)).rgb);

    float l_ns = l_n + l_s;
    float l_ew = l_e + l_w;
    float l_nwc = l_nw + l_ne;
    float l_swc = l_sw + l_se;
    float l_ewn = l_nw + l_sw;
    float l_ewe = l_ne + l_se;

    float edge_h = abs(-2.0 * l_w + l_ewn) + abs(-2.0 * l_m + l_ns) * 2.0 + abs(-2.0 * l_e + l_ewe);
    float edge_v = abs(-2.0 * l_n + l_nwc) + abs(-2.0 * l_m + l_ew) * 2.0 + abs(-2.0 * l_s + l_swc);
    bool is_horz = (edge_h >= edge_v);

    float l_1 = is_horz ? l_n : l_w;
    float l_2 = is_horz ? l_s : l_e;
    float g_1 = l_1 - l_m;
    float g_2 = l_2 - l_m;
    bool is_1_steepest = abs(g_1) >= abs(g_2);
    float grad_scaled = 0.25 * max(abs(g_1), abs(g_2));

    float step_len = is_horz ? rcp.y : rcp.x;
    float l_local_avg = 0.0;
    if (is_1_steepest) {
        step_len = -step_len;
        l_local_avg = 0.5 * (l_1 + l_m);
    } else {
        l_local_avg = 0.5 * (l_2 + l_m);
    }

    vec2 cur_uv = in_uv;
    if (is_horz) cur_uv.y += step_len * 0.5;
    else         cur_uv.x += step_len * 0.5;

    vec2 off = is_horz ? vec2(rcp.x, 0.0) : vec2(0.0, rcp.y);
    vec2 uv1 = cur_uv - off;
    vec2 uv2 = cur_uv + off;
    float l_end1 = luma(texture(u_ldr, uv1).rgb) - l_local_avg;
    float l_end2 = luma(texture(u_ldr, uv2).rgb) - l_local_avg;
    bool r1 = abs(l_end1) >= grad_scaled;
    bool r2 = abs(l_end2) >= grad_scaled;

    for (int i = 0; i < 8 && !(r1 && r2); ++i) {
        if (!r1) { uv1 -= off; l_end1 = luma(texture(u_ldr, uv1).rgb) - l_local_avg; r1 = abs(l_end1) >= grad_scaled; }
        if (!r2) { uv2 += off; l_end2 = luma(texture(u_ldr, uv2).rgb) - l_local_avg; r2 = abs(l_end2) >= grad_scaled; }
    }

    float d1 = is_horz ? (in_uv.x - uv1.x) : (in_uv.y - uv1.y);
    float d2 = is_horz ? (uv2.x - in_uv.x) : (uv2.y - in_uv.y);
    float d_min = min(d1, d2);
    float span = max(d1 + d2, 1e-6);
    float pix_off = -d_min / span + 0.5;

    bool m_smaller = (l_m < l_local_avg);
    bool good_var = ((d1 < d2 ? l_end1 : l_end2) < 0.0) != m_smaller;
    float final_off = good_var ? pix_off : 0.0;

    float l_avg = (2.0 * (l_ns + l_ew) + l_nwc + l_swc) / 12.0;
    float subpix = clamp(abs(l_avg - l_m) / max(l_range, 1e-6), 0.0, 1.0);
    float subpix2 = (-2.0 * subpix + 3.0) * subpix * subpix;
    final_off = max(final_off, subpix2 * subpix2 * pc.p1.z);

    vec2 final_uv = in_uv;
    if (is_horz) final_uv.y += final_off * step_len;
    else         final_uv.x += final_off * step_len;

    out_frag_color = vec4(texture(u_ldr, final_uv).rgb, 1.0);
}
