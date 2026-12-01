#!/usr/bin/env python3
"""NSO -> ELF conversion tool (Cleanroom, LZ4 decompression, no keys required)."""
import sys
import struct
import hashlib
from pathlib import Path

try:
    import lz4.block
except ImportError:
    print("Error: lz4 module not found. Run with .venv python.", file=sys.stderr)
    sys.exit(1)


def u32_at(data, off):
    return struct.unpack_from("<I", data, off)[0]


def i32_at(data, off):
    return struct.unpack_from("<i", data, off)[0]


def u64_at(data, off):
    return struct.unpack_from("<Q", data, off)[0]


def i64_at(data, off):
    return struct.unpack_from("<q", data, off)[0]


def nso2elf(raw_data: bytes) -> bytes:
    if len(raw_data) < 0x100 or raw_data[:4] != b"NSO0":
        raise ValueError("Not an NSO file (invalid magic)")

    flags = u32_at(raw_data, 12)
    segments = []

    for i in range(3):
        ho = 0x10 + i * 0x10
        cso = 0x60 + i * 4
        foff = u32_at(raw_data, ho)
        moff = u32_at(raw_data, ho + 4)
        size = u32_at(raw_data, ho + 8)
        csz = u32_at(raw_data, cso)

        seg_bytes = raw_data[foff : foff + csz]
        if flags & (1 << i):
            seg_bytes = lz4.block.decompress(seg_bytes, uncompressed_size=size)

        if len(seg_bytes) != size:
            raise ValueError(f"Segment {i} size mismatch: got {len(seg_bytes)}, expected {size}")

        expected_hash = raw_data[0xA0 + i * 0x20 : 0xC0 + i * 0x20]
        actual_hash = hashlib.sha256(seg_bytes).digest()
        if actual_hash != expected_hash:
            raise ValueError(f"Segment {i} SHA-256 hash mismatch!")

        segments.append((moff, seg_bytes))

    bss = u32_at(raw_data, 0x3C)
    tv, text = segments[0]
    rv, ro = segments[1]
    dv, data = segments[2]

    mem_len = dv + len(data)
    mem = bytearray(mem_len)
    for v, r in segments:
        mem[v : v + len(r)] = r

    # MOD0 -> Dynamic header
    m = u32_at(text, 4)
    if mem[m : m + 4] != b"MOD0":
        raise ValueError("Missing MOD0 header in text segment")

    dyn_off = i32_at(mem, m + 4)
    bss_s = i32_at(mem, m + 8)
    bss_e = i32_at(mem, m + 12)
    dynv = m + dyn_off

    tags = {}
    n = 0
    while True:
        t = i64_at(mem, dynv + n * 16)
        v = u64_at(mem, dynv + n * 16 + 8)
        n += 1
        if t == 0:
            break
        if t not in tags:
            tags[t] = v

    dynsz = n * 16
    symtab = tags[6]
    strtab = tags[5]
    strsz = tags[10]

    if 4 in tags:
        nsym = u32_at(mem, tags[4] + 4)
    else:
        nsym = (strtab - symtab) // 24

    OFF = 0x1000
    names = bytearray(b"\x00")
    secs = [bytearray(64)]

    def sec(name: str, typ: int, fl: int, addr: int, off: int, size: int, link: int, info: int, align: int, ent: int):
        ni = len(names)
        names.extend(name.encode("utf-8") + b"\x00")
        s = bytearray()
        s.extend(struct.pack("<IIQQQQIIQQ", ni, typ, fl, addr, off, size, link, info, align, ent))
        secs.append(s)

    def o(v: int) -> int:
        return OFF + v

    sec(".text", 1, 6, tv, o(tv), len(text), 0, 0, 16, 0)
    sec(".rodata", 1, 2, rv, o(rv), symtab - rv, 0, 0, 16, 0)
    sec(".dynsym", 11, 2, symtab, o(symtab), nsym * 24, 4, 1, 8, 24)
    sec(".dynstr", 3, 2, strtab, o(strtab), strsz, 0, 0, 1, 0)
    r1 = strtab + strsz
    sec(".rodata.1", 1, 2, r1, o(r1), (rv + len(ro)) - r1, 0, 0, 1, 0)
    sec(".data", 1, 3, dv, o(dv), dynv - dv, 0, 0, 16, 0)
    sec(".dynamic", 6, 3, dynv, o(dynv), dynsz, 4, 0, 8, 16)
    d1 = dynv + dynsz
    sec(".data.1", 1, 3, d1, o(d1), (dv + len(data)) - d1, 0, 0, 1, 0)
    sec(".bss", 8, 3, bss_s, o(dv + len(data)), bss_e - bss_s, 0, 0, 16, 0)

    shstr_i = len(secs)
    shstr_off = OFF + len(mem)
    sec(".shstrtab", 3, 0, 0, shstr_off, 0, 0, 0, 1, 0)
    # Update .shstrtab size in its header
    struct.pack_into("<Q", secs[-1], 32, len(names))

    shoff = (shstr_off + len(names) + 7) & ~7
    out = bytearray()
    out.extend(b"\x7fELF\x02\x01\x01" + bytes(9))
    out.extend(struct.pack("<HHIQQQIHHHHHH", 3, 183, 1, 0, 0x40, shoff, 0, 0x40, 0x38, 4, 0x40, len(secs), shstr_i))

    def phdr(t: int, fl: int, v: int, fsz: int, msz: int, al: int):
        out.extend(struct.pack("<IIQQQQQQ", t, fl, OFF + v, v, v, fsz, msz, al))

    phdr(1, 5, tv, len(text), len(text), 0x1000)
    phdr(1, 4, rv, len(ro), len(ro), 0x1000)
    msz = max(len(data), bss_e - dv, len(data) + bss)
    phdr(1, 6, dv, len(data), msz, 0x1000)
    phdr(2, 6, dynv, dynsz, dynsz, 8)

    out.extend(bytes(OFF - len(out)))
    out.extend(mem)
    out.extend(names)
    out.extend(bytes(shoff - len(out)))
    for s in secs:
        out.extend(s)

    return bytes(out)


def main():
    if len(sys.argv) < 3:
        print("Usage: nso2elf.py <input.nso> <output.elf>", file=sys.stderr)
        sys.exit(1)

    inp = Path(sys.argv[1])
    out = Path(sys.argv[2])
    out.parent.mkdir(parents=True, exist_ok=True)

    print(f"Converting {inp} -> {out}...")
    elf_bytes = nso2elf(inp.read_bytes())
    out.write_bytes(elf_bytes)
    print(f"✅ Success! Wrote {len(elf_bytes)} bytes ELF.")


if __name__ == "__main__":
    main()
