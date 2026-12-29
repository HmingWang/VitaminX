add_library(vx_containers STATIC)
add_library(VitaminX::Containers ALIAS vx_containers)

target_link_libraries(vx_containers
    PUBLIC
        VitaminX::Core
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_containers
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/containers.cppm
                src/sparse_set.cppm
                src/slot_map.cppm
                src/small_vector.cppm
                src/ring_buffer.cppm
                src/bit_set.cppm
    PRIVATE
        src/bit_set.cpp
)
