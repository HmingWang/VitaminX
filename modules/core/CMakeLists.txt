add_library(vx_core STATIC)
add_library(VitaminX::Core ALIAS vx_core)

target_link_libraries(vx_core
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_core
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/core.cppm
                src/types.cppm
                src/platform.cppm
                src/error.cppm
                src/time.cppm
                src/log.cppm
                src/memory.cppm
    PRIVATE
        src/platform.cpp
        src/error.cpp
        src/time.cpp
        src/log.cpp
        src/memory.cpp
)
