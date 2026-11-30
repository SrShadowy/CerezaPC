#!/usr/bin/env python3
"""tools/qa/anchors_sync.py — paridade entre SDK/symbols.toml e src/sdk/game_anchors.hpp.

O catalogo e gerado por tools/qa/extract_symbols.py a partir do main.elf local; o
header interno e a copia compilada. Se divergirem, a auditoria falha (anti-regressao
empirica, secao 2.5 do AGENTS.md). Nao le o dump: compara apenas arquivos versionados.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
TOML_PATH = ROOT / "SDK" / "symbols.toml"
HEADER_PATH = ROOT / "src" / "sdk" / "game_anchors.hpp"

HEADER_RE = re.compile(r"ANCHOR_([A-Z0-9_]+)\s*=\s*(0x[0-9A-Fa-f]+)ULL")
TOML_RE = re.compile(r"([A-Za-z0-9_]+)\s*=\s*(0x[0-9A-Fa-f]+)")


def toml_anchors():
    section = ""
    result = {}
    for line in TOML_PATH.read_text(encoding="utf-8").splitlines():
        stripped = line.strip()
        if stripped.startswith("[") and stripped.endswith("]"):
            section = stripped[1:-1]
            continue
        if section != "sdk.state_anchors" or not stripped or stripped.startswith("#"):
            continue
        match = TOML_RE.match(stripped)
        if match:
            result[match.group(1)] = int(match.group(2), 16)
    return result


def header_anchors():
    result = {}
    for line in HEADER_PATH.read_text(encoding="utf-8").splitlines():
        match = HEADER_RE.search(line)
        if match:
            result[match.group(1).lower()] = int(match.group(2), 16)
    return result


def main():
    catalog = toml_anchors()
    header = header_anchors()
    problems = []

    for key in sorted(set(catalog) | set(header)):
        if key not in catalog:
            problems.append(f"{key}: presente no header, ausente em symbols.toml")
        elif key not in header:
            problems.append(f"{key}: presente em symbols.toml, ausente no header")
        elif catalog[key] != header[key]:
            problems.append(f"{key}: 0x{catalog[key]:x} (toml) != 0x{header[key]:x} (header)")

    print(f"anchors_sync: {len(catalog)} no catalogo, {len(header)} no header")
    if problems:
        for problem in problems:
            print(f"  ERRO: {problem}")
        sys.exit(1)
    print("anchors_sync: OK (nenhuma divergencia de offset)")
    sys.exit(0)


if __name__ == "__main__":
    main()
