#!/usr/bin/env python3
"""Build system for CerezaPC: Static Recompilation & Native Runtime (Linux First).

Usage:
    python tools/build/build_game.py [--lift] [--game-only] [--runtime-only] [--jobs N]
"""
import concurrent.futures
import hashlib
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SRC = ROOT / "src"
RUNTIME = SRC / "runtime"
GENRT = RUNTIME / "gen"
BUILD = ROOT / "build"
GEN = BUILD / "gen"
OBJ_GAME = BUILD / "obj"
OBJ_HOST = BUILD / "obj_host"
TARGETS = ROOT / "targets" / "exefs"

CLANG = os.environ.get("CLANG", "clang")
JOBS = int(os.environ.get("JOBS", os.cpu_count() or 4))
OPTNONE_LIMIT = 4000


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

RUNTIME_MODULES = ("core", "plat", "audio", "fs", "hid", "movie", "cxx", "nn", "tex", "nvn", "ui")

INC_DIRS = [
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

GAME_FLAGS = [
    "-O2", "-ffp-contract=off", "-w", "-fno-strict-aliasing", "-mcx16", "-fPIC",
    "-D_GNU_SOURCE", "-D__declspec(x)=", "-D__stdcall=", "-D__cdecl=",
    "-Dinline=inline __attribute__((always_inline))",
] + INC_DIRS

HOST_FLAGS = [
    "-O2", "-g", "-w", "-fno-strict-aliasing", "-mcx16", "-fPIC",
    "-D_GNU_SOURCE", "-D__declspec(x)=", "-D__stdcall=", "-D__cdecl=",
    "-Dfn_table=(*game_fn_table_p)", "-Dfn_table_count=(*game_fn_table_count_p)",
    "-Ddyn_syms=(*game_dyn_syms_p)", "-Ddyn_sym_count=(*game_dyn_sym_count_p)",
] + INC_DIRS

# cvk's shader cache (cvk_shader.c) is valid for one translator: its sources' hash is part of every cache key
CVK_MX_SOURCES = sorted((RUNTIME / "nvn").glob("mx_*.*")) + [RUNTIME / "nvn" / "vk_glslang_shim.c"]
CVK_MX_STAMP = hashlib.sha1(b"".join(f.read_bytes() for f in CVK_MX_SOURCES)).hexdigest()[:16]
HOST_FLAGS.append(f"-DCVK_MX_STAMP=0x{CVK_MX_STAMP}ull")

HOST_LIBS = [
    "-L", str(BUILD), "-lgame", f"-Wl,-rpath,$ORIGIN",
    "-lSDL3", "-lvulkan",
    "-lavformat", "-lavcodec", "-lswscale", "-lswresample", "-lavutil",
    "-lglslang", "-lglslang-default-resource-limits",
    "-ldl", "-lpthread", "-lm",
    "-Wl,-z,stack-size=67108864",
]

DEF_RE = re.compile(r'^(?:static )?void (\w+)\((Ctx \*c(?:, uint64_t rp)?)\) \{$')


def run_cmd(cmd):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if p.returncode != 0:
        print(f"FAILED: {' '.join(str(c) for c in cmd)}")
        print(p.stdout)
        raise RuntimeError(f"Command failed with exit code {p.returncode}")
    return p.stdout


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

    cmd = [CLANG, "-c", str(src_path), "-o", str(obj_path)] + GAME_FLAGS + extra
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if p.returncode != 0:
        print(f"\nCompile error in {src_path.name}:")
        print(p.stdout)
        raise RuntimeError(f"Failed to compile {src_path.name}")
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
    if obj_path.exists() and obj_path.stat().st_mtime >= newest_mtime:
        return False
    cmd = [CLANG, "-c", str(src_path), "-o", str(obj_path)] + HOST_FLAGS
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if p.returncode != 0:
        print(f"\nCompile error in {src_path.name}:")
        print(p.stdout)
        raise RuntimeError(f"Failed to compile {src_path.name}")
    return True


def step_lift():
    if (GEN / "table.c").exists() and not "--lift" in sys.argv:
        print("Lifted code up-to-date in build/gen (use --lift to force).")
        return
    print(f"Lifting main.elf with {JOBS} jobs...")
    t0 = time.time()
    GEN.mkdir(parents=True, exist_ok=True)
    lifter_py = ROOT / "tools" / "lifter" / "recomp.py"
    cmd = [sys.executable, str(lifter_py), "full", str(GEN), str(JOBS)]
    run_cmd(cmd)
    print(f"Lift completed in {time.time() - t0:.1f}s.")


def ensure_video_sync_patch():
    c_001e = GEN / "c_001e.c"
    if not c_001e.exists():
        return
    content = c_001e.read_text(encoding="utf-8", errors="ignore")
    changed = False
    # The wait below calls usleep(); the lifted file only includes runtime.h / funcs.h, neither of which
    # pulls in <unistd.h> (glibc marks the implicit declaration an error since C99, clang 15+).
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


def step_game_lib():
    ensure_video_sync_patch()
    run_cmd(["bash", str(ROOT / "tools" / "build" / "build_sdk.sh")])     # the hooks call the mini-SDK (SDK/cereza_sdk_c.h)
    OBJ_GAME.mkdir(parents=True, exist_ok=True)
    sources = sorted(GEN.glob("c_*.c"))
    sources.append(GEN / "table.c")
    sources.append(GEN / "imports.c")
    sources.append(GENRT / "sdklift_gen.c")
    sources.extend(sorted((SRC / "hooks").glob("hooks_*.c")))
    sources.append(RUNTIME / "core" / "game_shim.c")
    sources.append(RUNTIME / "core" / "wt_tables.c")

    tasks = []
    for s in sources:
        o = OBJ_GAME / f"{s.stem}.o"
        tasks.append((s, o))

    print(f"Compiling game library ({len(tasks)} units, {JOBS} jobs)...")
    t0 = time.time()
    compiled = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=JOBS) as pool:
        futures = [pool.submit(compile_game_file, s, o) for s, o in tasks]
        for fut in concurrent.futures.as_completed(futures):
            if fut.result():
                compiled += 1

    print(f"Compiled {compiled} game units in {time.time() - t0:.1f}s.")

    game_so = BUILD / "libgame.so"
    print("Linking libgame.so...")
    t0 = time.time()
    objs = [str(o) for _, o in tasks]
    link_cmd = [CLANG, "-shared", "-fPIC", "-o", str(game_so)] + objs + [str(BUILD / "libcereza_sdk.a"), "-lstdc++", "-lm"]
    run_cmd(link_cmd)
    shutil.copy2(game_so, BUILD / "game.so")
    print(f"libgame.so linked in {time.time() - t0:.1f}s ({game_so.stat().st_size // 1024 // 1024} MB).")


