#!/usr/bin/env bash
# ==============================================================================
# CerezaPC — Suíte de Testes Empíricos do Mini-SDK (Anti-Regressão)
# ==============================================================================
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build"
SDK_DIR="${ROOT_DIR}/SDK"

CXX="${CXX:-clang++}"

echo "=== [1/3] Garantindo Build Atualizado do Mini-SDK ==="
"${ROOT_DIR}/tools/build/build_sdk.sh"

echo "=== [2/3] Compilando Suíte de Testes Empíricos ==="
TEST_SRC="${ROOT_DIR}/tools/qa/sdk_test.cpp"
TEST_BIN="${BUILD_DIR}/sdk_test"

"${CXX}" -std=c++20 -O2 -Wall -Wextra -I"${SDK_DIR}" \
    "${TEST_SRC}" -L"${BUILD_DIR}" -lcereza_sdk -lm \
    -o "${TEST_BIN}"

echo "=== [3/3] Executando Validação Empírica (Zero Regressão) ==="
"${TEST_BIN}"

echo "✅ Testes do Mini-SDK concluídos com sucesso total!"
