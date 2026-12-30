# VitaminX 独立游戏播放器运行时（零开发路径依赖，直接挂载 game.vxpak 启动）
add_executable(vx_player player/main.cpp)

target_link_libraries(vx_player
    PRIVATE
        VitaminX::Engine
        VitaminX::ProjectOptions
)

set_target_properties(vx_player PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

if (TARGET vx_engine_shaders)
    add_dependencies(vx_player vx_engine_shaders)
endif ()

if (VX_BUILD_TESTS AND BUILD_TESTING)
    add_test(NAME vx_player_smoke COMMAND vx_player --self-test)
endif ()
