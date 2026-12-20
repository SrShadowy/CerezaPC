#!/usr/bin/env python3
"""tools/qa/state_probe.py — descoberta empírica de estado do jogo (Fase 4).

Linux First: le a memoria guest do processo em execucao via /proc/<pid>/mem, ou
consome um dump produzido pelo SDK (cereza_sdk_probe_dump). Tira snapshots
NUMERICOS, compara dois momentos com uma unica mudanca conhecida (dano, item,
troca de area) e ranqueia os endereços que mudaram.

Sala limpa: os snapshots sao so bytes da memoria do proprio usuario e ficam fora
do git (pasta temporaria do sistema, $TMPDIR/cereza_qa). Nenhum dump, save ou codigo
do jogo e versionado.

Uso:
  state_probe.py snapshot --out "${TMPDIR:-/tmp}/cereza_qa/before.bin" [--pid N] [--range OFF SIZE]
  state_probe.py diff BEFORE AFTER --kind damage --top 20 --emit-capture CEREZA_HEALTH
  state_probe.py candidates BEFORE AFTER
  state_probe.py --selftest
"""
import argparse
import heapq
import os
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SYMBOLS = ROOT / "SDK" / "symbols.toml"
PAGE = 0x1000
MAGIC = b"CZSP1\n"
RECORD = 8 + PAGE

# Janela padrao: .bss de main (docs/re_notes.md, secao 2). Use --range para varrer mais.
MAIN_BASE = 0x7100000000
BSS_OFF = 0x1D66810
BSS_SIZE = 0x338F7F0


def main_base():
    text = SYMBOLS.read_text(encoding="utf-8")
    match = re.search(r"^main_base\s*=\s*(0x[0-9A-Fa-f]+)", text, re.M)
    return int(match.group(1), 16) if match else MAIN_BASE


def candidate_offsets():
    section = ""
    result = []
    for line in SYMBOLS.read_text(encoding="utf-8").splitlines():
        stripped = line.strip()
        if stripped.startswith("[") and stripped.endswith("]"):
            section = stripped[1:-1]
            continue
        if section != "sdk.state_anchors.candidates" or not stripped.startswith("world_state_globals"):
            continue
        result = [int(v, 16) for v in re.findall(r"0x([0-9A-Fa-f]+)", stripped)]
    return result


def write_pages(path, pages):
    with open(path, "wb") as handle:
        handle.write(MAGIC)
        for addr in sorted(pages):
            handle.write(struct.pack("<Q", addr))
            handle.write(pages[addr])


def read_pages(path):
    raw = Path(path).read_bytes()
    if not raw.startswith(MAGIC):
        raise ValueError(f"{path}: nao e um snapshot CZSP1")
    pos = len(MAGIC)
    pages = {}
    while pos + RECORD <= len(raw):
        addr = struct.unpack_from("<Q", raw, pos)[0]
        pages[addr] = raw[pos + 8: pos + RECORD]
        pos += RECORD
    return pages


def find_pid():
    found = subprocess.run(["pgrep", "-f", "cereza-game"], capture_output=True, text=True)
    pids = [int(v) for v in found.stdout.split() if v.isdigit()]
    return pids[0] if pids else None


def snapshot_from_proc(pid, base, size):
    """Le paginas de 4 KiB de /proc/<pid>/mem; paginas ilegiveis sao ignoradas."""
    pages = {}
    fd = os.open(f"/proc/{pid}/mem", os.O_RDONLY)
    try:
        for off in range(0, size, PAGE):
            addr = base + off
            try:
                data = os.pread(fd, PAGE, addr)
            except OSError:
                continue
            if len(data) == PAGE:
                pages[addr] = data
    finally:
        os.close(fd)
    return pages


def snapshot_candidate_windows(pid, offsets, base):
    pages = {}
    fd = os.open(f"/proc/{pid}/mem", os.O_RDONLY)
    try:
        for rel in offsets:
            target = base + rel
            page_addr = target & ~(PAGE - 1)
            if page_addr in pages:
                continue
            try:
                data = os.pread(fd, PAGE, page_addr)
            except OSError:
                continue
            if len(data) == PAGE:
                pages[page_addr] = data
    finally:
        os.close(fd)
    return pages


