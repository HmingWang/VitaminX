import std;
import vx.core;
import vx.math;
import vx.io;
import vx.rhi;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

std::vector<byte> build_synthetic_multipart_glb(std::span<const byte> embedded_image, std::string_view mime = "image/png") {
    // 构造一个共享 6 顶点缓冲（前 3 顶点给 part0，中间 1 个未使用离群顶点，后 3 顶点给 part1）
    io::ByteWriter bin{io::Endian::Little};
    const std::array<math::Vec3, 7> positions = {
        math::Vec3{0.0f, 0.0f, 0.0f},
        math::Vec3{1.0f, 0.0f, 0.0f},
        math::Vec3{0.0f, 1.0f, 0.0f},
        math::Vec3{999.0f, 999.0f, 999.0f}, // 未被任何索引引用的离群顶点，必须被压缩剔除
        math::Vec3{0.0f, 0.0f, 0.0f},
        math::Vec3{1.0f, 0.0f, 0.0f},
        math::Vec3{0.0f, 1.0f, 0.0f},
    };
    const usize pos_offset = bin.size();
    for (const auto& p : positions) {
        bin.write_f32(p.x);
        bin.write_f32(p.y);
        bin.write_f32(p.z);
    }
    const usize pos_len = bin.size() - pos_offset;

    const usize idx0_offset = bin.size();
    bin.write_u16(0);
    bin.write_u16(1);
    bin.write_u16(2);
    const usize idx0_len = bin.size() - idx0_offset;

    const usize idx1_offset = bin.size();
    bin.write_u16(4);
    bin.write_u16(5);
    bin.write_u16(6);
    const usize idx1_len = bin.size() - idx1_offset;

    while ((bin.size() & 3u) != 0u) {
        bin.write_u8(0);
    }
    const usize image_offset = bin.size();
    bin.write_bytes(embedded_image);
    const usize image_len = embedded_image.size();
    while ((bin.size() & 3u) != 0u) {
        bin.write_u8(0);
    }
    const auto bin_bytes = bin.take();

    const std::string json = std::format(R"({{
        "asset": {{"version": "2.0"}},
        "scene": 0,
        "scenes": [{{"nodes": [0]}}],
        "nodes": [
            {{"name": "Root", "children": [1, 2]}},
            {{"name": "PartA", "mesh": 0}},
            {{"name": "PartB", "mesh": 1, "translation": [2.0, 0.0, 0.0]}}
        ],
        "buffers": [{{"byteLength": {}}}],
        "bufferViews": [
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}}
        ],
        "accessors": [
            {{"bufferView": 0, "componentType": 5126, "count": 7, "type": "VEC3"}},
            {{"bufferView": 1, "componentType": 5123, "count": 3, "type": "SCALAR"}},
            {{"bufferView": 2, "componentType": 5123, "count": 3, "type": "SCALAR"}}
        ],
        "images": [{{"bufferView": 3, "mimeType": "{}"}}],
        "textures": [{{"source": 0}}],
        "materials": [
            {{"name": "MatA", "doubleSided": true, "alphaMode": "BLEND", "pbrMetallicRoughness": {{"baseColorTexture": {{"index": 0}}, "metallicFactor": 0.2, "roughnessFactor": 0.5}}}}
        ],
        "meshes": [
            {{"primitives": [{{"attributes": {{"POSITION": 0}}, "indices": 1, "material": 0}}]}},
            {{"primitives": [{{"attributes": {{"POSITION": 0}}, "indices": 2, "material": 0}}]}}
        ],
        "animations": [{{"name": "IgnoredHugeAnim", "channels": []}}]
    }})",
        bin_bytes.size(),
        pos_offset, pos_len,
        idx0_offset, idx0_len,
        idx1_offset, idx1_len,
        image_offset, image_len, mime);

    std::string padded_json = json;
    while ((padded_json.size() & 3u) != 0u) {
        padded_json.push_back(' ');
    }

    const u32 total_len = static_cast<u32>(12u + 8u + padded_json.size() + 8u + bin_bytes.size());
    io::ByteWriter glb{io::Endian::Little};
    glb.write_u32(0x46546C67u); // "glTF"
    glb.write_u32(2u);
    glb.write_u32(total_len);
    glb.write_u32(static_cast<u32>(padded_json.size()));
    glb.write_u32(0x4E4F534Au); // "JSON"
    glb.write_bytes(std::as_bytes(std::span{padded_json}));
    glb.write_u32(static_cast<u32>(bin_bytes.size()));
    glb.write_u32(0x004E4942u); // "BIN\0"
    glb.write_bytes(bin_bytes);
    return glb.take();
}

