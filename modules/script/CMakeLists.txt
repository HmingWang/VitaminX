add_library(vx_script STATIC)
add_library(VitaminX::Script ALIAS vx_script)

target_link_libraries(vx_script
    PUBLIC
        VitaminX::Core
        VitaminX::Math
        VitaminX::IO
    PRIVATE
        vx_lua
        VitaminX::ProjectOptions
)

target_sources(vx_script
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/script.cppm
                src/vm.cppm
    PRIVATE
        src/vm.cpp
)
