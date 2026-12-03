#!/usr/bin/env python3
"""tools/build/package_windows.py — build Windows + zip pronto para rodar em dist/.

    python tools/build/package_windows.py                 compila (--windows) e empacota
    python tools/build/package_windows.py --skip-build    so empacota o build-win/ atual
    python tools/build/package_windows.py --selftest      valida o empacotador sem toolchain

Layout do zip (extraido em qualquer pasta):

    CerezaPC-windows-<data>/
        Jogar.bat                 passa caminhos absolutos (%~dp0) ao jogo
        LEIA-ME.txt
        bin/                      cereza-game.exe, game.dll, wt_glslang.dll e as DLLs
        config/                   *.ini.example (o jogo cria os .ini na 1a execucao)
        targets/exefs/  romfs/    vazios: o jogador coloca o PROPRIO dump (BYOG)

`bin/` e `config/` sao irmaos de proposito: o runtime acha graphics.ini,
controllers.ini e mods.ini em <pasta do exe>/../config.

Antes de zipar, cada binario e conferido: precisa ser PE (MZ), e toda DLL que ele
importa precisa estar no pacote ou ser do Windows. Sala limpa: nenhum arquivo de
dump/chave entra no zip; o script se recusa a empacota-los.
"""
from __future__ import annotations

import argparse
import datetime
import hashlib
import logging
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pe_deps  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
LOG = logging.getLogger("package_windows")

REQUIRED = ("cereza-game.exe", "game.dll", "wt_glslang.dll")
OPTIONAL = ("libopus-0.dll",)     # LoadLibrary em nncodec_opus.c: sem ela o jogo roda mudo

# DLLs que o Windows ja traz (ou o driver de video, no caso do vulkan-1).
SYSTEM_DLLS = frozenset(name.lower() for name in (
    "kernel32.dll", "user32.dll", "gdi32.dll", "advapi32.dll", "shell32.dll", "ole32.dll",
    "oleaut32.dll", "ws2_32.dll", "winmm.dll", "opengl32.dll", "shlwapi.dll", "dbghelp.dll",
    "psapi.dll", "imm32.dll", "version.dll", "setupapi.dll", "cfgmgr32.dll", "hid.dll",
    "dinput8.dll", "xinput1_4.dll", "dwmapi.dll", "uxtheme.dll", "bcrypt.dll", "crypt32.dll",
    "secur32.dll", "ncrypt.dll", "mfplat.dll", "mfreadwrite.dll", "mf.dll", "propsys.dll",
    "d3d11.dll", "d3d12.dll", "dxgi.dll", "gdiplus.dll", "comdlg32.dll", "comctl32.dll",
    "iphlpapi.dll", "userenv.dll", "msvcrt.dll", "ucrtbase.dll", "ntdll.dll", "vulkan-1.dll",
    # importadas pelas dependencias do FFmpeg do MSYS2 (cairo, curl, gio, harfbuzz, pango, rsvg, srt): todas do Windows 10
    "msimg32.dll", "wldap32.dll", "dnsapi.dll", "usp10.dll", "rpcrt4.dll", "dwrite.dll", "bcryptprimitives.dll", "wsock32.dll",
))
SYSTEM_PREFIXES = ("api-ms-win-", "ext-ms-")

# Sala limpa (CLEANROOM.md): nada do jogo ou de chaves pode entrar no pacote.
FORBIDDEN_SUFFIXES = (".elf", ".nso", ".nsp", ".xci", ".nca", ".keys", ".pkz", ".romfs", ".sav")

BAT = r"""@echo off
rem CerezaPC — inicia o jogo com caminhos absolutos (funciona de qualquer pasta).
setlocal
set "ROOT=%~dp0"
if not exist "%ROOT%targets\exefs\main.elf" (
    echo [ERRO] Coloque o main.elf e o sdk.elf do SEU dump em targets\exefs\  ^(veja LEIA-ME.txt^)
    pause
    exit /b 1
)
set "WT_ROMFS=%ROOT%targets\romfs"
set "WT_USERDATA=%ROOT%userdata"
cd /d "%ROOT%bin"
cereza-game.exe "%ROOT%targets\exefs\main.elf" %*
if errorlevel 1 pause
"""

LAUNCHER_BAT = r"""@echo off
rem CerezaPC — o launcher (Python 3.10+ e PyQt6): converte os NSOs do seu dump, ajusta as opcoes e inicia o jogo.
setlocal
set "ROOT=%~dp0"
cd /d "%ROOT%"
where python >nul 2>nul
if errorlevel 1 (
    echo [ERRO] Python 3.10+ nao encontrado no PATH. Instale pelo python.org ^(marque "Add python.exe to PATH"^)
    echo        ou use Jogar.bat, que inicia o jogo sem o launcher.
    pause
    exit /b 1
)
if not exist "%ROOT%.venv\Scripts\python.exe" (
    echo [INFO] Primeira execucao: criando o ambiente do launcher ^(.venv^)...
    python -m venv "%ROOT%.venv" || (pause & exit /b 1)
)
"%ROOT%.venv\Scripts\python.exe" -c "import PyQt6, lz4" >nul 2>nul
if errorlevel 1 (
    echo [INFO] Instalando PyQt6 e lz4 ^(uma vez, ~70 MB^)...
    "%ROOT%.venv\Scripts\python.exe" -m pip install -q -r launcher\requirements.txt || (pause & exit /b 1)
)
set "WT_USERDATA=%ROOT%userdata"
"%ROOT%.venv\Scripts\python.exe" launcher\main.py %*
if errorlevel 1 pause
"""

