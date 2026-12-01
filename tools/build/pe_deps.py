#!/usr/bin/env python3
"""tools/build/pe_deps.py — dependencias de DLL de um executavel PE (Fase 8.1).

No Windows o loader procura as DLLs primeiro na pasta do .exe. As DLLs do MSYS2
clang64 tem dependencias em cascata (avcodec puxa dav1d, aom, zlib...), entao
uma lista fixa de nomes nao basta: este modulo le a tabela de importacao (normal
e delay-load) de cada PE e resolve recursivamente as DLLs que existem na pasta
`bin/` da toolchain. O que nao esta la e DLL do sistema (KERNEL32, api-ms-win-*).

Python puro, sem objdump: roda no Linux e no Windows. Sala limpa: so copia o que
ja esta instalado na maquina do usuario para a pasta de build (gitignorada).

    python3 tools/build/pe_deps.py <exe/dll>            lista os imports
    python3 tools/build/pe_deps.py --selftest
"""
from __future__ import annotations

import struct
import sys
from pathlib import Path

IMPORT_DIR = 1
DELAY_IMPORT_DIR = 13

# vulkan-1.dll vem do driver de video (System32). Usar a copia do sistema evita
# um loader antigo ao lado do .exe ignorar a ICD/camadas instaladas pelo driver.
NEVER_BUNDLE = frozenset({"vulkan-1.dll"})


def _rva_to_offset(sections, rva):
    for va, vsize, raw_size, raw_ptr in sections:
        if va <= rva < va + max(vsize, raw_size):
            return raw_ptr + (rva - va)
    return None


def _cstring(data, offset):
    end = data.find(b"\0", offset)
    return data[offset:end].decode("ascii", errors="replace") if end > offset else ""


def pe_imports(path) -> list[str]:
    """Nomes das DLLs importadas (normal + delay-load), na ordem do arquivo."""
    data = Path(path).read_bytes()
    if data[:2] != b"MZ":
        raise ValueError(f"{path}: nao e um executavel PE (sem 'MZ')")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise ValueError(f"{path}: assinatura PE ausente")
    nsections, opt_size = struct.unpack_from("<H12xH", data, pe + 6)
    opt = pe + 24
    magic = struct.unpack_from("<H", data, opt)[0]
    dirs = opt + (112 if magic == 0x20B else 96)      # PE32+ ou PE32
    sec_table = opt + opt_size
    sections = []
    for i in range(nsections):
        vsize, va, raw_size, raw_ptr = struct.unpack_from("<IIII", data, sec_table + i * 40 + 8)
        sections.append((va, vsize, raw_size, raw_ptr))

    names: list[str] = []
    for index, entry_size, name_field in ((IMPORT_DIR, 20, 12), (DELAY_IMPORT_DIR, 32, 4)):
        rva = struct.unpack_from("<I", data, dirs + index * 8)[0]
        offset = _rva_to_offset(sections, rva) if rva else None
        while offset is not None and offset + entry_size <= len(data):
            entry = data[offset:offset + entry_size]
            if not any(entry):
                break
            name_rva = struct.unpack_from("<I", entry, name_field)[0]
            name_off = _rva_to_offset(sections, name_rva)
            if name_off is not None:
                name = _cstring(data, name_off)
                if name and name not in names:
                    names.append(name)
            offset += entry_size
    return names


def resolve(roots, search_dirs, exclude=NEVER_BUNDLE) -> list[Path]:
    """DLLs (fecho transitivo) que as raizes importam e que existem em search_dirs.

    Comparacao sem diferenciar maiusculas, como o loader do Windows. Uma DLL que
    nao esta em nenhuma pasta de busca e tratada como DLL do sistema.
    """
    index: dict[str, Path] = {}
    for folder in search_dirs:
        folder = Path(folder)
        if folder.is_dir():
            for dll in folder.glob("*.dll"):
                index.setdefault(dll.name.lower(), dll)
    skip = {name.lower() for name in exclude}
    found: dict[str, Path] = {}
    pending = [Path(root) for root in roots]
    while pending:
        current = pending.pop()
        for name in pe_imports(current):
            key = name.lower()
            if key in skip or key in found or key not in index:
                continue
            found[key] = index[key]
            pending.append(index[key])
    return sorted(found.values(), key=lambda p: p.name.lower())


def write_minimal_pe(path, imports):
    """PE32+ minimo com so uma tabela de import (testes do build, sem toolchain)."""
    # Uma secao em RVA 0x1000 com: descritores de import + nomes.
    names_blob = b""
    name_rvas = []
    desc_size = 20 * (len(imports) + 1)
    for name in imports:
        name_rvas.append(0x1000 + desc_size + len(names_blob))
        names_blob += name.encode() + b"\0"
    descs = b"".join(struct.pack("<IIIII", 0, 0, 0, rva, 0) for rva in name_rvas) + b"\0" * 20
    section = descs + names_blob
    pe = 0x40
    opt_size = 112 + 16 * 8
    header = bytearray(0x200)
    header[0:2] = b"MZ"
    struct.pack_into("<I", header, 0x3C, pe)
    header[pe:pe + 4] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", header, pe + 4, 0x8664, 1, 0, 0, 0, opt_size, 0x22)
    struct.pack_into("<H", header, pe + 24, 0x20B)
    struct.pack_into("<II", header, pe + 24 + 112 + IMPORT_DIR * 8, 0x1000, len(descs))
    sec = pe + 24 + opt_size
    header[sec:sec + 8] = b".idata\0\0"
    struct.pack_into("<IIII", header, sec + 8, len(section), 0x1000, len(section), 0x200)
    Path(path).write_bytes(bytes(header) + section)


def selftest() -> int:
    """Gera PEs minimos em memoria e confere imports e o fecho transitivo."""
    import tempfile

    make_pe = write_minimal_pe
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        bin_dir = tmp / "bin"
        bin_dir.mkdir()
        make_pe(tmp / "app.exe", ["KERNEL32.dll", "game.dll", "SDL3.dll", "vulkan-1.dll"])
        make_pe(bin_dir / "SDL3.dll", ["KERNEL32.dll", "libwinpthread-1.dll"])
        make_pe(bin_dir / "libwinpthread-1.dll", ["KERNEL32.dll"])
        make_pe(bin_dir / "vulkan-1.dll", ["KERNEL32.dll"])
        make_pe(bin_dir / "unused.dll", ["KERNEL32.dll"])

        assert pe_imports(tmp / "app.exe") == ["KERNEL32.dll", "game.dll", "SDL3.dll", "vulkan-1.dll"]
        got = [p.name for p in resolve([tmp / "app.exe"], [bin_dir])]
        assert got == ["libwinpthread-1.dll", "SDL3.dll"], got   # transitiva; sem sistema/vulkan/sobra
    print("pe_deps selftest: OK (imports PE32+, fecho transitivo, DLLs do sistema e vulkan-1 fora)")
    return 0


def main() -> int:
    if len(sys.argv) > 1 and sys.argv[1] == "--selftest":
        return selftest()
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    for name in pe_imports(sys.argv[1]):
        print(name)
    return 0


if __name__ == "__main__":
    sys.exit(main())
