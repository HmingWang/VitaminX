add_library(vx_test STATIC)
add_library(VitaminX::Test ALIAS vx_test)

target_link_libraries(vx_test
    PUBLIC
        VitaminX::Core
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_test
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/test.cppm
    PRIVATE
        src/test.cpp
)
