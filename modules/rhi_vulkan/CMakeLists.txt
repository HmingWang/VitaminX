add_library(vx_rhi_vulkan STATIC)
add_library(VitaminX::RhiVulkan ALIAS vx_rhi_vulkan)

target_link_libraries(vx_rhi_vulkan
    PUBLIC
        VitaminX::Core
        VitaminX::Platform
        VitaminX::Rhi
    PRIVATE
        VitaminX::VulkanHpp
        VitaminX::ProjectOptions
)

target_sources(vx_rhi_vulkan
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/rhi_vulkan.cppm
    PRIVATE
        src/vulkan_device.cpp
)
