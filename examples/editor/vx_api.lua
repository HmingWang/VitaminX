---@meta
-- ============================================================================
-- VitaminX 引擎 LuaLS 智能补全定义文件（由 vx.engine:script_api 自动生成）
-- 将本文件置于脚本工作区目录（如 examples/editor/），VS Code Lua 插件将自动
-- 提供完整的 API 参数提示、返回类型校验与反射组件字段文档。
-- ============================================================================

---@class VxVec3 三维向量（Lua 表形式）
---@field x number
---@field y number
---@field z number

---@alias VxKeyName
---| '"A"' 
---| '"B"' 
---| '"C"' 
---| '"D"' 
---| '"E"' 
---| '"F"' 
---| '"G"' 
---| '"H"' 
---| '"I"' 
---| '"J"' 
---| '"K"' 
---| '"L"' 
---| '"M"' 
---| '"N"' 
---| '"O"' 
---| '"P"' 
---| '"Q"' 
---| '"R"' 
---| '"S"' 
---| '"T"' 
---| '"U"' 
---| '"V"' 
---| '"W"' 
---| '"X"' 
---| '"Y"' 
---| '"Z"' 
---| '"0"' 
---| '"1"' 
---| '"2"' 
---| '"3"' 
---| '"4"' 
---| '"5"' 
---| '"6"' 
---| '"7"' 
---| '"8"' 
---| '"9"' 
---| '"F1"' 
---| '"F2"' 
---| '"F3"' 
---| '"F4"' 
---| '"F5"' 
---| '"F6"' 
---| '"F7"' 
---| '"F8"' 
---| '"F9"' 
---| '"F10"' 
---| '"F11"' 
---| '"F12"' 
---| '"Space"' 
---| '"Enter"' 
---| '"Escape"' 
---| '"Tab"' 
---| '"Backspace"' 
---| '"Up"' 
---| '"Down"' 
---| '"Left"' 
---| '"Right"' 
---| '"LeftShift"' 
---| '"RightShift"' 
---| '"LeftCtrl"' 
---| '"RightCtrl"' 
---| '"LeftAlt"' 
---| '"RightAlt"' 
---| '"Delete"' 
---| '"Home"' 
---| '"End"' 
---| '"PageUp"' 
---| '"PageDown"' 

-- ----------------------------------------------------------------------------
-- 已注册的反射组件类型（用于 vx_get_prop / vx_set_prop 参考）
-- ----------------------------------------------------------------------------

---@class AudioListenerComponent 完整反射名：vx::engine::AudioListenerComponent
---@field primary boolean

---@class AudioSourceComponent 完整反射名：vx::engine::AudioSourceComponent
---@field clip_asset string
---@field volume number
---@field pitch number
---@field looping boolean
---@field spatial boolean
---@field play_on_start boolean
---@field min_distance number
---@field max_distance number

---@class BoneSocketComponent 完整反射名：vx::engine::BoneSocketComponent
---@field target_name string
---@field bone_name string
---@field local_offset VxVec3
---@field local_euler_deg VxVec3
---@field enabled boolean

---@class CameraComponent 完整反射名：vx::engine::CameraComponent
---@field fov_y_deg number
---@field ortho_size number
---@field near_plane number
---@field far_plane number
---@field flip_y_for_vulkan boolean
---@field primary boolean

---@class MeshRendererComponent 完整反射名：vx::engine::MeshRendererComponent
---@field visible boolean
---@field tint string
---@field metallic number
---@field roughness number
---@field ao number
---@field emissive_strength number
---@field normal_scale number

---@class NameComponent 完整反射名：vx::engine::NameComponent
---@field name string

---@class NavAgentComponent 完整反射名：vx::engine::NavAgentComponent
---@field enabled boolean
---@field move_speed number
---@field arrival_radius number
---@field loop_patrol boolean
---@field target_position VxVec3

---@class ParticleEmitterComponent 完整反射名：vx::engine::ParticleEmitterComponent
---@field enabled boolean
---@field emit_rate number
---@field spread number
---@field start_size number
---@field end_size number
---@field base_velocity VxVec3
---@field gravity VxVec3
---@field start_color string
---@field end_color string

---@class PointLightComponent 完整反射名：vx::engine::PointLightComponent
---@field color string
---@field intensity number
---@field range number
---@field enabled boolean

---@class RigidBodyComponent 完整反射名：vx::engine::RigidBodyComponent
---@field mass number
---@field linear_damping number
---@field gravity_scale number
---@field is_trigger boolean

---@class ScriptComponent 完整反射名：vx::engine::ScriptComponent
---@field script_path string
---@field enabled boolean

---@class TransformComponent 完整反射名：vx::engine::TransformComponent
---@field position VxVec3
---@field scale VxVec3

---@class VelocityComponent 完整反射名：vx::engine::VelocityComponent
---@field linear VxVec3
---@field angular_euler VxVec3

-- ----------------------------------------------------------------------------
-- 引擎全局脚本 API（共 30 个函数）
-- ----------------------------------------------------------------------------

---输出信息级别日志到引擎控制台
---@param msg any
function vx_log(msg) end

---输出警告级别日志到引擎控制台
---@param msg any
function vx_warn(msg) end

---创建新实体并可选设置初始位置，返回实体 ID
---@param name string
---@param x? number
---@param y? number
---@param z? number
---@return number|nil
function vx_spawn_entity(name, x, y, z) end

