#!/usr/bin/env python3
"""Alvos de compilacao nativa do CerezaPC (ROADMAP.md, Fase 8).

Linux   -> ELF: libgame.so + game.so, cereza-game, libwt_glslang.so.
Windows -> PE:  game.dll + libgame.dll.a, cereza-game.exe, wt_glslang.dll,
           via LLVM-MinGW (Clang + mingw-w64 UCRT).

Toda decisao de plataforma (compilador, flags, nomes de artefato, bibliotecas
e diretorios de objeto) vive aqui. O orquestrador build_game.py apenas consome
o BuildTarget: nenhum `if windows` fica espalhado pelo codigo de build.

Variaveis de ambiente (alvo Windows):
    CLANG                  compilador C (padrao: <triple>-clang)
    CXX / AR               compilador C++ e ar do mini-SDK
    CEREZA_MINGW_TRIPLE    triple (padrao: x86_64-w64-mingw32)
    CEREZA_MINGW_SYSROOT   raiz da toolchain (MSYS2 clang64 ou LLVM-MinGW)
    CEREZA_CXX_LIB         runtime C++ (padrao: c++ -> -lc++, LLVM-MinGW)
    CEREZA_VULKAN_LIB      import lib do loader (padrao: vulkan-1)

A descoberta do sysroot fica em mingw_env.py (Fase 8.1); aqui so consumimos os
caminhos resolvidos, nunca uma suposicao de que o compilador esta no PATH.
"""
from __future__ import annotations

import os
from dataclasses import dataclass
from pathlib import Path

import mingw_env

WIN_TRIPLE = "x86_64-w64-mingw32"
STACK_BYTES = 67108864

FN_TABLE_DEFINES = (
    "-Dfn_table=(*game_fn_table_p)",
    "-Dfn_table_count=(*game_fn_table_count_p)",
    "-Ddyn_syms=(*game_dyn_syms_p)",
    "-Ddyn_sym_count=(*game_dyn_sym_count_p)",
)

FFMPEG_LIBS = ("-lavformat", "-lavcodec", "-lswscale", "-lswresample", "-lavutil")
GLSLANG_LIBS = ("-lglslang", "-lglslang-default-resource-limits")

# mingw-w64 so declara localtime_r/gmtime_r quando _POSIX_C_SOURCE define
# _POSIX_THREAD_SAFE_FUNCTIONS (time.h). No Linux e o -D_GNU_SOURCE que abre o
# mesmo caminho; no PE a flag equivalente e esta, sem expor o resto do POSIX.
POSIX_COMPAT_DEFS = ("-D_POSIX_C_SOURCE=200809L",)


@dataclass(frozen=True)
class BuildTarget:
    """Configuracao imutavel de um alvo; listas sao tuplas para evitar mutacao."""

    name: str
    windows: bool
    cc: tuple[str, ...]
    inc_dirs: tuple[str, ...]
    game_flags: tuple[str, ...]
    host_flags: tuple[str, ...]
    host_libs: tuple[str, ...]
    glslang_libs: tuple[str, ...]
    shared_flags: tuple[str, ...]
    game_link_extra: tuple[str, ...]
    glslang_flags: tuple[str, ...]
    cxx_lib: str
    obj_game: Path
    obj_host: Path
    sdk_obj_dir: Path
    sdk_lib: Path
    game_lib: Path
    game_alias: Path | None
    game_implib: Path | None
    exe: Path
    glslang_lib: Path
    glslang_alias: Path | None
    sdk_env: dict
    notes: tuple[str, ...]


