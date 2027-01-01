module;
#include <ufbx.h>

module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.io;

namespace vx::engine {
namespace {

math::Vec3 to_vector(ufbx_vec3 v) {
    return {static_cast<f32>(v.x), static_cast<f32>(v.y), static_cast<f32>(v.z)};
}

math::Quat to_rotation(ufbx_quat q) {
    return math::Quat{static_cast<f32>(q.x), static_cast<f32>(q.y),
                      static_cast<f32>(q.z), static_cast<f32>(q.w)}.normalize();
}

std::string fbx_error(const ufbx_error& error) {
    char message[512]{};
    ufbx_format_error(message, sizeof(message), &error);
    return std::format("FBX 读取失败：{}", message);
}

std::string text_of(ufbx_string value) {
    return value.length ? std::string{value.data, value.length} : std::string{};
}

math::Mat4 matrix_of(const ufbx_matrix& source) {
    auto out = math::Mat4::identity();
    for (usize i = 0; i < 4; ++i) {
        const auto v = to_vector(source.cols[i]);
        out.cols[i] = {v.x, v.y, v.z, i == 3 ? 1.f : 0.f};
    }
    return out;
}

struct FbxMaterials {
    const io::VirtualFileSystem& vfs;
    std::string directory;
    SkeletonAsset& asset;
    bool& external;
    std::unordered_map<u32, i32> loaded{};

    i32 image(const ufbx_material_map& map) {
        const auto* tex = map.texture;
        if (!tex || !map.texture_enabled) return -1;
        if (tex->file_textures.count) tex = tex->file_textures[0];
        if (auto it = loaded.find(tex->typed_id); it != loaded.end()) return it->second;
        auto& index = loaded[tex->typed_id];
        index = -1;
        auto name = text_of(tex->relative_filename);
        if (name.empty()) name = text_of(tex->filename);
        if (name.empty()) name = text_of(tex->absolute_filename);
        std::ranges::replace(name, '\\', '/');
        std::vector<byte> bytes;
        std::span<const byte> data{static_cast<const byte*>(tex->content.data), tex->content.size};
        if (data.empty()) {
            // 仅在模型目录内查找，不访问 FBX 记录的机器绝对路径。
            external = true;
            const auto file = name.substr(name.rfind('/') + 1);
            if (file.empty() || file == ".." || file.contains(':')) return -1;
            for (const auto& rel : {name, file, "Textures/" + file, "textures/" + file}) {
                if (rel.contains("..") || rel.contains(':') || rel.starts_with('/')) continue;
                if (auto raw = vfs.read_bytes(directory + rel)) {
                    asset.external_images.push_back(directory + rel);
                    bytes = std::move(*raw);
                    data = bytes;
                    break;
                }
            }
        }
        if (!data.empty()) {
            if (auto decoded = decode_image_auto(data, name)) {
                index = static_cast<i32>(asset.images.size());
                asset.images.push_back(std::move(*decoded));
                return index;
            }
        }
        log::warn("FBX 贴图缺失或无法解码：{}", name);
        return -1;
    }

