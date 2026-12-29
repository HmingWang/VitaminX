import std;
import vx.core;
import vx.math;
import vx.io;
import vx.reflect;
import vx.ecs;
import vx.rhi;
import vx.engine;
import vx.test;

namespace {

using namespace vx;
using namespace vx::engine;

const test::TestRegistrar kProceduralMeshes{"engine", "procedural_meshes_valid", [] {
    const auto quad = make_quad(2.0f, 4.0f);
    test::expect_eq(quad.vertices.size(), 4u);
    test::expect_eq(quad.indices.size(), 6u);
    test::expect_true(quad.bounds.is_valid());

    const auto cube = make_cube(2.0f);
    test::expect_eq(cube.vertices.size(), 24u);
    test::expect_eq(cube.indices.size(), 36u);
    test::expect_near(cube.bounds.size().x, 2.0, 1e-5);
    test::expect_near(cube.bounds.size().y, 2.0, 1e-5);
    test::expect_near(cube.bounds.size().z, 2.0, 1e-5);

    const auto pyramid = make_pyramid(2.0f, 3.0f);
    test::expect_eq(pyramid.vertices.size(), 16u);
    test::expect_eq(pyramid.indices.size(), 18u);
    test::expect_near(pyramid.bounds.max.y, 3.0, 1e-5);

    const auto sphere = make_uv_sphere(1.0f, 16, 8);
    test::expect_eq(sphere.vertices.size(), static_cast<usize>(9 * 17));
    test::expect_eq(sphere.indices.size(), static_cast<usize>(8 * 16 * 6));
    test::expect_true(sphere.bounds.is_valid());
}};

const test::TestRegistrar kAssetManagerCacheAndSpirv{"engine", "asset_manager_cache_and_spirv", [] {
    auto device = rhi::create_null_device("AssetTestNull");
    io::VirtualFileSystem vfs;
    auto mem = std::make_shared<io::MemoryMount>();
    test::expect_ok(vfs.mount("/mem", mem));

    // 写入合法（4 字节对齐）与非法（3 字节）SPIR-V 测试数据
    const std::array<u32, 3> fake_spv{0x07230203u, 0x00010300u, 0x00000000u};
    test::expect_ok(vfs.write_bytes("/mem/ok.spv", std::as_bytes(std::span{fake_spv})));
    const std::array<byte, 3> bad_spv{byte{1}, byte{2}, byte{3}};
    test::expect_ok(vfs.write_bytes("/mem/bad.spv", bad_spv));

    AssetManager assets{*device, vfs};

    auto m1 = assets.get_or_create_mesh("cube", make_cube(1.0f));
    test::expect_ok(m1);
    auto m2 = assets.get_or_create_mesh("cube", make_cube(5.0f));
    test::expect_ok(m2);
    test::expect_eq(*m1, *m2);
    test::expect_eq(assets.mesh_count(), 1u);
    test::expect_eq(assets.find_mesh("cube"), *m1);

    const auto* gpu = assets.get_mesh(*m1);
    test::require_true(gpu != nullptr);
    test::expect_eq(gpu->index_count, 36u);

    auto words = assets.load_spirv_words("/mem/ok.spv");
    test::expect_ok(words);
    test::expect_eq(words->size(), 3u);
    test::expect_eq((*words)[0], 0x07230203u);

    auto bad = assets.load_spirv_words("/mem/bad.spv");
    test::expect_err(bad, ErrorCode::InvalidArgument);

    auto sh = assets.load_shader("/mem/ok.spv", rhi::ShaderStage::Vertex);
    test::expect_ok(sh);
    test::expect_eq(assets.shader_count(), 1u);

    test::expect_true(assets.destroy_mesh(*m1));
    test::expect_eq(assets.mesh_count(), 0u);
    test::expect_false(assets.find_mesh("cube").is_valid());
}};

const test::TestRegistrar kSceneHierarchyAndCycle{"engine", "scene_hierarchy_and_cycle_guard", [] {
    Scene scene;
    const auto root = scene.spawn("root")
                          .with_position({1.0f, 0.0f, 0.0f})
                          .with_scale({2.0f, 2.0f, 2.0f})
                          .entity();
    const auto mid = scene.spawn("mid")
                         .with_parent(root)
                         .with_position({3.0f, 0.0f, 0.0f})
                         .entity();
    const auto leaf = scene.spawn("leaf")
                          .with_parent(mid)
                          .with_position({0.0f, 5.0f, 0.0f})
                          .entity();
    const auto cam = scene.spawn("cam")
                         .with_camera({.primary = true})
                         .entity();

    scene.update_transforms();
    const auto leaf_pos = scene.world().get<TransformComponent>(leaf).world_matrix.cols[3].xyz();
    // root_x(1) + 2 * (mid_x(3) + 0) = 7, y = 2 * 5 = 10
    test::expect_near(leaf_pos.x, 7.0, 1e-4);
    test::expect_near(leaf_pos.y, 10.0, 1e-4);

    // 禁止将祖先挂接为后代的子节点
    test::expect_err(scene.set_parent(root, leaf), ErrorCode::InvalidArgument);
    test::expect_err(scene.set_parent(mid, mid), ErrorCode::InvalidArgument);

    test::expect_eq(scene.find_by_name("mid"), mid);
    test::require_true(scene.find_primary_camera().has_value());
    test::expect_eq(*scene.find_primary_camera(), cam);

    // 递归销毁 mid 会同时移除 leaf，保留 root 与 cam
    test::expect_true(scene.destroy_recursive(mid));
    test::expect_true(scene.world().alive(root));
    test::expect_false(scene.world().alive(mid));
    test::expect_false(scene.world().alive(leaf));
}};

const test::TestRegistrar kSceneJsonRoundtrip{"engine", "scene_json_roundtrip", [] {
    Scene src;
    const auto parent = src.spawn("ship")
                            .with_position({2.0f, 3.0f, -4.0f})
                            .with_velocity({.linear = {1.0f, 0.0f, 0.0f}, .angular_euler = {0.0f, 0.5f, 0.0f}})
                            .entity();
    src.spawn("turret")
        .with_parent(parent)
        .with_position({0.0f, 1.5f, 0.0f});
    src.spawn("main_cam")
        .with_position({0.0f, 5.0f, 10.0f})
        .with_camera({.fov_y_deg = 70.0f, .near_plane = 0.2f, .far_plane = 150.0f, .primary = true});

    const std::string dumped = io::dump_json(src.to_json(), 2);
    auto parsed = io::parse_json(dumped);
    test::require_true(parsed.has_value());

    Scene dst;
    test::expect_ok(dst.from_json(*parsed));

    const auto ship = dst.find_by_name("ship");
    const auto turret = dst.find_by_name("turret");
    test::require_true(ship.is_valid() && turret.is_valid());

    const auto turret_world_pos = dst.world().get<TransformComponent>(turret).world_matrix.cols[3].xyz();
    test::expect_near(turret_world_pos.x, 2.0, 1e-4);
    test::expect_near(turret_world_pos.y, 4.5, 1e-4);
    test::expect_near(turret_world_pos.z, -4.0, 1e-4);

    const auto cam_opt = dst.find_primary_camera();
    test::require_true(cam_opt.has_value());
    test::expect_near(dst.world().get<CameraComponent>(*cam_opt).fov_y_deg, 70.0, 1e-4);
    test::expect_near(dst.world().get<VelocityComponent>(ship).linear.x, 1.0, 1e-4);
}};

const test::TestRegistrar kBuiltinReflection{"engine", "builtin_components_reflection", [] {
    reflect::TypeRegistry reg;
    register_builtin_components(reg);

    const auto* name_info = reg.find<NameComponent>();
    test::require_true(name_info != nullptr);
    const auto* name_prop = name_info->find_property("name");
    test::require_true(name_prop != nullptr);

    NameComponent nc{"hero"};
    test::expect_ok(name_prop->set_as<std::string>(&nc, "knight"));
    auto val = name_prop->get_as<std::string>(&nc);
    test::expect_ok(val);
    test::expect_eq(*val, std::string{"knight"});

    test::expect_true(reg.find<CameraComponent>() != nullptr);
    test::expect_true(reg.find<MeshRendererComponent>() != nullptr);
    test::expect_true(reg.find<VelocityComponent>() != nullptr);
}};

const test::TestRegistrar kTgaAndBmpLoaders{"engine", "tga_roundtrip_and_bmp_decode", [] {
    const auto checker = make_checkerboard_image(
        4, 4, 2, {1.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f, 0.5f});
    test::require_true(checker.is_valid());

    // TGA 编解码像素级往返验证
    auto tga_bytes = encode_tga(checker);
    test::expect_ok(tga_bytes);
    auto decoded_tga = decode_tga(*tga_bytes);
    test::expect_ok(decoded_tga);
    test::expect_eq(decoded_tga->width, 4u);
    test::expect_eq(decoded_tga->height, 4u);
    test::expect_true(decoded_tga->rgba8 == checker.rgba8);

    // 合成 2x2 24 位无压缩 Windows BMP（左下角原点，每行 2*3=6B 对齐到 8B）
    io::ByteWriter bmp{io::Endian::Little};
    bmp.write_u8('B'); bmp.write_u8('M');
    bmp.write_u32(54 + 16); // file size
    bmp.write_u32(0);       // reserved
    bmp.write_u32(54);      // pixel offset
    bmp.write_u32(40);      // BITMAPINFOHEADER size
    bmp.write_i32(2);       // width
    bmp.write_i32(2);       // height (positive = bottom-up)
    bmp.write_u16(1);       // planes
    bmp.write_u16(24);      // bpp
    bmp.write_u32(0);       // BI_RGB
    bmp.write_u32(16);      // image size
    bmp.write_i32(0); bmp.write_i32(0);
    bmp.write_u32(0); bmp.write_u32(0);
    // 第 0 行（底部）：纯蓝 (255,0,0) 与纯绿 (0,255,0) + 2B padding
    bmp.write_u8(255); bmp.write_u8(0); bmp.write_u8(0);
    bmp.write_u8(0);   bmp.write_u8(255); bmp.write_u8(0);
    bmp.write_u16(0);
    // 第 1 行（顶部）：纯红 (0,0,255) 与纯白 (255,255,255) + 2B padding
    bmp.write_u8(0);   bmp.write_u8(0); bmp.write_u8(255);
    bmp.write_u8(255); bmp.write_u8(255); bmp.write_u8(255);
    bmp.write_u16(0);

    auto decoded_bmp = decode_bmp(bmp.bytes());
    test::expect_ok(decoded_bmp);
    test::expect_eq(decoded_bmp->width, 2u);
    test::expect_eq(decoded_bmp->height, 2u);
    // 顶部左侧像素 (0,0) 应为红色
    test::expect_eq(decoded_bmp->rgba8[0], u8{255});
    test::expect_eq(decoded_bmp->rgba8[1], u8{0});
    test::expect_eq(decoded_bmp->rgba8[2], u8{0});
    // 底部左侧像素 (0,1) 应为蓝色
    test::expect_eq(decoded_bmp->rgba8[8 + 0], u8{0});
    test::expect_eq(decoded_bmp->rgba8[8 + 1], u8{0});
    test::expect_eq(decoded_bmp->rgba8[8 + 2], u8{255});
}};

const test::TestRegistrar kGltfAndGlbLoader{"engine", "gltf_and_glb_loader", [] {
    io::VirtualFileSystem vfs;
    auto mem = std::make_shared<io::MemoryMount>();
    test::expect_ok(vfs.mount("/mem", mem));

    // 构造三角形原始二进制缓冲：3*VEC3 位置(36B) + 3*VEC2 UV(24B) + 3*u16 索引(6B, 补齐到 8B)
    io::ByteWriter bin{io::Endian::Little};
    bin.write_f32(0.0f); bin.write_f32(0.0f); bin.write_f32(0.0f);
    bin.write_f32(1.0f); bin.write_f32(0.0f); bin.write_f32(0.0f);
    bin.write_f32(0.0f); bin.write_f32(1.0f); bin.write_f32(0.0f);
    bin.write_f32(0.0f); bin.write_f32(0.0f);
    bin.write_f32(1.0f); bin.write_f32(0.0f);
    bin.write_f32(0.0f); bin.write_f32(1.0f);
    bin.write_u16(0); bin.write_u16(1); bin.write_u16(2);
    bin.write_u16(0); // 4B 对齐填充

    const std::string gltf_json = std::format(R"({{
        "asset": {{"version": "2.0"}},
        "buffers": [{{"uri": "tri.bin", "byteLength": {}}}],
        "bufferViews": [
            {{"buffer": 0, "byteOffset": 0, "byteLength": 36}},
            {{"buffer": 0, "byteOffset": 36, "byteLength": 24}},
            {{"buffer": 0, "byteOffset": 60, "byteLength": 6}}
        ],
        "accessors": [
            {{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}},
            {{"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC2"}},
            {{"bufferView": 2, "componentType": 5123, "count": 3, "type": "SCALAR"}}
        ],
        "meshes": [{{
            "primitives": [{{
                "attributes": {{"POSITION": 0, "TEXCOORD_0": 1}},
                "indices": 2
            }}]
        }}]
    }})", bin.size());

