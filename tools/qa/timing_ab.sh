#!/usr/bin/env bash
# ==============================================================================
# CerezaPC — A/B de cadência de frame (2026-11-29)
#
#   tools/qa/timing_ab.sh [segundos_por_run=40] [nome_da_rota]
#
# Compara a MESMA cena com a telemetria da aba Infos ligada e desligada e
# reporta os "resumo 10s" do HooksTiming. Objetivo: confirmar que
#   1) infos_tick() nao faz I/O na thread do jogo (cadencia por tempo + thread),
#   2) apply_real_time_frame_step() respeita o teto do passo (2 ticks; 4 no modo de 15 fps)
#      (step <= 2.000 na titulo mesmo com hitch), sem mudar o passo normal a 144 fps.
#
# Com rota (ex.: FPS_Low) o replay usa WT_PLAY e entra na cena pesada; nesse modo
# o hook roda em fixed_step (passo constante), entao o item 2 NAO e exercitado —
# o teste serve para medir a queda de fps e o custo da telemetria nela.
# Sem rota, fica na tela de titulo em real_step e exercita os dois itens.
# Requer o dump montado em targets/ (main.elf + romfs). Nao grava no userdata real.
# ==============================================================================
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
DUR="${1:-40}"
ROUTE="${2:-}"
# Com rota o progresso e por QUADRO (1 poll = 1 quadro): janelas de 10 s de
# parede cobrem trechos diferentes da rota em cada corrida, entao NAO sao
# comparaveis. O A/B valido e o tempo de parede ate o MESMO quadro apresentado
# (CEREZA_EXIT_FRAME, cvk_diag.c). Sem rota esse limite fica desligado.
EXIT_FRAME="${3:-0}"
# 4o argumento: 1 liga WT_QA_REAL_STEP (forca real_step sob WT_PLAY para validar
# o teto do passo). Nunca ligado por route.sh; replay fica NAO deterministico.
QA_REAL="${4:-0}"
# Diretorios separados por rota: sem isto uma corrida com rota sobrescreve os
# logs da corrida sem rota e os "resumo 10s" parecem incoerentes (fixed_step
# onde se esperava real_step).
OUT="${TMPDIR:-/tmp}/cereza_qa/cereza_timing_ab${ROUTE:+_$ROUTE}"
mkdir -p "$OUT"

if [[ -n "$ROUTE" ]]; then
    REC="$ROOT/build/routes/$ROUTE/input.rec"
    if [[ ! -f "$REC" ]]; then
        echo "[ERROR] rota nao gravada: $REC" >&2
        exit 1
    fi
fi

BASE=(WT_ROMFS="$ROOT/targets/romfs" WT_SHOW=0 WT_AUDIO_MUTE=1 WT_VOLUME=100)

run_case() {
    local tag="$1"
    local infos="$2"
    local dur="${3:-$DUR}"
    local log="$OUT/$tag.log"
    local -a game=("$ROOT/build/cereza-game" "$ROOT/targets/exefs/main.elf" "$dur")
    local -a env_args=("${BASE[@]}" WT_TRACE="$OUT/$tag.trace" WT_INFOS_EVERY_MS=1000)
    if [[ -n "$infos" ]]; then
        env_args+=(CEREZA_INFOS_FILE="$OUT/$tag.infos.txt")
    fi
    if [[ "$QA_REAL" == "1" ]]; then
        env_args+=(WT_QA_REAL_STEP=1)
    fi
    if [[ -n "$ROUTE" ]]; then
        # Copia fresca do save da rota para cada caso (nunca o userdata real).
        rm -rf "$OUT/work_$tag"
        mkdir -p "$OUT/work_$tag"
        cp -a "$ROOT/build/routes/$ROUTE/userdata/." "$OUT/work_$tag/" 2>/dev/null || true
        env_args+=(WT_PLAY="$REC" WT_USERDATA="$OUT/work_$tag")
        if [[ "$EXIT_FRAME" -gt 0 ]]; then
            env_args+=(CEREZA_EXIT_FRAME="$EXIT_FRAME")
        fi
    fi
    echo "[INFO] $tag: ${dur}s (log: $log)"
    local start_ns end_ns
    start_ns="$(date +%s%N)"
    (cd "$ROOT" && timeout $((dur + 90)) env "${env_args[@]}" "${game[@]}" > "$log" 2>&1) || true
    end_ns="$(date +%s%N)"
    echo $(((end_ns - start_ns) / 1000000)) > "$OUT/$tag.ms"
}

echo "======================================================================"
echo " CerezaPC — A/B de cadencia de frame (${DUR}s por caso)"
if [[ -n "$ROUTE" ]]; then
    if [[ "$QA_REAL" == "1" ]]; then
        echo " Rota: $ROUTE (WT_PLAY + WT_QA_REAL_STEP -> REAL_STEP; replay NAO deterministico)"
        echo " Objetivo: validar o teto do passo do anti-teleporte dentro da rota"
    else
        echo " Rota: $ROUTE (WT_PLAY -> fixed_step; cena pesada reproduzida)"
    fi
    if [[ "$EXIT_FRAME" -gt 0 ]]; then
        echo " Metrica alinhada por quadro: tempo de parede ate o quadro $EXIT_FRAME"
        echo " ATENCAO: os 'resumo 10s' abaixo NAO sao comparaveis entre casos"
        echo "          (1 poll = 1 quadro; 10 s de parede cobrem trechos diferentes da rota)"
    fi
