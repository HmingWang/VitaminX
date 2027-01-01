#version 450

struct PointLight {
    vec4 position_range;
    vec4 color_intensity;
};

// Set 0 Binding 0：每帧 PBR 场景 Uniform 缓冲（592B）
layout(set = 0, binding = 0) uniform SceneUBO {
    mat4 view_proj;
    mat4 view;
    mat4 light_view_proj[3];
    vec4 cascade_splits;          // x=s0, y=s1, z=s2, w=debug_csm
    vec4 dir_light_dir_intensity;
    vec4 dir_light_color_ambient;
    vec4 camera_pos_light_count;
    vec4 shadow_params;           // x=bias, y=1/atlas_w, z=shadows_active, w=1/atlas_h
    vec4 env_params;              // x=hdr_output, y=env_intensity, z=exposure, w=use_ibl_maps
    vec4 sky_zenith;
    vec4 sky_horizon;
    vec4 sky_ground;
    PointLight point_lights[4];
} u_scene;

// 每绘制调用 PBR 推送常量（112B）
layout(push_constant) uniform DrawPC {
    mat4 model;
    vec4 base_color;
    vec4 pbr_params;   // x=metallic, y=roughness, z=ao, w=emissive
    vec4 extra_params; // x=normal_scale
} pc;

layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec4 in_color;
layout(location = 3) in vec2 in_uv;
layout(location = 4) in vec4 in_tangent;

layout(location = 0) out vec3 out_world_pos;
layout(location = 1) out vec3 out_world_normal;
layout(location = 2) out vec4 out_color;
layout(location = 3) out vec2 out_uv;
layout(location = 4) out vec4 out_light_clip_pos;
layout(location = 5) out vec4 out_pbr_params;
layout(location = 6) out vec4 out_extra_params;
layout(location = 7) out vec4 out_world_tangent;

invariant gl_Position;

