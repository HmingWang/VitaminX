add_library(vx_ecs STATIC)
add_library(VitaminX::Ecs ALIAS vx_ecs)

target_link_libraries(vx_ecs
    PUBLIC
        VitaminX::Core
        VitaminX::Containers
        VitaminX::Async
        VitaminX::Event
        VitaminX::Reflect
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_ecs
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/ecs.cppm
                src/entity.cppm
                src/storage.cppm
                src/world.cppm
                src/commands.cppm
                src/schedule.cppm
    PRIVATE
        src/world.cpp
        src/schedule.cpp
)