# O launcher vai como codigo: so os arquivos VERSIONADOS (sala limpa: launcher/resources/, a capa local, fica de fora)
# e o conversor NSO -> ELF que ele chama.
LAUNCHER_PATHS = ("launcher", "tools/extract/nso2elf.py")

README = """CerezaPC — port nativo para Windows (build {stamp})

Este pacote contem SOMENTE o port. Nenhum arquivo do jogo vem junto.

Com o launcher (precisa do Python 3.10+ no PATH; na 1a vez ele instala o PyQt6):
1. Execute Launcher.bat. Na aba Jogar, aponte a pasta do SEU dump: ele converte os NSOs em
   targets\\exefs\\main.elf e sdk.elf. Copie a pasta romfs do dump para targets\\romfs\\.
2. Ajuste graficos e controles nas abas e clique em Jogar.

Sem o launcher: coloque main.elf e sdk.elf em targets\\exefs\\ e o romfs em targets\\romfs\\,
e execute Jogar.bat.

Saves ficam em userdata\\, configuracoes em config\\ (criadas na 1a execucao).
Requisitos: Windows 10/11 x64 e driver de video com Vulkan 1.3.
"""


def is_system_dll(name: str) -> bool:
    key = name.lower()
    return key in SYSTEM_DLLS or key.startswith(SYSTEM_PREFIXES)


def collect(build_dir: Path) -> list[Path]:
    """Binarios do pacote: os obrigatorios + toda DLL ao lado do .exe."""
    missing = [name for name in REQUIRED if not (build_dir / name).is_file()]
    if missing:
        raise SystemExit(f"[ERRO] faltam em {build_dir}: {', '.join(missing)} "
                         "(rode sem --skip-build ou confira o build --windows)")
    files = {build_dir / name for name in REQUIRED}
    files.update(p for p in build_dir.glob("*.dll") if p.is_file())
    for name in OPTIONAL:
        if not (build_dir / name).is_file():
            LOG.warning("%s ausente: o jogo vai rodar sem audio Opus", name)
    return sorted(files, key=lambda p: p.name.lower())


def validate(files: list[Path]) -> None:
    """Todo binario e PE e toda DLL importada esta no pacote ou e do Windows."""
    names = {p.name.lower() for p in files}
    problems = []
    for path in files:
        if path.name.lower().endswith(FORBIDDEN_SUFFIXES):
            problems.append(f"{path.name}: arquivo proibido pela sala limpa")
            continue
        if path.read_bytes()[:2] != b"MZ":
            problems.append(f"{path.name}: nao e PE (build Linux sobrescreveu? confira com `file`)")
            continue
        for dep in pe_deps.pe_imports(path):
            if dep.lower() not in names and not is_system_dll(dep):
                problems.append(f"{path.name} importa {dep}, que nao esta no pacote")
    if problems:
        for problem in problems:
            LOG.error(problem)
        raise SystemExit(f"[ERRO] pacote invalido ({len(problems)} problema(s)); nada foi gerado.")
    LOG.info("Validacao OK: %d binarios PE, todas as dependencias presentes", len(files))


def launcher_files() -> list[str]:
    """Arquivos do launcher que vao no pacote: os versionados no git (nunca um arquivo local fora dele)."""
    try:
        out = subprocess.run(["git", "-C", str(ROOT), "ls-files", *LAUNCHER_PATHS], capture_output=True,
                             text=True, check=True).stdout.split()
    except (OSError, subprocess.CalledProcessError) as exc:
        raise SystemExit(f"[ERRO] git ls-files falhou ({exc}): o launcher so entra no pacote a partir do repositorio git")
    bad = [f for f in out if f.lower().endswith(FORBIDDEN_SUFFIXES)]
    if bad or not out:
        raise SystemExit(f"[ERRO] arquivos do launcher recusados: {bad or 'nenhum arquivo versionado'}")
    return out