# Evidencia empirica (2026-11-29, jogo real): enderecos como 0x50cd1b0 mudam
# 896856144 -> 896856112 ( cursores/ponteiros). Lidos como f32 sao denormais que
# "caem" e enganavam o criterio damage. Estado de jogo (vida, contadores, IDs,
# segundos) nao passa de 1e6 e um float de vida e >= 1.0.
MAX_PLAUSIBLE_U32 = 1000000
MIN_PLAUSIBLE_F32 = 1.0


def change_score(before_u, after_u, before_f, after_f, kind):
    """Pontua uma mudanca de 4 bytes. None = ignora. Maior = mais plausivel."""
    if before_u == after_u:
        return None
    # item/time comparam u32 puro: bits crus de um float ou um ponteiro nao sao contadores.
    if kind in ("item", "time") and (before_u > MAX_PLAUSIBLE_U32 or after_u > MAX_PLAUSIBLE_U32):
        return None
    if kind == "damage":
        if after_u and 0 < after_u < before_u <= 100000 and before_u - after_u <= 10000:
            return 1000.0 / (1 + (before_u - after_u))
        # Um ponteiro lido como f32 e um denormal (~1e-15): nao e vida. Um float de
        # vida legitimo (ex.: 100.0 -> 87.5) tem a interpretacao f32 >= 1.0.
        if MIN_PLAUSIBLE_F32 <= after_f < before_f < 100000 and before_f - after_f <= 1000:
            return 1000.0 / (1 + (before_f - after_f))
    elif kind == "item":
        delta = after_u - before_u
        if 1 <= delta <= 8:
            return 1000.0 / delta
    elif kind == "time":
        if before_u < after_u and after_u - before_u < 600:
            return 1000.0 / (1 + (after_u - before_u))
    elif kind in ("area", "all"):
        return 1.0
    return None


def rank_changes(before, after, kind, top_n):
    """Heap limitado: varre 51 MiB sem acumular milhoes de resultados."""
    heap = []
    for addr, old in before.items():
        new = after.get(addr)
        if new is None or len(new) != PAGE:
            continue
        for off in range(0, PAGE, 4):
            bu = struct.unpack_from("<I", old, off)[0]
            au = struct.unpack_from("<I", new, off)[0]
            if bu == au:
                continue
            bf = struct.unpack_from("<f", old, off)[0]
            af = struct.unpack_from("<f", new, off)[0]
            score = change_score(bu, au, bf, af, kind)
            if score is None:
                continue
            entry = (score, addr + off, bu, au, bf, af)
            if len(heap) < top_n:
                heapq.heappush(heap, entry)
            elif entry > heap[0]:
                heapq.heapreplace(heap, entry)
    return sorted(heap, reverse=True)


def word_at(pages, addr):
    page_addr = addr & ~(PAGE - 1)
    page = pages.get(page_addr)
    if page is None:
        return None
    return struct.unpack_from("<I", page, addr - page_addr)[0]


def cmd_snapshot(args):
    pid = args.pid or find_pid()
    if not pid:
        print("ERRO: processo cereza-game nao encontrado; use --pid.", file=sys.stderr)
        return 1
    base = main_base()
    if args.range:
        start, size = args.range
        pages = snapshot_from_proc(pid, base + start, size)
    else:
        pages = snapshot_candidate_windows(pid, candidate_offsets(), base)
    write_pages(args.out, pages)
    print(f"snapshot: pid={pid} paginas={len(pages)} bytes={len(pages) * PAGE} -> {args.out}")
    return 0


def cmd_diff(args):
    before = read_pages(args.before)
    after = read_pages(args.after)
    ranked = rank_changes(before, after, args.kind, args.top)
    print(f"diff: {len(before)} / {len(after)} paginas, criterio={args.kind}, {len(ranked)} candidatos")
    for score, addr, bu, au, bf, af in ranked:
        print(f"  0x{addr:x}  u32 {bu} -> {au}  f32 {bf:.3f} -> {af:.3f}  score={score:.1f}")
    if args.emit_capture:
        print("\n/* CANDIDATOS: confirmar o significado antes de usar em producao */")
        for _, addr, _, _, _, _ in ranked[:args.top]:
            print(f"sdk::runtime_capture(GameAddress::{args.emit_capture}, 0x{addr:x}ULL);")
    return 0


