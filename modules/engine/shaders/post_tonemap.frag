#version 450
layout(set=0,binding=0) uniform sampler2D u_hdr;
layout(set=0,binding=1) uniform sampler2D u_bloom;
layout(set=0,binding=2) uniform sampler2D u_ssao;
layout(set=0,binding=3) uniform sampler2D u_depth;
layout(set=0,binding=4) uniform sampler2D u_history;
layout(set=0,binding=5) uniform Scene {
    mat4 vp;
    mat4 view;
    mat4 light_vp[3];
    vec4 splits;
    vec4 sun;
    vec4 sun_color;
    vec4 camera;
    vec4 shadow;
    vec4 env;
    vec4 zenith;
    vec4 horizon;
    vec4 ground;
} scene;
layout(set=0,binding=6) uniform sampler2D u_shadow;
layout(set=0,binding=7) uniform sampler2D u_motion;
layout(push_constant) uniform Resolve {
    vec4 light;   // 曝光、辉光强度、辉光开关、环境遮蔽开关
    vec4 effects; // 遮蔽强度、雾密度、接触阴影开关、历史有效
    vec4 lens;    // 对焦距离、光圈、饱和度、是否输出历史深度
    vec4 water;   // 时间、海平面、水面光学开关、近裁剪面
    mat4 previous;
} pc;
layout(location=0) in vec2 in_uv;
layout(location=0) out vec4 out_frag_color;

vec3 film(vec3 x) {
    x = max(x,vec3(0.0))*max(pc.light.x,0.05);
    return clamp((x*(2.51*x+0.03))/(x*(2.43*x+0.59)+0.14),0.0,1.0);
}
bool inside(vec2 q) { return all(greaterThan(q,vec2(0))) && all(lessThan(q,vec2(1))); }

// 按世界空间位置查询级联阴影，积累光路中的受光比例。
float visibility(vec3 p, float z) {
    if (scene.shadow.z < 0.5 || z > scene.splits.z) return 1.0;
    int k = z < scene.splits.x ? 0 : (z < scene.splits.y ? 1 : 2);
    vec4 h = scene.light_vp[k]*vec4(p,1);
    vec3 q = h.xyz/h.w;
    vec2 uv = q.xy*0.5+0.5;
    if (!inside(uv) || q.z < 0.0 || q.z > 1.0) return 1.0;
    uv.x = (uv.x+float(k))/3.0;
    return step(q.z-scene.shadow.x,textureLod(u_shadow,uv,0).r);
}

// 向光源步进，只接受薄层遮挡，避免前景轮廓向远处投影。
float contact(vec3 p, float z) {
    if (pc.effects.z < 0.5 || z>28.0 || scene.sun.y<0.0) return 1.0;
    for (int i=1;i<=5;++i) {
        vec4 clip = scene.vp*vec4(p+scene.sun.xyz*(0.065*float(i)),1);
        if (clip.w<=0.0) break;
        vec3 q = clip.xyz/clip.w;
        vec2 uv = q.xy*0.5+0.5;
        if (!inside(uv)) break;
        float gap = (q.z-textureLod(u_depth,uv,0).r)*clip.w*clip.w/max(pc.water.w,0.001);
        if (gap>0.024 && gap<0.18) return 0.74+0.04*float(i);
    }
    return 1.0;
}

// 屏幕空间反射追踪。离屏或没有相交时保留水体管线已有的天空反射。
vec3 ocean(vec3 col, vec3 ray, float distance_to_hit, float mask) {
    if (pc.water.z<0.5 || mask>=0.998 || mask<=0.001 || abs(ray.y)<0.0001) return col;
    float s = (pc.water.y-scene.camera.y)/ray.y;
    if (s<=0.0 || s>distance_to_hit+0.35) return col;
    vec3 surface = scene.camera.xyz+ray*s;
    vec2 wave = sin(surface.xz*1.75+pc.water.x*vec2(1.4,0.83))
              + 0.42*cos(surface.zx*4.3-pc.water.x*1.9);
    vec2 uv = in_uv + wave*0.0045*clamp(distance_to_hit-s,0.0,1.0);
    vec4 refr = textureLod(u_hdr,uv,0);
    if (inside(uv) && abs(refr.a-mask)<0.15) col = mix(col,refr.rgb,0.78*(1.0-mask));
    if (ray.y>=0.0 || s>95.0) return col;
    vec3 r = reflect(ray,normalize(vec3(wave.x*0.06,1,wave.y*0.06)));
    for (int i=1;i<=12;++i) {
        float t = float(i*i)*0.19;
        vec4 clip = scene.vp*vec4(surface+r*t,1);
        if (clip.w<=0.0) break;
        vec3 q = clip.xyz/clip.w;
        vec2 st = q.xy*0.5+0.5;
        if (!inside(st)) break;
        float gap = (q.z-textureLod(u_depth,st,0).r)*clip.w*clip.w/max(pc.water.w,0.001);
        if (gap>0.02 && gap<0.35+0.18*t) {
            vec4 reflected = textureLod(u_hdr,st,0);
            if (reflected.a>0.99) {
                float edge = 1.0-smoothstep(0.74,1.0,max(abs(q.x),abs(q.y)));
                col = mix(col,reflected.rgb,edge*(0.09+0.44*pow(1.0-abs(ray.y),4.0)));
                break;
            }
        }
    }
    return col;
}

