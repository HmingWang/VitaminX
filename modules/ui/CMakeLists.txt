add_library(vx_ui STATIC)
add_library(VitaminX::UI ALIAS vx_ui)

target_link_libraries(vx_ui
    PUBLIC
        VitaminX::Core
        VitaminX::Containers
        VitaminX::Text
        VitaminX::Math
        VitaminX::IO
        VitaminX::Platform
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_ui
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/ui.cppm
                src/font.cppm
                src/layout.cppm
                src/context.cppm
    PRIVATE
        src/font.cpp
        src/layout.cpp
        src/context.cpp
)
