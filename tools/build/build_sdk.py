#!/usr/bin/env python3
"""Build incremental do mini-SDK C++20 (src/sdk -> libcereza_sdk.a).

Fonte UNICA de verdade da Fase 8.2: `build_sdk.sh` e o alvo `--windows` de
`build_game.py` chamam este modulo. Assim o PE nao depende de um shell POSIX.

Regra 3 do AGENTS.md: um `.d` por objeto (-MMD); alterar um offset/fonte
recompila SOMENTE as unidades que realmente o incluem.
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
BUILD = ROOT / "build"
SDK_INCLUDE = ROOT / "SDK"
SDK_SRC = ROOT / "src" / "sdk"

SOURCES = (
    "types.cpp",
    "memory.cpp",
    "memory_scan.cpp",
    "time.cpp",
    "log.cpp",
    "runtime.cpp",
    "state_probe.cpp",
    "world_state.cpp",
    "game_state.cpp",
    "infos_export.cpp",
    "cereza.cpp",
    "cheshire.cpp",
    "camera.cpp",
    "input.cpp",
    "render.cpp",
    "saves.cpp",
    "save_library.cpp",
    "model_lod.cpp",
    "c_api.cpp",
)


def object_is_stale(obj: Path, src: Path, depfile: Path) -> bool:
    """Espelha o object_is_stale() do antigo build_sdk.sh."""
    if not obj.exists():
        return True
    obj_mtime = obj.stat().st_mtime
    if src.stat().st_mtime > obj_mtime:
        return True
    if not depfile.exists():
        return True
    for token in depfile.read_text(encoding="utf-8", errors="replace").split():
        dep = token.rstrip("\\")
        if not dep:
            continue
        path = Path(dep)
        if path.exists() and path.stat().st_mtime > obj_mtime:
            return True
    return False


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.environ.get("CXX", "clang++"))
    parser.add_argument("--ar", default=os.environ.get("AR", "ar"))
    parser.add_argument("--obj-dir",
                        default=os.environ.get("CEREZA_SDK_OBJ_DIR", str(BUILD / "obj_sdk")))
    parser.add_argument("--lib",
                        default=os.environ.get("CEREZA_SDK_LIB", str(BUILD / "libcereza_sdk.a")))
    parser.add_argument("--no-pic", action="store_true",
                        help="PE/Windows: -fPIC nao se aplica (CEREZA_SDK_PIC vazio)")
    parser.add_argument("--define", action="append", default=None, metavar="FLAG",
                        help="flag extra do compilador C++ (repetivel); no PE vem "
                             "CEREZA_SDK_DEFS com -D_POSIX_C_SOURCE=200809L, que "
                             "abre localtime_r/gmtime_r no CRT mingw-w64")
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    obj_dir = Path(args.obj_dir)
    lib = Path(args.lib)
    obj_dir.mkdir(parents=True, exist_ok=True)
    lib.parent.mkdir(parents=True, exist_ok=True)

    defines = list(args.define or [])
    if not defines and os.environ.get("CEREZA_SDK_DEFS"):
        defines = os.environ["CEREZA_SDK_DEFS"].split()
    defines = [flag for flag in defines if flag]

    common = [args.cxx, "-std=c++20", "-O2"]
    if not args.no_pic:
        common.append("-fPIC")
    common += ["-Wall", "-Wextra", *defines,
               "-I", str(SDK_INCLUDE), "-I", str(SDK_SRC)]

    # As flags fazem parte da entrada de compilacao: trocar de alvo (ELF -> PE)
    # na mesma pasta de objetos nao pode reaproveitar objetos compilados com
    # outras definicoes (Regra 3: incremental so quando nada mudou de fato).
    #
    # A estampa pode ter sido criada pelo outro host (Windows/WSL montando
    # build/ por 9p ou SMB), e ai ela pertence a outro uid e nao pode ser
    # truncada. Apagar e recriar resolve sem depender de dono/permissao.
    flags_stamp = obj_dir / "sdk_flags.txt"
    flags_text = " ".join(common)
    stale = True
    if flags_stamp.exists():
        try:
            stale = flags_stamp.read_text(encoding="utf-8") != flags_text
        except OSError:
            stale = True
    if stale:
        try:
            flags_stamp.write_text(flags_text, encoding="utf-8")
        except OSError:
            flags_stamp.unlink(missing_ok=True)
            flags_stamp.write_text(flags_text, encoding="utf-8")
        for name in SOURCES:
            obj_dir.joinpath(f"{Path(name).stem}.o").unlink(missing_ok=True)

    print(f"=== Build Incremental do CerezaPC Mini-SDK (src/sdk/*.cpp) ===")
    objects = []
    recompiled = 0
    for name in SOURCES:
        src = SDK_SRC / name
        obj = obj_dir / f"{src.stem}.o"
        dep = obj_dir / f"{src.stem}.d"
        objects.append(str(obj))
        if not object_is_stale(obj, src, dep):
            continue
        print(f"  [CXX] src/sdk/{name}")
        cmd = [*common, "-MMD", "-MF", str(dep), "-c", str(src), "-o", str(obj)]
        subprocess.run(cmd, check=True)
        recompiled += 1

    if recompiled > 0 or not lib.exists():
        print(f"  [AR]  Atualizando biblioteca estática: {lib} "
              f"({recompiled} unidades recompiladas)")
        subprocess.run([args.ar, "rcs", str(lib), *objects], check=True)
    else:
        print("  [CACHE] Mini-SDK já está atualizado (0 unidades necessárias).")

    print(f"[OK] CerezaPC Mini-SDK pronto em: {lib}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
