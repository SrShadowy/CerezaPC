#!/usr/bin/env python3
"""tools/qa/state_damage.py — confirma o endereço da VIDA por mudança controlada.

Em vez de depender de uma rota gravada com dano, amostra a memória guest em rajada
durante o jogo real e procura campos com FORMA DE HP: um platô estável, uma ou mais
quedas discretas e outro platô (um contador de tempo só sobe; uma posição muda em
todas as amostras; um ponteiro é grande demais). Interpreta cada palavra como u32
e como f32.

Modos:
  # automatizado (rota existente, sem janela) — usado para validar a ferramenta
  python3 tools/qa/state_damage.py --route fps --samples 16 --interval 1

  # INTERATIVO: abre o jogo com janela, você joga e leva dano; a ferramenta detecta
  python3 tools/qa/state_damage.py --interactive --samples 40 --interval 0.5

  # contra um jogo já rodando (exige ser o processo-pai, ptrace_scope=1)
  python3 tools/qa/state_damage.py --pid 12345 --samples 20

Nada é versionado: séries e snapshots ficam na pasta temporária do sistema ($TMPDIR/cereza_qa).
"""
import argparse
import heapq
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import state_probe as sp  # noqa: E402

TEMP = Path(tempfile.gettempdir()) / "cereza_qa" / "cereza_damage"
MAIN = sp.main_base()
PAGE = 0x1000

# Campos de estado plausíveis: vida 1..10000 (u32) ou 1.0..10000.0 (f32).
MAX_U32 = 100000
MIN_F32, MAX_F32 = 1.0, 10000.0


def frames(path):
    try:
        return sum(1 for line in path.read_text(errors="replace").splitlines()
                   if line.startswith("frame-mark:"))
    except OSError:
        return 0


def readable(pid):
    try:
        fd = os.open(f"/proc/{pid}/mem", os.O_RDONLY)
        try:
            return len(os.pread(fd, 4, MAIN)) == 4
        finally:
            os.close(fd)
    except OSError:
        return False


def take(pid, scan_off, scan_size):
    """Páginas da janela de varredura (mais as dos 7 candidatos, por contexto)."""
    pages = sp.snapshot_candidate_windows(pid, sp.candidate_offsets(), MAIN)
    pages.update(sp.snapshot_from_proc(pid, MAIN + scan_off, scan_size))
    return pages


def changing_series(snapshots):
    """Só endereços que mudaram ao menos uma vez -> (u32[], f32[])."""
    events = {}
    for index in range(len(snapshots) - 1):
        before, after = snapshots[index], snapshots[index + 1]
        for page in before.keys() & after.keys():
            old, new = before[page], after[page]
            if len(old) != PAGE or len(new) != PAGE:
                continue
            for off in range(0, PAGE, 4):
                a = struct.unpack_from("<I", old, off)[0]
                b = struct.unpack_from("<I", new, off)[0]
                if a != b:
                    events.setdefault(page + off, []).append((index, a, b))
    if not events:
        return {}

    series = {}
    for addr in events:
        u32s, f32s = [], []
        for snap in snapshots:
            page, off = addr & ~(PAGE - 1), addr & (PAGE - 1)
            data = snap.get(page, b"\0" * PAGE)
            raw = struct.unpack_from("<I", data, off)[0]
            u32s.append(raw)
            f32s.append(struct.unpack_from("<f", data, off)[0])
        series[addr] = (u32s, f32s, events[addr])
    return series


