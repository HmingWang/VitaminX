# Dear ImGui v1.93.1-docking 静态库构建（独立于 VitaminX::ProjectOptions 以免第三方源码触发 /W4 /WX）
add_library(vx_imgui STATIC
    imgui.cpp
    imgui_draw.cpp
    imgui_tables.cpp
    imgui_widgets.cpp
    imgui_demo.cpp
)
add_library(VitaminX::ImGui ALIAS vx_imgui)

target_include_directories(vx_imgui
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_compile_features(vx_imgui PUBLIC cxx_std_23)

if (MSVC)
    target_compile_options(vx_imgui PRIVATE /W0 /utf-8 /Zc:__cplusplus /Zc:preprocessor)
else ()
    target_compile_options(vx_imgui PRIVATE -w)
endif ()