else
    echo " Sem rota (titulo, real_step; exerce o teto do passo)"
fi
echo "======================================================================"
# Sem isto o PRIMEIRO caso sempre paga o boot frio (shader preparation de ~2 s)
# e o segundo ja vem com cache quente: a comparacao de fps ficaria enviesada.
echo "[INFO] aquecimento do cache de shaders (run descartado, 20s)..."
run_case "warmup" "" 20
run_case "infos_off" ""
run_case "infos_on"  "1"

for tag in infos_off infos_on; do
    log="$OUT/$tag.log"
    echo "----------------------------------------------------------------------"
    echo "=== $tag ==="
    printf 'modo do hook: '
    grep -ao 'modo=[a-z_]*' "$log" | sort -u | tr '\n' ' '; echo
    grep -a 'resumo 10s' "$log" | tail -3 || echo "(sem resumo 10s)"
    # A 1a janela e boot frio (shader preparation): separa-la do regime estavel.
    printf 'clamps boot / estavel: '
    grep -a 'resumo 10s' "$log" | head -1 | grep -ao 'clamps=[0-9]*' | awk -F= '{printf "%s / ", $2}'
    grep -a 'resumo 10s' "$log" | tail -n +2 | grep -ao 'clamps=[0-9]*' | awk -F= '{s+=$2} END {print s+0}'
    printf 'step maximo em WARN: '
    grep -a 'queda/slowdown' "$log" | grep -ao 'step=[0-9.]*' | awk -F= '{if ($2+0 > m) m=$2+0} END {printf "%.3f\n", m+0}'
    printf 'marcador do novo teto: '
    grep -ac 'CLAMP passo maximo' "$log" || true
    printf 'GUEST TRAP / HOST SIGNAL: '
    grep -acE 'GUEST TRAP|HOST SIGNAL|FATAL' "$log" || true
done

echo "----------------------------------------------------------------------"
echo "=== telemetria (caso ligado) ==="
if [[ -f "$OUT/infos_on.infos.txt" ]]; then
    echo "infos.txt gerado de forma assincrona: $(wc -l < "$OUT/infos_on.infos.txt") linhas"
    grep -a '^updated_unix=' "$OUT/infos_on.infos.txt" || true
else
    echo "X infos.txt NAO foi gerado"
fi
if compgen -G "$OUT/*.tmp" > /dev/null; then
    echo "X sobrou arquivo .tmp (rename nao concluiu)"
else
    echo "OK nenhum .tmp deixado para tras (rename atomico)"
fi
if [[ "$ROUTE" != "" && "$EXIT_FRAME" -gt 0 ]]; then
    echo "=== A/B alinhado por quadro (tempo de parede ate o quadro $EXIT_FRAME) ==="
    off_ms="$(cat "$OUT/infos_off.ms")"
    on_ms="$(cat "$OUT/infos_on.ms")"
    printf '  %-10s %6s ms\n' infos_off "$off_ms"
    printf '  %-10s %6s ms\n' infos_on "$on_ms"
    awk -v a="$off_ms" -v b="$on_ms" 'BEGIN { d = b - a; p = a > 0 ? 100.0 * d / a : 0; printf "  delta: %+d ms (%+.1f%%) — positivo = telemetria mais lenta\n", d, p }'
    # Se algum caso bateu no limite de tempo antes do quadro N, a comparacao e invalida.
    if (( off_ms >= DUR * 1000 - 2000 || on_ms >= DUR * 1000 - 2000 )); then
        echo "  X AVISO: algum caso caiu no limite de ${DUR}s antes do quadro $EXIT_FRAME; aumente DUR ou diminua EXIT_FRAME"
    fi
else
    echo "=== comparativo de fps medidos (ultima janela de 10s) ==="
    for tag in infos_off infos_on; do
        printf '  %-10s ' "$tag"
        grep -a 'resumo 10s' "$OUT/$tag.log" | tail -1 | grep -ao 'fps=[0-9.]*' || echo "n/d"
    done
fi

# Assercao do modo do hook: e o ponto desta flag. Sem ela, uma rota jamais
# exercita apply_real_time_frame_step() e o teto do passo fica sem validacao.
echo "=== assercao do modo do hook ==="
QA_OK=1
for tag in infos_off infos_on; do
    log="$OUT/$tag.log"
    if [[ "$QA_REAL" == "1" ]]; then
        want="real_step"
    elif [[ -n "$ROUTE" ]]; then
        want="fixed_step"
    else
        want="real_step"
    fi
    if grep -aq "modo=$want" "$log"; then
        echo "  OK $tag: modo=$want (esperado)"
    else
        echo "  X  $tag: modo=$want NAO encontrado"
        QA_OK=0
    fi
done
if [[ "$QA_REAL" == "1" ]]; then
    for tag in infos_off infos_on; do
        n="$(grep -ac 'CLAMP passo maximo' "$OUT/$tag.log" || true)"
        echo "  $tag: $n quadro(s) com o teto do passo aplicado"
    done
fi
[[ "$QA_OK" == "1" ]] || exit 1
