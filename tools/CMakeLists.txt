# VitaminX 正式工具链：独立资产打包与校验 CLI（.vxpak）
add_executable(vx_cook cook/main.cpp)

target_link_libraries(vx_cook
    PRIVATE
        VitaminX::Engine
        VitaminX::ProjectOptions
)

set_target_properties(vx_cook PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

if (VX_BUILD_TESTS AND BUILD_TESTING)
    add_test(NAME vx_cook_smoke COMMAND vx_cook --self-test)
endif ()
