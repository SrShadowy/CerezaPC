cmake_minimum_required(VERSION 3.20)
project(cereza_sdk LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(SDK_HEADERS
    cereza_sdk.hpp
    core/types.hpp
    core/memory.hpp
    core/runtime.hpp
    core/probe.hpp
    core/time.hpp
    core/log.hpp
    gameplay/cereza.hpp
    gameplay/cheshire.hpp
    gameplay/camera.hpp
    gameplay/input.hpp
    gameplay/world.hpp
    gameplay/state.hpp
    graphics/render.hpp
    graphics/model_lod.hpp
    cereza_sdk_c.h
    storage/saves.hpp
)

set(SDK_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/types.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/memory.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/memory_scan.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/time.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/log.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/runtime.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/state_probe.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/world_state.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/game_state.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/infos_export.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/cereza.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/cheshire.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/camera.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/input.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/render.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/saves.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/save_library.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/model_lod.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk/c_api.cpp
)

add_library(cereza_sdk STATIC ${SDK_SOURCES} ${SDK_HEADERS})

target_include_directories(cereza_sdk PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../src/sdk>
    $<INSTALL_INTERFACE:include>
)

# Fase 8.2: o alvo Linux mantem EXATAMENTE as flags de antes (-fPIC incluido).
# No PE o -fPIC nao existe e as definicoes/links passam a ser do mingw-w64.
if(WIN32)
    target_compile_definitions(cereza_sdk PRIVATE
        _WIN32_WINNT=0x0A00
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )
    if(MINGW)
        target_compile_options(cereza_sdk PRIVATE -Wall -Wextra -Wpedantic)
    elseif(MSVC)
        target_compile_options(cereza_sdk PRIVATE /W4 /permissive-)
    endif()
    target_link_libraries(cereza_sdk PUBLIC ws2_32 user32 advapi32)
else()
    target_compile_options(cereza_sdk PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -fPIC
    )
endif()
