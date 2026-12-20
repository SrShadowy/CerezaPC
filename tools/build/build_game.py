#!/usr/bin/env python3
"""Build system for CerezaPC: Static Recompilation & Native Runtime.

Usage:
    python tools/build/build_game.py [--windows] [--show-config] [--check-toolchain]
           [--lift] [--game-only] [--runtime-only] [--jobs N]

Alvo padrao: Linux/ELF. `--windows` seleciona o alvo PE via LLVM-MinGW
(ROADMAP.md, Fase 8). A configuracao de cada alvo vive em build_target.py;
a descoberta da toolchain Windows vive em mingw_env.py (Fase 8.1).
"""
import concurrent.futures
import hashlib
import logging
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_target import make_target  # noqa: E402
import mingw_env  # noqa: E402
import pe_deps  # noqa: E402

LOG = logging.getLogger("cereza.build")

ROOT = Path(__file__).resolve().parent.parent.parent
SRC = ROOT / "src"
RUNTIME = SRC / "runtime"
GENRT = RUNTIME / "gen"
BUILD = ROOT / "build"
GEN = BUILD / "gen"
TARGETS = ROOT / "targets" / "exefs"

JOBS = int(os.environ.get("JOBS", os.cpu_count() or 4))
OPTNONE_LIMIT = 4000
WINDOWS = "--windows" in sys.argv
SHOW_CONFIG = "--show-config" in sys.argv
CHECK_TOOLCHAIN = "--check-toolchain" in sys.argv

RUNTIME_MODULES = ("core", "plat", "audio", "fs", "hid", "movie", "cxx", "nn", "tex", "nvn", "ui")

# Diagnostico Linux puro (perf_event_open, /proc/self/task, dladdr): fora do PE
# por completo. Nao tem guard interno e nao faz parte do runtime do jogo.
WINDOWS_SKIP = {"cvk_drawtrace.c"}

# Contrapartes PE de unidades puladas acima: mesmo contrato em cvk_draw.h, corpo
# vazio (o PE nao tem perf_event_open/ucontext). Entram SOMENTE no alvo Windows.
WINDOWS_EXTRA = ("cvk/cvk_drawtrace_stub.c",)

# Sem o stub posix: o alvo Windows usa o <windows.h> real do mingw-w64 (Fase 8.3).
INC_DIRS = [
    f"--embed-dir={RUNTIME}",
    "-I", str(SRC / "platform"),
    "-I", str(RUNTIME),
    "-I", str(RUNTIME / "nvn_vk"),
    "-I", str(RUNTIME / "cvk"),
    "-I", str(GENRT),
    "-I", str(RUNTIME / "third_party"),
    "-I", str(GEN),
    "-I", str(SRC / "hooks"),
] + [flag for sub in RUNTIME_MODULES for flag in ("-I", str(RUNTIME / sub))]

CVK_MX_SOURCES = sorted((RUNTIME / "nvn").glob("mx_*.*")) + [RUNTIME / "nvn" / "vk_glslang_shim.c"]
CVK_MX_STAMP = hashlib.sha1(b"".join(f.read_bytes() for f in CVK_MX_SOURCES)).hexdigest()[:16]

TARGET = make_target(
    WINDOWS,
    inc_dirs=INC_DIRS,
    posix_inc=str(RUNTIME / "posix"),
    runtime=RUNTIME,
    build=BUILD,
    cvk_stamp=CVK_MX_STAMP,
)
CC = list(TARGET.cc)

DEF_RE = re.compile(r'^(?:static )?void (\w+)\((Ctx \*c(?:, uint64_t rp)?)\) \{$')


def setup_logging():
    level = logging.DEBUG if "--verbose" in sys.argv else logging.INFO
    # stdout: no PowerShell o stderr de um processo nativo vira NativeCommandError.
    logging.basicConfig(level=level, format="[%(levelname)s] %(message)s", stream=sys.stdout)


