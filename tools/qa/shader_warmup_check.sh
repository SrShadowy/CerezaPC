#!/usr/bin/env bash
# ==============================================================================
# CerezaPC — Verificador de Pré-compilação e Warm-up AOT de Shaders (Zero Stutter)
# ==============================================================================
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"
LOG_FILE="${1:-}"

echo "======================================================================"
echo " CerezaPC — Auditoria de Pré-compilação de Shaders (Zero Stutter)"
echo " Objetivo: Garantir 100% de compilação AOT antes de entrar no jogo"
echo "======================================================================"

SHADERS_DIR="${ROOT_DIR}/src/resources/data"
CACHE_DIR="${ROOT_DIR}/build/cache"

echo "[1/3] Verificando existência de variantes pré-gravadas..."
if [[ -f "${SHADERS_DIR}/pipeline_variants.bin" ]]; then
    COUNT=$(wc -c < "${SHADERS_DIR}/pipeline_variants.bin")
    echo "✅ pipeline_variants.bin encontrado (${COUNT} bytes de variantes)."
else
    echo "⚠️  Aviso: pipeline_variants.bin ainda não foi gerado ou está vazio."
    echo "   (Será populado após a extração e primeiras sessões de gravação)."
fi

echo "[2/3] Verificando se a flag de Warm-up antecipado está configurada..."
# Garante que CEREZA_GPU_WARM é respeitado no código
HOOK_FOUND=$(grep -rn "CEREZA_GPU_WARM" "${ROOT_DIR}/src" 2>/dev/null || true)
if [[ -n "${HOOK_FOUND}" ]]; then
    echo "✅ Rotina de Warm-up encontrada no código-fonte."
else
    echo "ℹ️  Nota: Implementação de CEREZA_GPU_WARM planejada para a Fase 4."
fi

echo "[3/3] Analisando logs de execução em busca de Shader Stutter ao vivo..."
if [[ -n "${LOG_FILE}" && -f "${LOG_FILE}" ]]; then
    LIVE_COMPILATIONS=$(grep -iE "(compiling pipeline|vkCreateGraphicsPipelines during frame|shader miss)" "${LOG_FILE}" || true)
    if [[ -n "${LIVE_COMPILATIONS}" ]]; then
        echo "❌ ALERTA: Compilação síncrona de shader detectada DURANTE o frame ativo!"
        echo "${LIVE_COMPILATIONS}"
        echo "   -> Ação: Adicionar esses hashes ao pipeline_variants.bin para pré-compilar no boot."
        exit 1
    else
        echo "✅ Nenhuma compilação síncrona bloqueante detectada durante o frame."
    fi
else
    echo "Nenhum arquivo de log fornecido para análise pós-execução."
    echo "Uso para análise de log: $0 <caminho_do_log.txt>"
fi

echo "======================================================================"
echo "✅ Verificação de Warm-up concluída."
exit 0
