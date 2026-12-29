add_library(vx_ai STATIC)
add_library(VitaminX::AI ALIAS vx_ai)

target_link_libraries(vx_ai
    PUBLIC
        VitaminX::Core
        VitaminX::Math
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_ai
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/ai.cppm
                src/nav_grid.cppm
                src/steering.cppm
                src/behavior_tree.cppm
    PRIVATE
        src/nav_grid.cpp
        src/steering.cpp
        src/behavior_tree.cpp
)