def invoke(cmd, label="", env=None, cwd=None):
    cmd = [str(c) for c in cmd]
    LOG.debug("exec: %s", " ".join(cmd))
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                        text=True, env=env, cwd=cwd)
    if p.returncode != 0:
        LOG.error("Falha%s: %s", f" em {label}" if label else "", " ".join(cmd))
        LOG.error(p.stdout)
        raise RuntimeError(f"Command failed with exit code {p.returncode}")
    return p.stdout


def load_optnone_allow():
    """Funcoes liftadas que NAO recebem optnone: hotspots medidos com perf.
    Lista versionada em tools/build/optnone_allow.txt + override por ambiente
    (CEREZA_OPTNONE_ALLOW, nomes separados por virgula/espaco) para experimentos.
    Subir OPTNONE_LIMIT global nao serve: existem funcoes de ate 158k linhas."""
    allow = set()
    path = ROOT / "tools" / "build" / "optnone_allow.txt"
    if path.exists():
        for line in path.read_text(encoding="utf-8").splitlines():
            name = line.split("#", 1)[0].strip()
            if name:
                allow.add(name)
    for token in os.environ.get("CEREZA_OPTNONE_ALLOW", "").replace(",", " ").split():
        allow.add(token.strip())
    return allow


OPTNONE_ALLOW = load_optnone_allow()


def show_config():
    """Mostra o alvo resolvido sem compilar (util sem a toolchain MinGW instalada)."""
    LOG.info("Alvo: %s | compilador: %s", TARGET.name, " ".join(TARGET.cc))
    if TARGET.windows:
        toolchain = mingw_env.find()
        LOG.info("Toolchain: %s | sysroot: %s", toolchain.flavour,
                 toolchain.root if toolchain.found else "nao encontrada")
    LOG.info("Objetos: %s | %s | %s",
             TARGET.obj_game, TARGET.obj_host, TARGET.sdk_obj_dir)
    LOG.info("Artefatos: %s | %s | %s | %s",
             TARGET.game_lib, TARGET.exe, TARGET.glslang_lib, TARGET.sdk_lib)
    if TARGET.game_implib:
        LOG.info("Biblioteca de importacao: %s", TARGET.game_implib)
    if TARGET.game_alias or TARGET.glslang_alias:
        LOG.info("Aliases Linux: %s | %s", TARGET.game_alias, TARGET.glslang_alias)
    LOG.info("Includes: %s", " ".join(TARGET.inc_dirs))
    LOG.info("GAME_FLAGS: %s", " ".join(TARGET.game_flags))
    LOG.info("HOST_FLAGS: %s", " ".join(TARGET.host_flags))
    LOG.info("HOST_LIBS: %s", " ".join(TARGET.host_libs))
    LOG.info("Link game: %s", " ".join(
        (*TARGET.cc, *TARGET.shared_flags, "-o", str(TARGET.game_lib), "<objs>",
         str(TARGET.sdk_lib), TARGET.cxx_lib, "-lm", *TARGET.game_link_extra)))
    LOG.info("Link exe: %s", " ".join(
        (*TARGET.cc, "-o", str(TARGET.exe), "<objs>", *TARGET.host_libs)))
    LOG.info("Link glslang: %s", " ".join(
        (*TARGET.cc, *TARGET.shared_flags, *TARGET.glslang_flags,
         str(RUNTIME / "nvn" / "vk_glslang_shim.c"), *TARGET.glslang_libs,
         "-o", str(TARGET.glslang_lib))))
    LOG.info("Env do mini-SDK: %s", TARGET.sdk_env)
    for note in TARGET.notes:
        LOG.warning(note)


def find_big_functions(src_path: Path, limit: int):
    out = []
    cur, count = None, 0
    with open(src_path, encoding='latin-1') as f:
        for line in f:
            if cur is None:
                m = DEF_RE.match(line.rstrip('\n'))
                if m:
                    cur, count = m.groups(), 0
            elif line.startswith('}'):
                if count > limit:
                    out.append((count, cur[0], cur[1]))
                cur = None
            else:
                count += 1
    return out


