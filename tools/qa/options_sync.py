#!/usr/bin/env python3
"""Confere que o menu F1 (src/runtime/ui/pcmenu.c) e o launcher (launcher/core/options_schema.py) listam as mesmas opções.

Compara, para cada opção que o menu mostra (k_tabs): a página e a lista de valores. Falha também se uma opção do launcher
não estiver no menu. Sai com 0 se tudo bate e com 1 se houver diferença (a lista de diferenças vai para a saída).
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "launcher"))
from core.options_schema import OPTIONS  # noqa: E402

PAGES = {"PG_DISPLAY": "display", "PG_GRAPHICS": "graphics", "PG_INPUT": "input"}


def parse_menu(source: str):
    """(páginas por chave, valores por chave) do pcmenu.c."""
    pages = {k: PAGES[p] for k, p in re.findall(r'\{"(\w+)", (PG_\w+)\}', source) if p in PAGES}
    values = {}
    # uma linha de k_rows: {"chave", "rótulo", "ajuda", env|NULL, padrão|NULL, A_TIPO, optional,  {valores...}, {nomes...}}
    row = re.compile(r'\{"(\w+)",\s*"(?:[^"\\]|\\.)*",\s*"(?:[^"\\]|\\.)*",\s*(?:NULL|"\w+"),\s*(?:NULL|"[^"]*"),\s*A_\w+,\s*\d+,\s*\{([^}]*)\}', re.S)
    for key, vals in row.findall(source):
        values[key] = re.findall(r'"([^"]*)"', vals)
    return pages, values


def main() -> int:
    pages, values = parse_menu((ROOT / "src/runtime/ui/pcmenu.c").read_text(encoding="utf-8"))
    schema = {o.key: o for o in OPTIONS}
    problems = []
    for key, page in pages.items():
        opt = schema.get(key)
        if opt is None:
            problems.append(f"menu mostra '{key}' ({page}) mas o launcher não tem")
            continue
        if opt.page != page:
            problems.append(f"'{key}': página {page} no menu, {opt.page} no launcher")
        want, got = values.get(key), [c.value for c in opt.choices]
        if want is None:
            problems.append(f"'{key}': não achei os valores no pcmenu.c")
        elif want != got:
            problems.append(f"'{key}': valores diferentes\n    menu:     {want}\n    launcher: {got}")
    for key in schema:
        if key not in pages:
            problems.append(f"launcher tem '{key}' mas o menu não o mostra")
    print(f"options_sync: {len(pages)} opções no menu, {len(schema)} no launcher")
    for p in problems:
        print("  ERRO:", p)
    print("options_sync: OK" if not problems else f"options_sync: {len(problems)} diferença(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