const test::TestRegistrar kEmbeddedJpeg{"tools", "gltf_embedded_jpeg_rgba", [] {
    // 3×2 纯红色系 JPEG，验证通道顺序和补齐的不透明度。
    constexpr u8 jpeg[] = {
        255, 216, 255, 224, 0, 16, 74, 70, 73, 70, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0,
        255, 219, 0, 67, 0, 8, 6, 6, 7, 6, 5, 8, 7, 7, 7, 9, 9, 8, 10, 12,
        20, 13, 12, 11, 11, 12, 25, 18, 19, 15, 20, 29, 26, 31, 30, 29, 26, 28, 28, 32,
        36, 46, 39, 32, 34, 44, 35, 28, 28, 40, 55, 41, 44, 48, 49, 52, 52, 52, 31, 39,
        57, 61, 56, 50, 60, 46, 51, 52, 50, 255, 219, 0, 67, 1, 9, 9, 9, 12, 11, 12,
        24, 13, 13, 24, 50, 33, 28, 33, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50,
        50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50,
        50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 50, 255, 192,
        0, 17, 8, 0, 2, 0, 3, 3, 1, 34, 0, 2, 17, 1, 3, 17, 1, 255, 196, 0,
        21, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6,
        255, 196, 0, 20, 16, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 255, 196, 0, 21, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 6, 7, 255, 196, 0, 20, 17, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 255, 218, 0, 12, 3, 1, 0, 2, 17, 3, 17, 0, 63,
        0, 150, 0, 101, 87, 127, 255, 217,
    };
    const auto bytes = std::as_bytes(std::span{jpeg});
    io::VirtualFileSystem vfs;
    test::expect_ok(vfs.mount("/assets", std::make_shared<io::MemoryMount>()));
    const auto glb = build_synthetic_multipart_glb(bytes, "image/jpeg");
    test::expect_ok(vfs.write_bytes("/assets/jpeg.glb", glb));
    const auto scene = load_gltf_scene(vfs, "/assets/jpeg.glb");
    test::require_true(scene && scene->images.size() == 1 && scene->images[0].is_valid());
    const auto& image = scene->images[0];
    test::expect_eq(image.width, 3u);
    test::expect_eq(image.height, 2u);
    test::expect_true(image.rgba8[0] > 210 && image.rgba8[1] < 45 && image.rgba8[2] < 25);
    test::expect_eq(image.rgba8[3], u8{255});
    test::expect_ok(decode_image_auto(bytes, "image/png"));
    test::expect_ok(decode_image_auto(bytes));
    test::expect_true(!decode_image_auto(bytes.first(12), "broken.JPG"));
    constexpr std::string_view unsupported = "RIFF....WEBPVP8 ....";
    const auto unknown = decode_image_auto(std::as_bytes(std::span{unsupported}), "image/webp");
    test::require_true(!unknown);
    test::expect_true(unknown.error().format().find("TGA") == std::string::npos);
}};