def shape_score(values, is_float, min_value=20.0, min_drop=2.0):
    """Pontua uma série com forma de HP. 0 = descartar.

    Evidência de 2026-11-29: a rota `fps` (sem dano) produziu dezenas de contadores
    de 1..11 caindo de 1 em 1 em pares idênticos. São contagens de quadro/animacão,
    não vida. Exigimos valor mínimo e uma queda de magnitude maior que 1.
    """
    n = len(values)
    if n < 4:
        return 0.0
    if is_float:
        if any(not math.isfinite(v) or not (max(MIN_F32, min_value) <= v <= MAX_F32) for v in values):
            return 0.0
    else:
        if any(v > MAX_U32 or v < min_value for v in values):
            return 0.0

    changes = sum(1 for i in range(n - 1) if values[i] != values[i + 1])
    if changes == 0 or changes > n * 0.6:      # estático ou posição/contador ruidoso
        return 0.0

    drops = [values[i] - values[i + 1] for i in range(n - 1)
             if values[i + 1] < values[i]]
    if not drops or max(drops) < min_drop:      # contador de 1 em 1 não é dano
        return 0.0
    rises = [(values[i + 1] - values[i]) for i in range(n - 1)
             if values[i + 1] > values[i]]

    # HP cai em degraus discretos e não sobe sozinho no meio da amostra.
    span = (max(values) - min(values)) or 1
    magnitude = sum(d for d in drops) / span
    plateau = 1.0 - (changes / n)
    penalty = 1.0 / (1.0 + len(rises))
    return (len(drops) * 10.0) * (0.4 + 0.6 * magnitude) * (0.4 + 0.6 * plateau) * penalty


def rank(series, top_n, min_value, min_drop):
    heap = []
    for addr, (u32s, f32s, events) in series.items():
        best = max(shape_score(u32s, False, min_value, min_drop),
                   shape_score(f32s, True, min_value, min_drop))
        if best <= 0:
            continue
        entry = (best, addr, u32s, f32s, events)
        if len(heap) < top_n:
            heapq.heappush(heap, entry)
        elif entry > heap[0]:
            heapq.heapreplace(heap, entry)
    return sorted(heap, reverse=True)


