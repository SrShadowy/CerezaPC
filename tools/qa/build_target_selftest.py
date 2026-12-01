#!/usr/bin/env python3
"""Anti-regressao dos alvos de build (ROADMAP.md, Fase 8).

O alvo Linux/ELF e um GOLDEN MASTER: as flags, os includes, as bibliotecas e os
nomes de artefato anteriores a Fase 8 estao congelados aqui. Mudar qualquer um
deles sem atualizar este arquivo (e justificar) reprova o audit.sh.

O alvo Windows/PE e verificado por invariantes: nada de stub posix, nada de
flags ELF, exports/implib de DLL e objetos separados do Linux.

Roda com python3 puro, sem clang, sem Qt e sem git: entra no passo 7 do audit.sh.
"""
from __future__ import annotations

import importlib.util
import os
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
TOOLS_BUILD = ROOT / "tools" / "build"
SRC = ROOT / "src"
RUNTIME = SRC / "runtime"
PLATFORM = SRC / "platform"
GENRT = RUNTIME / "gen"
BUILD = ROOT / "build"
GEN = BUILD / "gen"

RUNTIME_MODULES = (
    "core", "plat", "audio", "fs", "hid", "movie", "cxx", "nn", "tex", "nvn", "ui",
)

FAILURES: list[str] = []

sys.path.insert(0, str(TOOLS_BUILD))
import mingw_env  # noqa: E402  (deteccao da toolchain PE, sem efeitos colaterais)


def expect(name, got, want):
    if got == want:
        print(f"  OK    {name}")
        return
    FAILURES.append(name)
    print(f"  FALHA {name}")
    print(f"    obtido:   {got}")
    print(f"    esperado: {want}")


def golden_inc_dirs():
    """Lista exata de INC_DIRS do build Linux antes da Fase 8."""
    return [
        f"--embed-dir={RUNTIME}",
        "-I", str(RUNTIME / "posix"),
        "-I", str(SRC / "platform"),
        "-I", str(RUNTIME),
        "-I", str(RUNTIME / "nvn_vk"),
        "-I", str(RUNTIME / "cvk"),
        "-I", str(GENRT),
        "-I", str(RUNTIME / "third_party"),
        "-I", str(GEN),
        "-I", str(SRC / "hooks"),
    ] + [flag for sub in RUNTIME_MODULES for flag in ("-I", str(RUNTIME / sub))]


def golden_game_flags(inc):
    return [
        "-O2", "-ffp-contract=off", "-w", "-fno-strict-aliasing", "-mcx16", "-fPIC",
        "-D_GNU_SOURCE", "-D__declspec(x)=", "-D__stdcall=", "-D__cdecl=",
        "-Dinline=inline __attribute__((always_inline))",
    ] + inc


def golden_host_flags(inc):
    """HOST_FLAGS sem o -DCVK_MX_STAMP (hash dos fontes, verificado a parte)."""
    return [
        "-O2", "-g", "-w", "-fno-strict-aliasing", "-mcx16", "-fPIC",
        "-D_GNU_SOURCE", "-D__declspec(x)=", "-D__stdcall=", "-D__cdecl=",
        "-Dfn_table=(*game_fn_table_p)", "-Dfn_table_count=(*game_fn_table_count_p)",
        "-Ddyn_syms=(*game_dyn_syms_p)", "-Ddyn_sym_count=(*game_dyn_sym_count_p)",
    ] + inc


def golden_host_libs():
    return [
        "-L", str(BUILD), "-lgame", "-Wl,-rpath,$ORIGIN",
        "-lSDL3", "-lvulkan",
        "-lavformat", "-lavcodec", "-lswscale", "-lswresample", "-lavutil",
        "-lglslang", "-lglslang-default-resource-limits",
        "-ldl", "-lpthread", "-lm",
        "-Wl,-z,stack-size=67108864",
    ]


def os_function_names(text):
    """Extrai os nomes os_* declarados/definidos num header do contrato."""
    pattern = re.compile(
        r"\b(?:static inline\s+)?"
        r"(?:void|int|int32_t|int64_t|uint32_t|uint64_t|intptr_t)\s+"
        r"(os_\w+)\s*\(")
    return sorted(set(pattern.findall(text)))