const test::TestRegistrar kSyntheticMultipartGlb{"tools", "gltf_scene_multipart_compaction_and_textures", [] {
    const auto img = make_checkerboard_image(8, 8, 2, {1.0f, 0.2f, 0.2f, 1.0f}, {0.2f, 0.8f, 0.2f, 1.0f});
    auto png_res = encode_png(img);
    test::expect_ok(png_res);
    auto glb = build_synthetic_multipart_glb(*png_res);

    io::VirtualFileSystem vfs;
    auto mem = std::make_shared<io::MemoryMount>();
    test::expect_ok(vfs.mount("/assets", mem));
    test::expect_ok(vfs.write_bytes("/assets/multi.glb", glb));

    auto sd_res = load_gltf_scene(vfs, "/assets/multi.glb");
    test::expect_ok(sd_res);
    const auto& sd = *sd_res;
    test::expect_eq(sd.submeshes.size(), usize{2});
    test::expect_eq(sd.materials.size(), usize{1});
    test::expect_eq(sd.images.size(), usize{1});
    test::expect_true(sd.images[0].is_valid());
    test::expect_eq(sd.images[0].width, u32{8});
    // 离群顶点 (999, 999, 999) 必须被压缩剔除，每个子网格仅 3 顶点
    test::expect_eq(sd.submeshes[0].mesh.vertices.size(), usize{3});
    test::expect_eq(sd.submeshes[1].mesh.vertices.size(), usize{3});
    // PartB 节点 translation=(2,0,0) 必须已烘焙进包围盒
    test::expect_near(sd.submeshes[1].mesh.bounds.min.x, 2.0f, 1e-4f);
    test::expect_true(sd.bounds.max.x < 10.0f);

    // 上传至 Null 设备并校验 Scene JSON 往返自动恢复子网格与内嵌贴图
    auto dev = rhi::create_null_device("gltf_test_null");
    AssetManager assets{*dev, vfs};
    auto loaded = assets.load_gltf_scene("/assets/multi.glb");
    test::expect_ok(loaded);
    test::expect_eq(loaded->parts.size(), usize{2});
    test::expect_eq(loaded->total_vertices, u32{6});
    test::expect_eq(loaded->total_triangles, u32{2});
    test::expect_eq(loaded->texture_count, usize{1});
    test::expect_true(loaded->parts[0].albedo_texture.is_valid());

    Scene sc;
    const auto e0 = sc.spawn("PartA").entity();
    sc.world().emplace<MeshRendererComponent>(e0, MeshRendererComponent{
        .mesh = loaded->parts[0].mesh,
        .texture = loaded->parts[0].albedo_texture,
        .mesh_asset = loaded->parts[0].mesh_key,
        .texture_asset = loaded->parts[0].albedo_key,
    });
    const auto saved_json = sc.to_json();

    AssetManager fresh_assets{*dev, vfs};
    Scene restored;
    test::expect_ok(restored.from_json(saved_json, &fresh_assets));
    const auto r0 = restored.find_by_name("PartA");
    test::expect_true(r0.is_valid());
    const auto* mr = restored.world().try_get<MeshRendererComponent>(r0);
    test::require_true(mr != nullptr && mr->mesh.is_valid() && mr->texture.is_valid());
    const auto* gpu = fresh_assets.get_mesh(mr->mesh);
    test::expect_true(gpu && gpu->double_sided && gpu->alpha_blend);
}};

const test::TestRegistrar kBlackColors{"tools", "gltf_placeholder_vertex_colors", [] {
    GltfSceneData data;
    data.images.assign(2, make_solid_image(1, 1, math::Color::white()));
    data.materials.resize(2);
    data.submeshes.resize(2);
    for (usize i = 0; i < 2; ++i) {
        auto& sub = data.submeshes[i];
        sub.material_index = static_cast<i32>(i);
        sub.mesh = make_quad(1, 1, {0, 0, 0, 0.75f});
        data.materials[i].base_color_image = 0;
    }
    test::expect_true(!data.repair_placeholder_colors());
    data.materials[1].base_color_image = 1;
    data.materials[1].alpha_mode = "BLEND";
    data.materials[1].base_color_factor = {0, 0, 0, 0.5f};
    auto& v = data.submeshes[0].mesh.vertices[0];
    v.color.r = 0.1f;
    test::expect_true(!data.repair_placeholder_colors());
    v.color.r = 0;
    test::expect_true(data.repair_placeholder_colors());
    test::expect_true(v.color.g == 1 && v.color.a == 0.75f);
    const auto& tint = data.materials[1].base_color_factor;
    test::expect_true(tint.r == 1 && tint.a == 0.5f);
    test::expect_true(!data.repair_placeholder_colors());
}};

const test::TestRegistrar kLargeRig{"tools","character_large_rig_spring",[] {
    auto anim = std::make_unique<AnimatorComponent>();
    auto rig = std::make_shared<SkeletonAsset>();
    rig->skeleton.joints.resize(705);
    auto& last = rig->skeleton.joints.back();
    last.name = "Hair_Phy";
    last.parent_index = 0;
    last.rest_local.position = {0,1,0};
    AnimationClip clip{};
    clip.name = "Run";
    AnimationChannel track{};
    track.pos_times = {0,1};
    track.positions = {{0,0,0},{1,0,0}};
    clip.channels.push_back(track);
    rig->clips.push_back(clip);
    anim->asset = rig;
    advance_animator(*anim,0.01f);
    test::expect_eq(anim->springs.size(),usize{1});
    advance_animator(*anim,0.02f);
    const auto pose = anim->find_bone_pose("Hair_Phy");
    test::expect_true(pose.has_value());
    test::expect_true((*pose)[3].x>0 && (*pose)[3].x<0.03f);
    test::expect_eq((*pose)[3].y,1.0f);
    test::expect_eq(anim->bone_palette[704][3].x,(*pose)[3].x);
    advance_animator(*anim,0.3f);
    test::expect_true(anim->bone_palette[704][3].x>0.3f);
}};

