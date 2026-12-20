#!/usr/bin/env python3
"""tools/build/package_release_kit.py — zip LIMPO para anexar a uma Release.

    python tools/build/package_release_kit.py --name CerezaPC-kit-v0.9.0

O conteudo vem exclusivamente de `git ls-files`: codigo, launcher, ferramentas,
configs de exemplo e documentacao versionados. Nenhum binario do jogo, dump,
chave ou asset proprietario entra no pacote (CLEANROOM.md / BYOG). O jogador
compila game.so / game.dll e cereza-game na propria maquina, com o proprio dump.
"""
from __future__ import annotations

import argparse
import datetime
import hashlib
import logging
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LOG = logging.getLogger("package_release_kit")

# Sala limpa (CLEANROOM.md): nem um arquivo derivado do jogo pode ser versionado.
FORBIDDEN_SUFFIXES = (".elf", ".nso", ".nsp", ".xci", ".nca", ".npdm", ".keys",
                      ".key", ".pkz", ".sav", ".save", ".romfs", ".dll", ".exe")

LEIA_ME = """CerezaPC — kit de build {tag}

Este kit contem SOMENTE codigo-fonte, launcher, ferramentas e documentacao versionados.
Nenhum binario do jogo, dump, chave ou asset proprietario vem junto (BYOG / CLEANROOM.md).
O game.so / game.dll e o cereza-game SÃO gerados na SUA maquina a partir do SEU dump.

=== Linux (ELF) ===
1. Instale Python 3.10+, clang, SDL3, Vulkan 1.3 (loader + headers), FFmpeg e glslang.
2. Coloque main.elf e sdk.elf do SEU dump em targets/exefs/ e o romfs em targets/romfs/.
   O launcher converte os NSOs do dump para você (aba Jogar).
3. python3 tools/build/build_game.py
4. ./launcher.sh   (ou: ./build/cereza-game targets/exefs/main.elf)

=== Windows (PE, via LLVM-MinGW / MSYS2 clang64) ===
1. Instale Python 3.10+ e a toolchain: veja docs/windows-toolchain.md.
2. Converta os NSOs do SEU dump com Launcher.bat ou tools/extract/nso2elf.py.
3. build_windows.bat   (compila e gera dist/CerezaPC-windows-<data>.zip)
4. launcher.bat

O codigo C gerado (build/gen/, src/runtime/gen/) fica apenas no seu computador.
Nunca publique esse codigo, o dump, os ELFs ou as chaves do seu console.

Saves: userdata/   Configuracoes: config/   Suporte: README.md e docs/
Build: {stamp}
"""


def tracked_files() -> list[str]:
    """Arquivos versionados no commit atual — por definicao, livres de dump."""
    try:
        out = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-z"],
                             capture_output=True, text=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError) as exc:
        raise SystemExit(f"[ERRO] git ls-files falhou ({exc}): o kit so sai do repositorio git")
    files = sorted(p for p in out.split("\0") if p)
    if not files:
        raise SystemExit("[ERRO] nenhum arquivo versionado encontrado")
    bad = [p for p in files if Path(p).name.lower().endswith(FORBIDDEN_SUFFIXES)]
    if bad:
        for path in bad:
            LOG.error("arquivo proibido versionado: %s", path)
        raise SystemExit(f"[ERRO] sala limpa violada ({len(bad)} arquivo(s)); o kit nao foi gerado")
    unsafe = [p for p in files if Path(p).is_absolute() or ".." in Path(p).parts]
    if unsafe:
        raise SystemExit(f"[ERRO] caminhos inseguros no git: {unsafe}")
    LOG.info("Sala limpa OK: %d arquivos versionados, nenhum derivado de dump", len(files))
    return files


def write_zip(files: list[str], out_dir: Path, name: str, tag: str, stamp: str) -> Path:
    out_dir.mkdir(parents=True, exist_ok=True)
    zip_path = out_dir / f"{name}.zip"
    tmp_path = zip_path.with_suffix(".zip.tmp")
    with zipfile.ZipFile(tmp_path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for rel in files:
            zf.write(ROOT / rel, f"{name}/{rel}")
        zf.writestr(f"{name}/LEIA-ME.txt", LEIA_ME.format(tag=tag, stamp=stamp))
    tmp_path.replace(zip_path)            # nunca deixa um zip pela metade em dist/
    digest = hashlib.sha256(zip_path.read_bytes()).hexdigest()
    (out_dir / f"{name}.zip.sha256").write_text(f"{digest}  {zip_path.name}\n", encoding="utf-8")
    LOG.info("Kit: %s (%.2f MB) sha256=%s", zip_path, zip_path.stat().st_size / 1e6, digest[:16])
    return zip_path


def main() -> int:
    logging.basicConfig(level=logging.INFO, format="[%(levelname)s] %(message)s")
    parser = argparse.ArgumentParser(description="Zip limpo do repositorio para Release")
    parser.add_argument("--name", required=True, help="nome do kit, ex.: CerezaPC-kit-v0.9.0")
    parser.add_argument("--tag", default="", help="tag exibida no LEIA-ME")
    parser.add_argument("--out-dir", type=Path, default=ROOT / "dist")
    parser.add_argument("--check", action="store_true", help="so valida a sala limpa; nao gera zip")
    args = parser.parse_args()
    files = tracked_files()
    if args.check:
        return 0
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M")
    write_zip(files, args.out_dir, args.name, args.tag or args.name, stamp)
    return 0


if __name__ == "__main__":
    sys.exit(main())
