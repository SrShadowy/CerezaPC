#!/usr/bin/env python3
"""Descoberta e validacao da toolchain Windows/PE (ROADMAP.md, Fase 8.1).

Duas distribuicoes compativeis, ambas com o mesmo driver `<triple>-clang`:

  msys2-clang64  <root>/bin/x86_64-w64-mingw32-clang.exe  + pacman
  llvm-mingw     <root>/bin/x86_64-w64-mingw32-clang.exe  + release mstorsjo

Nada e versionado (sala limpa): o sysroot vive fora do repositorio e o build
apenas LE o caminho. Ordem de descoberta:

  1. CEREZA_MINGW_SYSROOT        caminho explicito (vence sempre)
  2. CLANG                       usa o diretorio do compilador indicado
  3. MSYS2_ROOT/clang64, %SystemDrive%/msys64/clang64, C:/msys64/clang64
  4. %LOCALAPPDATA%/cereza-toolchain/llvm-mingw*  e  %LOCALAPPDATA%/llvm-mingw*

Este modulo nao compila nada: so resolve caminhos e diz o que falta. Quem
consome e build_target.py (compilador/ar absolutos) e build_game.py
(--check-toolchain + copia das DLLs de runtime para build/).
"""
from __future__ import annotations

import os
import subprocess
from dataclasses import dataclass
from pathlib import Path

TRIPLE = "x86_64-w64-mingw32"
MSYS2_PACKAGE_PREFIX = f"mingw-w64-clang-{TRIPLE}"


@dataclass(frozen=True)
class Dep:
    """Uma dependencia Windows: headers, import libs e DLLs de runtime."""

    name: str
    package: str
    headers: tuple[str, ...] = ()
    libs: tuple[str, ...] = ()
    dlls: tuple[str, ...] = ()
    note: str = ""


# FFmpeg e glslang carregam a versao no nome do arquivo: os padroes cobrem
# ffmpeg 7/8/9 e glslang 15/16 sem fixar uma versao no codigo de build.
DEPS = (
    Dep("SDL3", f"{MSYS2_PACKAGE_PREFIX}-sdl3",
        headers=("SDL3/SDL.h",),
        libs=("libSDL3.dll.a",),
        dlls=("SDL3.dll",)),
    Dep("Vulkan loader", f"{MSYS2_PACKAGE_PREFIX}-vulkan-loader",
        headers=("vulkan/vulkan.h",),
        libs=("libvulkan-1.dll.a",),
        dlls=("vulkan-1.dll",)),
    Dep("FFmpeg", f"{MSYS2_PACKAGE_PREFIX}-ffmpeg",
        headers=("libavformat/avformat.h", "libavcodec/avcodec.h"),
        libs=("libavformat.dll.a", "libavcodec.dll.a", "libswscale.dll.a",
              "libswresample.dll.a", "libavutil.dll.a"),
        dlls=("avformat-*.dll", "avcodec-*.dll", "swscale-*.dll",
              "swresample-*.dll", "avutil-*.dll")),
    Dep("glslang", f"{MSYS2_PACKAGE_PREFIX}-glslang",
        headers=("glslang/Public/resource_limits_c.h",
                 "glslang/Include/glslang_c_interface.h"),
        libs=("libglslang.dll.a", "libglslang-default-resource-limits.dll.a"),
        dlls=("glslang.dll", "libglslang-default-resource-limits.dll")),
    Dep("libopus", f"{MSYS2_PACKAGE_PREFIX}-opus",
        dlls=("libopus-0.dll",),
        note="carregada em runtime por LoadLibrary (nncodec_opus.c), nao e linkada"),
)

# DLLs de apoio que a cadeia clang64 (libc++) exige ao lado do .exe.
RUNTIME_DLLS = ("libc++.dll", "libunwind.dll", "libwinpthread-1.dll")

# libopus e carregada por LoadLibrary (nncodec_opus.c), nao pelo loader do PE: mesmo
# assim precisa estar ao lado do .exe para o audio nao cair em silencio.
RUNTIME_OPTIONAL_DLLS = ("libopus-0.dll",)


