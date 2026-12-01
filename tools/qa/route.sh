#!/usr/bin/env bash
# ==============================================================================
# CerezaPC — rotas de teste gravadas pelo jogador
#
#   tools/qa/route.sh record <nome>                 grava: copia o save atual (../userdata) para
#                                                   build/routes/<nome>/userdata e abre o jogo normalmente
#                                                   sobre uma cópia dele; ao fechar o jogo, o controle
#                                                   (botões, analógicos, câmera do mouse) fica em
#                                                   build/routes/<nome>/input.rec
#   tools/qa/route.sh play <nome> [VAR=valor ...]   repete: o mesmo save (cópia nova a cada vez) e o mesmo
#                                                   controle (WT_PLAY); log em build/routes/<nome>/play.log
#
# O save real (../userdata) nunca é escrito. A repetição segue âncoras (filme de abertura, telas de
# carregamento), então cargas mais lentas não desalinham os comandos. Ao gravar e ao repetir, o passo de
# cada quadro do jogo é estável (hooks_timing.c, WT_REC / WT_PLAY): picos de tempo não adiantam o jogo, e
# o mesmo comando cai no mesmo quadro em toda repetição. Rotas gravadas antes disso (passo pelo relógio)
# podem ter toques no limite de um menu que precisam ser atrasados alguns polls. Exemplo:
#   tools/qa/route.sh play ponte CEREZA_EXIT_FRAME=3000 CEREZA_SHOT_EVERY=300
# Linux First: bash + systemd-run (limite de memória de 8 GB para o jogo).
# ==============================================================================
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
MODE="${1:-}"
NAME="${2:-}"
if [[ -z "$MODE" || -z "$NAME" || ! "$NAME" =~ ^[A-Za-z0-9_.-]+$ ]]; then
    echo "[ERROR] uso: tools/qa/route.sh record|play <nome> [VAR=valor ...]" >&2
    exit 2
fi
shift 2
DIR="$ROOT/build/routes/$NAME"
SAVE_SRC="$ROOT/../userdata"
GAME=("$ROOT/build/cereza-game" "$ROOT/targets/exefs/main.elf")
BASE_ENV=(WT_ROMFS="$ROOT/targets/romfs" WT_VOLUME=100 WT_OPUS_DLL=libopus.so.0)

# a fresh working copy of the route's save, so every run starts from the same point
fresh_save() {
    rm -rf -- "$DIR/work"
    cp -a -- "$DIR/userdata" "$DIR/work"
}

case "$MODE" in
record)
    if [[ -e "$DIR" ]]; then
        echo "[ERROR] a rota $NAME já existe ($DIR): escolha outro nome" >&2
        exit 1
    fi
    mkdir -p "$DIR"
    if [[ -d "$SAVE_SRC" ]]; then
        cp -a -- "$SAVE_SRC" "$DIR/userdata"
    else
        mkdir -p "$DIR/userdata"
    fi
    fresh_save
    echo "[INFO] save copiado para $DIR/userdata; jogue até o ponto desejado e feche o jogo"
    (cd "$ROOT" && env "${BASE_ENV[@]}" WT_USERDATA="$DIR/work" WT_REC="$DIR/input.rec" \
        "${GAME[@]}" > "$DIR/record.log" 2>&1) || true
    echo "[INFO] gravado: $(grep -vc '^#' "$DIR/input.rec" 2>/dev/null || echo 0) mudanças de controle em $DIR/input.rec"
    ;;
play)
    if [[ ! -f "$DIR/input.rec" ]]; then
        echo "[ERROR] rota $NAME não gravada ($DIR/input.rec)" >&2
        exit 1
    fi
    fresh_save
    echo "[INFO] repetindo $NAME (log: $DIR/play.log)"
    (cd "$ROOT" && systemd-run --user --scope --quiet -p MemoryMax=8G -p MemorySwapMax=1G nice -n 10 \
        env "${BASE_ENV[@]}" WT_USERDATA="$DIR/work" WT_PLAY="$DIR/input.rec" "$@" \
        "${GAME[@]}" > "$DIR/play.log" 2>&1) || true
    grep -a "making draw state\|^cvk: time\|input replay: [0-9]* changes" "$DIR/play.log" | tail -40 || true
    ;;
*)
    echo "[ERROR] modo desconhecido: $MODE (record | play)" >&2
    exit 2
    ;;
esac
