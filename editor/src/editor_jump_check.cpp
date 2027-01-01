module vx.editor.app;

import std;
import vx.core;
import vx.math;
import vx.ecs;
import vx.rhi;
import vx.engine;

namespace vx::editor_app {

// 使用正常的编辑、播放和渲染流程。仅显式请求截图时进行同步回读。
bool VitaminXEditorApp::verify_world_jump(const std::filesystem::path& output) {
    using namespace vx::engine;
    if (!output.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(output, ec);
        if (ec) {
            vx::log::error("无法创建跳跃截图目录，{}", ec.message());
            return false;
        }
    }
    auto advance = [&] {
        const auto before = frame_index();
        if (auto status = step_frame(); !status) {
            vx::log::error("跳跃验证帧 {} 失败，{}", before, status.error().format());
            return false;
        }
        return frame_index() == before + 1;
    };

    create_scene(SceneTemplate::SeamlessWorld);
    for (int i = 0; i < 3; ++i) if (!advance()) return false;
    if (!renderer().camera_override().active) return false;
    enter_play_mode();
    for (int i = 0; i < 20; ++i) if (!advance()) return false;

    const auto hero = scene().find_by_name("Hero");
    const auto camera = scene().find_primary_camera();
    if (!hero.is_valid() || !camera || renderer().camera_override().active) {
        vx::log::error("未能切换到大世界播放相机");
        return false;
    }
    auto& world = scene().world();
    for (int jump = 0; jump < 2; ++jump) {
        auto* controller = world.try_get<CharacterControllerComponent>(hero);
        if (!controller || !controller->grounded) {
            vx::log::error("第 {} 次起跳前角色未接地", jump + 1);
            return false;
        }
        const float floor_y = world.get<TransformComponent>(hero).render_matrix()[3].y;
        const float start_y = world.get<TransformComponent>(*camera).world_matrix[3].y;
        float previous = start_y, peak = 0, camera_peak = 0, max_step = 0;
        bool airborne = false, landed = false;
        controller->jump_requested = true;
        for (int frame = 0; frame < 75; ++frame) {
            if (!advance()) return false;
            // 流式加载可能使组件池扩容，每帧通过实体句柄重新读取。
            if (!options_.disable_hdr && !config().renderer.motion_vertex_shader_path.empty() &&
                last_render_stats().motion_draw_calls == 0) {
                vx::log::error("跳跃第 {} 帧未提交角色运动矢量", frame);
                return false;
            }
            const auto& cc = world.get<CharacterControllerComponent>(hero);
            const float y = world.get<TransformComponent>(hero).render_matrix()[3].y;
            const float camera_y = world.get<TransformComponent>(*camera).world_matrix[3].y;
            if (!std::isfinite(y) || !std::isfinite(camera_y)) return false;
            airborne |= !cc.grounded;
            landed |= airborne && cc.grounded;
            peak = std::max(peak, y - floor_y);
            camera_peak = std::max(camera_peak, camera_y - start_y);
            max_step = std::max(max_step, std::abs(camera_y - previous));
            previous = camera_y;
            if (jump == 0 && frame < 60 && !output.empty()) {
                const auto size = renderer().viewport_target_size();
                auto pixels = device().read_rgba8(renderer().viewport_color());
                if (!pixels || pixels->empty() || !last_render_stats().visible_draw_calls) {
                    vx::log::error("跳跃第 {} 帧缺少视口画面", frame);
                    return false;
                }
                auto png = encode_png({size.x, size.y, std::move(*pixels)});
                if (!png) return false;
                std::ofstream file(output / std::format("jump-{:03}.png", frame), std::ios::binary);
                file.write(reinterpret_cast<const char*>(png->data()), static_cast<std::streamsize>(png->size()));
                file.close();
                if (!file) return false;
            }
        }
        vx::log::info("第 {} 次跳跃，角色上升 {:.3f} 米，相机上升 {:.3f} 米，最大单帧位移 {:.3f} 米",
                      jump + 1, peak, camera_peak, max_step);
        // 60 Hz 下起跳速度约 8 米/秒，允许平滑跟随有少量滞后。
        if (!landed || peak < 1.4f || peak > 1.9f || camera_peak < 1.0f ||
            max_step > 0.2f || std::abs(previous - start_y) > 0.05f) return false;
    }
    return true;
}

} // namespace vx::editor_app