def runtime_dll_patterns() -> tuple[str, ...]:
    """Padroes copiados para build/ pelo step_runtime_dlls()."""
    return RUNTIME_DLLS + RUNTIME_OPTIONAL_DLLS


@dataclass(frozen=True)
class Toolchain:
    root: Path
    clang: Path
    cxx: Path
    ar: Path
    flavour: str
    found: bool

    @property
    def sysroot_flag(self) -> tuple[str, ...]:
        """--sysroot so quando o driver nao esta dentro de <root>/bin."""
        if not self.found:
            return ()
        if self.clang.parent == self.root / "bin":
            return ()
        return (f"--sysroot={self.root.as_posix()}",)

    @property
    def include_dir(self) -> Path:
        return self.root / "include"

    @property
    def bin_dir(self) -> Path:
        return self.root / "bin"

    def lib_dirs(self) -> tuple[Path, ...]:
        """Import libs: clang64 usa lib/, llvm-mingw pode usar <triple>/lib."""
        return (self.root / "lib", self.root / TRIPLE / "lib")

    def package_version(self, package: str) -> str:
        """Versao instalada no banco do pacman (so para msys2-clang64)."""
        db = self.root.parent / "var" / "lib" / "pacman" / "local"
        if not db.is_dir():
            return ""
        for entry in db.iterdir():
            name = entry.name
            if name.startswith(package + "-"):
                return name[len(package) + 1:]
        return ""


def _existing(paths) -> Path | None:
    for candidate in paths:
        if candidate and Path(candidate).exists():
            return Path(candidate)
    return None


def _msys2_install() -> Path:
    root = os.environ.get("MSYS2_ROOT")
    if root:
        return Path(root)
    drive = os.environ.get("SystemDrive", "C:")
    # Path("C:") e relativo; "C:/" e a raiz do drive.
    return Path(drive.rstrip("\\/") + "/") / "msys64"


def candidate_roots() -> list[Path]:
    """Raizes provaveis, em ordem de preferencia; duplicatas sao descartadas."""
    roots: list[Path] = []
    explicit = os.environ.get("CEREZA_MINGW_SYSROOT")
    if explicit:
        roots.append(Path(explicit))
    clang_env = os.environ.get("CLANG")
    if clang_env and Path(clang_env).exists():
        roots.append(Path(clang_env).parent.parent)
    roots.append(_msys2_install() / "clang64")
    roots.append(Path("C:/msys64/clang64"))
    local_app = os.environ.get("LOCALAPPDATA")
    if local_app:
        for pattern in ("cereza-toolchain/llvm-mingw*", "llvm-mingw*"):
            base = Path(local_app) / pattern.split("/")[0]
            if base.is_dir():
                roots.extend(sorted(p for p in base.glob(pattern.split("/")[-1]) if p.is_dir()))
    unique: list[Path] = []
    for root in roots:
        resolved = root.expanduser()
        if resolved not in unique:
            unique.append(resolved)
    return unique


def _flavour_of(root: Path) -> str:
    if (root.parent / "var" / "lib" / "pacman").is_dir():
        return "msys2-clang64"
    if (root / "bin" / "llvm-ar.exe").exists() or (root / "bin" / "llvm-ar").exists():
        return "llvm-mingw"
    return "desconhecida"


def _toolchain_from(root: Path) -> Toolchain | None:
    bin_dir = root / "bin"
    clang = _existing((bin_dir / f"{TRIPLE}-clang.exe", bin_dir / f"{TRIPLE}-clang",
                       bin_dir / "clang.exe"))
    if clang is None:
        return None
    cxx = _existing((bin_dir / f"{TRIPLE}-clang++.exe", bin_dir / f"{TRIPLE}-clang++",
                     bin_dir / "clang++.exe")) or clang
    ar = _existing((bin_dir / f"{TRIPLE}-ar.exe", bin_dir / "llvm-ar.exe",
                    bin_dir / "ar.exe",
                    bin_dir / f"{TRIPLE}-ar", bin_dir / "llvm-ar"))      # llvm-mingw hospedado no Linux (cross-compile)
    if ar is None:
        return None
    return Toolchain(root=root, clang=clang, cxx=cxx, ar=ar,
                     flavour=_flavour_of(root), found=True)


