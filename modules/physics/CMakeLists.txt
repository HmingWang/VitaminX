add_library(vx_physics STATIC)
add_library(VitaminX::Physics ALIAS vx_physics)

target_link_libraries(vx_physics
    PUBLIC
        VitaminX::Core
        VitaminX::Containers
        VitaminX::Math
        VitaminX::Event
        VitaminX::Reflect
        VitaminX::Ecs
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_physics
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/physics.cppm
                src/shapes.cppm
                src/broadphase.cppm
                src/narrowphase.cppm
                src/bvh.cppm
                src/world.cppm
    PRIVATE
        src/broadphase.cpp
        src/narrowphase.cpp
        src/bvh.cpp
        src/world.cpp
)
