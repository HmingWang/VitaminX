add_library(vx_ui STATIC)
add_library(VitaminX::UI ALIAS vx_ui)

target_link_libraries(vx_ui
    PUBLIC
        VitaminX::Core
        VitaminX::Containers
        VitaminX::Text
        VitaminX::Math
        VitaminX::Platform
    PRIVATE
        vx_imgui
        VitaminX::ProjectOptions
)

target_sources(vx_ui
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/ui.cppm
                src/draw_data.cppm
                src/context.cppm
    PRIVATE
        src/context.cpp
)