    test::expect_ok(vfs.write_bytes("/mem/tri.bin", bin.bytes()));
    test::expect_ok(vfs.write_text("/mem/tri.gltf", gltf_json));

    auto gltf_mesh = load_gltf_mesh(vfs, "/mem/tri.gltf");
    test::expect_ok(gltf_mesh);
    test::expect_eq(gltf_mesh->vertices.size(), 3u);
    test::expect_eq(gltf_mesh->indices.size(), 3u);
    test::expect_near(gltf_mesh->vertices[1].position.x, 1.0, 1e-5);
    test::expect_near(gltf_mesh->vertices[2].uv.y, 1.0, 1e-5);
    // 缺少 NORMAL 时应自动计算法线 (+Z)
    test::expect_near(gltf_mesh->vertices[0].normal.z, 1.0, 1e-4);

    // 合成对应的二进制 GLB（内嵌 JSON 与 BIN 块，4B 对齐）
    std::string glb_json = R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":68}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":24},{"buffer":0,"byteOffset":60,"byteLength":6}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},{"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"indices":2}]}]})";
    while ((glb_json.size() % 4u) != 0u) {
        glb_json.push_back(' ');
    }
    const u32 total_len = static_cast<u32>(12u + 8u + glb_json.size() + 8u + bin.size());
    io::ByteWriter glb{io::Endian::Little};
    glb.write_u32(0x46546C67u); // "glTF"
    glb.write_u32(2u);
    glb.write_u32(total_len);
    glb.write_u32(static_cast<u32>(glb_json.size()));
    glb.write_u32(0x4E4F534Au); // "JSON"
    glb.write_bytes(std::as_bytes(std::span{glb_json.data(), glb_json.size()}));
    glb.write_u32(static_cast<u32>(bin.size()));
    glb.write_u32(0x004E4942u); // "BIN\0"
    glb.write_bytes(bin.bytes());

    test::expect_ok(vfs.write_bytes("/mem/tri.glb", glb.bytes()));

    auto device = rhi::create_null_device("GltfAssetNull");
    AssetManager assets{*device, vfs};
    auto handle = assets.load_gltf_mesh("/mem/tri.glb");
    test::expect_ok(handle);
    const auto* gpu = assets.get_mesh(*handle);
    test::require_true(gpu != nullptr);
    test::expect_eq(gpu->vertex_count, 3u);
    test::expect_eq(gpu->index_count, 3u);

    auto tga_img = make_solid_image(2, 2, math::Color::green());
    auto tga_bytes = encode_tga(tga_img);
    test::require_true(tga_bytes.has_value());
    test::expect_ok(vfs.write_bytes("/mem/green.tga", *tga_bytes));
    auto tex_h = assets.load_texture("/mem/green.tga");
    test::expect_ok(tex_h);
    auto white_h = assets.white_texture();
    test::expect_ok(white_h);
    test::expect_eq(assets.texture_count(), 2u);
}};

} // namespace
