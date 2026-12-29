// ============================================================================
// 模块分区：vx.engine:inspector（基于 vx.reflect 的实时属性检查器）
// 功能：对已注册反射信息的组件及场景实体执行运行时属性快照、字符串格式化与
//       实时编辑（支持 bool/整数/浮点/字符串/Vec3/Color），并支持导出为 JSON DOM，
//       为调试 HUD 与未来可视化编辑器提供零侵入的检视后端。
// 核心接口：
//   InspectedProperty, InspectedComponent, EntityInspection
//   ReflectInspector（inspect_component/set_property_from_string/inspect_entity/edit_entity_property/to_json）
// 依赖：vx.core, vx.text, vx.math, vx.io, vx.reflect, vx.ecs, :components, :scene
// 用法：
//   import vx.engine;
//   auto snap = vx::engine::ReflectInspector::inspect_entity(scene, entity);
//   vx::engine::ReflectInspector::edit_entity_property(scene, entity, "PointLightComponent", "intensity", "6.5");
// ============================================================================
export module vx.engine:inspector;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.reflect;
import vx.ecs;
import vx.audio;
import vx.ui;
import :components;
import :assets;
import :scene;

export namespace vx::engine {

// 单个反射属性快照
struct InspectedProperty {
    std::string name{};
    reflect::PropertyKind kind{reflect::PropertyKind::Unknown};
    std::string value_text{};
    bool read_only{false};
};

// 单个组件检查快照
struct InspectedComponent {
    std::string type_name{};
    std::vector<InspectedProperty> properties{};
};

// 整实体反射检查快照
struct EntityInspection {
    ecs::Entity entity{ecs::Entity::invalid()};
    std::string name{};
    math::Vec3 local_position{math::Vec3::zero()};
    math::Vec3 world_position{math::Vec3::zero()};
    std::vector<InspectedComponent> components{};
};

// 基于 vx.reflect 的实时属性检查与编辑工具类
class ReflectInspector {
public:
    static InspectedComponent inspect_component(
        const reflect::TypeInfo& type,
        const void* instance);

    static Status set_property_from_string(
        const reflect::TypeInfo& type,
        void* instance,
        std::string_view prop_name,
        std::string_view value_text);

    static Result<EntityInspection> inspect_entity(
        const Scene& scene,
        ecs::Entity entity,
        const reflect::TypeRegistry& registry = reflect::TypeRegistry::global());

    static Status edit_entity_property(
        Scene& scene,
        ecs::Entity entity,
        std::string_view component_type,
        std::string_view prop_name,
        std::string_view value_text,
        const reflect::TypeRegistry& registry = reflect::TypeRegistry::global());

    static io::JsonValue to_json(const EntityInspection& inspection);

    // 使用 vx.ui 渲染可拖拽、可实时编辑属性的中文反射检查器窗口
    static void draw_ui(
        ui::UiContext& ui,
        Scene& scene,
        ecs::Entity& selected_entity,
        std::span<const ecs::Entity> candidates,
        bool* open = nullptr,
        const reflect::TypeRegistry& registry = reflect::TypeRegistry::global());

    // 在已有面板内直接绘制选中实体的完整编辑器检查器（含欧拉角旋转、资源拖放、音效试听与增删组件）
    static void draw_entity_inspector(
        ui::UiContext& ui,
        Scene& scene,
        ecs::Entity selected_entity,
        AssetManager* assets = nullptr,
        audio::AudioEngine* audio = nullptr,
        const io::VirtualFileSystem* vfs = nullptr,
        const reflect::TypeRegistry& registry = reflect::TypeRegistry::global());
};

} // namespace vx::engine
