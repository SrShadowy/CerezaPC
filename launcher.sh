#!/usr/bin/env bash
# ==============================================================================
# CerezaPC — Script de Inicialização do Launcher (Linux)
# ==============================================================================
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "${SCRIPT_DIR}"

VENV_DIR="${SCRIPT_DIR}/.venv"
PYTHON_BIN="python3"

if ! command -v "${PYTHON_BIN}" >/dev/null 2>&1; then
    echo "❌ Erro: python3 não encontrado no sistema. Instale o Python 3.10+."
    exit 1
fi

# Cria o ambiente virtual caso não exista
if [[ ! -d "${VENV_DIR}" ]]; then
    echo "📦 Criando ambiente virtual Python (.venv)..."
    "${PYTHON_BIN}" -m venv --system-site-packages "${VENV_DIR}"
fi

# Ativa o ambiente virtual
VENV_PYTHON="${VENV_DIR}/bin/python"
VENV_PIP="${VENV_DIR}/bin/pip"

# Verifica se o PyQt6 está disponível; caso contrário, instala via requirements.txt
if ! "${VENV_PYTHON}" -c "import PyQt6, lz4" >/dev/null 2>&1; then
    echo "📥 Instalando dependências do Launcher (PyQt6)..."
    "${VENV_PIP}" install -q -r launcher/requirements.txt
fi

echo "🚀 Iniciando CerezaPC Launcher..."
exec "${VENV_PYTHON}" launcher/main.py "$@"
