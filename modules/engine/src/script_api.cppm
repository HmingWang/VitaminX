// ============================================================================
// 模块分区：vx.engine:script_api（引擎完整脚本 API 绑定与 LuaLS 类型生成器）
// 功能：将场景实体、变换、反射属性、输入状态、物理射线、音频播放、骨骼动画、
//       粒子发射器、AI 寻路与自定义事件队列完整暴露给 vx.script，并提供基于
//       vx.reflect::TypeRegistry 与脚本函数文档元数据的 LuaLS（---@meta）类型
//       定义文件自动生成与 VFS 导出功能。
// 核心接口：
//   ScriptEventBus（emit/poll/pending_count/clear）
//   ScriptApiContext
//   parse_key_name(key_name)
//   bind_engine_script_api(engine, ctx)
//   generate_luals_definitions(engine, registry)
//   export_luals_definitions(engine, vfs, virtual_path, registry)
// 依赖：vx.core, vx.math, vx.io, vx.reflect, vx.ecs, vx.physics, vx.audio,
//       vx.platform, vx.script, :components, :assets, :animation, :particles,
//       :scene, :inspector
// 用法：
//   import vx.engine;
//   vx::engine::ScriptEventBus ev_bus;
//   vx::engine::bind_engine_script_api(scripts, {.scene = &scene, .script_events = &ev_bus});
//   auto meta = vx::engine::generate_luals_definitions(scripts);
// ============================================================================
export module vx.engine:script_api;

import std;
import vx.core;
import vx.math;
import vx.io;
import vx.reflect;
import vx.ecs;
import vx.physics;
import vx.audio;
import vx.platform;
import vx.script;
import :components;
import :assets;
import :animation;
import :particles;
import :scene;
import :combat;
import :world_streaming;
import :inspector;

export namespace vx::engine {

// 轻量脚本自定义事件队列（按事件名分组的 FIFO 负载队列，支持跨脚本解耦通信）
class ScriptEventBus {
public:
    void emit(std::string name, std::string payload = {});
    std::optional<std::string> poll(std::string_view name);
    usize pending_count(std::string_view name) const noexcept;
    void clear() noexcept;

private:
    std::unordered_map<std::string, std::deque<std::string>> queues_{};
};

// 绑定引擎脚本 API 所需的子系统上下文指针（均为非拥有引用，生命周期须长于 ScriptEngine）
struct ScriptApiContext {
    Scene* scene{nullptr};
    physics::PhysicsWorld* physics{nullptr};
    audio::AudioEngine* audio{nullptr};
    io::VirtualFileSystem* vfs{nullptr};
    AssetManager* assets{nullptr};
    platform::IWindow* window{nullptr};
    ScriptEventBus* script_events{nullptr};
    const platform::InputActionMap* actions{nullptr};
    CombatSystemState* combat{nullptr};
    SeamlessWorldManager* seamless_world{nullptr};
    const reflect::TypeRegistry* registry{&reflect::TypeRegistry::global()};
};

// 大小写不敏感地将按键名称字符串解析为 platform::KeyCode（如 "Space"、"W"、"F1"）
std::optional<platform::KeyCode> parse_key_name(std::string_view key_name) noexcept;

// 向脚本引擎注册完整的 VitaminX 引擎 API（含中文文档元数据，供 LuaLS 自动补全生成）
Status bind_engine_script_api(script::ScriptEngine& engine, ScriptApiContext ctx);

// 根据已注册的脚本函数文档与反射类型表生成 LuaLS 智能补全定义文本（---@meta）
std::string generate_luals_definitions(
    const script::ScriptEngine& engine,
    const reflect::TypeRegistry& registry = reflect::TypeRegistry::global());

// 生成 LuaLS 智能补全定义并写入 VFS 虚拟路径（如 "/workspace/editor/vx_api.lua"）
Status export_luals_definitions(
    const script::ScriptEngine& engine,
    io::VirtualFileSystem& vfs,
    std::string_view virtual_path,
    const reflect::TypeRegistry& registry = reflect::TypeRegistry::global());

} // namespace vx::engine