def compile_game_file(src_path: Path, obj_path: Path):
    extra = []
    header_mtime = 0
    header_changed = False
    if src_path.name.startswith("c_"):
        big = find_big_functions(src_path, OPTNONE_LIMIT)
        big = [b for b in big if b[1] not in OPTNONE_ALLOW]
        hdr = obj_path.with_suffix('.optnone.h')
        had_header = hdr.exists()
        content = '#include "runtime.h"\n' + "".join(
            f'void {fn}({params}) __attribute__((optnone, noinline));\n'
            for _, fn, params in big)
        if big:
            old = hdr.read_text(encoding='ascii') if had_header else None
            if old != content:
                hdr.write_text(content, encoding='ascii')
                header_changed = True
            extra = ['-include', str(hdr)]
            header_mtime = hdr.stat().st_mtime
        elif had_header:
            # A allowlist liberou todas as funcoes grandes deste arquivo: o objeto
            # antigo foi compilado com optnone e precisa ser refeito sem o -include.
            hdr.unlink()
            header_changed = True

    # O header e parte da entrada de compilacao: alterar a allowlist tem que
    # recompilar so os arquivos afetados, sem disparar recompilacao em cascata.
    newest = max(src_path.stat().st_mtime, header_mtime)
    if obj_path.exists() and obj_path.stat().st_mtime >= newest and not header_changed:
        return False

    cmd = [*CC, "-c", str(src_path), "-o", str(obj_path), *TARGET.game_flags, *extra]
    invoke(cmd, label=src_path.name)
    return True


def compile_host_file(src_path: Path, obj_path: Path):
    newest_mtime = src_path.stat().st_mtime
    if src_path.name == "nvn_vk.c":
        for sub in src_path.parent.glob("*.c"):
            newest_mtime = max(newest_mtime, sub.stat().st_mtime)
    if src_path.name == "display.c":
        for sub in (src_path.parent / "display").glob("*"):
            newest_mtime = max(newest_mtime, sub.stat().st_mtime)
    if src_path.name == "nvn_gl.c":
        for sub in (src_path.parent / "nvn_gl").glob("*"):
            newest_mtime = max(newest_mtime, sub.stat().st_mtime)
    if src_path.parent.name == "cvk":                    # cvk: its headers are shared by every module
        for sub in src_path.parent.glob("*.h"):
            newest_mtime = max(newest_mtime, sub.stat().st_mtime)
    embedded = {"cvk_post_src.c": "post", "cvk_astc.c": "comp", "cvk_fg_src.c": "fg"}   # cvk: shaders compiled in with #embed
    if src_path.parent.name == "cvk" and src_path.name in embedded:
        for sub in (src_path.parent / embedded[src_path.name]).glob("*"):
            newest_mtime = max(newest_mtime, sub.stat().st_mtime)
    if src_path.name == "cvk_shader.c":                  # the translator's stamp (CVK_MX_STAMP) is compiled in there
        for sub in CVK_MX_SOURCES:
            newest_mtime = max(newest_mtime, sub.stat().st_mtime)
    # platform headers/backends are shared by every unit: edit os_proc.h and
    # the whole host runtime must rebuild (Fase 8.1/8.4 contracts).
    if src_path.parent == RUNTIME or src_path.parent == SRC / "platform":
        for sub in (SRC / "platform").glob("*"):
            newest_mtime = max(newest_mtime, sub.stat().st_mtime)
    if obj_path.exists() and obj_path.stat().st_mtime >= newest_mtime:
        return False
    cmd = [*CC, "-c", str(src_path), "-o", str(obj_path), *TARGET.host_flags]
    invoke(cmd, label=src_path.name)
    return True