    SkinnedSubMesh read(const ufbx_material* material) {
        SkinnedSubMesh sm{};
        if (!material) return sm;
        const auto& p = material->pbr;
        if (p.base_color.has_value) {
            const auto c = to_vector(p.base_color.value_vec3);
            sm.base_color = {c.x, c.y, c.z, 1.f};
        }
        if (p.opacity.has_value) sm.base_color.a = static_cast<f32>(p.opacity.value_real);
        if (p.metalness.has_value) sm.metallic = static_cast<f32>(p.metalness.value_real);
        if (p.roughness.has_value) sm.roughness = static_cast<f32>(p.roughness.value_real);
        sm.albedo_image = image(p.base_color);
        sm.normal_image = image(p.normal_map);
        sm.emissive_image = image(p.emission_color);
        if (sm.emissive_image >= 0) sm.emissive_strength = 1.f;
        sm.shading_model = classify_character_shading_model(text_of(material->name), sm.metallic);
        sm.double_sided = material->features.double_sided.enabled;
        if (sm.base_color.a < 0.999f) sm.alpha_mode = AlphaMode::Blend;
        else if (sm.albedo_image >= 0) {
            const auto& pixels = asset.images[static_cast<usize>(sm.albedo_image)].rgba8;
            for (usize i = 3; i < pixels.size(); i += 4) {
                if (pixels[i] < 250) {
                    sm.alpha_mode = AlphaMode::Mask;
                    sm.double_sided = true;
                    break;
                }
            }
        }
        return sm;
    }
};

struct Influence {
    std::array<u32, 8> bones{};
    std::array<f32, 8> weights{};
    usize count{};
};

Influence influences(const ufbx_skin_deformer* skin, u32 vertex, u32 fallback,
                     const std::vector<i32>& indices) {
    Influence out{};
    f32 total = 0;
    if (skin && vertex < skin->vertices.count) {
        const auto& range = skin->vertices[vertex];
        for (usize i = 0; i < range.num_weights && out.count < 8; ++i) {
            const auto& weight = skin->weights[range.weight_begin + i];
            const auto* bone = skin->clusters[weight.cluster_index]->bone_node;
            if (!bone || indices[bone->typed_id] < 0 || !(weight.weight > 0)) continue;
            out.bones[out.count] = static_cast<u32>(indices[bone->typed_id]);
            out.weights[out.count] = static_cast<f32>(weight.weight);
            total += out.weights[out.count++];
        }
    }
    if (total > 0 && std::isfinite(total)) {
        for (usize i = 0; i < out.count; ++i) out.weights[i] /= total;
    } else {
        out.count = 1;
        out.bones[0] = fallback;
        out.weights[0] = 1;
    }
    return out;
}

Status read_meshes(const ufbx_scene& scene, const std::vector<i32>& indices, FbxMaterials& materials) {
    auto& asset = materials.asset;
    auto& joints = asset.skeleton.joints;
    std::unordered_map<std::string, usize> morphs;
    // 刚性附件使用节点变换，蒙皮顶点使用绑定时的骨骼世界矩阵。
    for (const auto* node : scene.nodes) {
        if (indices[node->typed_id] < 0) continue;
        auto& j = joints[static_cast<usize>(indices[node->typed_id])];
        j.inverse_bind_matrix = matrix_of(node->node_to_world).inverse().value_or(math::Mat4::identity());
    }
    for (const auto* node : scene.nodes) {
        if (!node->mesh || !node->mesh->num_triangles || indices[node->typed_id] < 0) continue;
        const auto& mesh = *node->mesh;
        if (mesh.num_triangles > (32'000'000 - asset.indices.size()) / 3)
            return err(ErrorCode::Unsupported, "FBX 三角形数量超过限制");
        const auto* skin = mesh.skin_deformers.count ? mesh.skin_deformers[0] : nullptr;
        auto transform = node->geometry_to_world;
        if (skin && skin->clusters.count) {
            const auto* first = skin->clusters[0];
            transform = ufbx_matrix_mul(&first->bind_to_world, &first->geometry_to_bone);
            for (const auto* cluster : skin->clusters) {
                if (!cluster->bone_node) continue;
                const auto id = indices[cluster->bone_node->typed_id];
                if (id < 0) continue;
                auto inverse = matrix_of(cluster->bind_to_world).inverse();
                if (!inverse) return err(ErrorCode::InvalidArgument, "FBX 骨骼绑定矩阵不可逆");
                joints[static_cast<usize>(id)].inverse_bind_matrix = *inverse;
            }
        }
        const auto normal_matrix = ufbx_matrix_for_normals(&transform);
        const bool mirrored = ufbx_matrix_determinant(&transform) < 0;
        std::vector<std::pair<usize, const ufbx_blend_shape*>> shapes;
        for (auto* blend : mesh.blend_deformers) {
            for (auto* channel : blend->channels) {
                if (!channel->target_shape) continue;
                auto name = text_of(channel->name);
                if (name.empty()) name = text_of(channel->target_shape->name);
                auto [it, added] = morphs.emplace(name, asset.morph_targets.size());
                if (added) asset.morph_targets.push_back({name, static_cast<f32>(channel->weight), {}});
                shapes.emplace_back(it->second, channel->target_shape);
            }
        }
        std::vector<u32> corners(mesh.max_face_triangles * 3);
        for (const auto& part : mesh.material_parts) {
            if (!part.num_triangles) continue;
            const auto meta = materials.read(part.index < node->materials.count ? node->materials[part.index] : nullptr);
            auto sm = meta;
            sm.index_offset = static_cast<u32>(asset.indices.size());
            std::unordered_map<u32, u32> vertices;
            std::array<i32, kMaxSkinJoints> palette{};
            palette.fill(-1);
            auto flush = [&] {
                sm.index_count = static_cast<u32>(asset.indices.size()) - sm.index_offset;
                if (sm.index_count) asset.submeshes.push_back(std::move(sm));
                sm = meta;
                sm.index_offset = static_cast<u32>(asset.indices.size());
                vertices.clear();
                palette.fill(-1);
            };
            for (u32 face_id : part.face_indices) {
                const auto face = mesh.faces[face_id];
                if (face.num_indices < 3) continue;
                const usize triangles = ufbx_triangulate_face(corners.data(), corners.size(), &mesh, face);
                for (usize t = 0; t < triangles * 3; t += 3) {
                    if (mirrored) std::swap(corners[t+1], corners[t+2]);
                    std::array<Influence, 3> weights{};
                    usize needed = 0;
                    for (usize c = 0; c < 3; ++c) {
                        weights[c] = influences(skin, mesh.vertex_indices[corners[t+c]],
                            static_cast<u32>(indices[node->typed_id]), indices);
                        for (usize k = 0; k < weights[c].count; ++k)
                            if (palette[weights[c].bones[k]] < 0) ++needed;
                    }
                    // 按整三角形划分局部骨骼表，跨批次重新生成顶点及其形态键。
                    if (sm.palette.size() + needed > kDrawSkinJoints) flush();
                    for (usize c = 0; c < 3; ++c) {
                        const u32 ix = corners[t+c];
                        auto [it, added] = vertices.emplace(ix, static_cast<u32>(asset.vertices.size()));
                        asset.indices.push_back(it->second);
                        if (!added) continue;
                        if (asset.vertices.size() >= 8'000'000)
                            return err(ErrorCode::Unsupported, "FBX 顶点数量超过限制");
                        const auto vi = mesh.vertex_indices[ix];
                        auto& v = asset.vertices.emplace_back();
                        v.position = to_vector(ufbx_transform_position(&transform, mesh.vertices[vi]));
                        asset.bounds.expand(v.position);
                        if (mesh.vertex_normal.exists)
                            v.normal = math::normalize_safe(to_vector(ufbx_transform_direction(&normal_matrix,
                                ufbx_get_vertex_vec3(&mesh.vertex_normal, ix))), math::Vec3::up());
                        if (mesh.vertex_uv.exists) {
                            const auto uv = ufbx_get_vertex_vec2(&mesh.vertex_uv, ix);
                            v.uv = {static_cast<f32>(uv.x), 1.f - static_cast<f32>(uv.y)};
                        }
                        if (mesh.vertex_tangent.exists && mesh.vertex_bitangent.exists) {
                            const auto tangent = math::normalize_safe(to_vector(ufbx_transform_direction(
                                &transform, ufbx_get_vertex_vec3(&mesh.vertex_tangent, ix))), math::Vec3::zero());
                            const auto bitangent = to_vector(ufbx_transform_direction(
                                &transform, ufbx_get_vertex_vec3(&mesh.vertex_bitangent, ix)));
                            // 纹理 V 轴翻转后副切线方向也随之反转。
                            const auto sign = math::dot(math::cross(v.normal, tangent), bitangent) > 0 ? -1.f : 1.f;
                            v.tangent = {tangent.x, tangent.y, tangent.z, sign};
                        }
                        if (mesh.vertex_color.exists) {
                            const auto col = ufbx_get_vertex_vec4(&mesh.vertex_color, ix);
                            v.color = {static_cast<f32>(col.x), static_cast<f32>(col.y),
                                       static_cast<f32>(col.z), static_cast<f32>(col.w)};
                        }
                        for (usize k = 0; k < weights[c].count; ++k) {
                            const u32 bone = weights[c].bones[k];
                            auto& local = palette[bone];
                            if (local < 0) {
                                local = static_cast<i32>(sm.palette.size());
                                sm.palette.push_back(bone);
                            }
                            auto& ids = k < 4 ? v.joint_indices : v.extra_indices;
                            auto& values = k < 4 ? v.joint_weights : v.extra_weights;
                            ids[k % 4] = static_cast<f32>(local);
                            values[k % 4] = weights[c].weights[k];
                        }
                        for (auto [target, shape] : shapes) {
                            const u32 delta = ufbx_get_blend_shape_offset_index(shape, vi);
                            if (delta >= shape->position_offsets.count) continue;
                            MorphDelta d{};
                            d.vertex_index = it->second;
                            d.position_delta = to_vector(ufbx_transform_direction(&transform, shape->position_offsets[delta]));
                            if (delta < shape->normal_offsets.count)
                                d.normal_delta = to_vector(ufbx_transform_direction(&normal_matrix, shape->normal_offsets[delta]));
                            asset.morph_targets[target].deltas.push_back(d);
                        }
                    }
                }
            }
            flush();
        }
    }
    if (asset.indices.empty())
        return err(ErrorCode::InvalidArgument, "FBX 没有角色网格。纯动作文件请在外部动画管理中导入");
    return ok();
}

// Mixamo 单动作通常只标记为 mixamo.com。保留原始轨迹，额外提供控制器使用的原地动作。
void prepare_mixamo(SkeletonAsset& asset, std::string_view path) {
    if (asset.clips.size() != 1 || asset.clips.front().name != "mixamo.com") return;
    path.remove_prefix(path.rfind('/') + 1);
    std::string stem{path.substr(0, path.rfind('.'))};
    if (stem.empty()) return;
    asset.clips.front().name = stem;
    for (char& c : stem) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const bool walk = stem == "walk" || stem == "walking";
    if (!walk && stem != "running" && stem != "run") return;

    auto in_place = asset.clips.front();
    in_place.name = walk ? "Walk" : "Run";
    std::array<math::Mat4, kMaxSkinJoints> palette{}, poses{};
    evaluate_animation_ex(asset.skeleton, {}, 0, palette, &poses);
    for (auto& channel : in_place.channels) {
        const auto& bone = asset.skeleton.joints[channel.joint_index];
        if (!bone.name.ends_with("Hips") || channel.positions.size() < 2) continue;
        const auto parent = bone.parent_index < 0 ? math::Mat4::identity() :
            poses[static_cast<usize>(bone.parent_index)];
        const auto inverse = parent.inverse();
        const auto span = channel.pos_times.back() - channel.pos_times.front();
        if (!inverse || span <= 0) continue;
        auto drift = parent.transform_vector(channel.positions.back() - channel.positions.front());
        drift.y = 0;
        const auto offset = inverse->transform_vector(drift);
        for (usize i = 0; i < channel.positions.size(); ++i)
            channel.positions[i] -= offset * ((channel.pos_times[i] - channel.pos_times.front()) / span);
    }
    asset.clips.front().name += " (原始位移)";
    asset.clips.insert(asset.clips.begin(), std::move(in_place));
    SkeletonAsset defaults{};
    defaults.skeleton = asset.skeleton;
    if (bind_default_humanoid_clips(defaults)) {
        for (auto& clip : defaults.clips)
            if (clip.name == "Stand" || clip.name == "Idle") asset.clips.push_back(std::move(clip));
    }
}

Result<SkeletonAsset> decode_fbx(const io::VirtualFileSystem& vfs, std::string_view path,
                                 std::span<const byte> bytes, bool model, bool& external) {
    ufbx_load_opts opts{};
    opts.file_format = UFBX_FILE_FORMAT_FBX;
    opts.ignore_geometry = !model;
    opts.generate_missing_normals = model;
    opts.ignore_embedded = !model;
    opts.load_external_files = false;
    opts.target_axes = ufbx_axes_right_handed_y_up;
    opts.target_unit_meters = 1.0;
    opts.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
    opts.node_depth_limit = 256;
    opts.temp_allocator.memory_limit = opts.result_allocator.memory_limit = (model ? 1024u : 256u) << 20;
    ufbx_error error{};
    std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)> scene{
        ufbx_load_memory(bytes.data(), bytes.size(), &opts, &error), ufbx_free_scene};
    if (!scene) return err(ErrorCode::InvalidArgument, fbx_error(error));

