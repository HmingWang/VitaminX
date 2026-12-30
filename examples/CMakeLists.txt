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
endif ()

# 引擎示例共用 modules/engine 提供的 vx_engine_shaders 与 VX_ENGINE_SHADER_DIR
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
            VX_ENGINE_SHADER_DIR="${VX_ENGINE_SHADER_DIR}"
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
            VX_ENGINE_SHADER_DIR="${VX_ENGINE_SHADER_DIR}"
    )
endif ()

# Phase 13: 核心子系统性能基准测试套件
add_executable(vx_benchmarks benchmarks/main.cpp)
target_link_libraries(vx_benchmarks
    PRIVATE
        VitaminX::Engine
        VitaminX::ProjectOptions
)

# Phase 28: 第三人称角色控制与骨骼动画实战演示
add_executable(vx_third_person_demo third_person_demo/main.cpp)
target_link_libraries(vx_third_person_demo
    PRIVATE
        VitaminX::Engine
        VitaminX::ProjectOptions
)
target_compile_definitions(vx_third_person_demo
    PRIVATE
        VX_PROJECT_ROOT="${CMAKE_SOURCE_DIR}"
)
if (TARGET vx_engine_shaders)
    add_dependencies(vx_third_person_demo vx_engine_shaders)
    target_compile_definitions(vx_third_person_demo
        PRIVATE
            VX_ENGINE_SHADER_DIR="${VX_ENGINE_SHADER_DIR}"
    )
endif ()

# Phase 30: 魔兽世界风格无缝大世界（上天/入地/下海/进建筑/进洞穴零加载）演示
add_executable(vx_seamless_world_demo seamless_world_demo/main.cpp)
target_link_libraries(vx_seamless_world_demo
    PRIVATE
        VitaminX::Engine
        VitaminX::ProjectOptions
)
target_compile_definitions(vx_seamless_world_demo
    PRIVATE
        VX_PROJECT_ROOT="${CMAKE_SOURCE_DIR}"
)
if (TARGET vx_engine_shaders)
    add_dependencies(vx_seamless_world_demo vx_engine_shaders)
    target_compile_definitions(vx_seamless_world_demo
        PRIVATE
            VX_ENGINE_SHADER_DIR="${VX_ENGINE_SHADER_DIR}"
    )
endif ()

if (VX_BUILD_TESTS AND BUILD_TESTING)
    add_test(NAME vx_arena_game_smoke COMMAND vx_arena_game --null --autoplay --frames=180)
    add_test(NAME vx_benchmarks_smoke COMMAND vx_benchmarks --quick)
    add_test(NAME vx_third_person_demo_smoke COMMAND vx_third_person_demo --null --autoplay --frames=180)
    add_test(NAME vx_seamless_world_demo_smoke COMMAND vx_seamless_world_demo --null --autoplay --frames=180)
endif ()