def find() -> Toolchain:
    """Resolve a toolchain; sem nada instalado devolve nomes nus (build avisa)."""
    for root in candidate_roots():
        toolchain = _toolchain_from(root)
        if toolchain is not None:
            return toolchain
    bare = Toolchain(root=Path(""), clang=Path(f"{TRIPLE}-clang"),
                     cxx=Path(f"{TRIPLE}-clang++"), ar=Path("llvm-ar"),
                     flavour="nao encontrada", found=False)
    return bare


def _missing_files(toolchain: Toolchain, dep: Dep) -> list[str]:
    missing: list[str] = []
    for header in dep.headers:
        if not (toolchain.include_dir / header).exists():
            missing.append(f"include/{header}")
    for lib in dep.libs:
        if not any((lib_dir / lib).exists() for lib_dir in toolchain.lib_dirs()):
            missing.append(f"lib/{lib}")
    for pattern in dep.dlls:
        if not any(toolchain.bin_dir.glob(pattern)):
            missing.append(f"bin/{pattern}")
    return missing


def missing_deps(toolchain: Toolchain) -> list[tuple[Dep, list[str]]]:
    return [(dep, gone) for dep in DEPS if (gone := _missing_files(toolchain, dep))]


def _clang_version(clang: Path) -> str:
    try:
        out = subprocess.run([str(clang), "--version"], capture_output=True,
                             text=True, errors="replace", timeout=30)
    except OSError:
        return "nao executavel"
    first = (out.stdout or out.stderr).splitlines()
    return first[0].strip() if first else "versao desconhecida"


def report() -> int:
    """`python tools/build/build_game.py --check-toolchain` (Fase 8.1)."""
    toolchain = find()
    if not toolchain.found:
        print("[ERRO] Nenhuma toolchain Windows/PE encontrada.")
        print("       Instale LLVM-MinGW ou MSYS2 clang64 e defina CEREZA_MINGW_SYSROOT.")
        print("       Passo a passo: docs/windows-toolchain.md")
        return 1

    print(f"[INFO] Toolchain: {toolchain.flavour} em {toolchain.root}")
    print(f"[INFO] clang: {toolchain.clang} ({_clang_version(toolchain.clang)})")
    print(f"[INFO] cxx:   {toolchain.cxx}")
    print(f"[INFO] ar:    {toolchain.ar}")
    flags = " ".join(toolchain.sysroot_flag) or "(driver autossuficiente)"
    print(f"[INFO] sysroot: {flags}")

    print("[INFO] Dependencias Windows:")
    missing = missing_deps(toolchain)
    for dep in DEPS:
        version = toolchain.package_version(dep.package)
        version = version or "instalada"
        state = "OK   " if all(gone_dep is not dep for gone_dep, _ in missing) else "FALTA"
        print(f"  {state} {dep.name:14} {version}")
        if dep.note:
            print(f"        {dep.note}")

    for dep, gone in missing:
        print(f"[ERRO] {dep.name}: faltam {', '.join(gone)}")
        if toolchain.flavour == "msys2-clang64":
            print(f"       pacman -S {dep.package}")
    for dll in RUNTIME_DLLS:
        if not (toolchain.bin_dir / dll).exists():
            print(f"[AVISO] DLL de apoio ausente: {dll} (a cadeia libc++ precisa dela ao lado do .exe)")

    if missing:
        print(f"[ERRO] {len(missing)} dependencia(s) incompleta(s): o link PE vai falhar.")
        return 1
    print("[INFO] Toolchain completa: python tools/build/build_game.py --windows")
    return 0


if __name__ == "__main__":
    raise SystemExit(report())