def step_lift():
    if (GEN / "table.c").exists() and not "--lift" in sys.argv:
        LOG.info("Lifted code up-to-date in build/gen (use --lift to force).")
        return
    LOG.info("Lifting main.elf with %d jobs...", JOBS)
    t0 = time.time()
    GEN.mkdir(parents=True, exist_ok=True)
    lifter_py = ROOT / "tools" / "lifter" / "recomp.py"
    cmd = [sys.executable, str(lifter_py), "full", str(GEN), str(JOBS)]
    invoke(cmd, label="lifter")
    LOG.info("Lift completed in %.1fs.", time.time() - t0)


def ensure_video_sync_patch():
    c_001e = GEN / "c_001e.c"
    if not c_001e.exists():
        return
    content = c_001e.read_text(encoding="utf-8", errors="ignore")
    changed = False
    # The wait below calls usleep(); the lifted file only includes runtime.h / funcs.h, neither of which
    # pulls in <unistd.h> (glibc marks the implicit declaration an error since C99, clang 15+).
    # shortcut: mingw-w64 tambem fornece usleep() em <unistd.h>; trocar por Sleep() quando 8.5 isolar o codigo POSIX.
    if "#include <unistd.h>" not in content:
        anchor = '#include "funcs.h"\n'
        if anchor in content:
            content = content.replace(anchor, anchor + "#include <unistd.h>\n", 1)
            changed = True
    if "wait_i < 1000" not in content and "f_7100172320" in content:
        target = "void f_7100172320(Ctx *c) {\n  c->fn = 0x7100172320ULL;\nL_7100172320:"
        replacement = ("void f_7100172320(Ctx *c) {\n"
                       "  c->fn = 0x7100172320ULL;\n"
                       "  if (c->x[0] != 0) {\n"
                       "    for (int wait_i = 0; wait_i < 1000; wait_i++) {\n"
                       "      uint32_t active = 0;\n"
                       "      for (int s = 0; s < 8; s++) active |= rd32(c->x[0] + 240 + s * 4);\n"
                       "      if (!active) break;\n"
                       "      usleep(50);\n"
                       "    }\n"
                       "  }\n"
                       "L_7100172320:")
        if target in content:
            content = content.replace(target, replacement)
            changed = True
    if changed:
        c_001e.write_text(content, encoding="utf-8")


def step_sdk():
    """Constroi o mini-SDK. No PE os objetos tem pastas/nomes proprios (sem misturar ELF).

    build_sdk.py e a fonte unica de verdade (o build_sdk.sh e so um wrapper para
    sdk_test.sh/audit.sh). Chamar o .py com sys.executable evita depender de bash
    no host, e com os argumentos padrao produz exatamente as mesmas flags do
    wrapper: -std=c++20 -O2 -fPIC -Wall -Wextra, CXX/AR vindos do ambiente.
    """
    cmd = [sys.executable, str(ROOT / "tools" / "build" / "build_sdk.py")]
    if TARGET.windows:
        env = TARGET.sdk_env
        cmd += ["--cxx", env["CXX"],
                "--ar", env["AR"],
                "--obj-dir", env["CEREZA_SDK_OBJ_DIR"],
                "--lib", env["CEREZA_SDK_LIB"],
                "--no-pic"]
        # PE: o CRT mingw so declara localtime_r/gmtime_r com _POSIX_C_SOURCE
        # (mesmo papel do -D_GNU_SOURCE no Linux). Cada flag vai como um
        # --define proprio; nada vira variavel de ambiente do processo.
        for flag in env.get("CEREZA_SDK_DEFS", "").split():
            cmd.append(f"--define={flag}")
    invoke(cmd, label="mini-SDK", cwd=ROOT)