def _linux_target(inc, linux_inc, posix_inc, runtime, build, stamp):
    """Reproduz exatamente as flags e os artefatos do build Linux atual."""
    common = (
        "-O2", "-ffp-contract=off", "-w", "-fno-strict-aliasing", "-mcx16", "-fPIC",
        "-D_GNU_SOURCE", "-D__declspec(x)=", "-D__stdcall=", "-D__cdecl=",
    )
    game_flags = common + ("-Dinline=inline __attribute__((always_inline))",) + linux_inc
    host_flags = (
        "-O2", "-g", "-w", "-fno-strict-aliasing", "-mcx16", "-fPIC",
        "-D_GNU_SOURCE", "-D__declspec(x)=", "-D__stdcall=", "-D__cdecl=",
    ) + FN_TABLE_DEFINES + linux_inc + (stamp,)
    host_libs = (
        "-L", str(build), "-lgame", "-Wl,-rpath,$ORIGIN", "-lSDL3", "-lvulkan",
    ) + FFMPEG_LIBS + GLSLANG_LIBS + (
        "-ldl", "-lpthread", "-lm", f"-Wl,-z,stack-size={STACK_BYTES}",
    )
    return BuildTarget(
        name="linux/ELF",
        windows=False,
        cc=(os.environ.get("CLANG", "clang"),),
        inc_dirs=linux_inc,
        game_flags=game_flags,
        host_flags=host_flags,
        host_libs=host_libs,
        glslang_libs=GLSLANG_LIBS,
        shared_flags=("-shared", "-fPIC"),
        game_link_extra=(),
        # No ELF todos os simbolos sao exportados; __declspec e neutralizado.
        glslang_flags=("-O2", "-I", posix_inc, "-I", str(runtime),
                       "-D_GNU_SOURCE", "-D__declspec(x)="),
        cxx_lib="-lstdc++",
        obj_game=build / "obj",
        obj_host=build / "obj_host",
        sdk_obj_dir=build / "obj_sdk",
        sdk_lib=build / "libcereza_sdk.a",
        game_lib=build / "libgame.so",
        game_alias=build / "game.so",
        game_implib=None,
        exe=build / "cereza-game",
        glslang_lib=build / "libwt_glslang.so",
        glslang_alias=build / "wt_glslang.dll",
        sdk_env={},
        notes=(),
    )


