add_executable(vx_core_demo
    core_demo/main.cpp
)

target_link_libraries(vx_core_demo
    PRIVATE
        VitaminX::Core
        VitaminX::ProjectOptions
)

if (VX_HAS_VULKAN AND TARGET Vulkan::glslc)
    set(_tri_shader_dir "${CMAKE_CURRENT_BINARY_DIR}/vulkan_triangle_shaders")
    file(MAKE_DIRECTORY "${_tri_shader_dir}")

    set(_tri_vert_in "${CMAKE_CURRENT_SOURCE_DIR}/vulkan_triangle/shaders/triangle.vert")
    set(_tri_frag_in "${CMAKE_CURRENT_SOURCE_DIR}/vulkan_triangle/shaders/triangle.frag")
    set(_tri_vert_spv "${_tri_shader_dir}/triangle.vert.spv")
    set(_tri_frag_spv "${_tri_shader_dir}/triangle.frag.spv")

    add_custom_command(
        OUTPUT "${_tri_vert_spv}"
        COMMAND Vulkan::glslc "${_tri_vert_in}" -o "${_tri_vert_spv}"
        DEPENDS "${_tri_vert_in}"
        COMMENT "正在编译着色器 triangle.vert -> SPIR-V"
        VERBATIM
    )
    add_custom_command(
        OUTPUT "${_tri_frag_spv}"
        COMMAND Vulkan::glslc "${_tri_frag_in}" -o "${_tri_frag_spv}"
        DEPENDS "${_tri_frag_in}"
        COMMENT "正在编译着色器 triangle.frag -> SPIR-V"
        VERBATIM
    )

    add_executable(vx_vulkan_triangle
        vulkan_triangle/main.cpp
        "${_tri_vert_spv}"
        "${_tri_frag_spv}"
    )

    target_link_libraries(vx_vulkan_triangle
        PRIVATE
            VitaminX::Core
            VitaminX::Math
            VitaminX::Text
            VitaminX::Event
            VitaminX::IO
            VitaminX::Platform
            VitaminX::Rhi
            VitaminX::RhiVulkan
            VitaminX::ProjectOptions
    )

    target_compile_definitions(vx_vulkan_triangle
        PRIVATE
            VX_SHADER_DIR="${_tri_shader_dir}"
    )

    # Windows 下自动将 SDL3 运行时 DLL 复制到示例输出目录
    if (WIN32 AND VX_HAS_SDL3)
        add_custom_command(TARGET vx_vulkan_triangle POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_RUNTIME_DLLS:vx_vulkan_triangle>
                $<TARGET_FILE_DIR:vx_vulkan_triangle>
            COMMAND_EXPAND_LISTS
        )
    endif ()
endif ()

# Phase 7–13: 通用引擎着色器共享构建目标（供 vx_engine_sandbox 与 vx_arena_game 复用）
set(_eng_spv_files "")
if (VX_HAS_VULKAN AND TARGET Vulkan::glslc)
    set(_eng_shader_dir "${CMAKE_CURRENT_BINARY_DIR}/engine_sandbox_shaders")
    file(MAKE_DIRECTORY "${_eng_shader_dir}")

    set(_eng_shaders
        mesh3d.vert
        mesh3d.frag
        skinned_mesh3d.vert
        shadow_depth.vert
        debug_line.vert
        debug_line.frag
        sprite2d.vert
        sprite2d.frag
        imgui.vert
        imgui.frag
        fullscreen.vert
        skybox.vert
        skybox.frag
        post_bright.frag
        post_blur.frag
        post_ssao.frag
        post_ssao_blur.frag
        post_tonemap.frag
        post_fxaa.frag
        particle.vert
        particle.frag
    )
    foreach (_sh IN LISTS _eng_shaders)
        set(_sh_in "${CMAKE_CURRENT_SOURCE_DIR}/engine_sandbox/shaders/${_sh}")
        set(_sh_spv "${_eng_shader_dir}/${_sh}.spv")
        add_custom_command(
            OUTPUT "${_sh_spv}"
            COMMAND Vulkan::glslc "${_sh_in}" -o "${_sh_spv}"
            DEPENDS "${_sh_in}"
            COMMENT "正在编译着色器 ${_sh} -> SPIR-V"
            VERBATIM
        )
        list(APPEND _eng_spv_files "${_sh_spv}")
    endforeach ()
    add_custom_target(vx_engine_shaders DEPENDS ${_eng_spv_files})
