add_library(vx_audio STATIC)
add_library(VitaminX::Audio ALIAS vx_audio)

target_link_libraries(vx_audio
    PUBLIC
        VitaminX::Core
        VitaminX::Containers
        VitaminX::Math
        VitaminX::IO
    PRIVATE
        VitaminX::ProjectOptions
)

target_sources(vx_audio
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/audio.cppm
                src/clip.cppm
                src/mixer.cppm
                src/engine.cppm
    PRIVATE
        src/clip.cpp
        src/mixer.cpp
        src/engine.cpp
)

if (VX_HAS_MINIAUDIO)
    target_sources(vx_audio PRIVATE src/output_miniaudio.cpp)
    target_include_directories(vx_audio PRIVATE "${VX_MINIAUDIO_INCLUDE_DIR}")
    # MSVC 已在实现文件内对第三方头单独隔离警告，保留封装代码的 /W4 /WX。
    set_source_files_properties(src/output_miniaudio.cpp PROPERTIES
        COMPILE_OPTIONS "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-w>"
    )
    if (WIN32)
        target_link_libraries(vx_audio PRIVATE ole32)
    elseif (APPLE)
        target_link_libraries(vx_audio PRIVATE
            "-framework CoreAudio"
            "-framework AudioToolbox"
            "-framework CoreFoundation"
        )
    else ()
        target_link_libraries(vx_audio PRIVATE dl m)
    endif ()
else ()
    target_sources(vx_audio PRIVATE src/output_miniaudio_stub.cpp)
endif ()

if (WIN32)
    target_sources(vx_audio PRIVATE src/output_winmm.cpp)
    target_link_libraries(vx_audio PRIVATE winmm)
else ()
    target_sources(vx_audio PRIVATE src/output_native_stub.cpp)
endif ()
