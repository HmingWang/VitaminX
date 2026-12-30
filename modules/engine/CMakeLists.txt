add_library(vx_engine STATIC)
add_library(VitaminX::Engine ALIAS vx_engine)

target_link_libraries(vx_engine
    PUBLIC
        VitaminX::Core
        VitaminX::Containers
        VitaminX::Text
        VitaminX::IO
        VitaminX::Math
        VitaminX::Async
        VitaminX::Event
        VitaminX::Reflect
        VitaminX::Ecs
        VitaminX::Physics
        VitaminX::AI
        VitaminX::Audio
        VitaminX::Platform
        VitaminX::UI
        VitaminX::Script
        VitaminX::Rhi
    PRIVATE
        VitaminX::ProjectOptions
)

if (VX_HAS_VULKAN)
    set(_vx_engine_backend_src src/backend_vulkan.cpp)
    target_link_libraries(vx_engine PRIVATE VitaminX::RhiVulkan)
else ()
    set(_vx_engine_backend_src src/backend_stub.cpp)
endif ()

target_sources(vx_engine
    PUBLIC
        FILE_SET CXX_MODULES
            BASE_DIRS src
            FILES
                src/engine.cppm
                src/components.cppm
                src/assets.cppm
                src/loaders.cppm
                src/ibl.cppm
                src/scene.cppm
                src/debug_draw.cppm
                src/renderer2d.cppm
                src/ui_renderer.cppm
                src/animation.cppm
                src/character.cppm
                src/particles.cppm
                src/async_loader.cppm
                src/renderer.cppm
                src/hot_reload.cppm
                src/inspector.cppm
                src/overlay.cppm
                src/editor.cppm
                src/combat.cppm
                src/game_hud.cppm
                src/script_api.cppm
                src/packager.cppm
                src/application.cppm
    PRIVATE
        src/components.cpp
        src/assets.cpp
        src/loaders.cpp
        src/ibl.cpp
        src/scene.cpp
        src/debug_draw.cpp
        src/renderer2d.cpp
        src/ui_renderer.cpp
        src/animation.cpp
        src/character.cpp
        src/particles.cpp
        src/async_loader.cpp
        src/renderer.cpp
        src/hot_reload.cpp
        src/inspector.cpp
        src/overlay.cpp
        src/editor.cpp
        src/combat.cpp
        src/game_hud.cpp
        src/script_api.cpp
        src/packager.cpp
        src/application.cpp
        ${_vx_engine_backend_src}
)
