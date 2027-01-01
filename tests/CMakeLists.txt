add_executable(vx_core_tests
    core/main.cpp
    core/test_types.cpp
    core/test_platform.cpp
    core/test_error.cpp
    core/test_time.cpp
    core/test_log.cpp
    core/test_memory.cpp
)

target_link_libraries(vx_core_tests
    PRIVATE
        VitaminX::Test
        VitaminX::ProjectOptions
)

add_test(NAME vx_core_tests COMMAND vx_core_tests)

add_executable(vx_containers_tests
    containers/main.cpp
    containers/test_sparse_set.cpp
    containers/test_slot_map.cpp
    containers/test_small_vector.cpp
    containers/test_ring_buffer.cpp
    containers/test_bit_set.cpp
)

target_link_libraries(vx_containers_tests
    PRIVATE
        VitaminX::Test
        VitaminX::Containers
        VitaminX::ProjectOptions
)

add_test(NAME vx_containers_tests COMMAND vx_containers_tests)

add_executable(vx_text_tests
    text/main.cpp
    text/test_string_utils.cpp
    text/test_utf8.cpp
    text/test_intern.cpp
)

target_link_libraries(vx_text_tests
    PRIVATE
        VitaminX::Test
        VitaminX::Text
        VitaminX::ProjectOptions
)

add_test(NAME vx_text_tests COMMAND vx_text_tests)

add_executable(vx_io_tests
    io/main.cpp
    io/test_binary.cpp
    io/test_json.cpp
    io/test_vfs.cpp
    io/test_pak.cpp
)

target_link_libraries(vx_io_tests
    PRIVATE
        VitaminX::Test
        VitaminX::IO
        VitaminX::ProjectOptions
)

add_test(NAME vx_io_tests COMMAND vx_io_tests)

add_executable(vx_math_tests
    math/main.cpp
    math/test_scalar_vec.cpp
    math/test_mat_quat.cpp
    math/test_geometry_color_rng.cpp
)

target_link_libraries(vx_math_tests
    PRIVATE
        VitaminX::Test
        VitaminX::Math
        VitaminX::ProjectOptions
)

add_test(NAME vx_math_tests COMMAND vx_math_tests)

add_executable(vx_async_tests
    async/main.cpp
    async/test_queues.cpp
    async/test_job_system.cpp
)

target_link_libraries(vx_async_tests
    PRIVATE
        VitaminX::Test
        VitaminX::Async
        VitaminX::ProjectOptions
)

add_test(NAME vx_async_tests COMMAND vx_async_tests)

add_executable(vx_event_tests
    event/main.cpp
    event/test_signal_bus.cpp
)

target_link_libraries(vx_event_tests
    PRIVATE
        VitaminX::Test
        VitaminX::Event
        VitaminX::ProjectOptions
)

add_test(NAME vx_event_tests COMMAND vx_event_tests)

add_executable(vx_reflect_tests
    reflect/main.cpp
    reflect/test_reflect.cpp
)

target_link_libraries(vx_reflect_tests
    PRIVATE
        VitaminX::Test
        VitaminX::Reflect
        VitaminX::ProjectOptions
)

add_test(NAME vx_reflect_tests COMMAND vx_reflect_tests)

add_executable(vx_ecs_tests
    ecs/main.cpp
    ecs/test_world_view.cpp
    ecs/test_commands_schedule.cpp
)

target_link_libraries(vx_ecs_tests
    PRIVATE
        VitaminX::Test
        VitaminX::Ecs
        VitaminX::ProjectOptions
)

add_test(NAME vx_ecs_tests COMMAND vx_ecs_tests)

add_executable(vx_physics_tests
    physics/main.cpp
    physics/test_collision_and_broadphase.cpp
    physics/test_physics_world.cpp
    physics/test_bvh.cpp
)

target_link_libraries(vx_physics_tests
    PRIVATE
        VitaminX::Test
        VitaminX::Physics
        VitaminX::ProjectOptions
)

add_test(NAME vx_physics_tests COMMAND vx_physics_tests)

add_executable(vx_ai_tests
    ai/main.cpp
    ai/test_ai.cpp
)

target_link_libraries(vx_ai_tests
    PRIVATE
        VitaminX::Test
        VitaminX::AI
        VitaminX::ProjectOptions
)

add_test(NAME vx_ai_tests COMMAND vx_ai_tests)

add_executable(vx_audio_tests
    audio/main.cpp
    audio/test_clip_and_wav.cpp
    audio/test_mixer_and_engine.cpp
)

target_link_libraries(vx_audio_tests
    PRIVATE
        VitaminX::Test
        VitaminX::Audio
        VitaminX::ProjectOptions
)

add_test(NAME vx_audio_tests COMMAND vx_audio_tests)

add_executable(vx_platform_tests
    platform/main.cpp
    platform/test_platform_window.cpp
)