const test::TestRegistrar kRealBloodElfGlb{"tools", "gltf_scene_bloodelffemale_hd_regression", [] {
    std::filesystem::path glb_path =
        std::filesystem::path{"e:/Gits/VitaminX/editor/assets/bloodelffemale_hd.glb"};
    std::error_code ec;
    if (!std::filesystem::exists(glb_path, ec)) {
        glb_path = std::filesystem::path{"e:/Gits/VitaminX/examples/editor/assets/bloodelffemale_hd.glb"};
    }
    if (!std::filesystem::exists(glb_path, ec)) {
        return; // CI/精简环境不含本地测试模型时自动跳过
    }

    io::VirtualFileSystem vfs;
    test::expect_ok(vfs.mount("/assets", std::make_shared<io::PhysicalMount>(glb_path.parent_path(), true)));

    auto sd_res = load_gltf_scene(vfs, "/assets/bloodelffemale_hd.glb");
    test::expect_ok(sd_res);
    const auto& sd = *sd_res;
    test::expect_eq(sd.submeshes.size(), usize{17});
    test::expect_eq(sd.materials.size(), usize{7});

    usize total_verts = 0;
    usize total_tris = 0;
    for (const auto& sub : sd.submeshes) {
        total_verts += sub.mesh.vertices.size();
        total_tris += sub.mesh.indices.size() / 3u;
    }
    test::expect_eq(total_verts, usize{4830});
    test::expect_eq(total_tris, usize{7669});
    test::expect_true(sd.bounds.min.y > -0.05f && sd.bounds.max.y < 2.10f);

    // 验证实际被引用的 4 张内嵌 PNG 贴图均解码成功
    test::expect_true(sd.images[0].is_valid() && sd.images[0].width == 2048u && sd.images[0].height == 1024u);
    test::expect_true(sd.images[1].is_valid() && sd.images[1].width == 512u && sd.images[1].height == 256u);
    test::expect_true(sd.images[2].is_valid() && sd.images[2].width == 256u && sd.images[2].height == 128u);
    test::expect_true(sd.images[6].is_valid() && sd.images[6].width == 128u && sd.images[6].height == 128u);

    auto dev = rhi::create_null_device("bloodelf_test_null");
    AssetManager assets{*dev, vfs};
    auto loaded = assets.load_gltf_scene("/assets/bloodelffemale_hd.glb");
    test::expect_ok(loaded);
    test::expect_eq(loaded->parts.size(), usize{17});
    test::expect_eq(loaded->texture_count, usize{4});
    test::expect_eq(loaded->total_vertices, u32{4830});
    test::expect_eq(loaded->total_triangles, u32{7669});

    // 验证 Phase 26：完整 245 骨骼 + 398 动画 + 中间 Pivot pre_transform 绑定姿态恒等性
    test::expect_true(has_gltf_skin(vfs, "/assets/bloodelffemale_hd.glb"));
    auto sk_res = load_gltf_skinned_asset(vfs, "/assets/bloodelffemale_hd.glb");
    test::expect_ok(sk_res);
    auto sk = std::move(*sk_res);
    test::expect_eq(sk.skeleton.joints.size(), usize{245});
    test::expect_eq(sk.clips.size(), usize{397}); // GLB 含 398 条记录，其中 FacePose(377) 为 0 通道空动作被自动过滤
    test::expect_eq(sk.vertices.size(), usize{4830});
    test::expect_eq(sk.indices.size() / 3u, usize{7669});
    test::expect_eq(sk.submeshes.size(), usize{4});
    test::expect_true(sk.clips[sk.default_clip_index].name.starts_with("Stand"));
    test::expect_near(estimate_model_yaw_offset_deg(sk), -90.0, 1e-3);

    // 静息绑定姿态下，全部 245 根骨骼的 global * inverse_bind_matrix 必须近似单位矩阵
    std::array<math::Mat4, kMaxSkinJoints> bind_pal{};
    AnimationClip empty_clip{};
    empty_clip.duration = 1.0f;
    evaluate_animation(sk.skeleton, empty_clip, 0.0f, bind_pal);
    f32 max_err = 0.0f;
    for (usize ji = 0; ji < sk.skeleton.joints.size(); ++ji) {
        const auto& m = bind_pal[ji];
        for (usize col = 0; col < 4; ++col) {
            for (usize row = 0; row < 4; ++row) {
                const f32 expected = (col == row) ? 1.0f : 0.0f;
                max_err = std::max(max_err, std::abs(m.cols[col][row] - expected));
            }
        }
    }
    test::expect_true(max_err < 1e-2f);

    // 推进 Stand 动画 0.5 秒后骨骼应发生有效运动且无 NaN
    AnimatorComponent anim{};
    anim.asset = std::make_shared<SkeletonAsset>(std::move(sk));
    anim.clip_index = anim.asset->default_clip_index;
    anim.playing = true;
    anim.looping = true;
    advance_animator(anim, 0.0f);
    const auto p0 = anim.bone_palette;
    advance_animator(anim, 0.5f);
    bool moved = false;
    bool finite_all = true;
    for (usize ji = 0; ji < anim.asset->skeleton.joints.size(); ++ji) {
        for (usize col = 0; col < 4; ++col) {
            for (usize row = 0; row < 4; ++row) {
                const f32 v = anim.bone_palette[ji].cols[col][row];
                if (!std::isfinite(v)) finite_all = false;
                if (std::abs(v - p0[ji].cols[col][row]) > 1e-4f) moved = true;
            }
        }
    }
    test::expect_true(finite_all && moved);

    // 验证上传至 GPU（含材质子网格贴图）
    auto gpu_sk = create_gpu_skinned_mesh(*dev, *anim.asset, &assets, "/assets/bloodelffemale_hd.glb");
    test::expect_ok(gpu_sk);
    test::expect_eq(gpu_sk->submeshes.size(), usize{4});
    test::expect_true(gpu_sk->submeshes[0].albedo_texture.is_valid());
    destroy_gpu_skinned_mesh(*dev, *gpu_sk);
}};

