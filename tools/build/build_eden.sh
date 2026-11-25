#!/bin/bash
# CerezaPC — Build Eden Vulkan Engine Shared Library
# Linux First: POSIX bash. Budget: <= 120 lines.

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build"
EDEN_DIR="/tmp/eden"
EDEN_BUILD="/tmp/eden_build"

mkdir -p "${BUILD_DIR}" /tmp/eden_objs

if [ ! -d "${EDEN_DIR}" ]; then
    echo "eden_vk: Eden source not found in /tmp/eden, copying from /home/shadowy/Documentos/GitHub/eden..."
    cp -r /home/shadowy/Documentos/GitHub/eden /tmp/eden
fi

if [ ! -f "${EDEN_BUILD}/src/video_core/libvideo_core.a" ]; then
    echo "eden_vk: Eden static libraries not found in /tmp/eden_build, configuring and building..."
    mkdir -p "${EDEN_BUILD}"
    cmake -B "${EDEN_BUILD}" -S "${EDEN_DIR}" -GNinja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
        -DVulkanHeaders_FORCE_BUNDLED=ON \
        -DENABLE_QT=OFF \
        -DENABLE_SDL2=OFF \
        -DYUZU_TESTS=OFF
    ninja -C "${EDEN_BUILD}" video_core shader_recompiler sirit
fi

echo "eden_vk: Compiling Eden bridge translation units..."
CXX=${CXX:-g++}
CC=${CC:-gcc}

EDEN_INCS=(
    -I"${ROOT_DIR}/src/runtime"
    -I"${ROOT_DIR}/src/runtime/eden_vk"
    -I/home/shadowy/.local/include
    -I"${EDEN_DIR}/src"
    -I"${EDEN_BUILD}/src"
    -I"${EDEN_DIR}/externals/Vulkan-Headers/include"
    -I"${EDEN_DIR}/externals/dynarmic/include"
    -I"${EDEN_DIR}/externals/sirit/include"
    -I"${EDEN_DIR}/externals/bc_decoder/include"
    -I"${EDEN_DIR}/externals/stb"
    -I"${EDEN_DIR}/externals/reshadefx/include"
    -I"${EDEN_DIR}/externals/oaknut/include"
)

OBJS=()
for src in "${ROOT_DIR}"/src/runtime/eden_vk/*.cpp; do
    base="$(basename "${src}" .cpp)"
    obj="/tmp/eden_objs/${base}.o"
    ${CXX} -std=c++23 -O2 -fno-rtti -fPIC -c "${src}" -o "${obj}" "${EDEN_INCS[@]}"
    OBJS+=("${obj}")
done

for src in nvn_vk_state nvn_vk_builder; do
    obj="/tmp/eden_objs/${src}.o"
    ${CC} -O2 -fPIC -c "${ROOT_DIR}/src/runtime/nvn_vk/${src}.c" -o "${obj}" \
        -I"${ROOT_DIR}/src/runtime" -I"${ROOT_DIR}/src/runtime/nvn_vk"
    OBJS+=("${obj}")
done

echo "eden_vk: Linking ${BUILD_DIR}/libeden_vulkan.so..."
${CXX} -shared -fPIC -o "${BUILD_DIR}/libeden_vulkan.so" "${OBJS[@]}" \
    -Wl,--whole-archive \
    "${EDEN_BUILD}/src/video_core/libvideo_core.a" \
    "${EDEN_BUILD}/src/shader_recompiler/libshader_recompiler.a" \
    "${EDEN_BUILD}/_deps/sirit-build/src/libsirit.a" \
    "${EDEN_BUILD}/externals/libbc_decoder.a" \
    "${EDEN_BUILD}/externals/libstb.a" \
    "${EDEN_BUILD}/externals/libreshadefx.a" \
    "${EDEN_BUILD}/src/video_core/gpu_logging/libgpu_logging.a" \
    "${EDEN_BUILD}/src/common/libcommon.a" \
    "${EDEN_BUILD}/src/dynarmic/src/dynarmic/libdynarmic.a" \
    "${EDEN_BUILD}/_deps/jacinth-build/libjacinth.a" \
    "${EDEN_BUILD}/_deps/hydrocarbon-build/libhydrocarbon.a" \
    "${EDEN_BUILD}/src/common/libzbic_compression.a" \
    "${EDEN_BUILD}/externals/glad/libglad.a" \
    -Wl,--no-whole-archive \
    -lSDL3 -lvulkan -lzstd -llz4 -lboost_context -lboost_filesystem -lavcodec -lavformat -lavutil

echo "eden_vk: Built ${BUILD_DIR}/libeden_vulkan.so successfully."