endif ()

# Phase 7: 通用引擎 3D 沙盒示例
add_executable(vx_engine_sandbox engine_sandbox/main.cpp)
target_link_libraries(vx_engine_sandbox
    PRIVATE
        VitaminX::Engine
        VitaminX::ProjectOptions
)
if (TARGET vx_engine_shaders)
    add_dependencies(vx_engine_sandbox vx_engine_shaders)
    target_compile_definitions(vx_engine_sandbox
        PRIVATE
            VX_ENGINE_SHADER_DIR="${_eng_shader_dir}"
    )
endif ()
if (WIN32 AND VX_HAS_SDL3)
    add_custom_command(TARGET vx_engine_sandbox POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:vx_engine_sandbox>
            $<TARGET_FILE_DIR:vx_engine_sandbox>
        COMMAND_EXPAND_LISTS
    )
endif ()

# Phase 13: 完整可玩 3D/2D 实战 Demo 游戏（Crystal Arena）
add_executable(vx_arena_game arena_game/main.cpp)
target_link_libraries(vx_arena_game
    PRIVATE
        VitaminX::Engine
        VitaminX::ProjectOptions
)
if (TARGET vx_engine_shaders)
    add_dependencies(vx_arena_game vx_engine_shaders)
    target_compile_definitions(vx_arena_game
        PRIVATE
            VX_ENGINE_SHADER_DIR="${_eng_shader_dir}"
    )
endif ()
if (WIN32 AND VX_HAS_SDL3)
    add_custom_command(TARGET vx_arena_game POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:vx_arena_game>
            $<TARGET_FILE_DIR:vx_arena_game>
        COMMAND_EXPAND_LISTS
    )
endif ()

# Phase 17: 可视化引擎编辑器工作台（ImGui Docking 四联工作台 + 离屏 3D 视口 + Gizmo）
add_executable(vx_editor editor/main.cpp)
target_link_libraries(vx_editor
    PRIVATE
        VitaminX::Engine
        VitaminX::ProjectOptions
)
target_compile_definitions(vx_editor
    PRIVATE
        VX_PROJECT_ROOT="${CMAKE_SOURCE_DIR}"
)
if (TARGET vx_engine_shaders)
    add_dependencies(vx_editor vx_engine_shaders)
    target_compile_definitions(vx_editor
        PRIVATE
            VX_ENGINE_SHADER_DIR="${_eng_shader_dir}"
    )
endif ()
if (WIN32 AND VX_HAS_SDL3)
    add_custom_command(TARGET vx_editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:vx_editor>
            $<TARGET_FILE_DIR:vx_editor>
        COMMAND_EXPAND_LISTS
    )
endif ()

# Phase 13: 核心子系统性能基准测试套件
add_executable(vx_benchmarks benchmarks/main.cpp)
target_link_libraries(vx_benchmarks
    PRIVATE
        VitaminX::Engine
        VitaminX::ProjectOptions
)

# Phase 25: 独立资产打包与校验 CLI 工具（.vxpak）
add_executable(vx_cook cook_tool/main.cpp)
target_link_libraries(vx_cook
    PRIVATE
        VitaminX::Engine
        VitaminX::ProjectOptions
)

if (VX_BUILD_TESTS AND BUILD_TESTING)
    add_test(NAME vx_arena_game_smoke COMMAND vx_arena_game --null --autoplay --frames=180)
    add_test(NAME vx_editor_smoke COMMAND vx_editor --null --frames=10)
    add_test(NAME vx_benchmarks_smoke COMMAND vx_benchmarks --quick)
    add_test(NAME vx_cook_smoke COMMAND vx_cook --self-test)
endif ()
