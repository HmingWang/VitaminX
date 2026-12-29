module vx.engine;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.ecs;

namespace vx::engine {

namespace {

io::JsonValue vec3_to_json(math::Vec3 v) {
    io::JsonValue arr = io::JsonValue::array();
    arr.push(static_cast<f64>(v.x));
    arr.push(static_cast<f64>(v.y));
    arr.push(static_cast<f64>(v.z));
    return arr;
}

io::JsonValue quat_to_json(math::Quat q) {
    io::JsonValue arr = io::JsonValue::array();
    arr.push(static_cast<f64>(q.x));
    arr.push(static_cast<f64>(q.y));
    arr.push(static_cast<f64>(q.z));
    arr.push(static_cast<f64>(q.w));
    return arr;
}

Result<math::Vec3> json_to_vec3(const io::JsonValue& val) {
    const auto* arr = val.as_array();
    if (!arr || arr->size() != 3) {
        return err(ErrorCode::InvalidArgument, "JSON Vec3 字段必须是长度为 3 的数组");
    }
    auto x = (*arr)[0].as_f64();
    auto y = (*arr)[1].as_f64();
    auto z = (*arr)[2].as_f64();
    if (!x || !y || !z) {
        return err(ErrorCode::InvalidArgument, "JSON Vec3 元素必须是数值");
    }
    return math::Vec3{static_cast<f32>(*x), static_cast<f32>(*y), static_cast<f32>(*z)};
}

Result<math::Quat> json_to_quat(const io::JsonValue& val) {
    const auto* arr = val.as_array();
    if (!arr || arr->size() != 4) {
        return err(ErrorCode::InvalidArgument, "JSON Quat 字段必须是长度为 4 的数组");
    }
    auto x = (*arr)[0].as_f64();
    auto y = (*arr)[1].as_f64();
    auto z = (*arr)[2].as_f64();
    auto w = (*arr)[3].as_f64();
    if (!x || !y || !z || !w) {
        return err(ErrorCode::InvalidArgument, "JSON Quat 元素必须是数值");
    }
    return math::Quat{
        static_cast<f32>(*x),
        static_cast<f32>(*y),
        static_cast<f32>(*z),
        static_cast<f32>(*w),
    };
}

} // namespace

EntityBuilder& EntityBuilder::with_transform(const math::Transform& local) {
    auto& tf = scene_->world().emplace<TransformComponent>(entity_);
    tf.local = local;
    tf.dirty = true;
    return *this;
}

EntityBuilder& EntityBuilder::with_position(math::Vec3 pos) {
    if (auto* tf = scene_->world().try_get<TransformComponent>(entity_)) {
        tf->set_position(pos);
    } else {
        auto& created = scene_->world().emplace<TransformComponent>(entity_);
        created.set_position(pos);
    }
    return *this;
}

EntityBuilder& EntityBuilder::with_rotation(math::Quat rot) {
    if (auto* tf = scene_->world().try_get<TransformComponent>(entity_)) {
        tf->set_rotation(rot);
    } else {
        auto& created = scene_->world().emplace<TransformComponent>(entity_);
        created.set_rotation(rot);
    }
    return *this;
}

EntityBuilder& EntityBuilder::with_scale(math::Vec3 scale) {
    if (auto* tf = scene_->world().try_get<TransformComponent>(entity_)) {
        tf->set_scale(scale);
    } else {
        auto& created = scene_->world().emplace<TransformComponent>(entity_);
        created.set_scale(scale);
    }
    return *this;
}

EntityBuilder& EntityBuilder::with_parent(ecs::Entity parent) {
    (void)scene_->set_parent(entity_, parent);
    return *this;
}

EntityBuilder& EntityBuilder::with_camera(const CameraComponent& camera) {
    scene_->world().emplace<CameraComponent>(entity_, camera);
    return *this;
}

EntityBuilder& EntityBuilder::with_mesh(
    MeshHandle mesh,
    math::Color tint,
    bool visible,
    const math::Aabb& local_bounds) {
    scene_->world().emplace<MeshRendererComponent>(entity_, MeshRendererComponent{
        .mesh = mesh,
        .texture = TextureAssetHandle::invalid(),
        .tint = tint,
        .visible = visible,
    });
    if (local_bounds.is_valid()) {
        scene_->world().emplace<BoundsComponent>(entity_, BoundsComponent{local_bounds});
    }
    return *this;
}

EntityBuilder& EntityBuilder::with_velocity(const VelocityComponent& velocity) {
    scene_->world().emplace<VelocityComponent>(entity_, velocity);
    return *this;
}

EntityBuilder Scene::spawn(std::string name, const math::Transform& local) {
    const ecs::Entity entity = world_.create();
    world_.emplace<NameComponent>(entity, NameComponent{std::move(name)});
    world_.emplace<TransformComponent>(entity, TransformComponent{
        .local = local,
        .world_matrix = local.to_mat4(),
        .dirty = true,
    });
    return EntityBuilder{*this, entity};
}

bool Scene::is_ancestor(ecs::Entity candidate_ancestor, ecs::Entity node) const noexcept {
    ecs::Entity cur = node;
    while (cur.is_valid() && world_.alive(cur)) {
        if (cur == candidate_ancestor) {
            return true;
        }
        const auto* h = world_.try_get<HierarchyComponent>(cur);
        if (!h) {
            break;
        }
        cur = h->parent;
    }
    return false;
}

Status Scene::set_parent(ecs::Entity child, ecs::Entity parent) {
    if (!world_.alive(child) || !world_.alive(parent)) {
        return err(ErrorCode::NotFound, "set_parent 的父实体或子实体无效");
    }
    if (child == parent || is_ancestor(child, parent)) {
        return err(ErrorCode::InvalidArgument, "不能将实体设为自身或其后代的子节点（存在层级环路）");
    }

    detach_parent(child);

    // 先确保两个实体都已拥有 HierarchyComponent，再重新获取引用，
    // 防止第二次 emplace 触发底层 vector 扩容导致首个引用悬空
    if (!world_.has<HierarchyComponent>(child)) {
        world_.emplace<HierarchyComponent>(child);
    }
    if (!world_.has<HierarchyComponent>(parent)) {
        world_.emplace<HierarchyComponent>(parent);
    }

    auto& child_h = world_.get<HierarchyComponent>(child);
    auto& parent_h = world_.get<HierarchyComponent>(parent);
    child_h.parent = parent;
    parent_h.children.push_back(child);

    if (auto* tf = world_.try_get<TransformComponent>(child)) {
        tf->dirty = true;
    }
    return ok();
}

void Scene::detach_parent(ecs::Entity child) {
    if (!world_.alive(child)) {
        return;
    }
    auto* child_h = world_.try_get<HierarchyComponent>(child);
    if (!child_h || !child_h->parent.is_valid()) {
        return;
    }
    const ecs::Entity old_parent = child_h->parent;
    child_h->parent = ecs::Entity::invalid();

    if (world_.alive(old_parent)) {
        if (auto* parent_h = world_.try_get<HierarchyComponent>(old_parent)) {
            std::erase(parent_h->children, child);
        }
    }
    if (auto* tf = world_.try_get<TransformComponent>(child)) {
        tf->dirty = true;
    }
}

void Scene::collect_subtree(ecs::Entity entity, std::vector<ecs::Entity>& out) const {
    if (!world_.alive(entity)) {
        return;
    }
    out.push_back(entity);
    if (const auto* h = world_.try_get<HierarchyComponent>(entity)) {
        for (ecs::Entity child : h->children) {
            collect_subtree(child, out);
        }
    }
}

bool Scene::destroy_recursive(ecs::Entity entity) {
    if (!world_.alive(entity)) {
        return false;
    }
    detach_parent(entity);

    std::vector<ecs::Entity> to_destroy;
    collect_subtree(entity, to_destroy);
    // 逆序销毁保证先清理叶子子节点
    for (auto it = to_destroy.rbegin(); it != to_destroy.rend(); ++it) {
        (void)world_.destroy(*it);
    }
    return true;
}

ecs::Entity Scene::find_by_name(std::string_view name) const {
    ecs::Entity found = ecs::Entity::invalid();
    const auto* name_pool = world_.find_pool<NameComponent>();
    if (!name_pool) {
        return found;
    }
    const auto indices = name_pool->dense_indices();
    const auto values = name_pool->values();
    for (usize i = 0; i < indices.size(); ++i) {
        if (values[i].name == name) {
            const ecs::Entity e = world_.entity_from_index(indices[i]);
            if (e.is_valid()) {
                return e;
            }
        }
    }
    return found;
}

std::optional<ecs::Entity> Scene::find_primary_camera() const {
    const auto* cam_pool = world_.find_pool<CameraComponent>();
    if (!cam_pool) {
        return std::nullopt;
    }
    const auto indices = cam_pool->dense_indices();
    const auto values = cam_pool->values();
    std::optional<ecs::Entity> fallback;
    for (usize i = 0; i < indices.size(); ++i) {
        const ecs::Entity e = world_.entity_from_index(indices[i]);
        if (!e.is_valid()) {
            continue;
        }
        if (values[i].primary) {
            return e;
        }
        if (!fallback) {
            fallback = e;
        }
    }
    return fallback;
}

void Scene::update_subtree(ecs::Entity entity, const math::Mat4& parent_world, bool parent_dirty) {
    if (!world_.alive(entity)) {
        return;
    }
    bool current_dirty = parent_dirty;
    math::Mat4 world_mat = parent_world;

    if (auto* tf = world_.try_get<TransformComponent>(entity)) {
        if (tf->dirty || parent_dirty) {
            tf->world_matrix = parent_world * tf->local.to_mat4();
            tf->dirty = false;
            current_dirty = true;
        }
        world_mat = tf->world_matrix;
    }

    if (auto* h = world_.try_get<HierarchyComponent>(entity)) {
        for (ecs::Entity child : h->children) {
            update_subtree(child, world_mat, current_dirty);
        }
    }
}

void Scene::update_transforms() {
    std::vector<ecs::Entity> roots;
    const auto* tf_pool = world_.find_pool<TransformComponent>();
    if (!tf_pool) {
        return;
    }
    const auto indices = tf_pool->dense_indices();
    roots.reserve(indices.size());
    for (u32 idx : indices) {
        const ecs::Entity e = world_.entity_from_index(idx);
        if (!e.is_valid()) {
            continue;
        }
        const auto* h = world_.try_get<HierarchyComponent>(e);
        if (!h || !h->parent.is_valid() || !world_.alive(h->parent)) {
            roots.push_back(e);
        }
    }
    const math::Mat4 identity = math::Mat4::identity();
    for (ecs::Entity root : roots) {
        update_subtree(root, identity, false);
    }
}

io::JsonValue Scene::to_json() const {
    io::JsonValue root = io::JsonValue::object();
    io::JsonValue entities_arr = io::JsonValue::array();

    std::vector<ecs::Entity> ordered;
    std::unordered_map<u64, i64> entity_to_idx;

    const auto* tf_pool = world_.find_pool<TransformComponent>();
    if (tf_pool) {
        const auto indices = tf_pool->dense_indices();
        ordered.reserve(indices.size());
        for (u32 idx : indices) {
            const ecs::Entity e = world_.entity_from_index(idx);
            if (!e.is_valid()) {
                continue;
            }
            entity_to_idx.emplace(e.raw(), static_cast<i64>(ordered.size()));
            ordered.push_back(e);
        }
    }

    for (ecs::Entity e : ordered) {
        io::JsonValue item = io::JsonValue::object();

        if (const auto* name = world_.try_get<NameComponent>(e)) {
            item.set("name", name->name);
        }

        if (const auto* tf = world_.try_get<TransformComponent>(e)) {
            io::JsonValue tf_obj = io::JsonValue::object();
            tf_obj.set("position", vec3_to_json(tf->local.position));
            tf_obj.set("rotation", quat_to_json(tf->local.rotation));
            tf_obj.set("scale", vec3_to_json(tf->local.scale));
            item.set("transform", std::move(tf_obj));
        }

        i64 parent_index = -1;
        if (const auto* h = world_.try_get<HierarchyComponent>(e); h && h->parent.is_valid()) {
            if (auto it = entity_to_idx.find(h->parent.raw()); it != entity_to_idx.end()) {
                parent_index = it->second;
            }
        }
        item.set("parent", parent_index);

        if (const auto* cam = world_.try_get<CameraComponent>(e)) {
            io::JsonValue cam_obj = io::JsonValue::object();
            cam_obj.set("projection", static_cast<i64>(cam->projection));
            cam_obj.set("fov_y_deg", static_cast<f64>(cam->fov_y_deg));
            cam_obj.set("ortho_size", static_cast<f64>(cam->ortho_size));
            cam_obj.set("near_plane", static_cast<f64>(cam->near_plane));
            cam_obj.set("far_plane", static_cast<f64>(cam->far_plane));
            cam_obj.set("flip_y_for_vulkan", cam->flip_y_for_vulkan);
            cam_obj.set("primary", cam->primary);
            item.set("camera", std::move(cam_obj));
        }

        if (const auto* vel = world_.try_get<VelocityComponent>(e)) {
            io::JsonValue vel_obj = io::JsonValue::object();
            vel_obj.set("linear", vec3_to_json(vel->linear));
            vel_obj.set("angular_euler", vec3_to_json(vel->angular_euler));
            item.set("velocity", std::move(vel_obj));
        }

        entities_arr.push(std::move(item));
    }

    root.set("version", 1);
    root.set("entities", std::move(entities_arr));
    return root;
}

Status Scene::from_json(const io::JsonValue& root) {
    const auto* entities_val = root.find("entities");
    if (!entities_val || !entities_val->is_array()) {
        return err(ErrorCode::InvalidArgument, "场景 JSON 缺少 entities 数组");
    }
    const auto& entities_arr = *entities_val->as_array();

    clear();
    std::vector<ecs::Entity> created;
    std::vector<i64> parent_indices;
    created.reserve(entities_arr.size());
    parent_indices.reserve(entities_arr.size());

    for (const auto& item : entities_arr) {
        if (!item.is_object()) {
            return err(ErrorCode::InvalidArgument, "场景 JSON 实体项必须是对象");
        }
        std::string name;
        if (const auto* name_val = item.find("name")) {
            if (auto s = name_val->as_string()) {
                name = std::string{*s};
            }
        }
        math::Transform local = math::Transform::identity();
        if (const auto* tf_val = item.find("transform"); tf_val && tf_val->is_object()) {
            if (const auto* p = tf_val->find("position")) {
                auto v = json_to_vec3(*p);
                if (!v) return std::unexpected(v.error());
                local.position = *v;
            }
            if (const auto* r = tf_val->find("rotation")) {
                auto q = json_to_quat(*r);
                if (!q) return std::unexpected(q.error());
                local.rotation = *q;
            }
            if (const auto* s = tf_val->find("scale")) {
                auto v = json_to_vec3(*s);
                if (!v) return std::unexpected(v.error());
                local.scale = *v;
            }
        }

        const ecs::Entity e = spawn(std::move(name), local).entity();

        if (const auto* cam_val = item.find("camera"); cam_val && cam_val->is_object()) {
            CameraComponent cam{};
            if (const auto* proj = cam_val->find("projection")) {
                if (auto v = proj->as_i64()) {
                    cam.projection = static_cast<ProjectionType>(*v);
                }
            }
            if (const auto* fov = cam_val->find("fov_y_deg")) {
                if (auto v = fov->as_f64()) cam.fov_y_deg = static_cast<f32>(*v);
            }
            if (const auto* os = cam_val->find("ortho_size")) {
                if (auto v = os->as_f64()) cam.ortho_size = static_cast<f32>(*v);
            }
            if (const auto* np = cam_val->find("near_plane")) {
                if (auto v = np->as_f64()) cam.near_plane = static_cast<f32>(*v);
            }
            if (const auto* fp = cam_val->find("far_plane")) {
                if (auto v = fp->as_f64()) cam.far_plane = static_cast<f32>(*v);
            }
            if (const auto* fy = cam_val->find("flip_y_for_vulkan")) {
                if (auto v = fy->as_bool()) cam.flip_y_for_vulkan = *v;
            }
            if (const auto* pr = cam_val->find("primary")) {
                if (auto v = pr->as_bool()) cam.primary = *v;
            }
            world_.emplace<CameraComponent>(e, cam);
        }

        if (const auto* vel_val = item.find("velocity"); vel_val && vel_val->is_object()) {
            VelocityComponent vel{};
            if (const auto* l = vel_val->find("linear")) {
                auto v = json_to_vec3(*l);
                if (!v) return std::unexpected(v.error());
                vel.linear = *v;
            }
            if (const auto* a = vel_val->find("angular_euler")) {
                auto v = json_to_vec3(*a);
                if (!v) return std::unexpected(v.error());
                vel.angular_euler = *v;
            }
            world_.emplace<VelocityComponent>(e, vel);
        }

        i64 parent_idx = -1;
        if (const auto* p_val = item.find("parent")) {
            if (auto v = p_val->as_i64()) {
                parent_idx = *v;
            }
        }
        created.push_back(e);
        parent_indices.push_back(parent_idx);
    }

    for (usize i = 0; i < created.size(); ++i) {
        const i64 p = parent_indices[i];
        if (p >= 0 && static_cast<usize>(p) < created.size()) {
            if (auto st = set_parent(created[i], created[static_cast<usize>(p)]); !st) {
                return st;
            }
        }
    }

    update_transforms();
    return ok();
}

void Scene::clear() {
    world_.clear();
}

} // namespace vx::engine