def write_zip(files: list[Path], out_dir: Path, name: str, stamp: str) -> Path:
    out_dir.mkdir(parents=True, exist_ok=True)
    zip_path = out_dir / f"{name}.zip"
    tmp_path = zip_path.with_suffix(".zip.tmp")
    with zipfile.ZipFile(tmp_path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for path in files:
            zf.write(path, f"{name}/bin/{path.name}")
        for example in sorted((ROOT / "config").glob("*.ini.example")):
            zf.write(example, f"{name}/config/{example.name}")
        zf.writestr(f"{name}/Jogar.bat", BAT.replace("\n", "\r\n"))
        zf.writestr(f"{name}/Launcher.bat", LAUNCHER_BAT.replace("\n", "\r\n"))
        for rel in launcher_files():
            zf.write(ROOT / rel, f"{name}/{rel}")
        zf.writestr(f"{name}/LEIA-ME.txt", README.format(stamp=stamp).replace("\n", "\r\n"))
        for folder in ("targets/exefs/", "targets/romfs/", "userdata/"):
            zf.writestr(f"{name}/{folder}", "")
    tmp_path.replace(zip_path)            # nunca deixa um zip pela metade em dist/
    digest = hashlib.sha256(zip_path.read_bytes()).hexdigest()
    (out_dir / f"{name}.zip.sha256").write_text(f"{digest}  {zip_path.name}\n", encoding="utf-8")
    LOG.info("Pacote: %s (%.1f MB) sha256=%s", zip_path, zip_path.stat().st_size / 1e6, digest[:16])
    return zip_path


def package(build_dir: Path, out_dir: Path, name: str | None = None) -> Path:
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M")
    files = collect(build_dir)
    validate(files)
    return write_zip(files, out_dir, name or f"CerezaPC-windows-{stamp}", stamp)


def selftest() -> int:
    """PEs minimos: pacote completo passa; DLL faltando ou ELF falham sem gerar zip."""
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        good, out = tmp / "good", tmp / "dist"
        good.mkdir()
        pe_deps.write_minimal_pe(good / "cereza-game.exe", ["KERNEL32.dll", "game.dll", "SDL3.dll", "vulkan-1.dll"])
        pe_deps.write_minimal_pe(good / "game.dll", ["KERNEL32.dll", "libwinpthread-1.dll"])
        pe_deps.write_minimal_pe(good / "wt_glslang.dll", ["api-ms-win-crt-heap-l1-1-0.dll"])
        pe_deps.write_minimal_pe(good / "SDL3.dll", ["USER32.dll"])
        pe_deps.write_minimal_pe(good / "libwinpthread-1.dll", ["KERNEL32.dll"])
        pe_deps.write_minimal_pe(good / "libopus-0.dll", ["KERNEL32.dll"])
        zip_path = package(good, out, "teste")
        with zipfile.ZipFile(zip_path) as zf:
            listed = set(zf.namelist())
        for entry in ("teste/bin/cereza-game.exe", "teste/bin/SDL3.dll", "teste/Jogar.bat",
                      "teste/LEIA-ME.txt", "teste/targets/exefs/", "teste/userdata/", "teste/Launcher.bat",
                      "teste/launcher/main.py", "teste/launcher/core/runner.py", "teste/launcher/requirements.txt",
                      "teste/tools/extract/nso2elf.py"):
            assert entry in listed, entry
        assert not any(e.endswith((".elf", ".a")) for e in listed)
        assert not any("__pycache__" in e or e.startswith("teste/launcher/resources/") for e in listed)
        assert (out / "teste.zip.sha256").is_file()

        (good / "SDL3.dll").unlink()                       # dependencia faltando
        try:
            package(good, out, "faltando")
            raise AssertionError("pacote sem SDL3.dll deveria falhar")
        except SystemExit:
            pass
        pe_deps.write_minimal_pe(good / "SDL3.dll", ["USER32.dll"])
        (good / "wt_glslang.dll").write_bytes(b"\x7fELF" + b"\0" * 60)   # alias ELF do Linux
        try:
            package(good, out, "elf")
            raise AssertionError("wt_glslang.dll ELF deveria falhar")
        except SystemExit:
            pass
        assert not (out / "faltando.zip").exists() and not (out / "elf.zip").exists()
    print("package_windows selftest: OK (layout, launcher versionado, validacao de DLLs, ELF recusado, sha256)")
    return 0


def main() -> int:
    logging.basicConfig(level=logging.INFO, format="[%(levelname)s] %(message)s")
    parser = argparse.ArgumentParser(description="Build Windows + zip em dist/")
    parser.add_argument("--skip-build", action="store_true", help="nao recompila; so empacota")
    parser.add_argument("--build-dir", type=Path, default=ROOT / "build-win")
    parser.add_argument("--out-dir", type=Path, default=ROOT / "dist")
    parser.add_argument("--name", help="nome do pacote (padrao: CerezaPC-windows-<data>)")
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args()
    if args.selftest:
        logging.getLogger().setLevel(logging.CRITICAL)      # erros esperados nao poluem a saida
        return selftest()
    if not args.skip_build:
        LOG.info("Compilando o alvo Windows (build_game.py --windows)...")
        result = subprocess.run([sys.executable, str(ROOT / "tools" / "build" / "build_game.py"),
                                 "--windows"], cwd=ROOT)
        if result.returncode != 0:
            LOG.error("Build Windows falhou (codigo %d); nada foi empacotado.", result.returncode)
            return result.returncode
    package(args.build_dir, args.out_dir, args.name)
    return 0


if __name__ == "__main__":
    sys.exit(main())
