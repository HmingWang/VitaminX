#version 450

layout(set = 0, binding = 0) uniform sampler2D u_depth;

layout(set = 0, binding = 1) uniform SsaoUBO {
    mat4 proj;
    mat4 inv_proj;
    vec4 params;      // x=radius, y=bias, z=intensity, w=enabled
    vec4 screen_size; // x=w, y=h, z=1/w, w=1/h
} u_ssao;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_ao;

const vec3 kKernel[16] = vec3[16](
    vec3( 0.04,  0.02,  0.10), vec3(-0.08,  0.06,  0.14),
    vec3( 0.12, -0.04,  0.16), vec3(-0.05, -0.14,  0.18),
    vec3( 0.18,  0.12,  0.22), vec3(-0.20,  0.08,  0.25),
    vec3( 0.06,  0.26,  0.28), vec3(-0.18, -0.22,  0.30),
    vec3( 0.32, -0.10,  0.34), vec3(-0.28,  0.24,  0.38),
    vec3( 0.14,  0.42,  0.40), vec3(-0.36, -0.16,  0.46),
    vec3( 0.44,  0.22,  0.48), vec3(-0.10, -0.48,  0.52),
    vec3( 0.28, -0.44,  0.60), vec3(-0.46,  0.34,  0.68)
);

vec3 reconstruct_view_pos(vec2 uv, float depth) {
    vec4 clip = vec4(uv * 2.0 - 1.0, depth, 1.0);
    vec4 vp = u_ssao.inv_proj * clip;
    return vp.xyz / max(vp.w, 1e-6);
}

float ign(vec2 p) {
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void main() {
    float depth = texture(u_depth, in_uv).r;
    if (depth >= 0.9999 || u_ssao.params.w < 0.5) {
        out_ao = vec4(1.0);
        return;
    }

    vec3 pos = reconstruct_view_pos(in_uv, depth);
    vec3 dpdx = dFdx(pos);
    vec3 dpdy = dFdy(pos);
    vec3 normal = normalize(cross(dpdx, dpdy));
    if (length(normal) < 0.01) {
        out_ao = vec4(1.0);
        return;
    }
    // 确保视图空间法线朝向相机（右手视图空间下相机在原点，朝向 -Z）
    if (dot(normal, -pos) < 0.0) {
        normal = -normal;
    }

    float angle = ign(gl_FragCoord.xy) * 6.2831853;
    vec3 rvec = normalize(vec3(cos(angle), sin(angle), 0.0));
    vec3 tangent = normalize(rvec - normal * dot(rvec, normal));
    vec3 bitangent = cross(normal, tangent);
    mat3 tbn = mat3(tangent, bitangent, normal);

    float radius = max(u_ssao.params.x, 0.05);
    float bias = u_ssao.params.y;
    float occ = 0.0;
    for (int i = 0; i < 16; ++i) {
        vec3 sample_pos = pos + tbn * (kKernel[i] * radius);
        vec4 offset = u_ssao.proj * vec4(sample_pos, 1.0);
        vec2 suv = (offset.xy / max(offset.w, 1e-6)) * 0.5 + 0.5;
        if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0) {
            continue;
        }
        float sample_depth = texture(u_depth, suv).r;
        vec3 actual_pos = reconstruct_view_pos(suv, sample_depth);
        float range_check = smoothstep(0.0, 1.0, radius / max(abs(pos.z - actual_pos.z), 1e-4));
        occ += (actual_pos.z >= sample_pos.z + bias ? 1.0 : 0.0) * range_check;
    }

    float ao = clamp(1.0 - (occ / 16.0), 0.0, 1.0);
    out_ao = vec4(ao, ao, ao, 1.0);
}
