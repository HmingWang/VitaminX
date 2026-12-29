# 必须在 project(...) 之前引入，以便 CMake 在探测编译器时同步检测 `import std;`。
if (NOT DEFINED CMAKE_EXPERIMENTAL_CXX_IMPORT_STD)
    if (CMAKE_VERSION VERSION_GREATER_EQUAL "4.3.0")
        set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "451f2fe2-a8a2-47c3-bc32-94786d8fc91b")
    elseif (CMAKE_VERSION VERSION_GREATER_EQUAL "4.0.3")
        set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "d0edc3af-4c50-42ea-a356-e2862fe7a444")
    elseif (CMAKE_VERSION VERSION_GREATER_EQUAL "4.0.0")
        set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "a9e1cf81-9932-4810-974b-6eccaf14e457")
    elseif (CMAKE_VERSION VERSION_GREATER_EQUAL "3.31.8")
        set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "d0edc3af-4c50-42ea-a356-e2862fe7a444")
    elseif (CMAKE_VERSION VERSION_GREATER_EQUAL "3.30.0")
        set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "0e5b6991-d74f-4b3d-a41c-cf096e0b2508")
    else ()
        message(FATAL_ERROR "VitaminX requires CMake >= 3.30 for C++23 `import std;` support.")
    endif ()
endif ()

# 在 macOS 上，Homebrew LLVM 的 libc++.modules.json 位于 <prefix>/lib/c++/，
# clang++ -print-file-name=libc++.modules.json 无法自动定位，需在 project() 前设置。
if (CMAKE_HOST_APPLE AND NOT CMAKE_CXX_STDLIB_MODULES_JSON)
    if (CMAKE_CXX_COMPILER)
        set(_vx_cxx_hint "${CMAKE_CXX_COMPILER}")
    elseif (DEFINED ENV{CXX} AND NOT "$ENV{CXX}" STREQUAL "")
        set(_vx_cxx_hint "$ENV{CXX}")
    else ()
        set(_vx_cxx_hint "clang++")
    endif ()

    if (IS_ABSOLUTE "${_vx_cxx_hint}")
        set(_vx_cxx_bin "${_vx_cxx_hint}")
    else ()
        find_program(_vx_cxx_bin NAMES "${_vx_cxx_hint}")
    endif ()

    if (_vx_cxx_bin AND EXISTS "${_vx_cxx_bin}")
        get_filename_component(_vx_cxx_dir "${_vx_cxx_bin}" DIRECTORY)
        file(REAL_PATH "${_vx_cxx_bin}" _vx_cxx_real)
        get_filename_component(_vx_cxx_real_dir "${_vx_cxx_real}" DIRECTORY)

        foreach (_vx_candidate IN ITEMS
            "${_vx_cxx_dir}/../lib/c++/libc++.modules.json"
            "${_vx_cxx_real_dir}/../lib/c++/libc++.modules.json"
            "${_vx_cxx_dir}/../lib/libc++.modules.json"
            "${_vx_cxx_real_dir}/../lib/libc++.modules.json"
        )
            cmake_path(NORMAL_PATH _vx_candidate)
            if (EXISTS "${_vx_candidate}")
                set(CMAKE_CXX_STDLIB_MODULES_JSON "${_vx_candidate}" CACHE FILEPATH
                    "Path to libc++.modules.json for C++23 import std;" FORCE)
                break ()
            endif ()
        endforeach ()
    endif ()

    unset(_vx_cxx_bin CACHE)
    unset(_vx_cxx_bin)
    unset(_vx_cxx_hint)
    unset(_vx_cxx_dir)
    unset(_vx_cxx_real)
    unset(_vx_cxx_real_dir)
    unset(_vx_candidate)
endif ()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_MODULE_STD ON)
set(CMAKE_CXX_SCAN_FOR_MODULES ON)
