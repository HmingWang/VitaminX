#version 450

const float PI = 3.14159265359;
const float TWO_PI = 6.28318530718;

layout(set = 0, binding = 0) uniform sampler2D u_env_map;

layout(push_constant) uniform SkyPC {
    mat4 inv_view_proj;
    vec4 sun_dir_intensity;
    vec4 sky_zenith;
    vec4 sky_horizon;
    vec4 sky_ground; // w > 0.5 时采样等距柱状 HDR 环境贴图
} pc;

layout(location = 0) in vec3 in_dir;
layout(location = 0) out vec4 out_frag_color;

// 连续云层采用随风平移的多尺度值噪声。
float hash(vec2 p) {
    vec3 v = fract(p.xyx * vec3(0.1031,0.11369,0.13787));
    v += dot(v,v.yzx+19.19);
    return fract((v.x+v.y)*v.z);
}
float noise2(vec2 p) {
    vec2 i=floor(p), f=fract(p);
    f=f*f*(3.0-2.0*f);
    return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),
               mix(hash(i+vec2(0,1)),hash(i+1.0),f.x),f.y);
}
float clouds(vec2 p) {
    float v=0.0, w=0.52;
    for(int i=0;i<5;++i) {
        v += w*noise2(p);
        p = mat2(1.6,-1.25,1.25,1.6)*p + 9.3;
        w *= 0.49;
    }
    return v;
}
void main() {
    vec3 d = normalize(in_dir);
    if (pc.sky_ground.w > 0.5) {
        float u = atan(d.x, -d.z) / TWO_PI + 0.5;
        float v = acos(clamp(d.y, -1.0, 1.0)) / PI;
        out_frag_color = vec4(texture(u_env_map, vec2(u, v)).rgb, 1.0);
        return;
    }

    vec3 sun = normalize(pc.sun_dir_intensity.xyz);
    float up = clamp(d.y, -1.0, 1.0);

    vec3 sky = mix(pc.sky_horizon.rgb, pc.sky_zenith.rgb, pow(clamp(up, 0.0, 1.0), 0.55));
    vec3 ground = mix(pc.sky_horizon.rgb * 0.55, pc.sky_ground.rgb, clamp(-up * 3.0, 0.0, 1.0));
    vec3 col = (up >= 0.0) ? sky : ground;

    float s = max(dot(d, sun), 0.0);
    float glow = pow(s, 10.0) * 0.25 + pow(s, 256.0) * 6.0;
    col += vec3(1.0, 0.92, 0.78) * glow * max(pc.sun_dir_intensity.w * 0.35, 0.0);

    float day = smoothstep(-0.08,0.23,sun.y);
    float air = 1.0/max(up+0.13,0.13);
    vec3 optical = exp(-vec3(0.035,0.074,0.14)*air);
    float phase = 0.75*(1.0+s*s);
    float mie = 0.19 / pow(max(1.81-1.8*s,0.01),1.5);
    col = mix(col, col*optical + (1.0-optical)*phase*vec3(0.50,0.68,1.0),0.52);
    col += vec3(1.0,0.77,0.48)*(0.04*mie+7.0*smoothstep(0.99991,0.99997,s))*day;
    col += vec3(0.78,0.28,0.055)*exp(-abs(up)*4.0)*(1.0-smoothstep(0.0,0.5,abs(sun.y)));
    if (up>0.005 && pc.sky_horizon.w>0.0) {
        vec2 p = d.xz / (0.11+up) * 1.65 + pc.sky_zenith.w*vec2(0.017,0.006);
        float density = clouds(p);
        float edge = 0.86-0.72*pc.sky_horizon.w;
        float mask = smoothstep(edge-0.07,edge+0.13,density)*smoothstep(0.01,0.16,up);
        float light = clamp((density-clouds(p+sun.xz*0.24))*2.8+0.64,0.0,1.0);
        col = mix(col,mix(vec3(0.41,0.53,0.68),vec3(1.22,1.15,1.03),light),mask*0.87);
    }
    col = mix(vec3(0.009,0.017,0.043)+0.07*col,col,day);
    out_frag_color = vec4(col, 1.0);
}