void main() {
    out_world_tangent = vec4(0.0);
    vec4 world_pos = pc.model * vec4(in_pos, 1.0);
    vec3 normal = in_normal;
    vec4 tint = in_color;
    if (pc.extra_params.w == -1.0) {
        float h = smoothstep(0.65,6.0,in_pos.y);
        float t = u_scene.sky_zenith.w;
        float gust = sin(dot(pc.model[3].xz,vec2(0.73,0.45))-t*2.1);
        world_pos.xz += vec2(1,0.36) * h * (0.093*gust + 0.025*sin(in_pos.y*4.0-t*4.3));
    }
    if (pc.extra_params.w > 0.0) {
        // 根部固定在三角面上，风以世界坐标定相，远处逐片收拢。
        // 扩大裁剪范围容纳风摆与压弯。不可见实例在展开前整丛剔除。
        vec4 root_clip = u_scene.view_proj*world_pos;
        float radius = pc.extra_params.w;
        vec3 offset = world_pos.xyz-u_scene.camera_pos_light_count.xyz;
        if (dot(offset,offset) > radius*radius || root_clip.w < -2.0 ||
            any(greaterThan(abs(root_clip.xy),vec2(root_clip.w+6.0)))) {
            gl_Position = vec4(-2,-2,0,1);
            return;
        }
        float blade = float(gl_VertexIndex / 3);
        int corner = gl_VertexIndex % 3;
        float tip = corner == 2 ? 1.0 : 0.0;
        float side = corner == 0 ? -1.0 : (corner == 1 ? 1.0 : 0.0);
        float phase = in_uv.x * 6.2831853;
        float angle = phase + blade * 2.399963;
        vec2 dir = vec2(cos(angle), sin(angle));
        float dist = length(world_pos.xyz - u_scene.camera_pos_light_count.xyz);
        float limit = pc.extra_params.w * (blade >= 5.0 ? 0.52 : (blade >= 3.0 ? 0.77 : 1.0));
        float fade = 1.0 - smoothstep(limit * 0.63, limit, dist);
        float species = fract(in_uv.x * 83.37);
        bool stone = species < 0.032;
        bool shrub = species >= 0.032 && species < 0.091;
        bool fern = species >= 0.091 && species < 0.19;
        bool flower = species >= 0.19 && species < 0.29;
        float height = in_uv.y * (1.0 - 0.045 * blade);
        if (shrub) height *= 1.94;
        if (fern) height *= 1.35;
        if (flower) height = in_uv.y*1.19;
        float time = pc.extra_params.z;
        float gust = sin(dot(world_pos.xz, vec2(0.73, 0.45)) - time * 2.1);
        float flutter = sin(phase + time * 4.8 + blade);
        vec2 base;
        vec2 bend = dir * (0.13 + 0.07 * blade) + vec2(1.0, 0.36) * (0.17 + 0.15 * gust + 0.05 * flutter);
        float width = shrub ? 2.8 : (fern ? 1.6 : 0.84);
        base = dir * (0.016*blade) + vec2(-dir.y,dir.x)*side*0.028*width;
        if (fern) {
            // 轴两侧成对排列的羽状小叶。
            vec2 axis = vec2(cos(phase),sin(phase));
            vec2 lateral = vec2(-axis.y,axis.x);
            float rank = floor(blade*0.5)/5.0;
            float hand = mod(blade,2.0)*2.0-1.0;
            base = axis*side*0.052;
            bend = axis*0.63 + lateral*(hand*(0.65-0.45*rank)) + bend*0.12;
            height = in_uv.y*(0.54+rank*0.70);
        }
        if (shrub) bend *= 0.68;
        // 使用受控角色脚底与草根的实际三维距离，角色离开后平滑回弹。
        vec3 delta = world_pos.xyz - pc.base_color.xyz;
        float pressure = (1.0-smoothstep(0.12,0.78,length(delta))) * pc.base_color.w;
        vec2 away = delta.xz/max(0.09,length(delta.xz));
        bend += pressure*away*0.85;
        height *= 1.0-0.64*pressure;
        if (flower && blade >= 5.0) {
            float a = (blade-5.0)*0.897598 + phase;
            vec2 radial = vec2(cos(a),sin(a));
            vec2 sway = vec2(1.0,0.36)*(0.17+0.15*gust+0.05*sin(phase+time*4.8));
            world_pos.xz += (height*(sway+pressure*away*0.85) + (1.0-tip)*radial*0.065
                            + side*vec2(-radial.y,radial.x)*0.024)*fade;
            world_pos.y += (height-0.025 + (1.0-tip)*0.022)*fade;
            tint.rgb = mix(in_uv.x > 0.5 ? vec3(0.57,0.29,0.93) : vec3(1.0,0.92,0.63),vec3(1,0.51,0.04),tip);
        } else if (stone) {
            float radius = 0.13 + 0.24*in_uv.x;
            float a = 1.256637*(mod(blade,5.0)+(corner==1 ? 1.0:0.0))+phase;
            vec2 radial = vec2(cos(a),sin(a));
            float scale = blade<5.0 ? 1.0-smoothstep(0.42,0.60,dist/pc.extra_params.w) : 0.0;
            world_pos.xz += radial*vec2(1,0.76)*radius*(1.0-tip)*scale;
            world_pos.y += radius*mix(-0.32,0.72,tip)*scale;
            normal = normalize(vec3(radial.x,1.0,radial.y));
            tint.rgb = vec3(0.29,0.265,0.23)*(0.48+0.52*tip);
        } else {
        if (flower && blade == 0.0) bend -= dir*0.13;
        world_pos.xz += (base + bend * height * tip) * fade;
        world_pos.y += (height * tip - dot(base, in_normal.xz) / max(in_normal.y, 0.5) - 0.025) * fade;
        normal = normalize(in_normal + vec3(dir.x, 0.0, dir.y) * 0.42);
        tint.rgb *= mix(vec3(0.43, 0.51, 0.38), vec3(1.42, 1.23, 0.86), tip);
        if (shrub) tint.rgb *= vec3(0.36,0.62,0.64);
        if (fern) tint.rgb *= vec3(0.48,0.94,0.53);
        }
    }
    mat3 model3 = mat3(pc.model);
    gl_Position = u_scene.view_proj * world_pos;
    out_world_pos = world_pos.xyz;
    out_world_normal = normalize(model3 * normal);
    if (pc.extra_params.w <= 0.0 && abs(in_tangent.w) > 0.5 && dot(in_tangent.xyz, in_tangent.xyz) > 1e-6) {
        float det_sign = determinant(model3) < 0.0 ? -1.0 : 1.0;
        out_world_tangent = vec4(normalize(model3 * in_tangent.xyz), in_tangent.w * det_sign);
    }
    out_color = pc.extra_params.w > 0.0 ? tint : tint * pc.base_color;
    out_uv = in_uv;
    out_light_clip_pos = u_scene.light_view_proj[0] * world_pos;
    out_pbr_params = pc.pbr_params;
    out_extra_params = pc.extra_params;
}
