add_library(vx_rhi STATIC)
add_library(VitaminX::Rhi ALIAS vx_rhi)

target_link_libraries(vx_rhi
    PUBLIC
        VitaminX::Core
        VitaminX::Math
        VitaminX::Containers
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_rhi
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/rhi.cppm
                src/types.cppm
                src/command.cppm
                src/device.cppm
                src/render_graph.cppm
    PRIVATE
        src/null_device.cpp
        src/render_graph.cpp
)
