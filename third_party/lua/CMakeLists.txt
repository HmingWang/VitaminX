# Lua 5.4.8 核心 C 静态库（独立于 VitaminX::ProjectOptions，避免触发 /W4 /WX）
file(GLOB VX_LUA_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.c")
list(FILTER VX_LUA_SOURCES EXCLUDE REGEX ".*/(lua|luac|onelua)\\.c$")

add_library(vx_lua STATIC ${VX_LUA_SOURCES})
add_library(VitaminX::Lua ALIAS vx_lua)

target_include_directories(vx_lua
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
)

if (UNIX AND NOT APPLE)
    target_compile_definitions(vx_lua PRIVATE LUA_USE_LINUX)
    target_link_libraries(vx_lua PUBLIC m dl)
elseif (APPLE)
    target_compile_definitions(vx_lua PRIVATE LUA_USE_MACOSX)
endif ()

if (MSVC)
    target_compile_options(vx_lua PRIVATE /W0 /utf-8)
else ()
    target_compile_options(vx_lua PRIVATE -w)
endif ()
