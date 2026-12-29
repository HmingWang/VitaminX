add_library(vx_event STATIC)
add_library(VitaminX::Event ALIAS vx_event)

target_link_libraries(vx_event
    PUBLIC
        VitaminX::Core
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_event
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/event.cppm
                src/signal.cppm
                src/event_bus.cppm
    PRIVATE
        src/event_bus.cpp
)
