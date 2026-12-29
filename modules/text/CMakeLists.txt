add_library(vx_text STATIC)
add_library(VitaminX::Text ALIAS vx_text)

target_link_libraries(vx_text
    PUBLIC
        VitaminX::Core
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_text
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/text.cppm
                src/string_utils.cppm
                src/utf8.cppm
                src/intern.cppm
    PRIVATE
        src/string_utils.cpp
        src/utf8.cpp
        src/intern.cpp
)
