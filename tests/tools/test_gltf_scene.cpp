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

const test::TestRegistrar kMipFilter{
    "tools", "texture_mips_and_normal_filter", [] {
        std::array<u8, 8> pair{0, 0, 0, 255, 255, 255, 255, 255};
        auto pixels = build_mip_chain(2, 1, std::as_bytes(std::span{pair}), MipKind::Color);
        test::require_true(pixels.size() == 12);
        test::expect_near(static_cast<u8>(pixels[8]), 188, 1);
        pair = {255, 128, 128, 255, 128, 255, 128, 255};
        pixels = build_mip_chain(2, 1, std::as_bytes(std::span{pair}), MipKind::Normal);
        test::expect_near(static_cast<u8>(pixels[8]), 218, 1);
        test::expect_near(static_cast<u8>(pixels[9]), 218, 1);
        pair = {255, 0, 0, 255, 0, 255, 0, 0};
        pixels = build_mip_chain(2, 1, std::as_bytes(std::span{pair}), MipKind::Coverage);
        test::expect_true(pixels[8] == byte{255} && pixels[9] == byte{0} && pixels[11] == byte{128});
        // 半幅发片，每个 2×2 区块含三个实心像素，缩小后仍应保留实心区域。
        auto hair = make_solid_image(8, 8, math::Color::white());
        for (usize y = 0; y < 8; ++y)
            for (usize x = 0; x < 8; ++x)
                if (x >= 4 || ((x % 2) == 0 && (y % 2) == 0))
                    hair.rgba8[(y * 8 + x) * 4 + 3] = 0;
        const auto covered = build_mip_chain(8, 8, hair.as_bytes(), MipKind::Coverage);
        test::require_true(covered.size() == 340);
        test::expect_true(static_cast<u8>(covered[259]) >= 230 && covered[271] == byte{0});
        auto image = make_solid_image(7, 3, math::Color::white());
        pixels = build_mip_chain(7, 3, image.as_bytes(), MipKind::Color);
        test::expect_eq(pixels.size(), usize{100});
        test::expect_true(build_mip_chain(8, 3, image.as_bytes(), MipKind::Color).empty());
        test::expect_eq(rhi::texture_upload_bytes(7, 3, 4, 4), usize{0});
        auto dev = rhi::create_null_device("mips");
        auto tex = dev->create_texture({.width = 7, .height = 3, .mip_levels = 3});
        test::require_true(tex.has_value());
        test::expect_err(dev->write_texture(*tex, image.as_bytes()), ErrorCode::InvalidArgument);
        test::expect_ok(dev->write_texture(*tex, pixels));
        dev->destroy_texture(*tex);
    }};

const test::TestRegistrar kModelCache{
    "tools", "model_cache_roundtrip_and_invalidation", [] {
        auto dev = rhi::create_null_device("cache");
        io::VirtualFileSystem vfs;
        test::expect_ok(vfs.mount("/test", std::make_shared<io::MemoryMount>()));
        constexpr auto path = "/test/hero.glb";
        auto write = [&](u32 side) {
            auto png = encode_png(make_solid_image(side, side, math::Color::white()));
            test::require_true(png.has_value());
            test::expect_ok(vfs.write_bytes(path, build_synthetic_multipart_glb(*png)));
        };
        auto load = [&](bool expected_hit, u32 side) {
            AssetManager assets{*dev, vfs};
            assets.set_model_cache_dir("/test/cache");
            auto model = assets.load_gltf_scene(path);
            test::require_true(model && model->cache_bytes && model->parts.size() == 2);
            test::expect_eq(model->disk_hit, expected_hit);
            test::expect_true(!model->memory_hit && model->mesh_bytes == 6 * sizeof(Vertex3D) + 6 * sizeof(u32));
            const auto *tex = assets.get_texture(model->parts[0].albedo_texture);
            test::require_true(tex && tex->width == side && tex->byte_size == model->texture_bytes);
            test::expect_eq(tex->mip_levels, static_cast<u32>(std::bit_width(side)));
            auto again = assets.load_gltf_scene(path);
            test::require_true(again && again->memory_hit && again->parts[0].mesh == model->parts[0].mesh);
        };
        write(8);
        load(false, 8);
        load(true, 8);
        const auto cache = std::format("/test/cache/{:016x}.vxmodel", fnv1a_64(path));
        auto blob = vfs.read_bytes(cache);
        test::require_true(blob && blob->size() > 50);
        (*blob)[48] ^= byte{1};
        test::expect_ok(vfs.write_bytes(cache, *blob));
        load(false, 8);
        write(4);
        load(false, 4);
        load(true, 4);
    }};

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

