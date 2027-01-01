// 颜色与运动矢量通道共用八权重蒙皮，保证覆盖的深度一致。
// 直接索引统一缓冲区，避免在每个顶点上把 256 个矩阵复制到函数参数中。
mat4 VX_BLEND_SKIN() {
    ivec4 j = clamp(ivec4(in_joints + 0.5), ivec4(0), ivec4(255));
    ivec4 h = clamp(ivec4(in_extra + 0.5), ivec4(0), ivec4(255));
    float wsum = dot(in_weights+in_weight2,vec4(1.0));
    return (wsum > 1e-4)
        ? ((VX_PALETTE[j.x] * in_weights.x +
            VX_PALETTE[j.y] * in_weights.y +
            VX_PALETTE[j.z] * in_weights.z +
            VX_PALETTE[j.w] * in_weights.w +
            VX_PALETTE[h.x] * in_weight2.x +
            VX_PALETTE[h.y] * in_weight2.y +
            VX_PALETTE[h.z] * in_weight2.z +
            VX_PALETTE[h.w] * in_weight2.w) / wsum)
        : mat4(1.0);
}
#undef VX_BLEND_SKIN
#undef VX_PALETTE
