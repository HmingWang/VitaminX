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

# Phase 7: 通用引擎 3D 沙盒示例（始终构建；存在 Vulkan+glslc 时自动编译 3D 着色器）
set(_engine_sandbox_sources engine_sandbox/main.cpp)
if (VX_HAS_VULKAN AND TARGET Vulkan::glslc)
    set(_eng_shader_dir "${CMAKE_CURRENT_BINARY_DIR}/engine_sandbox_shaders")
    file(MAKE_DIRECTORY "${_eng_shader_dir}")

    set(_eng_shaders
        mesh3d.vert
        mesh3d.frag
        shadow_depth.vert
        debug_line.vert
        debug_line.frag
        sprite2d.vert
        sprite2d.frag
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
        list(APPEND _engine_sandbox_sources "${_sh_spv}")
    endforeach ()
endif ()

add_executable(vx_engine_sandbox ${_engine_sandbox_sources})

target_link_libraries(vx_engine_sandbox
    PRIVATE
        VitaminX::Engine
        VitaminX::ProjectOptions
)

if (VX_HAS_VULKAN AND TARGET Vulkan::glslc)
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