    // 跳过虚拟根节点，保留骨架父级的辅助变换。无蒙皮文件也能从节点恢复层级。
    SkeletonAsset result;
    auto& joints = result.skeleton.joints;
    if (scene->nodes.count > kMaxSkinJoints + 1)
        return err(ErrorCode::Unsupported, "FBX 节点数超出骨架容量");
    std::vector<i32> indices(scene->nodes.count, -1);
    for (const auto* node : scene->nodes) {
        if (node == scene->root_node) continue;
        indices[node->typed_id] = static_cast<i32>(joints.size());
        auto& joint = joints.emplace_back();
        joint.name.assign(node->name.data, node->name.length);
        const auto& local = node->local_transform;
        joint.rest_local.position = to_vector(local.translation);
        joint.rest_local.rotation = to_rotation(local.rotation);
        joint.rest_local.scale = to_vector(local.scale);
    }
    for (const auto* node : scene->nodes) {
        if (node == scene->root_node || !node->parent) continue;
        joints[static_cast<usize>(indices[node->typed_id])].parent_index = indices[node->parent->typed_id];
    }

    if (model) {
        FbxMaterials materials{vfs, std::string{path.substr(0, path.rfind('/') + 1)}, result, external};
        if (auto st = read_meshes(*scene, indices, materials); !st) return std::unexpected(st.error());
    }