def report(ranked, emit_capture, samples, series=None, min_value=20.0, min_drop=2.0):
    lines = [f"=== candidatos com forma de HP ({len(ranked)}) — {samples} amostras ==="]
    print(f"\n{lines[0]}", flush=True)

    # Todas as séries que mudaram, não só as ranqueadas: permite re-analisar offline
    # com outros filtros sem relançar o jogo (a vida pode ser um contador de pétalas).
    if series is not None:
        previous = TEMP / "all_series.json"
        if previous.exists():
            history = TEMP / "history"
            history.mkdir(exist_ok=True)
            stamp = time.strftime("%Y%m%d_%H%M%S")
            shutil.copy2(previous, history / f"run_{stamp}.json")
        dump = []
        for addr, (u32s, f32s, events) in series.items():
            dump.append({
                "addr": f"0x{addr:x}",
                "u32": u32s,
                "f32": [round(v, 4) if math.isfinite(v) else None for v in f32s],
                "events": events,
                "score": round(max(shape_score(u32s, False, 1.0, 1.0),
                                   shape_score(f32s, True, 1.0, 1.0)), 2),
            })
        (TEMP / "all_series.json").write_text(json.dumps(dump), encoding="utf-8")
        print(f"  séries completas: {len(dump)} endereços em {TEMP}/all_series.json", flush=True)

    payload = []
    for score, addr, u32s, f32s, events in ranked:
        shown = u32s if max(u32s) <= MAX_U32 else [round(v, 2) for v in f32s]
        lines.append(f"  0x{addr:x} (main+0x{addr - MAIN:x}) score={score:.1f}")
        lines.append(f"    série: {shown}")
        lines.append(f"    quedas: {[(i, a, b) for i, a, b in events][:6]}")
        print(lines[-3], flush=True)
        print(lines[-2], flush=True)
        print(lines[-1], flush=True)
        payload.append({"addr": f"0x{addr:x}", "score": round(score, 2), "series": shown})
    if emit_capture and ranked:
        lines.append("\n/* CANDIDATOS: confirmar visualmente a barra de vida antes de fixar */")
        print(lines[-1], flush=True)
        for score, addr, *_ in ranked[:5]:
            line = f"sdk::runtime_capture(GameAddress::{emit_capture}, 0x{addr:x}ULL);"
            lines.append(line)
            print(line, flush=True)
    if ranked:
        lines.append("\n# Para ligar SEM recompilar (confirme visualmente a barra de vida antes):")
        env_line = f'CEREZA_STATE_ADDRS="{emit_capture.lower()}=0x{ranked[0][1]:x}"'
        lines.append(env_line)
        print(lines[-2], flush=True)
        print(lines[-1], flush=True)
    else:
        lines.append("Nenhum campo com forma de HP nesta sessão: nenhum dano detectado.")
        lines.append("Dica: repita durante um combate, ou aumente --samples/--interval.")
        print(lines[-2], flush=True)
        print(lines[-1], flush=True)

    (TEMP / "series.json").write_text(json.dumps(payload, indent=2), encoding="utf-8")
    (TEMP / "report.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"\nrelatório em {TEMP}/report.txt (fora do git)", flush=True)


def launch(route, interactive, env_extra):
    # Nunca apaga os artefatos da execução anterior: o histórico permite comparar
    # duas replays determinísticas sem relançar o jogo uma terceira vez.
    TEMP.mkdir(parents=True, exist_ok=True)
    source = ROOT.parent / "userdata"
    if source.exists():
        shutil.copytree(source, TEMP / "userdata", dirs_exist_ok=True)
    (TEMP / "userdata" / "save").mkdir(parents=True, exist_ok=True)

    env = os.environ.copy()
    env.update({
        "WT_ROMFS": str(ROOT / "targets" / "romfs"),
        "WT_VOLUME": "100",
        "WT_OPUS_DLL": "libopus.so.0",
        "WT_USERDATA": str(TEMP / "userdata"),
        "WT_FRAMELOG": "60",
        "CEREZA_EXIT_FRAME": "100000",
        "CEREZA_LOG_LEVEL": "INFO",
        "CEREZA_INFOS_FILE": str(ROOT / "logs" / "infos.txt"),
        "WT_INFOS_EVERY_MS": "2000",
        "WT_SHOW": "1" if interactive else "0",
        "WT_AUDIO_MUTE": "0" if interactive else "1",
    })
    if not interactive:
        env["WT_PLAY"] = str(ROOT / "build" / "routes" / route / "input.rec")
    env.update(env_extra)
    log_path = TEMP / "stdout.log"
    log = open(log_path, "w")
    proc = subprocess.Popen(
        [str(ROOT / "build" / "cereza-game"), str(ROOT / "targets" / "exefs" / "main.elf")],
        cwd=str(ROOT), env=env, stdout=log, stderr=subprocess.STDOUT,
    )
    return proc, log, log_path


def selftest():
    """Valida o detector sem o jogo: séries sintéticas com e sem forma de HP."""
    hp_u32 = [100, 100, 100, 87, 87, 87]
    hp_f32 = [100.0, 100.0, 100.0, 87.5, 87.5, 87.5]
    timer = [15, 16, 17, 18, 19, 20]
    position = [10, 42, 77, 130, 5, 91]
    pointer = [896856144, 896856144, 896856112, 896856112, 896856112, 896856112]
    static = [100, 100, 100, 100, 100, 100]
    # Contadores reais vistos na rota `fps` (sem dano): 11 -> 10 -> 9 em platôs.
    frame_counter = [11, 11, 11, 11, 11, 11, 10, 10, 10, 10, 10, 10, 9, 9]
    tiny_flag = [1, 1, 1, 1, 1, 0, 1, 0, 0, 1, 1, 1, 1, 0]

    assert shape_score(hp_u32, False) > 0, "vida u32 não detectada"
    assert shape_score(hp_f32, True) > 0, "vida f32 não detectada"
    assert shape_score(timer, False) == 0, "timer só sobe: deve ser descartado"
    assert shape_score(position, False) == 0, "posição muda sempre: deve ser descartada"
    assert shape_score(pointer, False) == 0, "ponteiro grande: deve ser descartado"
    assert shape_score(static, False) == 0, "estático: deve ser descartado"
    assert shape_score(frame_counter, False) == 0, "contador de quadro não é vida"
    assert shape_score(tiny_flag, False) == 0, "flag 0/1 não é vida"
    print("state_damage selftest: OK (vida u32/f32; timer/posição/ponteiro/contador/flag/estático descartados)")
    return 0


def main():
    if "--selftest" in sys.argv:
        return selftest()
    TEMP.mkdir(parents=True, exist_ok=True)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--route", default="fps", help="rota para o modo automatizado")
    parser.add_argument("--interactive", action="store_true",
                         help="abre o jogo com janela SEM replay: você joga e leva dano")
    parser.add_argument("--pid", type=int, help="anexar a um jogo já rodando (exige ser o pai)")
    parser.add_argument("--samples", type=int, default=16, help="número de snapshots")
    parser.add_argument("--interval", type=float, default=1.0, help="segundos entre snapshots")
    parser.add_argument("--scan-off", default="0x5000000", help="início da janela (hex, relativo a main)")
    parser.add_argument("--scan-size", default="0xF0000", help="tamanho da janela (hex)")
    parser.add_argument("--top", type=int, default=12)
    parser.add_argument("--min-value", type=float, default=20.0,
                         help="valor mínimo plausível de vida (descarta contadores 1..11)")
    parser.add_argument("--min-drop", type=float, default=2.0,
                         help="maior queda mínima (descarta contagens de 1 em 1)")
    parser.add_argument("--wait-frames", type=int, default=12,
                         help="frame-marks antes da 1ª amostra; use 2 em rotas curtas de dano")
    parser.add_argument("--emit-capture", metavar="GAME_ADDRESS", default="CEREZA_HEALTH")
    parser.add_argument("--boot-timeout", type=int, default=240)
    args = parser.parse_args()

    log = None
    proc = None
    log_path = TEMP / "stdout.log"
    if args.pid:
        print(f"anexado ao pid={args.pid}", flush=True)
    else:
        proc, log, log_path = launch(args.route, args.interactive, {})
        print(f"pid={proc.pid}  modo={'INTERATIVO' if args.interactive else 'rota ' + args.route}", flush=True)
        if args.interactive:
            print("Jogue agora e LEVE DANO; amostragem começa em ~20 quadros de gameplay.", flush=True)
        deadline = time.time() + args.boot_timeout
        while time.time() < deadline:
            if proc.poll() is not None:
                print(f"ERRO: jogo saiu (code={proc.returncode})", file=sys.stderr)
                print(log_path.read_text(errors="replace")[-2000:], file=sys.stderr)
                return 1
            if readable(proc.pid) and frames(log_path) >= args.wait_frames:
                break
            time.sleep(1.0)
        else:
            print("ERRO: jogo não entrou em gameplay", file=sys.stderr)
            proc.terminate()
            return 1

    pid = args.pid or proc.pid
    scan_off, scan_size = int(args.scan_off, 16), int(args.scan_size, 16)
    snapshots = []
    try:
        for i in range(args.samples):
            snapshots.append(take(pid, scan_off, scan_size))
            print(f"  amostra {i + 1}/{args.samples}: {len(snapshots[-1])} páginas", flush=True)
            if i + 1 < args.samples:
                time.sleep(args.interval)
        sp.write_pages(str(TEMP / "last.bin"), snapshots[-1])
        series = changing_series(snapshots)
        ranked = rank(series, args.top, args.min_value, args.min_drop)
        report(ranked, args.emit_capture, args.samples, series, args.min_value, args.min_drop)
    finally:
        if proc is not None:
            proc.terminate()
            try:
                proc.wait(timeout=6)
            except subprocess.TimeoutExpired:
                proc.kill()
        if log is not None:
            log.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