def step_runtime():
    OBJ_HOST.mkdir(parents=True, exist_ok=True)
    ignore = {"game_shim.c", "wt_tables.c"}         # compiled into the game library (step_game_lib)
    sources = [p for p in RUNTIME.glob("*.c") if p.name not in ignore]
    for sub in RUNTIME_MODULES + ("nvn_vk", "cvk"):
        sources.extend(p for p in sorted((RUNTIME / sub).glob("*.c")) if p.name not in ignore)
    # QA: the runtime selftests (nnsdk2.c calls run_all_sdk_selftests under WT_SDK_SELFTEST). They live in tests/
    # by rule (no *_selftest code in src/runtime) and link against the runtime units, so they are built here.
    tests_dir = ROOT / "tests"
    if tests_dir.exists():
        sources.extend(sorted(tests_dir.glob("*.c")))

    tasks = []
    seen = set()
    for s in sources:
        if s.name in seen:
            continue
        seen.add(s.name)
        o = OBJ_HOST / f"{s.stem}.o"
        tasks.append((s, o))

    print(f"Compiling host runtime ({len(tasks)} units, {JOBS} jobs)...")
    t0 = time.time()
    compiled = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=JOBS) as pool:
        futures = [pool.submit(compile_host_file, s, o) for s, o in tasks]
        for fut in concurrent.futures.as_completed(futures):
            if fut.result():
                compiled += 1
    print(f"Compiled {compiled} host units in {time.time() - t0:.1f}s.")

    exe = BUILD / "cereza-game"
    print("Linking cereza-game...")
    t0 = time.time()
    objs = [str(o) for _, o in tasks]
    link_cmd = [CLANG, "-o", str(exe)] + objs + HOST_LIBS
    run_cmd(link_cmd)
    print(f"cereza-game linked in {time.time() - t0:.1f}s.")

    # Build libwt_glslang.so shim for SPIR-V translation
    glslang_so = BUILD / "libwt_glslang.so"
    glsl_cmd = [
        CLANG, "-shared", "-fPIC", "-O2",
        "-I", str(RUNTIME / "posix"), "-I", str(RUNTIME),
        "-D_GNU_SOURCE", "-D__declspec(x)=",
        str(RUNTIME / "nvn" / "vk_glslang_shim.c"),
        "-lglslang", "-lglslang-default-resource-limits",
        "-o", str(glslang_so)
    ]
    run_cmd(glsl_cmd)
    shutil.copy2(glslang_so, BUILD / "wt_glslang.dll")


def main():
    print(f"=== CerezaPC Native Build (Linux First, {JOBS} cores) ===")
    BUILD.mkdir(parents=True, exist_ok=True)
    if not "--runtime-only" in sys.argv:
        step_lift()
        step_game_lib()
    if not "--game-only" in sys.argv:
        step_runtime()
    print("Build completed successfully!")


if __name__ == "__main__":
    main()
