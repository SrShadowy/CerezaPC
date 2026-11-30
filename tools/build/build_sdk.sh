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
    "memory_scan.cpp"
    "time.cpp"
    "log.cpp"
    "runtime.cpp"
    "state_probe.cpp"
    "world_state.cpp"
    "game_state.cpp"
    "infos_export.cpp"
    "cereza.cpp"
    "cheshire.cpp"
    "camera.cpp"
    "input.cpp"
    "render.cpp"
    "saves.cpp"
    "save_library.cpp"
    "model_lod.cpp"
    "c_api.cpp"
)

OBJECTS=()
RECOMPILED=0

# Regra 3 do AGENTS.md: alterar um offset/fonte recompila SOMENTE as unidades que
# realmente o incluem. O compilador gera um .d por objeto (-MMD); comparamos cada
# dependencia com o objeto, em vez de um "-nt" global em offsets.hpp.
object_is_stale() {
    local obj="$1" src="$2" depfile="$3" dep
    if [[ ! -f "${obj}" ]]; then
        return 0
    fi
    if [[ "${src}" -nt "${obj}" ]]; then
        return 0
    fi
    if [[ ! -f "${depfile}" ]]; then
        return 0
    fi
    while IFS= read -r dep; do
        dep="${dep%\\}"
        if [[ -f "${dep}" ]] && [[ "${dep}" -nt "${obj}" ]]; then
            return 0
        fi
    done < <(tr ' ' '\n' < "${depfile}")
    return 1
}

for src in "${SOURCES[@]}"; do
    SRC_FILE="${SDK_SRC_DIR}/${src}"
    BASE_NAME="$(basename "${src}" .cpp)"
    OBJ_FILE="${OBJ_DIR}/${BASE_NAME}.o"
    DEP_FILE="${OBJ_DIR}/${BASE_NAME}.d"
    OBJECTS+=("${OBJ_FILE}")

    if object_is_stale "${OBJ_FILE}" "${SRC_FILE}" "${DEP_FILE}"; then
        echo "  [CXX] src/sdk/${src}"
        "${CXX}" -std=c++20 -O2 -fPIC -Wall -Wextra \
            -I"${SDK_INCLUDE}" -I"${SDK_SRC_DIR}" \
            -MMD -MF "${DEP_FILE}" \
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
