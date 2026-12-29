add_library(vx_platform STATIC)
add_library(VitaminX::Platform ALIAS vx_platform)

target_link_libraries(vx_platform
    PUBLIC
        VitaminX::Core
        VitaminX::Math
        VitaminX::Event
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_platform
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/platform.cppm
                src/input.cppm
                src/window.cppm
    PRIVATE
        src/window_headless.cpp
)

if (VX_HAS_SDL3)
    target_sources(vx_platform PRIVATE src/window_sdl3.cpp)
    target_link_libraries(vx_platform PRIVATE SDL3::SDL3)
    target_compile_definitions(vx_platform PRIVATE VX_HAS_SDL3=1)
endif ()
