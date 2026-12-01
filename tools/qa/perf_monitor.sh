#!/usr/bin/env bash
# ==============================================================================
# CerezaPC — Monitor de Performance e Diagnóstico de Hardware (CPU, RAM, VRAM)
# ==============================================================================
set -euo pipefail

DURATION="${1:-10}"
PID_OR_CMD="${2:-}"

VRAM_BUDGET_MB=1024
RSS_BUDGET_MB=2048

echo "======================================================================"
echo " CerezaPC — Monitor de Performance e Diagnóstico de Hardware"
echo " Orçamento Low-VRAM Alvo: < ${VRAM_BUDGET_MB} MB (Compatibilidade GTX 1050 2GB)"
echo " Duração do Monitoramento: ${DURATION} segundos"
echo "======================================================================"

get_vram_usage() {
    if command -v nvidia-smi >/dev/null 2>&1; then
        local used
        used=$(nvidia-smi --query-gpu=memory.used --format=csv,noheader,nounits 2>/dev/null | head -n1 || echo "0")
        echo "${used}"
    else
        echo "0"
    fi
}

get_process_rss() {
    local pid="$1"
    if [[ -f "/proc/${pid}/status" ]]; then
        local rss_kb
        rss_kb=$(grep VmRSS "/proc/${pid}/status" 2>/dev/null | awk '{print $2}' || echo "0")
        echo $((rss_kb / 1024))
    else
        echo "0"
    fi
}

get_process_cpu() {
    local pid="$1"
    if command -v ps >/dev/null 2>&1 && ps -p "${pid}" >/dev/null 2>&1; then
        ps -p "${pid}" -o %cpu --no-headers 2>/dev/null | tr -d ' ' || echo "0"
    else
        echo "0"
    fi
}

TARGET_PID=""
if [[ -n "${PID_OR_CMD}" ]]; then
    if [[ "${PID_OR_CMD}" =~ ^[0-9]+$ ]]; then
        TARGET_PID="${PID_OR_CMD}"
    else
        echo "Iniciando comando de teste: ${PID_OR_CMD}..."
        ${PID_OR_CMD} &
        TARGET_PID=$!
        trap 'kill -9 ${TARGET_PID} 2>/dev/null || true' EXIT
    fi
else
    # Se nenhum PID for passado, monitora a GPU global e o sistema
    echo "Nenhum PID fornecido. Monitorando recursos globais do host..."
fi

MAX_RSS=0
MAX_VRAM=0
CPU_SUM=0
SAMPLES=0

echo -e "\nTempo(s)\tCPU(%)\tRAM RSS(MB)\tVRAM(MB)"
echo "--------------------------------------------------------"

for ((i = 1; i <= DURATION; i++)); do
    CURRENT_CPU=0
    CURRENT_RSS=0
    CURRENT_VRAM=$(get_vram_usage)

    if [[ -n "${TARGET_PID}" ]]; then
        if ! kill -0 "${TARGET_PID}" 2>/dev/null; then
            echo "Processo alvo finalizou antes do tempo."
            break
        fi
        CURRENT_CPU=$(get_process_cpu "${TARGET_PID}")
        CURRENT_RSS=$(get_process_rss "${TARGET_PID}")
    fi

    [[ ${CURRENT_RSS} -gt ${MAX_RSS} ]] && MAX_RSS=${CURRENT_RSS}
    [[ ${CURRENT_VRAM} -gt ${MAX_VRAM} ]] && MAX_VRAM=${CURRENT_VRAM}
    
    CPU_NUM=$(printf "%.0f" "${CURRENT_CPU:-0}" 2>/dev/null || echo "0")
    CPU_SUM=$((CPU_SUM + CPU_NUM))
    SAMPLES=$((SAMPLES + 1))

    printf "%2d s\t\t%s%%\t%4d MB\t\t%4d MB\n" "$i" "${CURRENT_CPU}" "${CURRENT_RSS}" "${CURRENT_VRAM}"
    sleep 1
done

AVG_CPU=0
[[ ${SAMPLES} -gt 0 ]] && AVG_CPU=$((CPU_SUM / SAMPLES))

echo "--------------------------------------------------------"
echo "=== Diagnóstico de Performance ==="
echo "Média de CPU: ${AVG_CPU}%"
echo "Pico de RAM (RSS): ${MAX_RSS} MB (Teto sugerido: ${RSS_BUDGET_MB} MB)"
echo "Pico de VRAM: ${MAX_VRAM} MB (Orçamento Alvo: ${VRAM_BUDGET_MB} MB)"

# Diagnóstico Automatizado
ANOMALIES=0
if [[ ${MAX_VRAM} -gt ${VRAM_BUDGET_MB} ]]; then
    echo "⚠️  ALERTA VRAM: Consumo (${MAX_VRAM} MB) ultrapassa o limite seguro de 1 GB!"
    echo "   -> Ação recomendada: Ativar transcodificação ASTC -> BC7 para evitar stutter na GTX 1050."
    ANOMALIES=$((ANOMALIES + 1))
else
    echo "✅ VRAM dentro do orçamento ideal (< ${VRAM_BUDGET_MB} MB)."
fi

if [[ ${AVG_CPU} -gt 75 ]]; then
    echo "⚠️  ALERTA CPU: Uso médio alto (${AVG_CPU}%). Possível gargalo em threads de Horizon HLE."
    echo "   -> Ação recomendada: Verificar spin-locks em sincronização de frames ou IPC."
    ANOMALIES=$((ANOMALIES + 1))
else
    echo "✅ CPU operando com folga."
fi

if [[ ${ANOMALIES} -eq 0 ]]; then
    echo "🚀 Diagnóstico: Sistema operando de forma leve, fluida e eficiente!"
fi

exit 0
