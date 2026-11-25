#!/usr/bin/env bash
# ==============================================================================
# CerezaPC — Build Incremental do Mini-SDK C++20 (src/sdk -> build/libcereza_sdk.a)
# ==============================================================================
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build"
SDK_INCLUDE="${ROOT_DIR}/SDK"
SDK_SRC_DIR="${ROOT_DIR}/src/sdk"
OBJ_DIR="${BUILD_DIR}/obj_sdk"

CXX="${CXX:-clang++}"
AR="${AR:-ar}"

mkdir -p "${OBJ_DIR}"

echo "=== Build Incremental do CerezaPC Mini-SDK (src/sdk/*.cpp) ==="

SOURCES=(
    "types.cpp"
    "memory.cpp"
    "time.cpp"
    "log.cpp"
    "cereza.cpp"
    "cheshire.cpp"
    "camera.cpp"
    "input.cpp"
    "render.cpp"
    "saves.cpp"
    "model_lod.cpp"
    "c_api.cpp"
)

OBJECTS=()
RECOMPILED=0

for src in "${SOURCES[@]}"; do
    SRC_FILE="${SDK_SRC_DIR}/${src}"
    BASE_NAME="$(basename "${src}" .cpp)"
    OBJ_FILE="${OBJ_DIR}/${BASE_NAME}.o"
    OBJECTS+=("${OBJ_FILE}")

    # Compilação incremental rápida: só recompila se o fonte for mais recente que o objeto
    if [[ ! -f "${OBJ_FILE}" ]] || [[ "${SRC_FILE}" -nt "${OBJ_FILE}" ]] || [[ "${SDK_SRC_DIR}/offsets.hpp" -nt "${OBJ_FILE}" ]] || [[ "${SDK_SRC_DIR}/guest_internal.hpp" -nt "${OBJ_FILE}" ]]; then
        echo "  [CXX] src/sdk/${src}"
        "${CXX}" -std=c++20 -O2 -fPIC -Wall -Wextra \
            -I"${SDK_INCLUDE}" -I"${SDK_SRC_DIR}" \
            -c "${SRC_FILE}" -o "${OBJ_FILE}"
        RECOMPILED=$((RECOMPILED + 1))
    fi
done

LIB_OUT="${BUILD_DIR}/libcereza_sdk.a"

if [[ ${RECOMPILED} -gt 0 ]] || [[ ! -f "${LIB_OUT}" ]]; then
    echo "  [AR]  Atualizando biblioteca estática: ${LIB_OUT} (${RECOMPILED} unidades recompiladas)"
    "${AR}" rcs "${LIB_OUT}" "${OBJECTS[@]}"
else
    echo "  [CACHE] Mini-SDK já está atualizado (0 unidades necessárias)."
fi

echo "✅ CerezaPC Mini-SDK pronto em: ${LIB_OUT}"
