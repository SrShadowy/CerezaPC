#!/usr/bin/env python3
"""tools/qa/state_confirm.py — confirmação empírica de endereços COM O JOGO ABERTO.

Lança build/cereza-game como processo FILHO (obrigatório: ptrace_scope=1 só permite
ao processo-pai ler /proc/<pid>/mem), espera o jogo entrar em gameplay e tira dois
snapshots numéricos com state_probe.py. Cruza os 7 candidatos estáticos e ranqueia
as mudanças. Nada é versionado: snapshots e logs ficam na pasta temporária do sistema ($TMPDIR/cereza_qa).

Uso:
  python3 tools/qa/state_confirm.py --route fps --wait-frames 20 --interval 12
  python3 tools/qa/state_confirm.py --scan-off 0x5000000 --scan-size 0xF0000

Pré-requisitos: targets/romfs montado, build/cereza-game, main.elf, uma rota gravada
(build/routes/<nome>/input.rec) e DISPLAY disponível (WT_SHOW=0 esconde a janela).
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import state_probe as sp  # noqa: E402

TEMP = Path(tempfile.gettempdir()) / "cereza_qa" / "cereza_confirm"
MAIN = sp.main_base()


def readable(pid):
    try:
        fd = os.open(f"/proc/{pid}/mem", os.O_RDONLY)
        try:
            return len(os.pread(fd, 4, MAIN)) == 4
        finally:
            os.close(fd)
    except OSError:
        return False


def frames(path):
    try:
        return sum(1 for line in path.read_text(errors="replace").splitlines()
                   if line.startswith("frame-mark:"))
    except OSError:
        return 0


def take(pid, offsets, scan_off, scan_size):
    pages = sp.snapshot_candidate_windows(pid, offsets, MAIN)
    if scan_size:
        pages.update(sp.snapshot_from_proc(pid, MAIN + scan_off, scan_size))
    return pages


def report(before, after, offsets):
    print(f"\n=== {len(offsets)} candidatos estáticos ===")
    for rel in offsets:
        addr = MAIN + rel
        a, b = sp.word_at(before, addr), sp.word_at(after, addr)
        state = "ilegível" if a is None or b is None else ("MUDOU" if a != b else "inalterado")
        print(f"  main+0x{rel:x}: u32 {a} -> {b}  [{state}]")
    for kind in ("damage", "item", "time", "all"):
        ranked = sp.rank_changes(before, after, kind, 10)
        print(f"\n=== diff --kind {kind} ({len(ranked)} mudanças) ===")
        for score, addr, before_u, after_u, before_f, after_f in ranked[:10]:
            print(f"  0x{addr:x} (main+0x{addr - MAIN:x}) u32 {before_u}->{after_u} "
                  f"f32 {before_f:.2f}->{after_f:.2f} score={score:.1f}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--route", default="fps", help="rota gravada em build/routes/")
    parser.add_argument("--wait-frames", type=int, default=20,
                         help="frame-marks (x60) antes do snapshot A")
    parser.add_argument("--interval", type=int, default=12, help="segundos entre A e B")
    parser.add_argument("--scan-off", default="0x5000000", help="início da varredura (hex, relativo a main)")
    parser.add_argument("--scan-size", default="0xF0000", help="tamanho da varredura (hex)")
    parser.add_argument("--boot-timeout", type=int, default=240, help="segundos de espera pelo gameplay")
    args = parser.parse_args()

    route = ROOT / "build" / "routes" / args.route
    if not (route / "input.rec").is_file():
        print(f"ERRO: rota não gravada: {route / 'input.rec'}", file=sys.stderr)
        return 2
    if not (ROOT / "build" / "cereza-game").is_file():
        print("ERRO: build/cereza-game ausente; rode tools/build/build_game.py", file=sys.stderr)
        return 2

    shutil.rmtree(TEMP, ignore_errors=True)
    TEMP.mkdir(parents=True)
    source = ROOT.parent / "userdata"
    if source.exists():
        shutil.copytree(source, TEMP / "userdata", dirs_exist_ok=True)
    (TEMP / "userdata" / "save").mkdir(parents=True, exist_ok=True)

    env = os.environ.copy()
    env.update({
        "WT_ROMFS": str(ROOT / "targets" / "romfs"),
        "WT_VOLUME": "100",
        "WT_OPUS_DLL": "libopus.so.0",
        "WT_USERDATA": str(TEMP / "userdata"),     # nunca escreve no save real
        "WT_PLAY": str(route / "input.rec"),
        "WT_SHOW": "0",
        "WT_AUDIO_MUTE": "1",
        "WT_FRAMELOG": "60",
        "CEREZA_EXIT_FRAME": "100000",
        "CEREZA_LOG_LEVEL": "INFO",
        "CEREZA_INFOS_FILE": str(ROOT / "logs" / "infos.txt"),  # valida tambem a telemetria da aba Infos
        "WT_INFOS_EVERY_MS": "2000",
    })
    log_path = TEMP / "stdout.log"
    with open(log_path, "w") as log:
        proc = subprocess.Popen(
            [str(ROOT / "build" / "cereza-game"), str(ROOT / "targets" / "exefs" / "main.elf")],
            cwd=str(ROOT), env=env, stdout=log, stderr=subprocess.STDOUT,
        )
        print(f"pid={proc.pid} (processo filho: leitura /proc/<pid>/mem permitida)", flush=True)
        try:
            import time
            deadline = time.time() + args.boot_timeout
            while time.time() < deadline:
                if proc.poll() is not None:
                    print(f"ERRO: jogo saiu (code={proc.returncode})", file=sys.stderr)
                    print(log_path.read_text(errors="replace")[-2500:], file=sys.stderr)
                    return 1
                if readable(proc.pid) and frames(log_path) >= args.wait_frames:
                    break
                time.sleep(1.0)
            else:
                print(f"ERRO: não entrou em gameplay (frame-marks={frames(log_path)})", file=sys.stderr)
                return 1

            offsets = sp.candidate_offsets()
            before = take(proc.pid, offsets, int(args.scan_off, 16), int(args.scan_size, 16))
            sp.write_pages(str(TEMP / "before.bin"), before)
            print(f"snapshot A: {len(before)} páginas, frame-marks={frames(log_path)}", flush=True)

            time.sleep(args.interval)
            after = take(proc.pid, offsets, int(args.scan_off, 16), int(args.scan_size, 16))
            sp.write_pages(str(TEMP / "after.bin"), after)
            print(f"snapshot B: {len(after)} páginas, frame-marks={frames(log_path)}", flush=True)
            report(before, after, offsets)
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=6)
            except subprocess.TimeoutExpired:
                proc.kill()

    infos = ROOT / "logs" / "infos.txt"
    if infos.is_file():
        keys = {}
        for line in infos.read_text(errors="replace").splitlines():
            if "=" in line and not line.startswith("#"):
                key, value = line.split("=", 1)
                keys[key.strip()] = value.strip()
        print(f"\n=== telemetria real: {infos.stat().st_size} bytes ===")
        print(f"  runtime_ready_count = {keys.get('runtime_ready_count', '?')}")
        print(f"  addr_time_manager = {keys.get('addr_time_manager', '?')}")
        print(f"  addr_model_lod_selector = {keys.get('addr_model_lod_selector', '?')}")
        print(f"  cereza_health_valid = {keys.get('cereza_health_valid', '?')} (0 = ainda nao capturado)")

    print(f"\nsnapshots em {TEMP} (fora do git)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
