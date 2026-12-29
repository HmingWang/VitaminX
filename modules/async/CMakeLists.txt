add_library(vx_async STATIC)
add_library(VitaminX::Async ALIAS vx_async)

target_link_libraries(vx_async
    PUBLIC
        VitaminX::Core
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_async
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/async.cppm
                src/queues.cppm
                src/job_system.cppm
                src/channel.cppm
    PRIVATE
        src/job_system.cpp
)