std::vector<byte> build_synthetic_skinned_glb() {
    // 2 根骨骼（中间夹一个非骨骼 Pivot 节点 y=+1.0），故意将 joints 顺序倒排 [child, root] 测试记忆化求值
    io::ByteWriter bin{io::Endian::Little};
    const std::array<math::Vec3, 3> pos = {
        math::Vec3{0.0f, 0.0f, 0.0f},
        math::Vec3{1.0f, 0.0f, 0.0f},
        math::Vec3{0.0f, 1.0f, 0.0f},
    };
    const usize pos_off = bin.size();
    for (const auto& p : pos) {
        bin.write_f32(p.x);
        bin.write_f32(p.y);
        bin.write_f32(p.z);
    }
    const usize pos_len = bin.size() - pos_off;

    const usize jnt_off = bin.size();
    for (int i = 0; i < 3; ++i) {
        bin.write_u8(0); bin.write_u8(1); bin.write_u8(0); bin.write_u8(0);
    }
    const usize jnt_len = bin.size() - jnt_off;

    const usize wgt_off = bin.size();
    for (int i = 0; i < 3; ++i) {
        bin.write_u8(200); bin.write_u8(55); bin.write_u8(0); bin.write_u8(0);
    }
    const usize wgt_len = bin.size() - wgt_off;

    const usize idx_off = bin.size();
    bin.write_u16(0); bin.write_u16(1); bin.write_u16(2);
    const usize idx_len = bin.size() - idx_off;

    while ((bin.size() & 3u) != 0u) bin.write_u8(0);
    const usize ibm_off = bin.size();
    // joint 0 = node 2 (Child): world pos = (0, 2.5, 0) -> IBM = T(0, -2.5, 0)
    // joint 1 = node 0 (Root): world pos = (0, 0, 0) -> IBM = I
    const math::Mat4 ibm0 = math::Mat4::translation({0.0f, -2.5f, 0.0f});
    const math::Mat4 ibm1 = math::Mat4::identity();
    for (const auto& m : {ibm0, ibm1}) {
        for (usize c = 0; c < 4; ++c) {
            for (usize r = 0; r < 4; ++r) {
                bin.write_f32(m.cols[c][r]);
            }
        }
    }
    const usize ibm_len = bin.size() - ibm_off;

    const usize t_off = bin.size();
    bin.write_f32(0.0f);
    bin.write_f32(1.0f);
    const usize t_len = bin.size() - t_off;

    const usize tr_off = bin.size();
    bin.write_f32(0.0f); bin.write_f32(1.5f); bin.write_f32(0.0f);
    bin.write_f32(3.0f); bin.write_f32(1.5f); bin.write_f32(0.0f);
    const usize tr_len = bin.size() - tr_off;

    const auto bin_bytes = bin.take();
    std::string json = std::format(R"({{
        "asset": {{"version": "2.0"}},
        "scene": 0,
        "scenes": [{{"nodes": [0, 3]}}],
        "nodes": [
            {{"name": "RootJoint", "children": [1]}},
            {{"name": "PivotOffset", "translation": [0.0, 1.0, 0.0], "children": [2]}},
            {{"name": "ChildJoint", "translation": [0.0, 1.5, 0.0]}},
            {{"name": "SkinnedMeshNode", "mesh": 0, "skin": 0}}
        ],
        "skins": [{{"joints": [2, 0], "inverseBindMatrices": 4}}],
        "buffers": [{{"byteLength": {}}}],
        "bufferViews": [
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}}
        ],
        "accessors": [
            {{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}},
            {{"bufferView": 1, "componentType": 5121, "count": 3, "type": "VEC4"}},
            {{"bufferView": 2, "componentType": 5121, "count": 3, "type": "VEC4", "normalized": true}},
            {{"bufferView": 3, "componentType": 5123, "count": 3, "type": "SCALAR"}},
            {{"bufferView": 4, "componentType": 5126, "count": 2, "type": "MAT4"}},
            {{"bufferView": 5, "componentType": 5126, "count": 2, "type": "SCALAR"}},
            {{"bufferView": 6, "componentType": 5126, "count": 2, "type": "VEC3"}}
        ],
        "meshes": [
            {{"primitives": [{{"attributes": {{"POSITION": 0, "JOINTS_0": 1, "WEIGHTS_0": 2}}, "indices": 3}}]}}
        ],
        "animations": [
            {{
                "name": "IdleSlide",
                "samplers": [{{"input": 5, "output": 6, "interpolation": "LINEAR"}}],
                "channels": [{{"sampler": 0, "target": {{"node": 2, "path": "translation"}}}}]
            }}
        ]
    }})",
        bin_bytes.size(),
        pos_off, pos_len,
        jnt_off, jnt_len,
        wgt_off, wgt_len,
        idx_off, idx_len,
        ibm_off, ibm_len,
        t_off, t_len,
        tr_off, tr_len);
    while ((json.size() & 3u) != 0u) json.push_back(' ');

    const u32 total = static_cast<u32>(12u + 8u + json.size() + 8u + bin_bytes.size());
    io::ByteWriter glb{io::Endian::Little};
    glb.write_u32(0x46546C67u);
    glb.write_u32(2u);
    glb.write_u32(total);
    glb.write_u32(static_cast<u32>(json.size()));
    glb.write_u32(0x4E4F534Au);
    glb.write_bytes(std::as_bytes(std::span{json}));
    glb.write_u32(static_cast<u32>(bin_bytes.size()));
    glb.write_u32(0x004E4942u);
    glb.write_bytes(bin_bytes);
    return glb.take();
}

