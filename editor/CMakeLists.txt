# VitaminX 可视化引擎编辑器工作台（独立主体目标，不依赖 VX_BUILD_EXAMPLES）
add_executable(vx_editor)

target_sources(vx_editor
    PRIVATE
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/editor_app.cppm
    PRIVATE
        src/editor_app.cpp
        src/editor_jump_check.cpp
        src/editor_scenes.cpp
        src/editor_assets.cpp
        src/editor_project.cpp
        src/editor_convert.cpp
        src/editor_panels.cpp
        src/editor_battle.cpp
        src/editor_animation.cpp
        src/main.cpp
)

target_link_libraries(vx_editor
    PRIVATE
        VitaminX::Engine
        VitaminX::ProjectOptions
)

set_target_properties(vx_editor PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

target_compile_definitions(vx_editor
    PRIVATE
        VX_PROJECT_ROOT="${CMAKE_SOURCE_DIR}"
)

if (WIN32)
    file(GLOB blender_roots LIST_DIRECTORIES TRUE
        "$ENV{ProgramFiles}/Blender Foundation/Blender *"
        "D:/Program Files/Blender Foundation/Blender *"
        "E:/Program Files/Blender Foundation/Blender *")
    list(SORT blender_roots COMPARE NATURAL ORDER DESCENDING)
endif ()
find_program(VX_BLENDER NAMES blender PATHS ${blender_roots} "/Applications/Blender.app/Contents/MacOS")
if (VX_BLENDER)
    target_compile_definitions(vx_editor PRIVATE VX_BLENDER_PATH="${VX_BLENDER}")
endif ()

if (TARGET vx_engine_shaders)
    add_dependencies(vx_editor vx_engine_shaders)
    target_compile_definitions(vx_editor
        PRIVATE
            VX_ENGINE_SHADER_DIR="${VX_ENGINE_SHADER_DIR}"
    )
endif ()

if (VX_BUILD_TESTS AND BUILD_TESTING)
    add_test(NAME vx_editor_smoke COMMAND vx_editor --null --frames=10)
    add_test(NAME vx_editor_anim_smoke COMMAND vx_editor --null --anim --frames=10)
    add_test(NAME vx_editor_jump_smoke COMMAND vx_editor --null --verify-jump)
endif ()