const test::TestRegistrar kLayeredAlpha{"tools", "gltf_layered_alpha_coverage", [] {
    auto dev = rhi::create_null_device("LayeredAlpha");
    io::VirtualFileSystem vfs;
    test::expect_ok(vfs.mount("/assets", std::make_shared<io::MemoryMount>()));
    AssetManager assets{*dev, vfs};
    SceneRenderer renderer;
    test::expect_ok(renderer.initialize(*dev, assets, {}));
    auto check = [&](std::string path, u8 low, u8 high, bool layered) {
        auto img = make_solid_image(8, 8, math::Color::white());
        for (usize i = 3; i < img.rgba8.size(); i += 4) img.rgba8[i] = i < 128 ? low : high;
        auto png = encode_png(img);
        test::require_true(png.has_value());
        test::expect_ok(vfs.write_bytes(path, build_synthetic_multipart_glb(*png)));
        auto loaded = assets.load_gltf_scene(path);
        test::require_true(loaded && !loaded->parts.empty());
        const auto& part = loaded->parts.front();
        const auto* mesh = assets.get_mesh(part.mesh);
        test::require_true(mesh && mesh->alpha_blend && part.albedo_texture.is_valid());
        test::expect_eq(mesh->layered_albedo == part.albedo_texture, layered);
        Scene scene;
        scene.spawn("camera").with_camera({.primary = true});
        const auto e = scene.spawn("card").with_position({0,0,-4}).entity();
        scene.world().emplace<MeshRendererComponent>(e, MeshRendererComponent{
            .mesh = part.mesh, .texture = part.albedo_texture});
        scene.update_transforms();
        auto cmd = dev->begin_frame();
        test::require_true(cmd.has_value());
        auto stats = renderer.render_scene(*dev, assets, scene, *cmd, {640, 480});
        test::expect_ok(dev->end_frame());
        test::require_true(stats.has_value());
        test::expect_eq(stats->visible_draw_calls, layered ? 2u : 1u);
    };
    check("/assets/strands.glb", 0, 255, true);
    check("/assets/glass.glb", 128, 128, false);
    check("/assets/opaque.glb", 255, 255, false);
    renderer.shutdown(*dev);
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

std::vector<byte> build_synthetic_multiskin_sparse_morph_glb() {
    auto img = make_solid_image(4, 4, {1.0f, 0.5f, 0.25f, 1.0f});
    img.rgba8[3] = 0; // 保留透明像素用于覆盖率贴图测试
    auto png_res = encode_png(img);
    test::require_true(png_res.has_value());

    io::ByteWriter bin{io::Endian::Little};
    auto align4 = [&]() {
        while ((bin.size() & 3u) != 0u) bin.write_u8(0);
    };
    auto write_vec3 = [&](math::Vec3 v) {
        bin.write_f32(v.x);
        bin.write_f32(v.y);
        bin.write_f32(v.z);
    };
    auto write_mat4 = [&](const math::Mat4& m) {
        for (usize c = 0; c < 4; ++c)
            for (usize r = 0; r < 4; ++r)
                bin.write_f32(m.cols[c][r]);
    };

    // Mesh0 (hair, skin 1, MASK 0.4, morph with u32 sparse pos + u16 sparse norm)
    const usize p0_off = bin.size();
    write_vec3({0, 1, 0});
    write_vec3({1, 1, 0});
    write_vec3({0, 2, 0});
    const usize p0_len = bin.size() - p0_off;

    const usize n0_off = bin.size();
    write_vec3({0, 0, 1});
    write_vec3({0, 0, 1});
    write_vec3({0, 0, 1});
    const usize n0_len = bin.size() - n0_off;

    const usize uv0_off = bin.size();
    for (int i = 0; i < 3; ++i) {
        bin.write_f32(0.0f);
        bin.write_f32(0.0f);
    }
    const usize uv0_len = bin.size() - uv0_off;

    const usize j0_off = bin.size();
    for (int i = 0; i < 3; ++i) {
        bin.write_u8(0); bin.write_u8(0); bin.write_u8(0); bin.write_u8(0);
    }
    const usize j0_len = bin.size() - j0_off;
    align4();

    const usize w0_off = bin.size();
    for (int i = 0; i < 3; ++i) {
        bin.write_f32(1.0f); bin.write_f32(0.0f); bin.write_f32(0.0f); bin.write_f32(0.0f);
    }
    const usize w0_len = bin.size() - w0_off;

    const usize i0_off = bin.size();
    bin.write_u16(0); bin.write_u16(1); bin.write_u16(2);
    const usize i0_len = bin.size() - i0_off;
    align4();

    // Morph0 POS sparse (u32 idx) - vertex 2 shifts +0.5 in Y
    const usize mp0_idx_off = bin.size();
    bin.write_u32(2);
    const usize mp0_idx_len = bin.size() - mp0_idx_off;
    const usize mp0_val_off = bin.size();
    write_vec3({0.0f, 1.0f, 0.0f});
    const usize mp0_val_len = bin.size() - mp0_val_off;

    // Morph0 NORM sparse (u16 idx) - vertex 2 tilts +1.0 in X
    const usize mn0_idx_off = bin.size();
    bin.write_u16(2);
    const usize mn0_idx_len = bin.size() - mn0_idx_off;
    align4();
    const usize mn0_val_off = bin.size();
    write_vec3({1.0f, 0.0f, 0.0f});
    const usize mn0_val_len = bin.size() - mn0_val_off;

    // Mesh1 (body, skin 0, OPAQUE + mrTex + normalScale=0.6, morph with u8 sparse pos)
    const usize p1_off = bin.size();
    write_vec3({0, 0, 0});
    write_vec3({0.5f, 0, 0});
    write_vec3({0, 0.5f, 0});
    const usize p1_len = bin.size() - p1_off;

    const usize mp1_idx_off = bin.size();
    bin.write_u8(1);
    const usize mp1_idx_len = bin.size() - mp1_idx_off;
    align4();
    const usize mp1_val_off = bin.size();
    write_vec3({0.25f, 0.0f, 0.0f});
    const usize mp1_val_len = bin.size() - mp1_val_off;

    // IBM for skin 0 (2 joints: hip at (0,0,0), head at (0,1,0))
    const usize ibm0_off = bin.size();
    write_mat4(math::Mat4::identity());
    write_mat4(math::Mat4::translation({0.0f, -1.0f, 0.0f}));
    const usize ibm0_len = bin.size() - ibm0_off;

    // IBM for skin 1 (1 joint: hair root at (0,1,0))
    const usize ibm1_off = bin.size();
    write_mat4(math::Mat4::translation({0.0f, -1.0f, 0.0f}));
    const usize ibm1_len = bin.size() - ibm1_off;

    // Embedded PNG
    const usize img_off = bin.size();
    bin.write_bytes(*png_res);
    const usize img_len = png_res->size();
    align4();

    const auto bin_bytes = bin.take();
    std::string json = std::format(R"({{
        "asset": {{"version": "2.0"}},
        "scene": 0,
        "scenes": [{{"nodes": [0, 3]}}],
        "nodes": [
            {{"name": "hip", "children": [1, 2]}},
            {{"name": "head", "translation": [0, 1, 0]}},
            {{"name": "BodyMesh", "mesh": 1, "skin": 0, "weights": [1.0]}},
            {{"name": "hair_root", "children": [4, 5]}},
            {{"name": "hair_bone", "translation": [0, 1, 0]}},
            {{"name": "HairMesh", "mesh": 0, "skin": 1}}
        ],
        "skins": [
            {{"name": "body_rig", "joints": [0, 1], "inverseBindMatrices": 10}},
            {{"name": "hair_rig", "joints": [4], "inverseBindMatrices": 11}}
        ],
        "buffers": [{{"byteLength": {}}}],
        "bufferViews": [
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": {}}},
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
            {{"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"}},
            {{"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC2"}},
            {{"bufferView": 3, "componentType": 5121, "count": 3, "type": "VEC4"}},
            {{"bufferView": 4, "componentType": 5126, "count": 3, "type": "VEC4"}},
            {{"bufferView": 5, "componentType": 5123, "count": 3, "type": "SCALAR"}},
            {{"componentType": 5126, "count": 3, "type": "VEC3", "sparse": {{"count": 1, "indices": {{"bufferView": 6, "componentType": 5125}}, "values": {{"bufferView": 7}}}}}},
            {{"componentType": 5126, "count": 3, "type": "VEC3", "sparse": {{"count": 1, "indices": {{"bufferView": 8, "componentType": 5123}}, "values": {{"bufferView": 9}}}}}},
            {{"bufferView": 10, "componentType": 5126, "count": 3, "type": "VEC3"}},
            {{"componentType": 5126, "count": 3, "type": "VEC3", "sparse": {{"count": 1, "indices": {{"bufferView": 11, "componentType": 5121}}, "values": {{"bufferView": 12}}}}}},
            {{"bufferView": 13, "componentType": 5126, "count": 2, "type": "MAT4"}},
            {{"bufferView": 14, "componentType": 5126, "count": 1, "type": "MAT4"}}
        ],
        "images": [{{"bufferView": 15, "mimeType": "image/png"}}],
        "textures": [{{"source": 0}}],
        "materials": [
            {{"name": "HairMat", "alphaMode": "MASK", "alphaCutoff": 0.4, "doubleSided": true, "pbrMetallicRoughness": {{"baseColorTexture": {{"index": 0}}, "metallicFactor": 0.0, "roughnessFactor": 0.5}}}},
            {{"name": "BodyMat", "normalTexture": {{"index": 0, "scale": 0.6}}, "pbrMetallicRoughness": {{"baseColorTexture": {{"index": 0}}, "metallicRoughnessTexture": {{"index": 0}}}}}}
        ],
        "meshes": [
            {{"weights": [0.5], "primitives": [{{"attributes": {{"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2, "JOINTS_0": 3, "WEIGHTS_0": 4}}, "indices": 5, "material": 0, "targets": [{{"POSITION": 6, "NORMAL": 7}}]}}]}},
            {{"primitives": [{{"attributes": {{"POSITION": 8, "NORMAL": 1, "TEXCOORD_0": 2, "JOINTS_0": 3, "WEIGHTS_0": 4}}, "indices": 5, "material": 1, "targets": [{{"POSITION": 9}}]}}]}}
        ]
    }})",
        bin_bytes.size(),
        p0_off, p0_len,
        n0_off, n0_len,
        uv0_off, uv0_len,
        j0_off, j0_len,
        w0_off, w0_len,
        i0_off, i0_len,
        mp0_idx_off, mp0_idx_len,
        mp0_val_off, mp0_val_len,
        mn0_idx_off, mn0_idx_len,
        mn0_val_off, mn0_val_len,
        p1_off, p1_len,
        mp1_idx_off, mp1_idx_len,
        mp1_val_off, mp1_val_len,
        ibm0_off, ibm0_len,
        ibm1_off, ibm1_len,
        img_off, img_len);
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

const test::TestRegistrar kMultiSkinSparseMorph{"tools", "gltf_multiskin_sparse_morph_and_mask_material", [] {
    io::VirtualFileSystem vfs;
    test::expect_ok(vfs.mount("/assets", std::make_shared<io::MemoryMount>()));
    test::expect_ok(vfs.write_bytes("/assets/ms.glb", build_synthetic_multiskin_sparse_morph_glb()));

    // 1. 验证静态场景加载 + 模型缓存往返
    auto dev = rhi::create_null_device("MultiSkinTest");
    for (int pass = 0; pass < 2; ++pass) {
        AssetManager assets{*dev, vfs};
        assets.set_model_cache_dir("/assets/cache");
        auto loaded = assets.load_gltf_scene("/assets/ms.glb");
        test::require_true(loaded.has_value() && loaded->parts.size() == 2);
        test::expect_eq(loaded->disk_hit, pass == 1);
        const auto* hair_mesh = assets.get_mesh(loaded->parts[1].mesh);
        test::require_true(hair_mesh != nullptr);
        test::expect_true(hair_mesh->alpha_mask && hair_mesh->double_sided);
        test::expect_near(hair_mesh->alpha_cutoff, 0.4f, 1e-4f);
        test::expect_near(loaded->parts[0].normal_scale, 0.6f, 1e-4f);
        test::expect_near(loaded->parts[0].metallic, 1.0f, 1e-4f);
        test::expect_near(loaded->parts[0].roughness, 1.0f, 1e-4f);
        // Body vertex 1 shifted by +0.25 in X via node.weights=[1.0] (u8 sparse)
        // Hair vertex 2 shifted by +0.5 in Y via mesh.weights=[0.5] (u32 sparse)
        test::expect_near(loaded->parts[0].mesh_key.empty() ? 0.0f : hair_mesh->bounds.max.y, 2.5f, 1e-4f);
    }

    // 2. 验证蒙皮加载 + 多骨架合并 + 附属骨架自动挂载 + GPU 上传与渲染
    auto sk_res = load_gltf_skinned_asset(vfs, "/assets/ms.glb");
    test::require_true(sk_res.has_value());
    const auto& sk = *sk_res;
    test::expect_eq(sk.skeleton.joints.size(), usize{3}); // hip, head, hair_bone
    test::expect_eq(sk.submeshes.size(), usize{2});
    test::expect_eq(sk.vertices.size(), usize{6});
    // 验证 Morph Target 位移与法线已叠加（Body v1 x=0.75, Hair v2 y=2.5, n=(+0.5,+0,+1)归一化）
    test::expect_near(sk.vertices[1].position.x, 0.75f, 1e-4f);
    test::expect_near(sk.vertices[5].position.y, 2.5f, 1e-4f);
    test::expect_true(sk.vertices[5].normal.x > 0.4f);
    // 验证附属骨架 hair_bone 自动挂到主骨架 head（索引 1）且静息姿态 global * IBM == I
    test::expect_eq(sk.skeleton.joints[2].parent_index, 1);
    std::array<math::Mat4, kMaxSkinJoints> pal{};
    evaluate_animation(sk.skeleton, {}, 0.0f, pal);
    for (usize ji = 0; ji < sk.skeleton.joints.size(); ++ji) {
        for (usize c = 0; c < 4; ++c) {
            for (usize r = 0; r < 4; ++r) {
                test::expect_near(pal[ji].cols[c][r], c == r ? 1.0f : 0.0f, 1e-4f);
            }
        }
    }
    // 验证材质元数据完整保留
    test::expect_eq(sk.submeshes[0].mr_image, 0);
    test::expect_near(sk.submeshes[0].normal_scale, 0.6f, 1e-4f);
    test::expect_near(sk.submeshes[0].metallic, 1.0f, 1e-4f);
    test::expect_eq(sk.submeshes[1].alpha_mode, AlphaMode::Mask);
    test::expect_near(sk.submeshes[1].alpha_cutoff, 0.4f, 1e-4f);
    test::expect_true(sk.submeshes[1].double_sided);

    AssetManager assets{*dev, vfs};
    auto gpu_res = create_gpu_skinned_mesh(*dev, sk, &assets, "/assets/ms.glb");
    test::require_true(gpu_res.has_value());
    test::expect_true(gpu_res->submeshes[0].mr_texture.is_valid());
    test::expect_true(gpu_res->submeshes[1].albedo_texture.is_valid());
    destroy_gpu_skinned_mesh(*dev, *gpu_res);
}};

const test::TestRegistrar kRealTifaTestGlb{"tools", "gltf_skinned_tifa_test_regression", [] {
    std::filesystem::path glb_path =
        std::filesystem::path{"editor/assets/Tifa_Test.glb"};
    std::error_code ec;
    if (!std::filesystem::exists(glb_path, ec)) {
        glb_path = std::filesystem::path{"/Users/xminsky/git/VitaminX/editor/assets/Tifa_Test.glb"};
    }
    if (!std::filesystem::exists(glb_path, ec)) {
        return; // CI/精简环境不含本地测试模型时自动跳过
    }

    io::VirtualFileSystem vfs;
    test::expect_ok(vfs.mount("/assets", std::make_shared<io::PhysicalMount>(glb_path.parent_path(), true)));
    test::expect_true(has_gltf_skin(vfs, "/assets/Tifa_Test.glb"));

    auto sk_res = load_gltf_skinned_asset(vfs, "/assets/Tifa_Test.glb");
    test::require_true(sk_res.has_value());
    const auto& sk = *sk_res;

    // 4 组蒙皮全部合并：5 + 82 + 72 + 304 = 463 骨骼，17 材质子网格，176808 顶点，637383 索引
    test::expect_eq(sk.skeleton.joints.size(), usize{463});
    test::expect_eq(sk.submeshes.size(), usize{17});
    test::expect_eq(sk.vertices.size(), usize{176808});
    test::expect_eq(sk.indices.size(), usize{637383});

    // 包围盒必须是完整角色高度（> 1.6m），而非 1.4cm 耳环
    const f32 height = sk.bounds.max.y - sk.bounds.min.y;
    test::expect_true(height > 1.6f && height < 2.0f);

    // 所有子网格调色板 <= 256
    for (const auto& sm : sk.submeshes) {
        test::expect_true(sm.palette.size() <= kDrawSkinJoints);
    }

    // 头发子网格：AlphaMode::Mask, cutoff=0.4, double_sided=true, 底色与法线贴图有效
    bool found_hair = false;
    usize valid_eye_count = 0;
    for (const auto& sm : sk.submeshes) {
        if (sm.alpha_mode == AlphaMode::Mask && std::abs(sm.alpha_cutoff - 0.4f) < 1e-3f && sm.double_sided) {
            found_hair = true;
            test::expect_true(sm.albedo_image >= 0 && sk.images[static_cast<usize>(sm.albedo_image)].is_valid());
            test::expect_true(sm.normal_image >= 0 && sk.images[static_cast<usize>(sm.normal_image)].is_valid());
        }
        if (sm.albedo_image == 34 && sk.images[34].is_valid() &&
            sk.images[34].width == 2048 && sk.images[34].height == 2048) {
            ++valid_eye_count;
        }
    }
    test::expect_true(found_hair);
    test::expect_eq(valid_eye_count, usize{2});

    // 验证 17 个合并材质子网格自动分配了精准角色着色模型（皮肤 4 / 头发眉毛共用材质+睫毛 2 / 左右眼球 2 / 服装首饰指甲口腔 9）
    usize skin_sm_count = 0, hair_sm_count = 0, eye_sm_count = 0, std_sm_count = 0;
    for (const auto& sm : sk.submeshes) {
        if (sm.shading_model == SurfaceShadingModel::Skin) ++skin_sm_count;
        else if (sm.shading_model == SurfaceShadingModel::Hair) ++hair_sm_count;
        else if (sm.shading_model == SurfaceShadingModel::Eye) ++eye_sm_count;
        else ++std_sm_count;
    }
    test::expect_eq(skin_sm_count, usize{4});
    test::expect_eq(hair_sm_count, usize{2});
    test::expect_eq(eye_sm_count, usize{2});
    test::expect_eq(std_sm_count, usize{9});

    // 验证全部 176808 个蒙皮顶点均自动生成了正交单位切线与合法手性 (±1)
    usize valid_tan_count = 0;
    f32 max_tan_ortho_err = 0.0f;
    for (const auto& v : sk.vertices) {
        const math::Vec3 t{v.tangent.x, v.tangent.y, v.tangent.z};
        const f32 tlen = math::length(t);
        if (std::abs(tlen - 1.0f) < 1e-3f && std::abs(std::abs(v.tangent.w) - 1.0f) < 1e-3f) {
            ++valid_tan_count;
            max_tan_ortho_err = std::max(max_tan_ortho_err, std::abs(math::dot(t, v.normal)));
        }
    }
    test::expect_eq(valid_tan_count, sk.vertices.size());
    test::expect_true(max_tan_ortho_err < 1e-3f);

    // 默认人形动作绑定已成功生成（Stand / Walk / Run）
    test::expect_true(sk.clips.size() >= 3);
    bool has_stand = false, has_walk = false, has_run = false;
    for (const auto& c : sk.clips) {
        if (c.name == "Stand") has_stand = true;
        if (c.name == "Walk") has_walk = true;
        if (c.name == "Run") has_run = true;
    }
    test::expect_true(has_stand && has_walk && has_run);

    // 静息姿态下全部 463 骨骼 global * IBM ≈ I
    std::array<math::Mat4, kMaxSkinJoints> pal{}, poses{};
    evaluate_animation_ex(sk.skeleton, {}, 0.0f, pal, &poses);
    f32 max_err = 0.0f;
    for (usize ji = 0; ji < sk.skeleton.joints.size(); ++ji) {
        for (usize c = 0; c < 4; ++c) {
            for (usize r = 0; r < 4; ++r) {
                const f32 expected = (c == r) ? 1.0f : 0.0f;
                max_err = std::max(max_err, std::abs(pal[ji].cols[c][r] - expected));
            }
        }
    }
    test::expect_true(max_err < 1e-3f);

    // 验证 Stand / Walk 手臂外展不穿模、膝盖屈伸、前臂/脚踝通道与 arm_parent 重挂
    auto find_joint = [&](std::string_view name) -> usize {
        for (usize i = 0; i < sk.skeleton.joints.size(); ++i) {
            if (sk.skeleton.joints[i].name == name) return i;
        }
        return sk.skeleton.joints.size();
    };
    const usize j_chest = find_joint("chest");
    const usize j_clav_l = find_joint("clavicle.L");
    const usize j_clav_r = find_joint("clavicle.R");
    const usize j_ap_l = find_joint("arm_parent.L");
    const usize j_ap_r = find_joint("arm_parent.R");
    const usize j_ua_l = find_joint("upper_arm.L");
    const usize j_ua_r = find_joint("upper_arm.R");
    const usize j_fa_l = find_joint("forearm.L");
    const usize j_fa_r = find_joint("forearm.R");
    const usize j_hd_l = find_joint("hand.L");
    const usize j_hd_r = find_joint("hand.R");
    const usize j_th_l = find_joint("thigh.L");
    const usize j_sh_l = find_joint("shin.L");
    const usize j_sh_r = find_joint("shin.R");
    const usize j_ft_l = find_joint("foot.L");
    const usize j_ft_r = find_joint("foot.R");
    test::require_true(j_chest < sk.skeleton.joints.size() && j_ap_l < sk.skeleton.joints.size() &&
                       j_ap_r < sk.skeleton.joints.size() && j_ua_l < sk.skeleton.joints.size() &&
                       j_ua_r < sk.skeleton.joints.size() && j_hd_l < sk.skeleton.joints.size() &&
                       j_hd_r < sk.skeleton.joints.size() && j_sh_l < sk.skeleton.joints.size() &&
                       j_ft_l < sk.skeleton.joints.size());
    test::expect_eq(sk.skeleton.joints[j_ap_l].parent_index, static_cast<i32>(j_clav_l));
    test::expect_eq(sk.skeleton.joints[j_ap_r].parent_index, static_cast<i32>(j_clav_r));

    const AnimationClip* stand_clip = nullptr;
    const AnimationClip* walk_clip = nullptr;
    for (const auto& c : sk.clips) {
        if (c.name == "Stand") stand_clip = &c;
        if (c.name == "Walk") walk_clip = &c;
    }
    test::require_true(stand_clip != nullptr && walk_clip != nullptr);

    // Stand 时双手位于肩膀外侧（Tifa_Test.glb 左肩为 +X，右肩为 -X）
    evaluate_animation_ex(sk.skeleton, *stand_clip, 0.0f, pal, &poses);
    test::expect_true(poses[j_hd_l].cols[3].x > poses[j_ua_l].cols[3].x + 0.04f);
    test::expect_true(poses[j_hd_r].cols[3].x < poses[j_ua_r].cols[3].x - 0.04f);

    // Walk 必须驱动小腿、脚踝与前臂
    auto has_ch = [&](const AnimationClip& clip, usize jid) {
        for (const auto& ch : clip.channels) {
            if (ch.joint_index == static_cast<u32>(jid)) return true;
        }
        return false;
    };
    test::expect_true(has_ch(*walk_clip, j_sh_l) && has_ch(*walk_clip, j_sh_r));
    test::expect_true(has_ch(*walk_clip, j_ft_l) && has_ch(*walk_clip, j_ft_r));
    test::expect_true(has_ch(*walk_clip, j_fa_l) && has_ch(*walk_clip, j_fa_r));

    f32 min_out_l = 999.0f;
    f32 min_out_r = 999.0f;
    f32 max_knee_bend_l = 0.0f;
    for (int s = 0; s < 16; ++s) {
        const f32 t = walk_clip->duration * (static_cast<f32>(s) / 16.0f);
        evaluate_animation_ex(sk.skeleton, *walk_clip, t, pal, &poses);
        min_out_l = std::min(min_out_l, poses[j_hd_l].cols[3].x - poses[j_ua_l].cols[3].x);
        min_out_r = std::min(min_out_r, poses[j_ua_r].cols[3].x - poses[j_hd_r].cols[3].x);
        const auto thigh_dir = math::normalize_safe(
            poses[j_sh_l].cols[3].xyz() - poses[j_th_l].cols[3].xyz(), -math::Vec3::up());
        const auto shin_dir = math::normalize_safe(
            poses[j_ft_l].cols[3].xyz() - poses[j_sh_l].cols[3].xyz(), -math::Vec3::up());
        // Tifa_Test.glb 面向 +Z，膝盖向后屈曲时小腿相对大腿更朝 -Z
        max_knee_bend_l = std::max(max_knee_bend_l, thigh_dir.z - shin_dir.z);
    }
    test::expect_true(min_out_l > 0.04f);
    test::expect_true(min_out_r > 0.04f);
    test::expect_true(max_knee_bend_l > 0.4f);

    // 验证 Tifa_Test.glb 链式物理骨骼与完整全身胶囊碰撞器在 Walk 全周期中零穿模、保长且柔顺
    auto anim = std::make_unique<AnimatorComponent>();
    anim->asset = std::make_shared<SkeletonAsset>(sk);
    for (usize i = 0; i < sk.clips.size(); ++i) {
        if (sk.clips[i].name == "Walk") {
            anim->clip_index = i;
            break;
        }
    }
    anim->playing = true;
    anim->looping = true;
    advance_animator(*anim, 1.0f / 60.0f);
    test::expect_true(anim->springs.size() >= 100u);
    test::expect_true(anim->spring_colliders.size() >= 12u);

    const usize j_th_r = find_joint("thigh.R");
    const usize j_skirt_la = find_joint("L_SkirtA_a_Phy");
    const usize j_skirt_lb = find_joint("L_SkirtA_b_Phy");
    const usize j_skirt_lc = find_joint("L_SkirtA_c_Phy");
    const usize j_skirt_rc = find_joint("R_SkirtA_c_Phy");
    const usize j_hair_back = find_joint("C_HairD_g_Phy");
    const usize j_hair_front = find_joint("R_HairB_e_Phy");
    test::require_true(j_th_r < sk.skeleton.joints.size() &&
                       j_skirt_la < sk.skeleton.joints.size() &&
                       j_skirt_lb < sk.skeleton.joints.size() &&
                       j_skirt_lc < sk.skeleton.joints.size() &&
                       j_skirt_rc < sk.skeleton.joints.size() &&
                       j_hair_back < sk.skeleton.joints.size() &&
                       j_hair_front < sk.skeleton.joints.size());

    auto seg_dist = [](math::Vec3 p, math::Vec3 a, math::Vec3 b) {
        const math::Vec3 ab = b - a;
        const f32 l2 = math::length_sq(ab);
        if (l2 <= 1e-8f) return math::length(p - a);
        const f32 t = std::clamp(math::dot(p - a, ab) / l2, 0.0f, 1.0f);
        return math::length(p - (a + ab * t));
    };

    f32 max_skirt_dyn_delta = 0.0f;
    f32 max_hair_dyn_delta = 0.0f;
    f32 min_skirt_l_dist = 999.0f;
    f32 min_skirt_r_dist = 999.0f;
    f32 max_skirt_l_push = 0.0f;
    f32 max_hair_penetration = 0.0f;

    // 步进 90 帧（1.5s，覆盖完整左右迈步循环）逐帧检测防穿模与柔顺度
    for (int f = 0; f < 90; ++f) {
        advance_animator(*anim, 1.0f / 60.0f);
        std::array<math::Mat4, kMaxSkinJoints> raw_pal{}, raw_poses{};
        evaluate_animation_ex(sk.skeleton, sk.clips[anim->clip_index], anim->time_sec, raw_pal, &raw_poses);

        const auto dyn_sk = anim->global_bone_poses[j_skirt_lc].cols[3].xyz();
        const auto raw_sk = raw_poses[j_skirt_lc].cols[3].xyz();
        const auto dyn_hr = anim->global_bone_poses[j_hair_back].cols[3].xyz();
        const auto raw_hr = raw_poses[j_hair_back].cols[3].xyz();
        test::expect_true(std::isfinite(dyn_sk.x) && std::isfinite(dyn_sk.y) && std::isfinite(dyn_sk.z));
        test::expect_true(std::isfinite(dyn_hr.x) && std::isfinite(dyn_hr.y) && std::isfinite(dyn_hr.z));
        max_skirt_dyn_delta = std::max(max_skirt_dyn_delta, math::length(dyn_sk - raw_sk));
        max_hair_dyn_delta = std::max(max_hair_dyn_delta, math::length(dyn_hr - raw_hr));

        // 1. 裙摆末梢距离同侧大腿骨骼轴线全程不穿入大腿前表面（皮肤半径 ~0.095m），前迈峰值被推开至 >= 0.120m
        const f32 dl = seg_dist(
            dyn_sk,
            anim->global_bone_poses[j_th_l].cols[3].xyz(),
            anim->global_bone_poses[j_sh_l].cols[3].xyz());
        const f32 dr = seg_dist(
            anim->global_bone_poses[j_skirt_rc].cols[3].xyz(),
            anim->global_bone_poses[j_th_r].cols[3].xyz(),
            anim->global_bone_poses[j_sh_r].cols[3].xyz());
        min_skirt_l_dist = std::min(min_skirt_l_dist, dl);
        min_skirt_r_dist = std::min(min_skirt_r_dist, dr);
        max_skirt_l_push = std::max(max_skirt_l_push, dl);

        // 2. 全部头发物理链节尾部相对于上半身/头/颈/胸/肩胶囊绝不向内刺入
        for (const auto& sp : anim->springs) {
            if (sp.bone_length <= 0.0f || sp.collider_mask != 2u) continue;
            for (usize ci = 0; ci < anim->spring_colliders.size(); ++ci) {
                const auto& c = anim->spring_colliders[ci];
                if ((c.group & 2u) == 0u) continue;
                const math::Vec3 ca = anim->global_bone_poses[c.joint_a].transform_point(c.offset_a);
                const math::Vec3 cb = anim->global_bone_poses[c.joint_b].transform_point(c.offset_b);
                const f32 d = seg_dist(sp.position, ca, cb);
                const f32 d_rest = (ci < sp.rest_collider_dists.size()) ? sp.rest_collider_dists[ci] : 999.0f;
                const f32 allowed_min = std::min(c.radius, std::max(0.01f, d_rest - 0.001f));
                if (d < allowed_min) {
                    max_hair_penetration = std::max(max_hair_penetration, allowed_min - d);
                }
            }
        }
    }

    test::expect_true(max_skirt_dyn_delta > 0.015f && max_skirt_dyn_delta < 0.35f);
    test::expect_true(max_hair_dyn_delta > 0.001f && max_hair_dyn_delta < 0.08f);
    test::expect_true(min_skirt_l_dist > 0.095f);
    test::expect_true(min_skirt_r_dist > 0.095f);
    test::expect_true(max_skirt_l_push > 0.120f);
    test::expect_true(max_hair_penetration < 0.005f);

    // 验证 Tifa_Test.glb 动态面部 Morph Targets 提取与微笑表情驱动
    test::expect_true(sk.morph_targets.size() >= 6u);
    bool has_blink_morph = false, has_smile_morph = false;
    for (const auto& mt : sk.morph_targets) {
        if (mt.name.find("EyeBlink") != std::string::npos) has_blink_morph = true;
        if (mt.name.find("MouthSmile") != std::string::npos) has_smile_morph = true;
    }
    test::expect_true(has_blink_morph && has_smile_morph);

    anim->facial.auto_blink = false;
    anim->facial.gpu_dirty = false;
    anim->facial.smile = 0.8f;
    update_facial_morphs(*anim, 0.016f);
    test::expect_true(anim->facial.gpu_dirty);
    test::expect_true(anim->facial.dirty_vertex_end > anim->facial.dirty_vertex_begin);
    f32 max_face_disp = 0.0f;
    for (u32 vi = anim->facial.dirty_vertex_begin; vi < anim->facial.dirty_vertex_end; ++vi) {
        const auto& p = anim->facial.morphed_vertices[vi].position;
        test::expect_true(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
        max_face_disp = std::max(max_face_disp, math::length(p - sk.vertices[vi].position));
    }
    test::expect_true(max_face_disp > 1e-4f && max_face_disp < 0.08f);

    // 验证 Look-At IK 驱动 Tifa_Test.glb 头部与左右眼球追视且无 NaN
    const usize j_head = find_joint("head");
    const usize j_eye_l = find_joint("eye.L");
    const usize j_eye_r = find_joint("eye.R");
    test::require_true(j_head < sk.skeleton.joints.size() &&
                       j_eye_l < sk.skeleton.joints.size() &&
                       j_eye_r < sk.skeleton.joints.size());
    const math::Vec3 head_fwd_before = anim->global_bone_poses[j_head].cols[2].xyz();
    TransformComponent tifa_tf{};
    tifa_tf.world_matrix = math::Mat4::identity();
    anim->look_at_ik.enabled = true;
    anim->look_at_ik.target_world = {-1.2f, 1.9f, 2.0f};
    anim->look_at_ik.smooth_speed = 60.0f;
    apply_character_ik(*anim, tifa_tf, nullptr, 0.1f, {}, true);
    const math::Vec3 head_fwd_after = anim->global_bone_poses[j_head].cols[2].xyz();
    test::expect_true(math::length(head_fwd_after - head_fwd_before) > 0.05f);
    test::expect_true(std::isfinite(anim->global_bone_poses[j_eye_l].cols[2].x));
    test::expect_true(std::isfinite(anim->global_bone_poses[j_eye_r].cols[2].x));

    // 验证 Tifa_Test.glb .vxskin 二进制磁盘缓存写入与命中往返
    vfs.mount("/cache", std::make_shared<io::MemoryMount>());
    auto cold = load_gltf_skinned_asset_cached(vfs, "/assets/Tifa_Test.glb", "/cache");
    test::require_true(cold.has_value());
    test::expect_false(cold->disk_hit);
    test::expect_true(cold->cache_bytes > 0u);

    auto warm = load_gltf_skinned_asset_cached(vfs, "/assets/Tifa_Test.glb", "/cache");
    test::require_true(warm.has_value());
    test::expect_true(warm->disk_hit);
    test::expect_eq(warm->cache_bytes, cold->cache_bytes);
    test::expect_eq(warm->asset.vertices.size(), sk.vertices.size());
    test::expect_eq(warm->asset.indices.size(), sk.indices.size());
    test::expect_eq(warm->asset.skeleton.joints.size(), sk.skeleton.joints.size());
    test::expect_eq(warm->asset.clips.size(), sk.clips.size());
    test::expect_eq(warm->asset.submeshes.size(), sk.submeshes.size());
    test::expect_eq(warm->asset.images.size(), sk.images.size());
    test::expect_eq(warm->asset.morph_targets.size(), sk.morph_targets.size());
    log::info("[Tifa .vxskin] 冷加载 {:.2f} ms | 命中加载 {:.2f} ms | 缓存 {:.2f} MiB",
              cold->load_ms, warm->load_ms, static_cast<double>(warm->cache_bytes) / 1048576.0);

    // 验证 Tifa_Test.glb 左右手武器挂点自动识别与陆行/奔跑/游泳/飞行状态驱动无 NaN
    const auto r_pose = resolve_weapon_socket_pose(sk, false, false);
    const auto l_pose = resolve_weapon_socket_pose(sk, true, false);
    test::expect_true(!r_pose.bone_name.empty() && !l_pose.bone_name.empty() && r_pose.bone_name != l_pose.bone_name);
    test::expect_true(std::isfinite(r_pose.local_offset.z) && std::isfinite(r_pose.local_euler_deg.x));
    test::expect_true(std::isfinite(l_pose.local_offset.z) && std::isfinite(l_pose.local_euler_deg.x));

    CharacterControllerComponent tifa_cc{};
    apply_wow_character_preset(tifa_cc);
    tifa_cc.model_yaw_offset_deg = estimate_model_yaw_offset_deg(sk);
    apply_character_locomotion(*anim, tifa_cc);
    for (const auto mode : {MovementMode::Ground, MovementMode::Swimming, MovementMode::Flying}) {
        tifa_cc.movement_mode = mode;
        anim->state_machine.set_float("speed", mode == MovementMode::Ground ? 7.0f : 3.5f);
        anim->state_machine.set_bool("grounded", mode == MovementMode::Ground);
        anim->state_machine.set_bool("swimming", mode == MovementMode::Swimming);
        anim->state_machine.set_bool("flying", mode == MovementMode::Flying);
        advance_animator(*anim, 1.0f / 60.0f);
        test::expect_true(std::isfinite(anim->global_bone_poses[j_head].cols[3].x) &&
                          std::isfinite(anim->global_bone_poses[j_head].cols[3].y));
    }

    // 验证 Tifa_Test.glb（面向 +Z）播放 Swim 动画时为俯卧前游（头部位于骨盆前方 +Z）
    const AnimationClip* tifa_swim = nullptr;
    for (const auto& c : sk.clips) {
        if (c.name == "Swim") {
            tifa_swim = &c;
            break;
        }
    }
    test::require_true(tifa_swim != nullptr);
    const usize j_hip = find_joint("hip");
    test::require_true(j_hip < sk.skeleton.joints.size());
    evaluate_animation_ex(sk.skeleton, *tifa_swim, 0.25f, pal, &poses);
    test::expect_true(poses[j_head].cols[3].z > poses[j_hip].cols[3].z + 0.30f);
}};

const test::TestRegistrar kSpringChainCollision{"tools", "spring_chain_cloth_capsule_collision", [] {
    auto rig = std::make_shared<SkeletonAsset>();
    auto add = [&](std::string name, i32 parent, math::Vec3 pos) {
        Joint j{};
        j.name = std::move(name);
        j.parent_index = parent;
        j.rest_local.position = pos;
        const i32 id = static_cast<i32>(rig->skeleton.joints.size());
        rig->skeleton.joints.push_back(std::move(j));
        return id;
    };
    const i32 hips = add("hip", -1, {0.0f, 1.0f, 0.0f});
    const i32 thigh = add("thigh.L", hips, {0.0f, 0.0f, 0.0f});
    const i32 shin = add("shin.L", thigh, {0.0f, -0.45f, 0.0f});
    add("foot.L", shin, {0.0f, -0.45f, 0.0f});
    const i32 spo = add("L_SkirtA_Spo", hips, {0.0f, 0.0f, -0.14f});
    const i32 sa = add("L_SkirtA_a_Phy", spo, {0.0f, 0.0f, 0.0f});
    const i32 sb = add("L_SkirtA_b_Phy", sa, {0.0f, -0.10f, 0.0f});
    const i32 sc = add("L_SkirtA_c_Phy", sb, {0.0f, -0.10f, 0.0f});

    // 计算逆绑定矩阵
    std::vector<math::Mat4> g(rig->skeleton.joints.size(), math::Mat4::identity());
    for (usize i = 0; i < rig->skeleton.joints.size(); ++i) {
        const math::Mat4 local = rig->skeleton.joints[i].pre_transform * rig->skeleton.joints[i].rest_local.to_mat4();
        const i32 p = rig->skeleton.joints[i].parent_index;
        g[i] = (p >= 0) ? (g[static_cast<usize>(p)] * local) : local;
        rig->skeleton.joints[i].inverse_bind_matrix = g[i].inverse().value_or(math::Mat4::identity());
    }

    // 构造前迈再收回的大腿动画（0.4s 前迈 +55° 撞向前裙摆，0.8s 后收回至 0°）
    AnimationClip clip{.name = "Kick", .duration = 1.2f};
    AnimationChannel ch{};
    ch.joint_index = static_cast<u32>(thigh);
    ch.rot_times = {0.0f, 0.35f, 0.70f, 1.2f};
    ch.rotations = {
        math::Quat::identity(),
        math::Quat::from_euler_xyz({math::to_radians(55.0f), 0.0f, 0.0f}),
        math::Quat::from_euler_xyz({math::to_radians(55.0f), 0.0f, 0.0f}),
        math::Quat::identity(),
    };
    clip.channels.push_back(std::move(ch));
    rig->clips.push_back(std::move(clip));

    auto anim = std::make_unique<AnimatorComponent>();
    anim->asset = rig;
    anim->playing = true;
    anim->looping = false;

    auto closest_dist_to_leg = [&](math::Vec3 pt) {
        const math::Vec3 a = anim->global_bone_poses[static_cast<usize>(thigh)].cols[3].xyz();
        const math::Vec3 b = anim->global_bone_poses[static_cast<usize>(shin)].cols[3].xyz();
        const math::Vec3 ab = b - a;
        const f32 t = std::clamp(math::dot(pt - a, ab) / std::max(1e-6f, math::length_sq(ab)), 0.0f, 1.0f);
        return math::length(pt - (a + ab * t));
    };

    // 步进到大腿前迈峰值（t ≈ 0.45s）
    for (int f = 0; f < 27; ++f) {
        advance_animator(*anim, 1.0f / 60.0f);
    }
    const auto find_sp = [&](i32 jid) -> const AnimatorComponent::Spring* {
        for (const auto& s : anim->springs) {
            if (s.index == static_cast<usize>(jid)) return &s;
        }
        return nullptr;
    };
    const auto* sp_a = find_sp(sa);
    const auto* sp_b = find_sp(sb);
    const auto* sp_c = find_sp(sc);
    test::require_true(sp_a != nullptr && sp_b != nullptr && sp_c != nullptr);
    test::expect_true(sp_a->bone_length > 0.09f && sp_b->bone_length > 0.09f);

    // 1. 链节定长约束保持严格准确
    const math::Vec3 head_a = anim->global_bone_poses[static_cast<usize>(sa)].cols[3].xyz();
    const math::Vec3 head_b = anim->global_bone_poses[static_cast<usize>(sb)].cols[3].xyz();
    test::expect_near(math::length(sp_a->position - head_a), sp_a->bone_length, 1e-3f);
    test::expect_near(math::length(sp_b->position - head_b), sp_b->bone_length, 1e-3f);

    // 2. 裙摆被大腿胶囊推离到前方（Z < -0.16），未穿入大腿轴线
    test::expect_true(sp_b->position.z < -0.16f);
    const f32 dist_b = closest_dist_to_leg(sp_b->position);
    test::expect_true(dist_b > 0.09f);

    // 3. 大腿收回后（推进至结尾并持续播放待机），裙摆平滑回落到静息附近
    rig->clips[0].channels[0].rot_times = {0.0f, 1.0f};
    rig->clips[0].channels[0].rotations = {math::Quat::identity(), math::Quat::identity()};
    anim->time_sec = 0.0f;
    for (int f = 0; f < 60; ++f) {
        advance_animator(*anim, 1.0f / 60.0f);
    }
    test::expect_true(sp_b->position.z > -0.165f);
    test::expect_true(sp_b->position.y < 0.85f);
}};

const test::TestRegistrar kCharacterShadingAndTangents{"tools", "character_shading_model_and_tangents", [] {
    // 1. 角色材质名与金属度智能分类验证
    test::expect_eq(classify_character_shading_model("Head tifa", 0.0f), SurfaceShadingModel::Skin);
    test::expect_eq(classify_character_shading_model("Body tifa", 0.0f), SurfaceShadingModel::Skin);
    test::expect_eq(classify_character_shading_model("Arms tifa", 0.0f), SurfaceShadingModel::Skin);
    test::expect_eq(classify_character_shading_model("Legs tifa", 0.0f), SurfaceShadingModel::Skin);
    test::expect_eq(classify_character_shading_model("Face_Skin_01", 0.0f), SurfaceShadingModel::Skin);

    // 服装、皮带（即使带 Legs 字样但 metallic >= 0.5）、指甲、口腔、牙齿、发带均应保持 Standard
    test::expect_eq(classify_character_shading_model("PC0002_11_Legs", 1.0f), SurfaceShadingModel::Standard);
    test::expect_eq(classify_character_shading_model("PC0002_11_Skirt", 1.0f), SurfaceShadingModel::Standard);
    test::expect_eq(classify_character_shading_model("PC0002_11_Tops", 1.0f), SurfaceShadingModel::Standard);
    test::expect_eq(classify_character_shading_model("Fingernails tifa", 0.0f), SurfaceShadingModel::Standard);
    test::expect_eq(classify_character_shading_model("Toenails tifa", 0.0f), SurfaceShadingModel::Standard);
    test::expect_eq(classify_character_shading_model("Mouth Cavity tifa", 0.0f), SurfaceShadingModel::Standard);
    test::expect_eq(classify_character_shading_model("Teeth.001", 0.0f), SurfaceShadingModel::Standard);
    test::expect_eq(classify_character_shading_model("Hair_Ribbon", 0.0f), SurfaceShadingModel::Standard);

    // 头发、眉毛、睫毛 -> Hair；眼球、虹膜 -> Eye
    test::expect_eq(classify_character_shading_model("PC0002_11_Hair", 0.0f), SurfaceShadingModel::Hair);
    test::expect_eq(classify_character_shading_model("PC0002_11_Eyelash", 0.0f), SurfaceShadingModel::Hair);
    test::expect_eq(classify_character_shading_model("Genesis9_Eyebrow", 0.0f), SurfaceShadingModel::Hair);
    test::expect_eq(classify_character_shading_model("Eye Left cycles", 0.0f), SurfaceShadingModel::Eye);
    test::expect_eq(classify_character_shading_model("Iris_Right", 0.0f), SurfaceShadingModel::Eye);

    // 2. 静态 glTF（无显式 TANGENT 属性 + 镜像负缩放节点）自动生成正交切线与镜像手性验证
    std::vector<f32> pos_data{
        0.0f, 0.0f, 0.0f,
        1.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
    };
    std::vector<f32> nrm_data{
        0.0f, 0.0f, 1.0f,
        0.0f, 0.0f, 1.0f,
        0.0f, 0.0f, 1.0f,
    };
    std::vector<f32> uv_data{
        0.0f, 0.0f,
        1.0f, 0.0f,
        0.0f, 1.0f,
    };
    std::vector<u16> idx_data{0, 1, 2, 0}; // 补齐 4 字节对齐

    std::vector<byte> bin;
    auto append_raw = [&](const void* p, usize bytes) {
        const usize off = bin.size();
        const auto* b = static_cast<const byte*>(p);
        bin.insert(bin.end(), b, b + bytes);
        return off;
    };
    const usize off_pos = append_raw(pos_data.data(), pos_data.size() * sizeof(f32));
    const usize off_nrm = append_raw(nrm_data.data(), nrm_data.size() * sizeof(f32));
    const usize off_uv  = append_raw(uv_data.data(), uv_data.size() * sizeof(f32));
    const usize off_idx = append_raw(idx_data.data(), 3 * sizeof(u16));
    while (bin.size() % 4u != 0u) bin.push_back(byte{0});

    const std::string json_str = std::format(R"({{
        "asset": {{"version": "2.0"}},
        "scene": 0,
        "scenes": [{{"nodes": [0, 1]}}],
        "nodes": [
            {{"name": "Head", "mesh": 0}},
            {{"name": "HeadMirror", "mesh": 0, "scale": [-1.0, 1.0, 1.0]}}
        ],
        "materials": [{{"name": "Head_Skin", "pbrMetallicRoughness": {{"metallicFactor": 0.0, "roughnessFactor": 0.5}}}}],
        "meshes": [{{
            "primitives": [{{
                "attributes": {{"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}},
                "indices": 3,
                "material": 0
            }}]
        }}],
        "buffers": [{{"byteLength": {}}}],
        "bufferViews": [
            {{"buffer": 0, "byteOffset": {}, "byteLength": 36}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": 36}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": 24}},
            {{"buffer": 0, "byteOffset": {}, "byteLength": 6}}
        ],
        "accessors": [
            {{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}},
            {{"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"}},
            {{"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC2"}},
            {{"bufferView": 3, "componentType": 5123, "count": 3, "type": "SCALAR"}}
        ]
    }})", bin.size(), off_pos, off_nrm, off_uv, off_idx);

    std::string json_padded = json_str;
    while (json_padded.size() % 4u != 0u) json_padded.push_back(' ');
    io::ByteWriter glb{io::Endian::Little};
    glb.write_u32(0x46546C67u);
    glb.write_u32(2u);
    glb.write_u32(static_cast<u32>(12u + 8u + json_padded.size() + 8u + bin.size()));
    glb.write_u32(static_cast<u32>(json_padded.size()));
    glb.write_u32(0x4E4F534Au);
    glb.write_bytes(std::as_bytes(std::span{json_padded.data(), json_padded.size()}));
    glb.write_u32(static_cast<u32>(bin.size()));
    glb.write_u32(0x004E4942u);
    glb.write_bytes(bin);

    auto mem = std::make_shared<io::MemoryMount>();
    test::expect_ok(mem->write_bytes("tan_test.glb", glb.bytes()));
    io::VirtualFileSystem vfs;
    test::expect_ok(vfs.mount("/mem", mem));

    auto scene_res = load_gltf_scene(vfs, "/mem/tan_test.glb");
    test::require_true(scene_res.has_value());
    test::require_true(scene_res->materials.size() == 1u);
    test::expect_eq(scene_res->materials[0].shading_model, SurfaceShadingModel::Skin);
    test::require_true(scene_res->submeshes.size() == 2u);

    const auto& v_norm = scene_res->submeshes[0].mesh.vertices[0];
    const auto& v_mirr = scene_res->submeshes[1].mesh.vertices[0];
    test::expect_near(v_norm.tangent.x, 1.0f, 1e-4f);
    test::expect_near(std::abs(v_norm.tangent.w), 1.0f, 1e-4f);
    test::expect_near(v_mirr.tangent.x, -1.0f, 1e-4f);
    // 镜像缩放节点的手性符号相反
    test::expect_near(v_mirr.tangent.w, -v_norm.tangent.w, 1e-4f);
}};

} // namespace
