# 将 Khronos 官方 Vulkan-Hpp 命名模块（vulkan.cppm）封装为独立的 CMake 目标
# 注意：不要把 VitaminX::ProjectOptions（/W4 /WX）注入第三方 SDK 模块目标中。

set(VX_HAS_VULKAN_HPP_MODULE OFF)

if (Vulkan_FOUND)
    set(_vx_vk_cppm "${Vulkan_INCLUDE_DIR}/vulkan/vulkan.cppm")
    set(_vx_vk_video_cppm "${Vulkan_INCLUDE_DIR}/vulkan/vulkan_video.cppm")

    if (EXISTS "${_vx_vk_cppm}" AND EXISTS "${_vx_vk_video_cppm}")
        # 兼容部分 Vulkan SDK 版本（如 1.4.335.0）的上游命名 bug：
        # vulkan.cppm 声明 `export module vulkan; export import :video;`，
        # 但 vulkan_video.cppm 误写成 `export module vulkan_hpp:video;`。
        # 将其复制到构建目录并修正模块名，绝不修改系统 SDK 文件。
        set(_vx_vk_gen_dir "${CMAKE_BINARY_DIR}/generated_vulkan_hpp")
        file(MAKE_DIRECTORY "${_vx_vk_gen_dir}")

        set(_vx_vk_cppm_use "${_vx_vk_cppm}")
        set(_vx_vk_video_cppm_use "${_vx_vk_video_cppm}")

        file(READ "${_vx_vk_video_cppm}" _vx_vk_video_content)
        set(_vx_vk_video_modified FALSE)
        if (_vx_vk_video_content MATCHES "export module vulkan_hpp:video;")
            string(REPLACE "export module vulkan_hpp:video;" "export module vulkan:video;"
                   _vx_vk_video_content "${_vx_vk_video_content}")
            set(_vx_vk_video_modified TRUE)
            message(STATUS "VitaminX: 已在构建目录自动修正 vulkan_video.cppm 分区名 (vulkan_hpp:video -> vulkan:video)")
        endif ()

        if (APPLE)
            # macOS Vulkan-Hpp 头文件在 DynamicLoader 中调用 getenv()，需在全局模块片段内显式包含 <stdlib.h>
            string(REGEX REPLACE "(^|\n)module;[ \t]*\r?\n" "\\1module;\n#include <stdlib.h>\n"
                   _vx_vk_video_content "${_vx_vk_video_content}")
            set(_vx_vk_video_modified TRUE)

            file(READ "${_vx_vk_cppm}" _vx_vk_cppm_content)
            string(REGEX REPLACE "(^|\n)module;[ \t]*\r?\n" "\\1module;\n#include <stdlib.h>\n"
                   _vx_vk_cppm_content "${_vx_vk_cppm_content}")
            set(_vx_vk_cppm_use "${_vx_vk_gen_dir}/vulkan.cppm")
            file(CONFIGURE OUTPUT "${_vx_vk_cppm_use}" CONTENT "${_vx_vk_cppm_content}" @ONLY)
        endif ()

        if (_vx_vk_video_modified)
            set(_vx_vk_video_cppm_use "${_vx_vk_gen_dir}/vulkan_video.cppm")
            file(CONFIGURE OUTPUT "${_vx_vk_video_cppm_use}" CONTENT "${_vx_vk_video_content}" @ONLY)
        endif ()

        add_library(vx_vulkan_hpp STATIC)
        add_library(VitaminX::VulkanHpp ALIAS vx_vulkan_hpp)

        target_compile_features(vx_vulkan_hpp PUBLIC cxx_std_23)
        target_link_libraries(vx_vulkan_hpp PUBLIC Vulkan::Vulkan)
        target_compile_definitions(vx_vulkan_hpp
            PUBLIC
                VULKAN_HPP_CXX_MODULE_EXPERIMENTAL_WARNING=
        )

        # 在 MSVC 上同步与 __cmake_cxx23 一致的 ABI 选项，消除 C5050 警告
        if (MSVC)
            target_compile_options(vx_vulkan_hpp PRIVATE /utf-8 /Zc:__cplusplus /Zc:preprocessor)
        endif ()

        target_sources(vx_vulkan_hpp
            PUBLIC
                FILE_SET CXX_MODULES
                    BASE_DIRS "${Vulkan_INCLUDE_DIR}/vulkan" "${_vx_vk_gen_dir}"
                    FILES
                        "${_vx_vk_cppm_use}"
                        "${_vx_vk_video_cppm_use}"
        )

        set(VX_HAS_VULKAN_HPP_MODULE ON)
        message(STATUS "VitaminX: 已启用 Vulkan-Hpp C++23 官方模块 (export module vulkan;)")
    else ()
        message(WARNING "VitaminX: 未在 ${Vulkan_INCLUDE_DIR}/vulkan 找到 vulkan.cppm，跳过 Vulkan-Hpp 模块后端")
    endif ()
endif ()
