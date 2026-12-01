#!/usr/bin/env bash
# ==============================================================================
# CerezaPC — Wrapper do Mini-SDK (Fase 8.2)
# A implementacao unica esta em tools/build/build_sdk.py; este wrapper existe
# apenas para sdk_test.sh, audit.sh e a aba Ferramentas do launcher.
# No alvo --windows, build_game.py chama o .py direto, sem precisar de bash.
# ==============================================================================
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"

if command -v python3 >/dev/null 2>&1; then
    PY=python3
else
    PY=python
fi

exec "${PY}" "${ROOT_DIR}/tools/build/build_sdk.py" "$@"