def _windows_target(inc, runtime, build, stamp):
    """Alvo PE via LLVM-MinGW. Fase 8.1: toolchain descoberta por mingw_env.py.

    Saida em <raiz>/build-win/, irma de build/: o repo e compartilhado entre o
    Linux e o Windows, e os dois alvos gravavam build/wt_glslang.dll (ELF alias x
    PE). Irma e nao filha de build/ porque o runtime acha config/ e mods/ como
    <pasta do exe>/../config: build-win/../config continua sendo <raiz>/config.
    """
    out = build.parent / "build-win"
    triple = os.environ.get("CEREZA_MINGW_TRIPLE", WIN_TRIPLE)
    toolchain = mingw_env.find()
    if toolchain.found and "CEREZA_MINGW_TRIPLE" not in os.environ:
        triple = toolchain.clang.name.rsplit("-clang", 1)[0]

    # Com a toolchain encontrada, os tres binarios sao caminhos absolutos: o
    # build funciona sem `PATH`/`msys2_shell` e nao depende de um compilador
    # global. Sem toolchain, os nomes nus preservam o diagnostico claro.
    default_clang = str(toolchain.clang) if toolchain.found else f"{triple}-clang"
    default_cxx = str(toolchain.cxx) if toolchain.found else f"{triple}-clang++"
    default_ar = str(toolchain.ar) if toolchain.found else f"{triple}-ar"
    clang = os.environ.get("CLANG", default_clang)
    cxx = os.environ.get("CXX", default_cxx)
    ar = os.environ.get("AR", default_ar)
    sysroot = os.environ.get("CEREZA_MINGW_SYSROOT", "")
    if not sysroot and toolchain.found and toolchain.sysroot_flag:
        sysroot = str(toolchain.root)

    cc = [clang]
    if sysroot:
        cc.append(f"--sysroot={sysroot}")

    # -D_GNU_SOURCE e -fPIC nao existem no PE; __declspec e neutralizado no
    # runtime (auto-import do MinGW), mas PRESERVADO no shim glslang, cujos
    # __declspec(dllexport) sao os unicos exports da DLL.
    # HLE/plataforma: __USE_MINGW_ANSI_STDIO=0 mantem o printf do msvcrt (o
    # mesmo que o jogo ja usa no Linux via glibc); _CRT_SECURE_NO_WARNINGS so
    # silencia o aviso MSVC que o Clang/Mingw nem emite.
    # _WIN32_WINNT: Windows 10 (PrefetchVirtualMemory, CPU sets, SetProcessInformation). MSYS2 clang64 ja assume isso;
    # o llvm-mingw para Linux (cross-compile) assume Windows 7 (0x601) e esconderia essas declaracoes.
    compat = POSIX_COMPAT_DEFS + ("-D__USE_MINGW_ANSI_STDIO=0",
                                 "-D_CRT_SECURE_NO_WARNINGS", "-D_WIN32_WINNT=0x0A00")
    common = (
        "-O2", "-ffp-contract=off", "-w", "-fno-strict-aliasing", "-mcx16",
        "-D__declspec(x)=", "-D__stdcall=", "-D__cdecl=",
    ) + compat
    game_flags = common + ("-Dinline=inline __attribute__((always_inline))",) + inc
    host_flags = (
        "-O2", "-g", "-w", "-fno-strict-aliasing", "-mcx16",
        "-D__declspec(x)=", "-D__stdcall=", "-D__cdecl=",
    ) + compat + FN_TABLE_DEFINES + inc + (stamp,)

    cxx_lib = "-l" + os.environ.get("CEREZA_CXX_LIB", "c++")
    vulkan_lib = "-l" + os.environ.get("CEREZA_VULKAN_LIB", "vulkan-1")
    # O CRT do mingw-w64 nao linka pthread_* sozinho: winpthread e uma
    # biblioteca separada (pthread_create, clock_gettime64, nanosleep). Sem
    # ela o game.dll (hooks/cvk/fs) nao resolve os simbolos de thread e tempo.
    pthread_lib = "-l" + os.environ.get("CEREZA_PTHREAD_LIB", "winpthread")
    host_libs = (
        "-L", str(out), "-lgame", "-lSDL3", vulkan_lib,
    ) + FFMPEG_LIBS + GLSLANG_LIBS + (
        pthread_lib,
        # winmm: waveOut*/timeBeginPeriod (nnaudio_out.c, plat_audio); o backend
        # Win32 de audio usa a API de ondas do sistema, nao SDL.
        "-lwinmm",
        # opengl32/wgl: o caminho GL legado de nvn_c4.c (wglGetProcAddress,
        # glGetIntegerv). No PE o opengl32 do sistema exporta os gl* de 1.1.
        "-lopengl32",
        "-lshlwapi",     # SHGetValueW (registro, gfx_options/nnpad_cfg)
        "-lws2_32", "-luser32", "-lgdi32", "-ladvapi32", "-luuid",
        "-lole32", "-lshell32", "-ldbghelp", "-lpsapi", "-lm",
        f"-Wl,--stack,{STACK_BYTES}",
    )

    implib = out / "libgame.dll.a"
    notes = (
        "Fase 8.1: toolchain Windows via mingw_env.py (MSYS2 clang64 ou LLVM-MinGW); "
        "rode --check-toolchain para conferir SDL3, Vulkan, FFmpeg, glslang e libopus.",
        "Fase 8.5/8.5a pendentes: unidades do cvk/fs/hid/movie ainda usam POSIX puro "
        "sem guard (pthread, sysconf, /proc, mmap); docs/windows-port-8.5.md lista arquivo a arquivo.",
        "Fase 8.2 entregue: o mini-SDK e construido por tools/build/build_sdk.py "
        "(sem bash no PE) e SDK/CMakeLists.txt tem if(WIN32)/if(MINGW).",
        "Nenhum artefato ELF e reaproveitado: objetos, SDK e DLLs do PE usam "
        "pastas e nomes proprios; wt_glslang.dll agora e PE de verdade.",
    )
    return BuildTarget(
        name=f"windows/PE ({triple})",
        windows=True,
        cc=tuple(cc),
        inc_dirs=inc,
        game_flags=game_flags,
        host_flags=host_flags,
        host_libs=host_libs,
        glslang_libs=GLSLANG_LIBS,
        shared_flags=("-shared",),
        game_link_extra=(pthread_lib,
                         "-Wl,--export-all-symbols",
                         f"-Wl,--out-implib,{implib}"),
        glslang_flags=("-O2", "-I", str(runtime)),
        cxx_lib=cxx_lib,
        obj_game=out / "obj_win",
        obj_host=out / "obj_host_win",
        sdk_obj_dir=out / "obj_sdk_win",
        sdk_lib=out / "libcereza_sdk_win.a",
        game_lib=out / "game.dll",
        game_alias=None,
        game_implib=implib,
        exe=out / "cereza-game.exe",
        glslang_lib=out / "wt_glslang.dll",
        glslang_alias=None,
        sdk_env={
            "CXX": cxx,
            "AR": ar,
            "CEREZA_SDK_OBJ_DIR": str(out / "obj_sdk_win"),
            "CEREZA_SDK_LIB": str(out / "libcereza_sdk_win.a"),
            "CEREZA_SDK_DEFS": " ".join(POSIX_COMPAT_DEFS),
        },
        notes=notes,
    )


def make_target(windows, *, inc_dirs, posix_inc, runtime, build, cvk_stamp):
    """Seleciona o alvo. `inc_dirs` vem SEM o stub posix; o Linux o readiciona."""
    inc = tuple(inc_dirs)
    stamp = f"-DCVK_MX_STAMP=0x{cvk_stamp}ull"
    if not windows:
        # --embed-dir continua em primeiro; o stub posix vem logo depois, como antes.
        linux_inc = inc[:1] + ("-I", posix_inc) + inc[1:]
        return _linux_target(inc, linux_inc, posix_inc, runtime, build, stamp)
    return _windows_target(inc, runtime, build, stamp)
