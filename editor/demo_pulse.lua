-- VitaminX 示例热重载 Lua 脚本（完整支持 vx_api.lua LuaLS 智能补全）
-- 修改保存此文件后，运行模式（Play）会自动通过 FNV-1a 内容哈希检测并热重载！
local t = 0.0

---@param entity_id number 当前挂载此脚本的实体 ID
---@param dt number 本帧时间增量（秒）
function on_update(entity_id, dt)
    t = t + dt
    local y = 1.6 + math.sin(t * 2.2) * 0.45
    local p = vx_get_pos(entity_id)
    if p ~= nil then
        vx_set_pos(entity_id, p.x, y, p.z)
    end
end
