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

target_compile_options(cereza_sdk PRIVATE
    -Wall
    -Wextra
    -Wpedantic
    -fPIC
)