const test::TestRegistrar kSyntheticSkinnedGlb{"tools", "gltf_skinned_pivot_and_animation_playback", [] {
    io::VirtualFileSystem vfs;
    auto mem = std::make_shared<io::MemoryMount>();
    test::expect_ok(vfs.mount("/assets", mem));
    test::expect_ok(vfs.write_bytes("/assets/rig.glb", build_synthetic_skinned_glb()));

    test::expect_true(has_gltf_skin(vfs, "/assets/rig.glb"));
    auto sk_res = load_gltf_skinned_asset(vfs, "/assets/rig.glb");
    test::expect_ok(sk_res);
    const auto& sk = *sk_res;
    test::expect_eq(sk.skeleton.joints.size(), usize{2});
    test::expect_eq(sk.skeleton.joints[0].parent_index, 1); // Child -> Root（倒排拓扑）
    test::expect_eq(sk.clips.size(), usize{1});
    test::expect_eq(sk.default_clip_index, usize{0});

    // t=0.0s 绑定姿态应接近单位矩阵；t=0.5s 应沿 +X 平移 1.5
    std::array<math::Mat4, kMaxSkinJoints> pal0{}, pal_mid{};
    evaluate_animation(sk.skeleton, sk.clips[0], 0.0f, pal0);
    test::expect_near(pal0[0].cols[3].x, 0.0f, 1e-4f);
    test::expect_near(pal0[0].cols[3].y, 0.0f, 1e-4f);
    evaluate_animation(sk.skeleton, sk.clips[0], 0.5f, pal_mid);
    test::expect_near(pal_mid[0].cols[3].x, 1.5f, 1e-3f);
    test::expect_near(pal_mid[0].cols[3].y, 0.0f, 1e-3f);
}};

} // namespace