def step_game_lib():
    ensure_video_sync_patch()
    step_sdk()     # the hooks call the mini-SDK (SDK/cereza_sdk_c.h)
    TARGET.obj_game.mkdir(parents=True, exist_ok=True)
    sources = sorted(GEN.glob("c_*.c"))
    sources.append(GEN / "table.c")
    sources.append(GEN / "imports.c")
    sources.append(GENRT / "sdklift_gen.c")
    sources.extend(sorted((SRC / "hooks").glob("hooks_*.c")))
    sources.append(RUNTIME / "core" / "game_shim.c")
    sources.append(RUNTIME / "core" / "wt_tables.c")

    tasks = []
    for s in sources:
        o = TARGET.obj_game / f"{s.stem}.o"
        tasks.append((s, o))

    LOG.info("Compiling game library (%d units, %d jobs)...", len(tasks), JOBS)
    t0 = time.time()
    compiled = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=JOBS) as pool:
        futures = [pool.submit(compile_game_file, s, o) for s, o in tasks]
        for fut in concurrent.futures.as_completed(futures):
            if fut.result():
                compiled += 1

    LOG.info("Compiled %d game units in %.1fs.", compiled, time.time() - t0)

    LOG.info("Linking %s...", TARGET.game_lib.name)
    t0 = time.time()
    objs = [str(o) for _, o in tasks]
    link_cmd = [*CC, *TARGET.shared_flags, "-o", str(TARGET.game_lib)] + objs + [
        str(TARGET.sdk_lib), TARGET.cxx_lib, "-lm", *TARGET.game_link_extra]
    invoke(link_cmd, label="game library")
    if TARGET.game_alias:
        shutil.copy2(TARGET.game_lib, TARGET.game_alias)
    LOG.info("%s linked in %.1fs (%d MB).", TARGET.game_lib.name,
             time.time() - t0, TARGET.game_lib.stat().st_size // 1024 // 1024)


def step_runtime():
    TARGET.obj_host.mkdir(parents=True, exist_ok=True)
    ignore = {"game_shim.c", "wt_tables.c"}         # compiled into the game library (step_game_lib)
    if TARGET.windows:
        ignore |= WINDOWS_SKIP                       # Linux-only diagnostics never enter the PE
    sources = [p for p in RUNTIME.glob("*.c") if p.name not in ignore]
    for sub in RUNTIME_MODULES + ("nvn_vk", "cvk"):
        sources.extend(p for p in sorted((RUNTIME / sub).glob("*.c")) if p.name not in ignore)
    sources.append(GENRT / "sdkdata.c")             # derived from the player's sdk.elf: lives only in gen/ (cleanroom)
    # QA: the runtime selftests (nnsdk2.c calls run_all_sdk_selftests under WT_SDK_SELFTEST). They live in tests/
    # by rule (no *_selftest code in src/runtime) and link against the runtime units, so they are built here.
    tests_dir = ROOT / "tests"
    if tests_dir.exists():
        sources.extend(sorted(tests_dir.glob("*.c")))

    if TARGET.windows:
        # Fase 8.4: backends Win32 so no alvo PE. No Linux a lista de fontes
        # permanece identica a de antes (os corpos POSIX seguem inline no .h).
        sources.extend(sorted((SRC / "platform").glob("*_win.c")))
        # Contrapartes dos arquivos de WINDOWS_SKIP: mesmo contrato, corpo PE.
        sources.extend(RUNTIME / extra for extra in WINDOWS_EXTRA)

    tasks = []
    seen = set()
    for s in sources:
        if s.name in seen:
            continue
        seen.add(s.name)
        o = TARGET.obj_host / f"{s.stem}.o"
        tasks.append((s, o))

    LOG.info("Compiling host runtime (%d units, %d jobs)...", len(tasks), JOBS)
    t0 = time.time()
    compiled = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=JOBS) as pool:
        futures = [pool.submit(compile_host_file, s, o) for s, o in tasks]
        for fut in concurrent.futures.as_completed(futures):
            if fut.result():
                compiled += 1
    LOG.info("Compiled %d host units in %.1fs.", compiled, time.time() - t0)

    LOG.info("Linking %s...", TARGET.exe.name)
    t0 = time.time()
    objs = [str(o) for _, o in tasks]
    link_cmd = [*CC, "-o", str(TARGET.exe)] + objs + list(TARGET.host_libs)
    invoke(link_cmd, label="host runtime")
    LOG.info("%s linked in %.1fs.", TARGET.exe.name, time.time() - t0)

    LOG.info("Linking %s (shim SPIR-V)...", TARGET.glslang_lib.name)
    glsl_cmd = [*CC, *TARGET.shared_flags, *TARGET.glslang_flags,
                str(RUNTIME / "nvn" / "vk_glslang_shim.c"),
                *TARGET.glslang_libs, "-o", str(TARGET.glslang_lib)]
    invoke(glsl_cmd, label="wt_glslang")
    if TARGET.glslang_alias:
        shutil.copy2(TARGET.glslang_lib, TARGET.glslang_alias)