def cmd_candidates(args):
    before = read_pages(args.before)
    after = read_pages(args.after)
    base = main_base()
    offsets = candidate_offsets()
    print(f"candidates: {len(offsets)} globais estaticos de [sdk.state_anchors.candidates]")
    for rel in offsets:
        addr = base + rel
        b = word_at(before, addr)
        a = word_at(after, addr)
        state = "ilegivel" if b is None or a is None else ("MUDOU" if b != a else "inalterado")
        print(f"  main+0x{rel:x} (0x{addr:x}): u32 {b} -> {a}  [{state}]")
    return 0


def selftest():
    page = bytearray(PAGE)
    struct.pack_into("<I", page, 0x00, 100)      # dano (u32)
    struct.pack_into("<f", page, 0x10, 100.0)     # dano (f32)
    struct.pack_into("<I", page, 0x20, 5)          # item +1
    struct.pack_into("<I", page, 0x30, 12345)      # tempo +1
    struct.pack_into("<I", page, 0x40, 777)        # inalterado
    struct.pack_into("<I", page, 0x50, 896856144)  # ponteiro/cursor (nao e estado)
    changed = bytearray(page)
    struct.pack_into("<I", changed, 0x00, 87)
    struct.pack_into("<f", changed, 0x10, 87.5)
    struct.pack_into("<I", changed, 0x20, 6)
    struct.pack_into("<I", changed, 0x30, 12346)
    struct.pack_into("<I", changed, 0x50, 896856112)

    before = {MAIN_BASE: bytes(page)}
    after = {MAIN_BASE: bytes(changed)}
    damage = {addr for _, addr, *_ in rank_changes(before, after, "damage", 10)}
    items = {addr for _, addr, *_ in rank_changes(before, after, "item", 10)}
    times = {addr for _, addr, *_ in rank_changes(before, after, "time", 10)}
    assert MAIN_BASE + 0x00 in damage and MAIN_BASE + 0x10 in damage, "dano u32/f32 nao detectado"
    assert MAIN_BASE + 0x20 in items, "item +1 nao detectado"
    assert MAIN_BASE + 0x30 in times, "tempo +1 nao detectado"
    assert MAIN_BASE + 0x40 not in damage | items | times, "inalterado entrou no diff"
    assert MAIN_BASE + 0x50 not in damage | items | times, "ponteiro/cursor nao deve parecer estado"

    out = Path(tempfile.gettempdir()) / "cereza_qa" / "state_probe_selftest.bin"
    out.parent.mkdir(parents=True, exist_ok=True)
    write_pages(str(out), before)
    assert read_pages(str(out)) == before, "roundtrip do snapshot falhou"
    out.unlink()

    assert candidate_offsets(), "catalogo de candidatos vazio"
    assert word_at(before, MAIN_BASE + 0x40) == 777
    print("state_probe selftest: OK (dano u32/f32, item +1, tempo +1, roundtrip, candidatos)")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--selftest", action="store_true", help="valida o algoritmo sem o jogo aberto")
    sub = parser.add_subparsers(dest="action")

    snap = sub.add_parser("snapshot")
    snap.add_argument("--out", required=True)
    snap.add_argument("--pid", type=int)
    snap.add_argument("--range", nargs=2, metavar=("OFFSET", "SIZE"),
                      help="faixa relativa a main, em hex (padrao: janelas dos candidatos)")

    diff = sub.add_parser("diff")
    diff.add_argument("before")
    diff.add_argument("after")
    diff.add_argument("--kind", choices=["damage", "item", "time", "area", "all"], default="all")
    diff.add_argument("--top", type=int, default=20)
    diff.add_argument("--emit-capture", metavar="GAME_ADDRESS",
                      help="emite linhas runtime_capture para o slot informado")

    cand = sub.add_parser("candidates")
    cand.add_argument("before")
    cand.add_argument("after")

    args = parser.parse_args()
    if args.selftest:
        return selftest()
    if args.action == "snapshot":
        if args.range:
            args.range = [int(v, 16) for v in args.range]
        return cmd_snapshot(args)
    if args.action == "diff":
        return cmd_diff(args)
    if args.action == "candidates":
        return cmd_candidates(args)
    parser.print_help()
    return 1


if __name__ == "__main__":
    sys.exit(main())
