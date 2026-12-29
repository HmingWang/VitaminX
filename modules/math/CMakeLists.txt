add_library(vx_math STATIC)
add_library(VitaminX::Math ALIAS vx_math)

target_link_libraries(vx_math
    PUBLIC
        VitaminX::Core
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_math
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/math.cppm
                src/scalar.cppm
                src/vec.cppm
                src/mat.cppm
                src/quat.cppm
                src/transform.cppm
                src/geometry.cppm
                src/color.cppm
                src/random.cppm
    PRIVATE
        src/random.cpp
)
