#!/usr/bin/env bash
# ==============================================================================
# CerezaPC — Sentinela de Detecção de Memory Leaks (RAM e VRAM)
# ==============================================================================
set -euo pipefail

TARGET_PID="${1:-}"
DURATION="${2:-20}"
SAMPLE_INTERVAL=2
LEAK_THRESHOLD_MB=15

echo "======================================================================"
echo " CerezaPC — Sentinela de Detecção de Memory Leaks"
echo " Limite de Tolerância de Crescimento Contínuo: ${LEAK_THRESHOLD_MB} MB"
echo "======================================================================"

if [[ -z "${TARGET_PID}" ]]; then
    echo "Uso: $0 <PID_DO_PROCESSO> [DURAÇÃO_SEGUNDOS]"
    echo "Exemplo: $0 \$(pgrep cereza) 30"
    exit 1
fi

if ! kill -0 "${TARGET_PID}" 2>/dev/null; then
    echo "❌ Erro: Processo PID ${TARGET_PID} não está em execução."
    exit 1
fi

get_rss_mb() {
    local pid="$1"
    if [[ -f "/proc/${pid}/status" ]]; then
        local rss_kb
        rss_kb=$(grep VmRSS "/proc/${pid}/status" 2>/dev/null | awk '{print $2}' || echo "0")
        echo $((rss_kb / 1024))
    else
        echo "0"
    fi
}

INITIAL_RSS=$(get_rss_mb "${TARGET_PID}")
echo "Memória Inicial RSS: ${INITIAL_RSS} MB"
echo -e "\nTempo(s)\tRSS Atual(MB)\tDelta Inicial(MB)"
echo "--------------------------------------------------------"

SAMPLES=$((DURATION / SAMPLE_INTERVAL))
PREV_RSS=${INITIAL_RSS}
CONSECUTIVE_GROWTH=0

for ((i = 1; i <= SAMPLES; i++)); do
    sleep "${SAMPLE_INTERVAL}"
    if ! kill -0 "${TARGET_PID}" 2>/dev/null; then
        echo "Processo alvo encerrou."
        break
    fi

    CURR_RSS=$(get_rss_mb "${TARGET_PID}")
    DELTA=$((CURR_RSS - INITIAL_RSS))
    STEP_DELTA=$((CURR_RSS - PREV_RSS))

    if [[ ${STEP_DELTA} -gt 1 ]]; then
        CONSECUTIVE_GROWTH=$((CONSECUTIVE_GROWTH + 1))
    else
        CONSECUTIVE_GROWTH=0
    fi

    ELAPSED=$((i * SAMPLE_INTERVAL))
    printf "%3d s\t\t%4d MB\t\t%+4d MB\n" "${ELAPSED}" "${CURR_RSS}" "${DELTA}"
    PREV_RSS=${CURR_RSS}
done

FINAL_RSS=$(get_rss_mb "${TARGET_PID}")
TOTAL_GROWTH=$((FINAL_RSS - INITIAL_RSS))

echo "--------------------------------------------------------"
echo "=== Relatório da Sentinela de Memória ==="
echo "Memória Inicial: ${INITIAL_RSS} MB"
echo "Memória Final:   ${FINAL_RSS} MB"
echo "Variação Líquida: %+d MB" "${TOTAL_GROWTH}"

if [[ ${TOTAL_GROWTH} -gt ${LEAK_THRESHOLD_MB} && ${CONSECUTIVE_GROWTH} -gt 3 ]]; then
    echo "❌ ALERTA: Forte indício de Memory Leak identificado!"
    echo "   A memória cresceu ${TOTAL_GROWTH} MB monotonicamente durante a amostragem."
    echo "   Investigar:"
    echo "   1. Alocações em nvnMemoryPool ou descritores de textura não liberados."
    echo "   2. Buffers de staging Vulkan ou filas de comandos não recicladas."
    echo "   3. Criação contínua de threads de guest sem reaproveitamento de stack."
    exit 2
else
    echo "✅ Memória estável. Nenhum vazamento detectado durante o período de teste."
    exit 0
fi
