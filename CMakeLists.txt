cmake_minimum_required(VERSION 3.30)

# 必须在 project() 启用 CXX 编译器之前开启实验性 C++23 `import std;` 支持。
include(cmake/ImportStd.cmake)

project(VitaminX VERSION 0.1.0 LANGUAGES C CXX)

if (NOT "23" IN_LIST CMAKE_CXX_COMPILER_IMPORT_STD)
    message(FATAL_ERROR
        "C++23 `import std;` is not supported by the active toolchain/generator.\n"
        "Detected CMAKE_CXX_COMPILER_IMPORT_STD = '${CMAKE_CXX_COMPILER_IMPORT_STD}'.\n"
        "Use Ninja with MSVC 14.36+ (VS 2022/2026) or Clang 18+ with libc++.")
endif ()

option(VX_BUILD_TESTS "Build VitaminX unit tests" ON)
option(VX_BUILD_EXAMPLES "Build VitaminX example applications" ON)
option(VX_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(VX_ENABLE_SDL3 "启用 SDL3 跨平台窗口后端" ON)
option(VX_ENABLE_VULKAN "启用 Vulkan C++ (Vulkan-Hpp) 后端" ON)
option(VX_ENABLE_MINIAUDIO "启用 miniaudio 跨平台音频输出后端（可选单头文件）" ON)

find_package(Threads REQUIRED)

# 规范化 VULKAN_SDK 路径分隔符（避免 Windows 反斜杠在路径拼接中产生问题）
set(_vx_vulkan_sdk "")
if (DEFINED ENV{VULKAN_SDK} AND NOT "$ENV{VULKAN_SDK}" STREQUAL "")
    file(TO_CMAKE_PATH "$ENV{VULKAN_SDK}" _vx_vulkan_sdk)
endif ()

# 可选探测 SDL3（兼容标准 SDL3Config.cmake 与 Windows Vulkan SDK 内置库布局）
set(VX_HAS_SDL3 OFF)
if (VX_ENABLE_SDL3)
    if ("${_vx_vulkan_sdk}" STREQUAL ""
        OR NOT EXISTS "${_vx_vulkan_sdk}/cmake/SDL3Config.cmake"
        OR EXISTS "${_vx_vulkan_sdk}/cmake/SDL3headersTargets.cmake")
        find_package(SDL3 CONFIG QUIET
            HINTS
                "${_vx_vulkan_sdk}/cmake"
                "${_vx_vulkan_sdk}"
        )
    endif ()

    if (SDL3_FOUND AND TARGET SDL3::SDL3)
        set(VX_HAS_SDL3 ON)
        message(STATUS "VitaminX: 已通过 Config 找到 SDL3 (${SDL3_VERSION})")
    elseif (NOT "${_vx_vulkan_sdk}" STREQUAL ""
            AND EXISTS "${_vx_vulkan_sdk}/Include/SDL3/SDL.h"
            AND EXISTS "${_vx_vulkan_sdk}/Lib/SDL3.lib")
        add_library(SDL3::SDL3 SHARED IMPORTED)
        set_target_properties(SDL3::SDL3 PROPERTIES
            INTERFACE_INCLUDE_DIRECTORIES "${_vx_vulkan_sdk}/Include"
            IMPORTED_IMPLIB "${_vx_vulkan_sdk}/Lib/SDL3.lib"
            IMPORTED_LOCATION "${_vx_vulkan_sdk}/Bin/SDL3.dll"
        )
        if (EXISTS "${_vx_vulkan_sdk}/Lib/SDL3d.lib" AND EXISTS "${_vx_vulkan_sdk}/Bin/SDL3d.dll")
            set_target_properties(SDL3::SDL3 PROPERTIES
                IMPORTED_IMPLIB_DEBUG "${_vx_vulkan_sdk}/Lib/SDL3d.lib"
                IMPORTED_LOCATION_DEBUG "${_vx_vulkan_sdk}/Bin/SDL3d.dll"
                IMPORTED_IMPLIB_RELEASE "${_vx_vulkan_sdk}/Lib/SDL3.lib"
                IMPORTED_LOCATION_RELEASE "${_vx_vulkan_sdk}/Bin/SDL3.dll"
            )
        endif ()
        set(VX_HAS_SDL3 ON)
        message(STATUS "VitaminX: 已从 VULKAN_SDK 导入 SDL3 (${_vx_vulkan_sdk})")
    else ()
        message(STATUS "VitaminX: 未找到 SDL3，vx.platform 将仅启用 Headless 窗口后端")
    endif ()
endif ()

# 可选探测 Vulkan SDK 与 glslc 着色器编译器
set(VX_HAS_VULKAN OFF)
if (VX_ENABLE_VULKAN)
    find_package(Vulkan QUIET COMPONENTS glslc)
    if (Vulkan_FOUND)
        include(cmake/VulkanHppModule.cmake)
        if (VX_HAS_VULKAN_HPP_MODULE)
            set(VX_HAS_VULKAN ON)
        endif ()
    else ()
        message(STATUS "VitaminX: 未找到 Vulkan SDK，跳过 vx.rhi.vulkan 后端")
    endif ()
endif ()

# 可选探测 miniaudio 单头文件（放入 third_party/miniaudio/miniaudio.h 即可自动启用）
set(VX_HAS_MINIAUDIO OFF)
if (VX_ENABLE_MINIAUDIO)
    find_path(VX_MINIAUDIO_INCLUDE_DIR
        NAMES miniaudio.h
        PATHS
            "${CMAKE_SOURCE_DIR}/third_party/miniaudio"
            "${CMAKE_SOURCE_DIR}/third_party"
    )
    if (VX_MINIAUDIO_INCLUDE_DIR)
        set(VX_HAS_MINIAUDIO ON)
        message(STATUS "VitaminX: 已找到 miniaudio (${VX_MINIAUDIO_INCLUDE_DIR})")
    else ()
        message(STATUS "VitaminX: 未找到 miniaudio.h（放入 third_party/miniaudio/miniaudio.h 即可自动启用）")
    endif ()
endif ()

message(STATUS "VitaminX ${PROJECT_VERSION} | OS=${CMAKE_SYSTEM_NAME} (${CMAKE_SYSTEM_PROCESSOR}) | "
               "CXX=${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} | "
               "import_std=[${CMAKE_CXX_COMPILER_IMPORT_STD}] | SDL3=${VX_HAS_SDL3} | Vulkan=${VX_HAS_VULKAN} | Miniaudio=${VX_HAS_MINIAUDIO} | ImGui=ON (1.93.1-docking) | Lua=ON (5.4.8)")

# 仅作用于项目自身的编译选项；切勿使用全局 add_compile_options()，
# 以免 CMake 自动生成的 `__cmake_cxx23` 目标（编译 `std.ixx`）被注入警告选项。
add_library(vx_project_options INTERFACE)
add_library(VitaminX::ProjectOptions ALIAS vx_project_options)
target_compile_features(vx_project_options INTERFACE cxx_std_23)
target_link_libraries(vx_project_options INTERFACE Threads::Threads)

if (MSVC)
    # 将影响 ABI 的选项（如 /utf-8）同步到 CMake 自动生成的 std 模块目标，
    # 以消除 MSVC 警告 C5050，同时不把 /W4 /WX 泄漏到 std.ixx 中。
    if (TARGET __cmake_cxx23)
        target_compile_options(__cmake_cxx23 PRIVATE /utf-8 /Zc:__cplusplus /Zc:preprocessor)
    endif ()
    target_compile_options(vx_project_options INTERFACE
        /W4
        /permissive-
        /utf-8
        /Zc:__cplusplus
        /Zc:preprocessor
        $<$<BOOL:${VX_WARNINGS_AS_ERRORS}>:/WX>
    )
else ()
    target_compile_options(vx_project_options INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        $<$<BOOL:${VX_WARNINGS_AS_ERRORS}>:-Werror>
    )
endif ()

if (APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    # 解决 macOS SDK <math.h> 与 Homebrew LLVM libc++ <float.h> 在 -std=c++23 模块编译下
    # 缺失 INFINITY / NAN 定义的问题，仅作用于 __cmake_cxx23 私有编译选项。
    if (TARGET __cmake_cxx23
        AND CMAKE_CXX_COMPILER_CLANG_RESOURCE_DIR
        AND EXISTS "${CMAKE_CXX_COMPILER_CLANG_RESOURCE_DIR}/include/__float_infinity_nan.h")
        target_compile_options(__cmake_cxx23 PRIVATE -include __float_infinity_nan.h)
    endif ()

    # 当直接通过 CMake/VS Code preset 调用 Homebrew LLVM 时，补充 libc++ 搜索路径与 rpath。
    get_filename_component(_vx_clang_bin_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    set(_vx_llvm_libcxx_dir "${_vx_clang_bin_dir}/../lib/c++")
    cmake_path(NORMAL_PATH _vx_llvm_libcxx_dir)
    if (EXISTS "${_vx_llvm_libcxx_dir}/libc++.dylib")
        link_directories("${_vx_llvm_libcxx_dir}")
        add_link_options("-Wl,-rpath,${_vx_llvm_libcxx_dir}")
    endif ()
endif ()

include(CTest)

add_subdirectory(modules/core)
add_subdirectory(modules/containers)
add_subdirectory(modules/text)
add_subdirectory(modules/io)
add_subdirectory(modules/math)
add_subdirectory(modules/async)
add_subdirectory(modules/event)
add_subdirectory(modules/reflect)
add_subdirectory(modules/ecs)
add_subdirectory(modules/physics)
add_subdirectory(modules/ai)
add_subdirectory(modules/audio)
add_subdirectory(modules/platform)
add_subdirectory(third_party/imgui)
add_subdirectory(third_party/lua)
add_subdirectory(modules/script)
add_subdirectory(modules/ui)
add_subdirectory(modules/rhi)
if (VX_HAS_VULKAN)
    add_subdirectory(modules/rhi_vulkan)
endif ()
add_subdirectory(modules/engine)
add_subdirectory(modules/test)

if (VX_BUILD_TESTS AND BUILD_TESTING)
    add_subdirectory(tests)
endif ()

if (VX_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif ()