---递归销毁实体及其全部子节点
---@param entity_id number
---@return boolean
function vx_destroy_entity(entity_id) end

---按名称查找首个存活实体，未找到返回 nil
---@param name string
---@return number|nil
function vx_find_entity(name) end

---判断实体当前是否仍然存活
---@param entity_id number
---@return boolean
function vx_entity_alive(entity_id) end

---返回当前场景中存活实体总数
---@return number
function vx_entity_count() end

---设置实体父级节点；parent_id 省略或为 0 时解除父级
---@param child_id number
---@param parent_id? number
---@return boolean
function vx_set_parent(child_id, parent_id) end

---读取实体局部坐标
---@param entity_id number
---@return VxVec3|nil
function vx_get_pos(entity_id) end

---设置实体局部坐标（支持传入 x, y, z 或 VxVec3 表）
---@param entity_id number
---@param x number|VxVec3
---@param y? number
---@param z? number
---@return boolean
function vx_set_pos(entity_id, x, y, z) end

---读取实体局部缩放
---@param entity_id number
---@return VxVec3|nil
function vx_get_scale(entity_id) end

---设置实体局部缩放（支持传入 x, y, z 或 VxVec3 表）
---@param entity_id number
---@param x number|VxVec3
---@param y? number
---@param z? number
---@return boolean
function vx_set_scale(entity_id, x, y, z) end

---按角度制欧拉角 (rx, ry, rz) 设置实体局部旋转
---@param entity_id number
---@param rx number
---@param ry number
---@param rz number
---@return boolean
function vx_set_euler_deg(entity_id, rx, ry, rz) end

---通过反射读取实体组件属性（component 支持短名或完整反射名）
---@param entity_id number
---@param component string
---@param prop string
---@return any
function vx_get_prop(entity_id, component, prop) end

---通过反射修改实体组件属性（component 支持短名或完整反射名，value 支持字符串/数字/布尔/VxVec3）
---@param entity_id number
---@param component string
---@param prop string
---@param value any
---@return boolean
function vx_set_prop(entity_id, component, prop, value) end

---查询指定按键当前是否持续按下（无头模式返回 false）
---@param key VxKeyName
---@return boolean
function vx_is_key_down(key) end

---查询指定按键在本帧是否刚按下（无头模式返回 false）
---@param key VxKeyName
---@return boolean
function vx_is_key_pressed(key) end

---执行物理世界射线检测，命中时返回世界空间交点坐标
---@param ox number
---@param oy number
---@param oz number
---@param dx number
---@param dy number
---@param dz number
---@param max_dist? number
---@return VxVec3|nil
function vx_raycast(ox, oy, oz, dx, dy, dz, max_dist) end

---执行物理世界射线检测，命中时返回对应实体 ID
---@param ox number
---@param oy number
---@param oz number
---@param dx number
---@param dy number
---@param dz number
---@param max_dist? number
---@return number|nil
function vx_raycast_entity(ox, oy, oz, dx, dy, dz, max_dist) end

---播放音频资产（支持 VFS .wav 与 procedural:chime/impact/sine），带坐标时启用 3D 空间化
---@param clip_asset string
---@param volume? number
---@param x? number
---@param y? number
---@param z? number
---@return boolean
function vx_play_audio(clip_asset, volume, x, y, z) end

---停止当前正在播放的全部音频声部
function vx_stop_all_audio() end

---将实体骨骼动画平滑交叉淡入淡出到指定剪辑索引
---@param entity_id number
---@param clip_index number
---@param duration? number
---@return boolean
function vx_anim_crossfade(entity_id, clip_index, duration) end

---设置实体动画状态机的布尔条件参数
---@param entity_id number
---@param param string
---@param value boolean
---@return boolean
function vx_anim_set_bool(entity_id, param, value) end

---触发实体动画状态机的一次性 Trigger 参数
---@param entity_id number
---@param param string
---@return boolean
function vx_anim_trigger(entity_id, param) end

---开关实体的粒子发射器组件
---@param entity_id number
---@param enabled boolean
---@return boolean
function vx_particle_set_enabled(entity_id, enabled) end

---设置实体的粒子发射速率（粒/秒）
---@param entity_id number
---@param rate number
---@return boolean
function vx_particle_set_rate(entity_id, rate) end

---为 AI 寻路代理设置新目标点并请求重新规划 A* 路径
---@param entity_id number
---@param x number
---@param y number
---@param z number
---@return boolean
function vx_nav_set_target(entity_id, x, y, z) end

---根据场景中的静态刚体重新烘焙 AI A* 导航网格
---@param agent_radius? number
---@return boolean
function vx_nav_rebuild_grid(agent_radius) end

---向脚本事件队列发布自定义事件（FIFO）
---@param name string
---@param payload? string
function vx_emit_event(name, payload) end

---消费并弹出指定事件名的最早一条负载，无事件时返回 nil
---@param name string
---@return string|nil
function vx_poll_event(name) end

-- ----------------------------------------------------------------------------
-- 实体脚本生命周期回调约定
-- function on_update(entity_id, dt) end
--   entity_id: number  当前挂载脚本的实体 ID
--   dt: number         本帧时间增量（秒）
-- ----------------------------------------------------------------------------