def step_runtime_dlls():
    """Copia para a pasta do .exe todas as DLLs que ele carrega (Fase 8.1).

    No Windows o loader procura primeiro ao lado do .exe. pe_deps le a tabela de
    importacao do .exe, do game.dll e do wt_glslang.dll e resolve o fecho
    transitivo dentro de <toolchain>/bin (SDL3, FFmpeg e as dezenas de DLLs que
    ele puxa, glslang, libc++, winpthread...). libopus nao e importada (vem por
    LoadLibrary em nncodec_opus.c), entao entra como raiz extra. vulkan-1.dll fica de
    fora de proposito: o loader do driver de video (System32) e o correto.
    Sala limpa: nada e versionado, so copiado do sysroot local para build-win/.
    """
    toolchain = mingw_env.find()
    if not toolchain.found:
        LOG.warning("Toolchain Windows nao encontrada: DLLs de runtime nao copiadas.")
        return
    out_dir = TARGET.exe.parent
    roots = [p for p in (TARGET.exe, TARGET.game_lib, TARGET.glslang_lib) if p.exists()]
    for name in mingw_env.RUNTIME_OPTIONAL_DLLS:
        if (toolchain.bin_dir / name).exists():
            roots.append(toolchain.bin_dir / name)
            shutil.copy2(toolchain.bin_dir / name, out_dir / name)
            LOG.info("Runtime DLL (LoadLibrary): %s", name)
    dlls = pe_deps.resolve(roots, [toolchain.bin_dir])
    for dll in dlls:
        shutil.copy2(dll, out_dir / dll.name)
    LOG.info("Runtime DLLs: %d copiadas de %s para %s", len(dlls), toolchain.bin_dir, out_dir)
    missing = [name for root in roots for name in pe_deps.pe_imports(root)
               if name.lower().startswith(("sdl3", "avcodec", "glslang", "libc++"))
               and not (out_dir / name).exists()]
    if missing:
        LOG.warning("DLLs esperadas nao encontradas em %s: %s", toolchain.bin_dir,
                    ", ".join(sorted(set(missing))))


def main():
    setup_logging()
    if CHECK_TOOLCHAIN:
        return mingw_env.report()
    LOG.info("=== CerezaPC Native Build (alvo=%s, %d cores) ===", TARGET.name, JOBS)
    for note in TARGET.notes:
        LOG.warning(note)
    if SHOW_CONFIG:
        show_config()
        return
    BUILD.mkdir(parents=True, exist_ok=True)
    TARGET.exe.parent.mkdir(parents=True, exist_ok=True)     # build/ (ELF) ou build-win/ (PE)
    if not "--runtime-only" in sys.argv:
        step_lift()
        step_game_lib()
    if not "--game-only" in sys.argv:
        step_runtime()
        if TARGET.windows:
            step_runtime_dlls()
    LOG.info("Build completed successfully!")


if __name__ == "__main__":
    main()