void main() {
    vec2 pixel = 1.0/vec2(textureSize(u_hdr,0));
    float d = texture(u_depth,in_uv).r;
    vec4 raw = texture(u_hdr,in_uv);
    vec4 world = inverse(scene.vp)*vec4(in_uv*2.0-1.0,d,1.0);
    vec3 p = world.xyz/max(world.w,1e-7);
    vec3 delta = p-scene.camera.xyz;
    float dist = max(length(delta),0.0001);
    vec3 ray = delta/dist;
    float z = min(60000.0,1.0/max(world.w,0.00001));
    vec3 col = ocean(raw.rgb,ray,dist,raw.a);
    bool water_pixel = pc.water.z > 0.5 && raw.a < 0.998 && raw.a > 0.001 && abs(ray.y)>0.0001;
    float surface_distance = water_pixel ? (pc.water.y-scene.camera.y)/ray.y : -1.0;
    float fog_length = surface_distance>0.0 ? min(dist,surface_distance) : dist;
    vec3 lo=raw.rgb, hi=raw.rgb;
    float blur = clamp(abs(pc.lens.x-z)/max(z,0.1)*pc.lens.y,0.0,1.0);
    vec3 blur_sum = col;
    float count=1.0;
    // 邻域颜色限制历史拖影，景深采样拒绝明显更近的前景。
    for (int i=0;i<8;++i) {
        float a = float(i)*0.785398;
        vec2 dir = vec2(cos(a),sin(a))*pixel;
        vec3 other = texture(u_hdr,in_uv+dir).rgb;
        lo = min(lo,other); hi=max(hi,other);
        if (blur>0.08) {
            vec2 uv = in_uv + dir*(1.0+blur*2.5);
            if (textureLod(u_depth,uv,0).r>=d-0.001) {
                blur_sum += textureLod(u_hdr,uv,0).rgb;
                count += 1.0;
            }
        }
    }
    col = mix(col,blur_sum/count,blur*0.8);
    if (d<0.999999 || surface_distance>0.0) {
        if (pc.light.w>0.5 && !water_pixel) col *= pow(clamp(texture(u_ssao,in_uv).r,0.08,1.0),max(pc.effects.x,0.2));
        if (!water_pixel) col *= contact(p,z);
        if (pc.effects.y>0.0) {
            float integrated = 0.0, optical = 0.0;
            float len = min(fog_length,220.0);
            for (int i=0;i<8;++i) {
                float t = (float(i)+0.5)*len/8.0;
                vec3 sample_pos = scene.camera.xyz + ray*t;
                float density = exp(-max(sample_pos.y-3.0,0.0)*0.05);
                integrated += density * visibility(sample_pos,t*z/dist);
                optical += density;
            }
            float trans = exp(-pc.effects.y*len*optical/8.0);
            float phase = pow(max(dot(ray,scene.sun.xyz),0.0),12.0);
            vec3 air = scene.horizon.rgb*0.62 + scene.sun_color.rgb*scene.sun.w*(0.055+0.38*phase)*integrated/8.0;
            col = mix(air,col,trans);
        }
    }
    if (pc.water.z > 0.5 && scene.camera.y < pc.water.y) {
        float under = smoothstep(0.0,0.55,pc.water.y-scene.camera.y);
        vec3 trans = exp(-vec3(0.17,0.054,0.039)*fog_length);
        vec3 scatter = vec3(0.012,0.112,0.168) * (0.7+0.3*max(0.0,ray.y));
        col = mix(col, col*trans+scatter*(1.0-trans),under);
        if (surface_distance>0.0) {
            col += vec3(0.02,0.07,0.09)*exp(-0.08*surface_distance)*under;
        }
    }
    if (pc.light.z>0.5) col += texture(u_bloom,in_uv).rgb*pc.light.y;
    vec3 current = film(col);
    float luminance = dot(current,vec3(0.2126,0.7152,0.0722));
    current = mix(vec3(luminance),current,pc.lens.z);
    current *= mix(vec3(0.985,0.995,1.012),vec3(1.015,1.004,0.990),luminance);
    if (pc.effects.w>0.5 && !water_pixel) {
        // 运动边界不能双线性混合不同实体的速度。静态像素仍由深度重建。
        vec4 mv = pc.effects.w>1.5 ? texelFetch(u_motion, ivec2(gl_FragCoord.xy), 0) : vec4(0);
        bool sky = d>=1.0;
        vec4 prior = pc.previous * (sky ? vec4(delta,0) : vec4(p,1));
        vec2 st = mv.w>0.5 ? in_uv-mv.xy : prior.xy/max(prior.w,0.0001)*0.5+0.5;
        float expected = mv.w>0.5 ? mv.z : (sky ? z : prior.w);
        vec2 margin = pixel*0.5;
        if (mv.w>=0.0 && (mv.w>0.5 || prior.w>0.0) && all(greaterThanEqual(st,margin)) && all(lessThanEqual(st,1.0-margin))) {
            vec4 history = textureLod(u_history,st,0);
            float err = abs(expected-history.a);
            float tolerance = max(0.025,expected*0.015);
            if (err<tolerance) {
                vec3 old = clamp(history.rgb,current+film(lo)-film(raw.rgb)-0.025,
                                            current+film(hi)-film(raw.rgb)+0.025);
                float speed = length((in_uv-st)/pixel);
                float weight = mix(0.83,0.42,smoothstep(1.0,18.0,speed));
                weight *= (1.0-smoothstep(0.25,1.0,err/tolerance))*exp(-4.0*length(old-current));
                // 风吹草木等没有独立运动矢量，历史颜色偏离当前邻域时降低其权重。
                weight *= 1.0 - 0.75*smoothstep(0.03,0.18,length(history.rgb-old));
                current = mix(current,old,weight);
            }
        }
    }
    out_frag_color = vec4(clamp(current,0.0,1.0),pc.lens.w>0.5 ? z : 1.0);
}
