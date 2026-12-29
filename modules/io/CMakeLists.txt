add_library(vx_io STATIC)
add_library(VitaminX::IO ALIAS vx_io)

target_link_libraries(vx_io
    PUBLIC
        VitaminX::Core
        VitaminX::Text
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_io
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/io.cppm
                src/binary.cppm
                src/json.cppm
                src/vfs.cppm
                src/pak.cppm
    PRIVATE
        src/binary.cpp
        src/json.cpp
        src/vfs.cpp
        src/pak.cpp
)