target_link_libraries(vx_platform_tests
    PRIVATE
        VitaminX::Test
        VitaminX::Platform
        VitaminX::ProjectOptions
)

add_test(NAME vx_platform_tests COMMAND vx_platform_tests)

add_executable(vx_script_tests
    script/main.cpp
    script/test_script.cpp
)

target_link_libraries(vx_script_tests
    PRIVATE
        VitaminX::Test
        VitaminX::Script
        VitaminX::ProjectOptions
)

add_test(NAME vx_script_tests COMMAND vx_script_tests)

add_executable(vx_ui_tests
    ui/main.cpp
    ui/test_imgui_ui.cpp
)

target_link_libraries(vx_ui_tests
    PRIVATE
        VitaminX::Test
        VitaminX::UI
        VitaminX::ProjectOptions
)

add_test(NAME vx_ui_tests COMMAND vx_ui_tests)

add_executable(vx_rhi_tests
    rhi/main.cpp
    rhi/test_rhi_and_graph.cpp
)

target_link_libraries(vx_rhi_tests
    PRIVATE
        VitaminX::Test
        VitaminX::Rhi
        VitaminX::ProjectOptions
)

add_test(NAME vx_rhi_tests COMMAND vx_rhi_tests)

if (VX_HAS_VULKAN)
    add_executable(vx_rhi_vulkan_tests
        rhi_vulkan/main.cpp
        rhi_vulkan/test_vulkan_device.cpp
    )

    target_link_libraries(vx_rhi_vulkan_tests
        PRIVATE
            VitaminX::Test
            VitaminX::RhiVulkan
            VitaminX::ProjectOptions
    )

    if (VX_BUILD_EXAMPLES AND TARGET vx_vulkan_triangle)
        add_dependencies(vx_rhi_vulkan_tests vx_vulkan_triangle)
        target_compile_definitions(vx_rhi_vulkan_tests
            PRIVATE
                VX_TEST_SHADER_DIR="${CMAKE_BINARY_DIR}/examples/vulkan_triangle_shaders"
        )
    endif ()

    if (TARGET vx_engine_shaders)
        add_dependencies(vx_rhi_vulkan_tests vx_engine_shaders)
        target_compile_definitions(vx_rhi_vulkan_tests
            PRIVATE
                VX_TEST_ENGINE_SHADER_DIR="${VX_ENGINE_SHADER_DIR}"
        )
    endif ()

    add_test(NAME vx_rhi_vulkan_tests COMMAND vx_rhi_vulkan_tests)
    set_tests_properties(vx_rhi_vulkan_tests PROPERTIES SKIP_RETURN_CODE 77)
endif ()

add_executable(vx_engine_tests
    engine/main.cpp
    engine/test_scene_and_assets.cpp
    engine/test_application_and_renderer.cpp
)

target_link_libraries(vx_engine_tests
    PRIVATE
        VitaminX::Test
        VitaminX::Engine
        VitaminX::ProjectOptions
)

if (VX_HAS_VULKAN)
    target_link_libraries(vx_engine_tests PRIVATE VitaminX::RhiVulkan)
    target_compile_definitions(vx_engine_tests PRIVATE VX_TEST_VULKAN=1)
endif ()
if (TARGET vx_engine_shaders)
    add_dependencies(vx_engine_tests vx_engine_shaders)
    target_compile_definitions(vx_engine_tests PRIVATE VX_TEST_ENGINE_SHADER_DIR="${VX_ENGINE_SHADER_DIR}")
endif ()
add_test(NAME vx_engine_tests COMMAND vx_engine_tests)

add_executable(vx_tools_tests
    tools/main.cpp
    tools/test_inspector_and_hot_reload.cpp
    tools/test_overlay.cpp
    tools/test_editor.cpp
    tools/test_phase18_19_20.cpp
    tools/test_phase21.cpp
    tools/test_phase22.cpp
    tools/test_phase23.cpp
    tools/test_phase24.cpp
    tools/test_phase25.cpp
    tools/test_phase27.cpp
    tools/test_phase28.cpp
    tools/test_phase29.cpp
    tools/test_phase30.cpp
    tools/test_phase32_anim_editor.cpp
    tools/test_phase33_locomotion.cpp
    tools/test_phase34_hair_cloth_physics.cpp
    tools/test_phase35_character_rendering.cpp
    tools/test_phase36_combat_feel.cpp
    tools/test_phase37_rpg_inventory.cpp
    tools/test_phase38_world_perf.cpp
    tools/test_gltf_scene.cpp
)

target_link_libraries(vx_tools_tests
    PRIVATE
        VitaminX::Test
        VitaminX::Engine
        VitaminX::ProjectOptions
)

add_test(NAME vx_tools_tests COMMAND vx_tools_tests)
