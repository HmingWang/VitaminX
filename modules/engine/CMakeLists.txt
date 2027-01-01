# 单独编译 ufbx，避免 C 依赖进入引擎模块接口。
add_library(vx_ufbx STATIC "${PROJECT_SOURCE_DIR}/third_party/ufbx/ufbx.c")
target_include_directories(vx_ufbx SYSTEM PUBLIC "${PROJECT_SOURCE_DIR}/third_party/ufbx")
set_target_properties(vx_ufbx PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)

add_library(vx_engine STATIC)
add_library(VitaminX::Engine ALIAS vx_engine)
target_include_directories(vx_engine SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party/stb")

target_link_libraries(vx_engine
    PUBLIC
        VitaminX::Core
        VitaminX::Containers
        VitaminX::Text
        VitaminX::IO
        VitaminX::Math
        VitaminX::Async
        VitaminX::Event
        VitaminX::Reflect
        VitaminX::Ecs
        VitaminX::Physics
        VitaminX::AI
        VitaminX::Audio
        VitaminX::Platform
        VitaminX::UI
        VitaminX::Script
        VitaminX::Rhi
    PRIVATE
        vx_ufbx
        VitaminX::ProjectOptions
)

if (VX_HAS_VULKAN)
    set(_vx_engine_backend_src src/backend_vulkan.cpp)
    target_link_libraries(vx_engine PRIVATE VitaminX::RhiVulkan)
else ()
    set(_vx_engine_backend_src src/backend_stub.cpp)
endif ()

target_sources(vx_engine
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/engine.cppm
                src/components.cppm
                src/assets.cppm
                src/loaders.cppm
                src/ibl.cppm
                src/scene.cppm
                src/debug_draw.cppm
                src/renderer2d.cppm
                src/ui_renderer.cppm
                src/animation.cppm
                src/character.cppm
                src/particles.cppm
                src/async_loader.cppm
                src/renderer.cppm
                src/hot_reload.cppm
                src/inspector.cppm
                src/overlay.cppm
                src/editor.cppm
                src/combat.cppm
                src/rpg.cppm
                src/world_streaming.cppm
                src/game_hud.cppm
                src/script_api.cppm
                src/packager.cppm
                src/application.cppm
    PRIVATE
        src/components.cpp
        src/assets.cpp
        src/loaders.cpp
        src/image_decode.cpp
        src/mipmap.cpp
        src/model_cache.cpp
        src/ibl.cpp
        src/scene.cpp
        src/debug_draw.cpp
        src/renderer2d.cpp
        src/ui_renderer.cpp
        src/animation.cpp
        src/fbx_animation.cpp
        src/character.cpp
        src/particles.cpp
        src/async_loader.cpp
        src/renderer.cpp
        src/motion.cpp
        src/hot_reload.cpp
        src/inspector.cpp
        src/overlay.cpp
        src/editor.cpp
        src/combat.cpp
        src/rpg.cpp
        src/world_streaming.cpp
        src/game_hud.cpp
        src/script_api.cpp
        src/packager.cpp
        src/application.cpp
        ${_vx_engine_backend_src}
)

# 引擎内置共享着色器编译目标（供编辑器、运行时播放器、示例与测试统一复用）
if (VX_HAS_VULKAN AND TARGET Vulkan::glslc)
    set(_eng_shader_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
    file(MAKE_DIRECTORY "${_eng_shader_dir}")

    set(_eng_shaders
        mesh3d.vert
        mesh3d.frag
        skinned_mesh3d.vert
        motion.vert
        skinned_motion.vert
        motion.frag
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
        water.vert
        water.frag
    )
    set(_eng_spv_files "")
    foreach (_sh IN LISTS _eng_shaders)
        set(_sh_in "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${_sh}")
        set(_sh_spv "${_eng_shader_dir}/${_sh}.spv")
        set(_sh_deps "${_sh_in}")
        if (_sh MATCHES "^skinned_")
            list(APPEND _sh_deps "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skin_blend.glsl")
        endif ()
        add_custom_command(
            OUTPUT "${_sh_spv}"
            COMMAND Vulkan::glslc "${_sh_in}" -o "${_sh_spv}"
            DEPENDS ${_sh_deps}
            COMMENT "正在编译引擎着色器 ${_sh} -> SPIR-V"
            VERBATIM
        )
        list(APPEND _eng_spv_files "${_sh_spv}")
    endforeach ()
    add_custom_target(vx_engine_shaders DEPENDS ${_eng_spv_files})
    set(VX_ENGINE_SHADER_DIR "${_eng_shader_dir}" CACHE INTERNAL "VitaminX 引擎内置 SPIR-V 着色器输出目录")
endif ()
