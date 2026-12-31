cmake_minimum_required(VERSION 3.30)

# 在启用编译器前统一标准库模块、引擎和第三方静态库的 MSVC 运行库。
# 发布版使用 /MT，调试版使用 /MTd，编辑器导出同目录播放器时无需附带 VC 运行库。
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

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
option(VX_BUILD_EDITOR "Build VitaminX visual editor workbench" ON)
option(VX_BUILD_TOOLS "Build VitaminX official CLI tools (vx_cook)" ON)
option(VX_BUILD_RUNTIME "Build VitaminX standalone game player runtime (vx_player)" ON)
option(VX_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(VX_ENABLE_GLFW "启用内置静态 GLFW 3.4 跨平台窗口后端" ON)
option(VX_ENABLE_VULKAN "启用 Vulkan C++ (Vulkan-Hpp) 后端" ON)
option(VX_ENABLE_MINIAUDIO "启用 miniaudio 跨平台音频输出后端（可选单头文件）" ON)

find_package(Threads REQUIRED)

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

# 可选内置静态构建 GLFW 3.4（零外部运行时 DLL 依赖）
set(VX_HAS_GLFW OFF)
if (VX_ENABLE_GLFW)
    if (EXISTS "${CMAKE_SOURCE_DIR}/third_party/glfw/CMakeLists.txt")
        set(GLFW_LIBRARY_TYPE STATIC CACHE STRING "" FORCE)
        set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
        set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
        set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
        set(USE_MSVC_RUNTIME_LIBRARY_DLL OFF CACHE BOOL "" FORCE)

        set(_vx_glfw_can_build ON)
        if (APPLE)
            enable_language(OBJC)
        elseif (UNIX AND NOT APPLE)
            # 按需探测 X11 与 Wayland 依赖；若无桌面开发包则优雅降级为 Headless
            set(_vx_glfw_x11 OFF)
            find_package(X11 QUIET)
            if (X11_FOUND
                AND X11_X11_INCLUDE_PATH
                AND X11_Xrandr_INCLUDE_PATH
                AND X11_Xinerama_INCLUDE_PATH
                AND X11_Xkb_INCLUDE_PATH
                AND X11_Xcursor_INCLUDE_PATH
                AND X11_Xi_INCLUDE_PATH
                AND X11_Xshape_INCLUDE_PATH)
                set(_vx_glfw_x11 ON)
            endif ()

            set(_vx_glfw_wayland OFF)
            find_program(_vx_wayland_scanner NAMES wayland-scanner)
            find_package(PkgConfig QUIET)
            if (_vx_wayland_scanner AND PkgConfig_FOUND)
                pkg_check_modules(_VX_WAYLAND QUIET
                    wayland-client>=0.2.7
                    wayland-cursor>=0.2.7
                    wayland-egl>=0.2.7
                    xkbcommon>=0.5.0)
                if (_VX_WAYLAND_FOUND)
                    set(_vx_glfw_wayland ON)
                endif ()
            endif ()

            set(GLFW_BUILD_X11 ${_vx_glfw_x11} CACHE BOOL "" FORCE)
            set(GLFW_BUILD_WAYLAND ${_vx_glfw_wayland} CACHE BOOL "" FORCE)
            if (NOT _vx_glfw_x11 AND NOT _vx_glfw_wayland)
                set(_vx_glfw_can_build OFF)
                message(STATUS "VitaminX: Linux 环境未检测到 X11/Wayland 开发包，vx.platform 将仅启用 Headless 窗口后端")
            endif ()
        endif ()

        if (_vx_glfw_can_build)
            add_subdirectory(third_party/glfw)
            set(VX_HAS_GLFW ON)
            message(STATUS "VitaminX: 已内置静态构建 GLFW 3.4（零外部运行时 DLL 依赖）")
        endif ()
    else ()
        message(STATUS "VitaminX: 未找到 third_party/glfw/CMakeLists.txt，vx.platform 将仅启用 Headless 窗口后端")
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
               "import_std=[${CMAKE_CXX_COMPILER_IMPORT_STD}] | GLFW=${VX_HAS_GLFW} | Vulkan=${VX_HAS_VULKAN} | Miniaudio=${VX_HAS_MINIAUDIO} | ImGui=ON (1.93.1-docking) | Lua=ON (5.4.8)")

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

if (VX_BUILD_RUNTIME)
    add_subdirectory(runtime)
endif ()

if (VX_BUILD_TOOLS)
    add_subdirectory(tools)
endif ()

if (VX_BUILD_EDITOR)
    add_subdirectory(editor)
endif ()

if (VX_BUILD_TESTS AND BUILD_TESTING)
    add_subdirectory(tests)
endif ()

if (VX_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif ()
