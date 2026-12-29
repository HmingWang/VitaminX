add_library(vx_reflect STATIC)
add_library(VitaminX::Reflect ALIAS vx_reflect)

target_link_libraries(vx_reflect
    PUBLIC
        VitaminX::Core
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_reflect
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/reflect.cppm
                src/type_id.cppm
                src/registry.cppm
    PRIVATE
        src/registry.cpp
)