    // 由 ufbx 烘焙分轴曲线、预旋转和动画层，保持各通道自身的关键帧时间。
    ufbx_bake_opts bake{};
    bake.resample_rate = 60.0;
    bake.temp_allocator.memory_limit = bake.result_allocator.memory_limit = 128u << 20;
    std::unordered_set<std::string> names;
    usize remaining = 8'000'000;
    for (const auto* stack : scene->anim_stacks) {
        std::unique_ptr<ufbx_baked_anim, decltype(&ufbx_free_baked_anim)> motion{
            ufbx_bake_anim(scene.get(), stack->anim, &bake, &error), ufbx_free_baked_anim};
        if (!motion) return err(ErrorCode::InvalidArgument, fbx_error(error));
        if (!motion->nodes.count) continue;
        const double start = motion->key_time_min;
        const double duration = motion->key_time_max - start;
        if (!(duration > 0.0 && duration < 86400.0)) continue;
        AnimationClip clip{};
        clip.duration = static_cast<f32>(duration);
        for (const auto& track : motion->nodes) {
            const auto index = indices[track.typed_id];
            if (index < 0) continue;
            const auto count = track.translation_keys.count + track.rotation_keys.count + track.scale_keys.count;
            if (!count) continue;
            if (count > remaining) return err(ErrorCode::Unsupported, "FBX 动画关键帧过多");
            remaining -= count;
            auto& ch = clip.channels.emplace_back();
            ch.joint_index = static_cast<u32>(index);
            for (const auto& k : track.translation_keys) {
                ch.pos_times.push_back(static_cast<f32>(k.time - start));
                ch.positions.push_back(to_vector(k.value));
            }
            for (const auto& k : track.rotation_keys) {
                ch.rot_times.push_back(static_cast<f32>(k.time - start));
                ch.rotations.push_back(to_rotation(k.value));
            }
            for (const auto& k : track.scale_keys) {
                ch.scale_times.push_back(static_cast<f32>(k.time - start));
                ch.scales.push_back(to_vector(k.value));
            }
        }
        if (clip.channels.empty()) continue;
        clip.name.assign(stack->name.data, stack->name.length);
        if (clip.name.empty()) clip.name = "动作";
        const auto base = clip.name;
        for (usize n = 2; !names.insert(clip.name).second; ++n)
            clip.name = std::format("{}_{}", base, n);
        result.clips.push_back(std::move(clip));
    }
    if (model) {
        prepare_mixamo(result, path);
        if (result.clips.empty()) bind_default_humanoid_clips(result);
        if (result.clips.empty()) result.clips.push_back(AnimationClip{.name = "Bind"});
        for (usize i = 0; i < result.clips.size(); ++i) {
            auto name = result.clips[i].name;
            for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (name.starts_with("idle") || name.starts_with("stand")) {
                result.default_clip_index = i;
                break;
            }
        }
        calibrate_character_skin_submeshes(result);
        return result;
    }
    if (result.clips.empty()) return err(ErrorCode::InvalidArgument, "FBX 中没有可用的骨骼动作");
    if (result.clips.size() == 1) {
        path.remove_prefix(path.rfind('/') + 1);
        result.clips.front().name = path.substr(0, path.rfind('.'));
    }
    return result;
}
} // namespace

Result<SkeletonAsset> load_fbx_animation_library(const io::VirtualFileSystem& vfs, std::string_view path) {
    auto bytes = vfs.read_bytes(path);
    if (!bytes) return std::unexpected(bytes.error());
    bool external = false;
    return decode_fbx(vfs, path, *bytes, false, external);
}

Result<SkeletonAsset> load_fbx_skinned_asset(const io::VirtualFileSystem& vfs, std::string_view path) {
    auto bytes = vfs.read_bytes(path);
    if (!bytes) return std::unexpected(bytes.error());
    bool external = false;
    return decode_fbx(vfs, path, *bytes, true, external);
}

Result<SkeletonAsset> decode_fbx_character(const io::VirtualFileSystem& vfs, std::string_view path,
                                           std::span<const byte> bytes, bool& external) {
    return decode_fbx(vfs, path, bytes, true, external);
}
} // namespace vx::engine
