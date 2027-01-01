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
                src/actions.cppm
                src/window.cppm
    PRIVATE
        src/window_headless.cpp
)

if (VX_HAS_GLFW)
    target_sources(vx_platform PRIVATE src/window_glfw.cpp)
    target_link_libraries(vx_platform PRIVATE glfw)
    if (APPLE)
        target_link_libraries(vx_platform PRIVATE "-framework AppKit" objc)
    elseif (WIN32)
        target_link_libraries(vx_platform PRIVATE dwmapi imm32)
    endif ()
    target_compile_definitions(vx_platform PRIVATE VX_HAS_GLFW=1)
    if (VX_HAS_VULKAN AND TARGET Vulkan::Headers)
        target_link_libraries(vx_platform PRIVATE Vulkan::Headers)
        target_compile_definitions(vx_platform PRIVATE VX_HAS_VULKAN=1)
    elseif (VX_HAS_VULKAN AND DEFINED Vulkan_INCLUDE_DIRS)
        target_include_directories(vx_platform PRIVATE ${Vulkan_INCLUDE_DIRS})
        target_compile_definitions(vx_platform PRIVATE VX_HAS_VULKAN=1)
    endif ()
endif ()
