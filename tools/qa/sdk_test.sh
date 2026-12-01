#!/usr/bin/env bash
# ==============================================================================
# CerezaPC — Suíte de Testes Empíricos do Mini-SDK (Anti-Regressão)
# ==============================================================================
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build"
SDK_DIR="${ROOT_DIR}/SDK"

CC="${CC:-clang}"
CXX="${CXX:-clang++}"

echo "=== [1/3] Garantindo Build Atualizado do Mini-SDK ==="
"${ROOT_DIR}/tools/build/build_sdk.sh"

echo "=== [2/3] Compilando Suíte Modular de Testes Empíricos ==="
QA_DIR="${ROOT_DIR}/tools/qa"
OBJ_DIR="${BUILD_DIR}/obj_qa"
TEST_BIN="${BUILD_DIR}/sdk_test"
mkdir -p "${OBJ_DIR}"

"${CC}" -std=c11 -O2 -Wall -Wextra -I"${SDK_DIR}" \
    -c "${QA_DIR}/sdk_test_c_api.c" -o "${OBJ_DIR}/sdk_test_c_api.o"

"${CXX}" -std=c++20 -O2 -Wall -Wextra -I"${SDK_DIR}" \
    "${QA_DIR}/sdk_test.cpp" \
    "${QA_DIR}/sdk_test_core.cpp" \
    "${QA_DIR}/sdk_test_time.cpp" \
    "${QA_DIR}/sdk_test_gameplay.cpp" \
    "${QA_DIR}/sdk_test_graphics.cpp" \
    "${QA_DIR}/sdk_test_runtime.cpp" \
    "${QA_DIR}/sdk_test_world.cpp" \
    "${QA_DIR}/sdk_test_game_state.cpp" \
    "${QA_DIR}/sdk_test_infos.cpp" \
    "${QA_DIR}/sdk_test_saves.cpp" \
    "${OBJ_DIR}/sdk_test_c_api.o" \
    -L"${BUILD_DIR}" -lcereza_sdk -lm \
    -o "${TEST_BIN}"

echo "=== [3/3] Executando Validação Empírica (Zero Regressão) ==="
"${TEST_BIN}"

echo "✅ Testes do Mini-SDK concluídos com sucesso total!"
