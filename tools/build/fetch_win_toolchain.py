#!/usr/bin/env python3
"""tools/build/fetch_win_toolchain.py — toolchain Windows/PE para compilar NO LINUX (cross-compile).

Monta em ~/.cache/cereza-toolchain (fora do repositorio, sala limpa):
  1. llvm-mingw (release do mstorsjo, versao hospedada no Linux): o compilador x86_64-w64-mingw32-clang;
  2. os pacotes MSYS2 clang64 de SDL3, vulkan-loader/headers, ffmpeg, glslang e opus, com o fecho de dependencias
     calculado pelo indice oficial (clang64.db) e cada pacote conferido pelo SHA-256 do indice;
  3. junta as bibliotecas ao llvm-mingw onde o compilador (x86_64-w64-mingw32/) e o mingw_env.py (include/, bin/)
     procuram. Arquivos que o llvm-mingw ja tem (OpenMP) nao sao sobrescritos.

    python3 tools/build/fetch_win_toolchain.py            baixa e monta (imprime o CEREZA_MINGW_SYSROOT a usar)
    python3 tools/build/fetch_win_toolchain.py --list     so mostra pacotes e tamanhos, sem baixar pacotes

Depois: CEREZA_MINGW_SYSROOT=<raiz> python3 tools/build/package_windows.py   (docs/windows-toolchain.md)
"""
from __future__ import annotations

import hashlib
import re
import shutil
import subprocess
import sys
import urllib.request
from pathlib import Path

LLVM_MINGW = "20261202"      # release testada (build + jogo no wine, 2026-12-03)
LLVM_ASSET = f"llvm-mingw-{LLVM_MINGW}-ucrt-ubuntu-22.04-x86_64"
LLVM_URL = f"https://github.com/mstorsjo/llvm-mingw/releases/download/{LLVM_MINGW}/{LLVM_ASSET}.tar.xz"
REPO = "https://repo.msys2.org/mingw/clang64"
PREFIX = "mingw-w64-clang-x86_64-"
ROOTS = ("sdl3", "vulkan-loader", "vulkan-headers", "ffmpeg", "glslang", "opus")
# o llvm-mingw ja traz CRT, headers do Windows, libc++/libunwind/winpthreads e o compilador; o resto e de build
SKIP = ("crt-git", "headers-git", "libc++", "libc++-runtime", "libunwind", "libwinpthread", "libwinpthread-git",
        "winpthreads", "winpthreads-git", "compiler-rt", "clang", "llvm", "lld", "llvm-libs", "gcc-libs", "libssp",
        "omp", "openmp", "python", "tcl", "tk", "ca-certificates")
CACHE = Path.home() / ".cache" / "cereza-toolchain"


def fetch(url: str, dest: Path) -> None:
    if dest.exists():
        return
    print(f"  baixando {url}")
    tmp = dest.with_suffix(dest.suffix + ".part")
    with urllib.request.urlopen(url) as r, open(tmp, "wb") as f:
        shutil.copyfileobj(r, f)
    tmp.rename(dest)


def read_index(db_dir: Path) -> tuple[dict, dict]:
    packages, provides = {}, {}
    for desc in db_dir.glob("*/desc"):
        sec = {m.group(1): m.group(2).split("\n") for m in
               re.finditer(r"%([A-Z0-9]+)%\n(.*?)(?:\n\n|\Z)", desc.read_text(encoding="utf-8"), re.S)}
        packages[sec["NAME"][0]] = sec
        for p in sec.get("PROVIDES", []):
            provides[re.split(r"[<>=]", p)[0]] = sec["NAME"][0]
    return packages, provides


def closure(packages: dict, provides: dict) -> list[dict]:
    skip = {PREFIX + s for s in SKIP}
    seen, out = set(), []

    def walk(name: str) -> None:
        name = name if name in packages else provides.get(name, name)
        if name in seen or name in skip:
            return
        if name not in packages:
            raise SystemExit(f"[ERRO] dependencia ausente do indice: {name}")
        seen.add(name)
        out.append(packages[name])
        for dep in packages[name].get("DEPENDS", []):
            walk(re.split(r"[<>=]", dep)[0])

    for root in ROOTS:
        walk(PREFIX + root)
    return out


def main() -> int:
    only_list = "--list" in sys.argv
    dl = CACHE / "dl"
    (dl / "pkgs").mkdir(parents=True, exist_ok=True)
    index = dl / "clang64.db"
    index.unlink(missing_ok=True)                      # o indice muda a cada dia: sempre o atual
    fetch(f"{REPO}/clang64.db", index)
    db = dl / "db"
    shutil.rmtree(db, ignore_errors=True)
    db.mkdir()
    subprocess.run(["tar", "-xf", str(index), "-C", str(db)], check=True)
    pkgs = closure(*read_index(db))
    total = sum(int(p["CSIZE"][0]) for p in pkgs)
    print(f"[INFO] {len(pkgs)} pacotes MSYS2 clang64, {total / 1e6:.1f} MB; llvm-mingw {LLVM_MINGW}")
    if only_list:
        for p in sorted(pkgs, key=lambda p: p["NAME"][0]):
            print(f"  {p['FILENAME'][0]:70} {int(p['CSIZE'][0]) / 1e6:6.1f} MB")
        return 0

    llvm = CACHE / LLVM_ASSET
    if not llvm.exists():
        archive = dl / f"{LLVM_ASSET}.tar.xz"
        fetch(LLVM_URL, archive)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(CACHE)], check=True)
    msys = CACHE / "msys2"
    for p in pkgs:
        path = dl / "pkgs" / p["FILENAME"][0]
        fetch(f"{REPO}/{p['FILENAME'][0]}", path)
        if hashlib.sha256(path.read_bytes()).hexdigest() != p["SHA256SUM"][0]:
            path.unlink()
            raise SystemExit(f"[ERRO] SHA-256 nao confere: {path.name} (apagado; rode de novo)")
        msys.mkdir(exist_ok=True)
        subprocess.run(["tar", "--zstd", "-xf", str(path), "-C", str(msys), "--exclude=.BUILDINFO",
                        "--exclude=.PKGINFO", "--exclude=.MTREE", "--exclude=.INSTALL"], check=True)

    clang64, target = msys / "clang64", llvm / "x86_64-w64-mingw32"
    subprocess.run(["cp", "-rn", f"{clang64}/include/.", f"{target}/include/"], check=True)
    subprocess.run(["cp", "-rn", f"{clang64}/lib/.", f"{target}/lib/"], check=True)
    for dll in (clang64 / "bin").glob("*.dll"):           # DLLs: onde o compilador e onde o mingw_env.py procuram
        for dest in (target / "bin", llvm / "bin"):
            if not (dest / dll.name).exists():
                shutil.copy2(dll, dest)
    for dll in ("libc++.dll", "libunwind.dll", "libwinpthread-1.dll"):
        if not (llvm / "bin" / dll).exists():
            shutil.copy2(target / "bin" / dll, llvm / "bin")
    inc = llvm / "include"                                 # mingw_env.py confere os headers em <raiz>/include
    if inc.is_dir() and not inc.is_symlink() and not any(inc.iterdir()):
        inc.rmdir()
    if not inc.exists():
        inc.symlink_to("x86_64-w64-mingw32/include")
    print(f"[INFO] pronto. Use: CEREZA_MINGW_SYSROOT={llvm}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