def load_build_game():
    """Importa o orquestrador forcando o alvo padrao (sys.argv e lido no import)."""
    saved_argv = sys.argv
    sys.argv = ["build_game.py"]
    try:
        spec = importlib.util.spec_from_file_location(
            "cereza_build_game", TOOLS_BUILD / "build_game.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module
    finally:
        sys.argv = saved_argv


def main():
    sys.path.insert(0, str(TOOLS_BUILD))
    import build_target

    bg = load_build_game()
    linux = bg.TARGET
    inc = golden_inc_dirs()

    print("Alvo Linux/ELF (golden master, anterior a Fase 8):")
    expect("nao e Windows", linux.windows, False)
    expect("compilador", list(linux.cc), [os.environ.get("CLANG", "clang")])
    expect("includes", list(linux.inc_dirs), inc)
    expect("GAME_FLAGS", list(linux.game_flags), golden_game_flags(inc))

    host = list(linux.host_flags)
    expect("HOST_FLAGS (sem stamp)", host[:-1], golden_host_flags(inc))
    stamp = host[-1] if host else ""
    expect("formato do CVK_MX_STAMP",
           bool(re.fullmatch(r"-DCVK_MX_STAMP=0x[0-9a-f]{16}ull", stamp)), True)

    expect("HOST_LIBS", list(linux.host_libs), golden_host_libs())
    expect("shared flags", list(linux.shared_flags), ["-shared", "-fPIC"])
    expect("sem extras no link da game", list(linux.game_link_extra), [])
    expect("cxx lib", linux.cxx_lib, "-lstdc++")
    expect("glslang flags", list(linux.glslang_flags),
           ["-O2", "-I", str(RUNTIME / "posix"), "-I", str(RUNTIME),
            "-D_GNU_SOURCE", "-D__declspec(x)="])
    expect("glslang libs", list(linux.glslang_libs),
           ["-lglslang", "-lglslang-default-resource-limits"])
    expect("obj_game", str(linux.obj_game), str(BUILD / "obj"))
    expect("obj_host", str(linux.obj_host), str(BUILD / "obj_host"))
    expect("sdk_obj_dir", str(linux.sdk_obj_dir), str(BUILD / "obj_sdk"))
    expect("sdk_lib", str(linux.sdk_lib), str(BUILD / "libcereza_sdk.a"))
    expect("game_lib", str(linux.game_lib), str(BUILD / "libgame.so"))
    expect("game_alias", str(linux.game_alias), str(BUILD / "game.so"))
    expect("exe", str(linux.exe), str(BUILD / "cereza-game"))
    expect("glslang_lib", str(linux.glslang_lib), str(BUILD / "libwt_glslang.so"))
    expect("glslang_alias", str(linux.glslang_alias), str(BUILD / "wt_glslang.dll"))

    win = build_target.make_target(
        True,
        inc_dirs=bg.INC_DIRS,
        posix_inc=str(RUNTIME / "posix"),
        runtime=RUNTIME,
        build=BUILD,
        cvk_stamp=bg.CVK_MX_STAMP,
    )
    print("Alvo Windows/PE (invariantes da Fase 8):")
    expect("e Windows", win.windows, True)
    expect("sem stub posix", str(RUNTIME / "posix") in list(win.inc_dirs), False)
    expect("sem -D_GNU_SOURCE", "-D_GNU_SOURCE" in list(win.game_flags), False)
    expect("sem -fPIC (game)", "-fPIC" in list(win.game_flags), False)
    expect("sem -ldl/-lpthread",
           bool({"-ldl", "-lpthread"} & set(win.host_libs)), False)
    expect("sem rpath ELF",
           any("rpath" in flag for flag in win.host_libs), False)
    expect("exporta simbolos da DLL",
           any("--export-all-symbols" in f for f in win.game_link_extra), True)
    expect("gera biblioteca de importacao",
           any("--out-implib" in f for f in win.game_link_extra), True)
    expect("shim glslang preserva dllexport",
           "-D__declspec(x)=" in list(win.glslang_flags), False)
    expect("exe PE", win.exe.name, "cereza-game.exe")
    expect("game PE", win.game_lib.name, "game.dll")
    expect("glslang PE", win.glslang_lib.name, "wt_glslang.dll")
    expect("sem alias ELF no PE", win.glslang_alias, None)
    expect("objetos separados", win.obj_game != linux.obj_game, True)
    expect("SDK separado", win.sdk_lib != linux.sdk_lib, True)
    expect("libs Win32",
           all(f"-l{name}" in win.host_libs
               for name in ("ws2_32", "user32", "gdi32", "advapi32")), True)
    expect("threads/time do PE (winpthread)",
           "-lwinpthread" in win.host_libs, True)
    expect("audio Win32 (winmm)", "-lwinmm" in win.host_libs, True)
    expect("GL legado do PE (opengl32)", "-lopengl32" in win.host_libs, True)
    expect("registro (shlwapi)", "-lshlwapi" in win.host_libs, True)
    expect("sem cxx_lib ELF no PE", win.cxx_lib != "-lstdc++", True)
    expect("stack PE", any("--stack" in f for f in win.host_libs), True)
    expect("stamp compartilhado",
           [f for f in win.host_flags if f.startswith("-DCVK_MX_STAMP=")],
           [stamp])
    expect("_POSIX_C_SOURCE no game PE",
           "-D_POSIX_C_SOURCE=200809L" in win.game_flags, True)
    expect("_POSIX_C_SOURCE no host PE",
           "-D_POSIX_C_SOURCE=200809L" in win.host_flags, True)
    expect("_POSIX_C_SOURCE chega ao mini-SDK",
           win.sdk_env.get("CEREZA_SDK_DEFS"), "-D_POSIX_C_SOURCE=200809L")
    # So faz sentido com uma toolchain instalada: sem ela mingw_env devolve nomes
    # nus de proposito (o build avisa) e um host Linux sem MinGW nao e regressao.
    if mingw_env.find().found:
        expect("toolchain PE por caminho absoluto",
               all(str(t).startswith(str(ROOT.parent)) or Path(str(t)).is_absolute()
                   for t in win.cc), True)
    else:
        print("  SKIP  toolchain PE por caminho absoluto (nenhuma toolchain PE neste host)")
    expect("SDK do PE tem obj-dir/lib proprios",
           win.sdk_env["CEREZA_SDK_OBJ_DIR"] != str(linux.sdk_obj_dir)
           and win.sdk_env["CEREZA_SDK_LIB"] != str(linux.sdk_lib), True)
    expect("game PE ligado a winpthread",
           "-lwinpthread" in win.game_link_extra, True)

    print("Fronteira do build (sem regressao no caminho Linux):")
    build_src = (TOOLS_BUILD / "build_game.py").read_text(encoding="utf-8")
    sdk_src = (TOOLS_BUILD / "build_sdk.sh").read_text(encoding="utf-8")
    sdk_py = (TOOLS_BUILD / "build_sdk.py").read_text(encoding="utf-8")
    cmake_src = (ROOT / "SDK" / "CMakeLists.txt").read_text(encoding="utf-8")
    expect("step_sdk usa o mesmo builder Python nos dois alvos",
           'str(ROOT / "tools" / "build" / "build_sdk.py")' in build_src, True)
    expect("step_sdk nao depende de bash no host",
           '["bash",' not in build_src and '"bash"' not in build_src, True)
    expect("step_sdk: flags Linux sem --no-pic/--define", "if TARGET.windows:" in build_src, True)
    expect("build_sdk.sh delega para o modulo Python",
           "build_sdk.py" in sdk_src and "exec" in sdk_src, True)
    expect("build_sdk.py: fonte unica (SOURCES + incremental)",
           "SOURCES" in sdk_py and "object_is_stale" in sdk_py, True)
    expect("build_sdk.py: PIC configuravel (--no-pic no PE)",
           "--no-pic" in sdk_py, True)
    expect("build_sdk.py: obj-dir/lib configuraveis",
           "--obj-dir" in sdk_py and "--lib" in sdk_py, True)
    expect("CMake: if(WIN32) / if(MINGW)",
           "if(WIN32)" in cmake_src and "if(MINGW)" in cmake_src, True)
    expect("CMake: target_link_libraries",
           "target_link_libraries" in cmake_src, True)
    expect("CMake: flags Linux preservadas", "-fPIC" in cmake_src, True)

    print("Backends de plataforma (Fase 8.4, sem regressao no Linux):")
    file_h = (PLATFORM / "os_file.h").read_text(encoding="utf-8")
    sync_h = (PLATFORM / "os_sync.h").read_text(encoding="utf-8")
    # Fase 8.5: rmutex/rwlock POSIX moram em os_lock_posix.h (incluido por os_sync.h).
    lock_h = (PLATFORM / "os_lock_posix.h").read_text(encoding="utf-8")
    file_win_h = (PLATFORM / "os_file_win.h").read_text(encoding="utf-8")
    sync_win_h = (PLATFORM / "os_sync_win.h").read_text(encoding="utf-8")
    file_win_c = (PLATFORM / "os_file_win.c").read_text(encoding="utf-8")
    sync_win_c = (PLATFORM / "os_sync_win.c").read_text(encoding="utf-8")

    expect("os_file.h: corpos POSIX intactos",
           "ssize_t ret = pread((int)handle, buf, count, (off_t)offset);" in file_h, True)
    expect("os_sync.h: corpos POSIX intactos",
           "return kill((pid_t)pid, 0) == 0 ? 1 : 0;" in sync_h, True)
    expect("os_sync.h: typedef POSIX intacto",
           "typedef pthread_mutex_t os_mutex_t;" in sync_h, True)
    expect("os_sync.h: inicializador POSIX intacto",
           "#define OS_MUTEX_INITIALIZER PTHREAD_MUTEX_INITIALIZER" in sync_h, True)
    expect("os_file.h seleciona backend por ifdef",
           '#include "os_file_win.h"' in file_h and "#ifdef _WIN32" in file_h, True)
    expect("os_sync.h seleciona backend por ifdef",
           '#include "os_sync_win.h"' in sync_h and "#ifdef _WIN32" in sync_h, True)
    win_include = re.compile(r"#\s*include\s*<windows\.h>")
    expect("nenhum #include <windows.h> nos headers publicos",
           any(win_include.search(text)
               for text in (file_h, sync_h, file_win_h, sync_win_h)), False)

    expect("os_file_win.h: MESMAS funcoes do os_file.h",
           os_function_names(file_win_h), os_function_names(file_h))
    expect("os_sync.h inclui os_lock_posix.h no branch POSIX",
           '#include "os_lock_posix.h"' in sync_h, True)
    expect("os_sync_win.h: MESMAS funcoes do os_sync.h (+ os_lock_posix.h)",
           os_function_names(sync_win_h), os_function_names(sync_h + lock_h))

    expect("os_file_win.c Guardado por _WIN32",
           "#ifdef _WIN32" in file_win_c and "#include <windows.h>" in file_win_c, True)
    expect("os_sync_win.c guardado por _WIN32",
           "#ifdef _WIN32" in sync_win_c and "#include <windows.h>" in sync_win_c, True)
    expect("backends Win32 so entram no alvo PE",
           'if TARGET.windows:' in build_src and 'glob("*_win.c")' in build_src, True)

    print("Desvio de diagnostico Linux (WINDOWS_SKIP/WINDOWS_EXTRA):")
    expect("cvk_drawtrace.c pulado no PE",
           "cvk_drawtrace.c" in bg.WINDOWS_SKIP, True)
    expect("stub PE de drawtrace registrado",
           "cvk/cvk_drawtrace_stub.c" in bg.WINDOWS_EXTRA, True)
    expect("stub PE existe no disco",
           (RUNTIME / "cvk" / "cvk_drawtrace_stub.c").is_file(), True)
    stub_src = (RUNTIME / "cvk" / "cvk_drawtrace_stub.c").read_text(encoding="utf-8")
    expect("stub PE guardado por _WIN32", "#ifdef _WIN32" in stub_src, True)
    expect("stub PE cumpre o contrato de cvk_draw.h",
           all(name in stub_src for name in
               ("cvk_drawtrace_on", "cvk_drawtrace", "cvk_drawtrace_report")), True)
    expect("WINDOWS_SKIP removido antes de compilar",
           "WINDOWS_SKIP" in build_src and "sources = [" in build_src, True)
    expect("WINDOWS_EXTRA entram so no PE",
           "WINDOWS_EXTRA" in build_src and "TARGET.windows" in build_src, True)

    print("Contratos de processo (os_proc, Fase 8.5):")
    proc_h = (PLATFORM / "os_proc.h").read_text(encoding="utf-8")
    proc_win_c = (PLATFORM / "os_proc_win.c").read_text(encoding="utf-8")
    expect("os_proc.h sem implementacao de plataforma",
           'os_proc_win.c"' not in proc_h, True)
    for name in ("os_setenv", "os_system_name", "os_cpu_count", "os_stdio_sync",
                 "os_self_exe_path", "os_resolve_path", "os_worker_below_normal"):
        expect(f"os_proc.h declara {name}", name in proc_h, True)
        expect(f"os_proc_win.c implementa {name}", name in proc_win_c, True)
    expect("os_proc_win.c guardado por _WIN32",
           "#ifdef _WIN32" in proc_win_c, True)
    expect("os_proc.h respeita o teto de 120 linhas",
           len(proc_h.splitlines()) <= 120, True)

    print("Empacotamento do runtime PE (DLLs):")
    expect("step_runtime_dlls existe",
           "def step_runtime_dlls" in build_src, True)
    expect("DLLs copiadas para a pasta do .exe",
           "copy2" in build_src and "TARGET.exe.parent" in build_src, True)
    expect("DLLs resolvidas pelo fecho transitivo (pe_deps)",
           "pe_deps.resolve(" in build_src, True)
    # build-win/ e IRMA de build/: o runtime acha config/ e mods/ em <exe>/../config.
    expect("PE fora de build/ (sem colisao com o ELF)",
           win.exe.parent != linux.exe.parent, True)
    expect("PE irmao de build/ (<exe>/../config = <raiz>/config)",
           win.exe.parent.parent == linux.exe.parent.parent, True)
    expect("wt_glslang.dll do PE nao colide com o alias ELF",
           win.glslang_lib != linux.glslang_alias, True)
    expect("DLLs do PE conhecidas pelo mingw_env",
           "libc++.dll" in (TOOLS_BUILD / "mingw_env.py").read_text(encoding="utf-8"), True)

    if FAILURES:
        print(f"build_target_selftest: {len(FAILURES)} divergencia(s): "
              + ", ".join(FAILURES))
        return 1
    print("build_target_selftest: alvos validados, ZERO REGRESSAO.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
