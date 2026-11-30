/* Guest image loading: fixed mappings, ELF read, relocations, page protection
 * and the ahead-of-time code prefetch. Split out of the old hostrt.c. */
#include <stdio.h>
#include <stdlib.h>
#include "plat.h"
#include "runtime.h"
#include "hostrt.h"
#include "hostrt_internal.h"
#include "image_layout.h"          /* [Recomps#1] FILE_IMAGE, IMAGE_SIZE, GUEST_RO_END, RELA(SZ), JMPREL, PLTRELSZ, MAIN_SYMTAB */

#define FILE_OFF 0x1000ULL

#ifndef _WIN32
#include <dlfcn.h>
#include <fcntl.h>
#endif

/* #136: the lifted code (game.dll / game.so, about 150 MB) is paged in from disk the first time each path runs. On a hard
 * disk a first cutscene stopped for seconds: the game's thread used no CPU and sat at the first instruction of one function
 * after another. A thread reads the whole library ahead at start in large I/O, then touches the lifted functions' pages
 * (that waits for the reads, so the log line measures the disk). WT_CODE_PREFETCH=0: off. */
static DWORD WINAPI code_prefetch(LPVOID arg) {
    (void)arg;
    const uint8_t *lo = (const uint8_t *)(uintptr_t)g_by_host[0].fn, *hi = (const uint8_t *)(uintptr_t)g_by_host[fn_table_count - 1].fn;
    ULONGLONG t0 = GetTickCount64();
#ifdef _WIN32
    HMODULE m = NULL;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)lo, &m)) {
        const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)((const char *)m + ((const IMAGE_DOS_HEADER *)m)->e_lfanew);
        WIN32_MEMORY_RANGE_ENTRY r = {m, nt->OptionalHeader.SizeOfImage};
        PrefetchVirtualMemory(GetCurrentProcess(), 1, &r, 0);
    }
#else
    Dl_info di;
    int fd = dladdr((const void *)lo, &di) && di.dli_fname ? open(di.dli_fname, O_RDONLY) : -1;
    off_t n = fd >= 0 ? lseek(fd, 0, SEEK_END) : 0;
#ifdef __APPLE__
    for (off_t o = 0; o < n; o += 128 << 10) { struct radvisory ra = { o, 128 << 10 }; fcntl(fd, F_RDADVISE, &ra); }
#else
    for (off_t o = 0; o < n; o += 128 << 10) posix_fadvise(fd, o, 128 << 10, POSIX_FADV_WILLNEED);     /* a call reads at most the readahead size */
#endif
    if (fd >= 0) close(fd);
#endif
    unsigned sum = 0;
    for (const uint8_t *p = lo; p < hi; p += 4096) sum += *(const volatile uint8_t *)p;
    printf("code prefetch: %.0f MB of lifted code in memory %.1f s after the read began\n", (double)(hi - lo) / 1048576.0, (double)(GetTickCount64() - t0) / 1000.0);
    return sum;
}

void hostrt_prefetch_start(void) {
    const char *e = getenv("WT_CODE_PREFETCH");      /* after the image read: on a hard disk the two would take turns */
    HANDLE t = fn_table_count && !(e && !atoi(e)) ? CreateThread(NULL, 0, code_prefetch, NULL, 0, NULL) : NULL;
    if (t) CloseHandle(t);
}

void hostrt_image_load(const char *elf) {
    void *mem = plat_map_fixed(GUEST_BASE, IMAGE_SIZE);
    if (!mem) { fprintf(stderr, "cannot map guest image at 0x%llx\n", GUEST_BASE); exit(1); }
    /* data symbols provided by other modules: zero-filled placeholders, IMPORT_SLOT bytes each */
    void *imp = plat_map_fixed(IMPORT_BASE, (size_t)dyn_sym_count * IMPORT_SLOT);
    if (!imp) { fprintf(stderr, "cannot map import area\n"); exit(1); }
    FILE *f = fopen(elf, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", elf); exit(1); }
    fseek(f, (long)FILE_OFF, SEEK_SET);
    if (fread(mem, 1, FILE_IMAGE, f) != FILE_IMAGE) { fprintf(stderr, "short read on image\n"); exit(1); }
    fclose(f);

    unsigned long long rel = 0, sym_int = 0, sym_ext = 0, sym_weak = 0, other = 0;
    const uint64_t tables[2][2] = {{RELA, RELASZ}, {JMPREL, PLTRELSZ}};
    for (int t = 0; t < 2; t++) {
        for (uint64_t i = 0; i < tables[t][1] / 24; i++) {
            uint64_t e = GUEST_BASE + tables[t][0] + i * 24;
            uint64_t off = rd64(e), info = rd64(e + 8);
            int64_t addend = (int64_t)rd64(e + 16);
            uint32_t type = (uint32_t)info, sym = (uint32_t)(info >> 32);
            if (type == 0x403) { wr64(GUEST_BASE + off, GUEST_BASE + (uint64_t)addend); rel++; }
            else if (type == 0x101 || type == 0x401 || type == 0x402) {
                uint64_t s;
                if (dyn_syms[sym].defined) { s = GUEST_BASE + dyn_syms[sym].value; sym_int++; }
                /* An undefined WEAK symbol is null unless a module defines it. main has 14 (__rel_dyn/plt_start/end, nu::VirtualAllocHook,
                 * nu::VirtualFreeHook, 8 glslc*; .dynsym of main at 0x4197610) and neither sdk nor subsdk0 exports any of them
                 * (dynsym of both read 2026-10-08): the game's `if (hook)` tests are false, as on the console. */
                else if ((rd8(GUEST_BASE + MAIN_SYMTAB + (uint64_t)sym * 24 + 4) >> 4) == 2 && !(g_import_addr && g_import_addr[sym])) { s = 0; sym_weak++; }
                else { s = g_import_addr && g_import_addr[sym] ? g_import_addr[sym] : IMPORT_BASE + (uint64_t)sym * IMPORT_SLOT; sym_ext++; }
                wr64(GUEST_BASE + off, s + (type == 0x101 ? (uint64_t)addend : 0));
            } else other++;
        }
    }
    printf("image mapped at 0x%llx: %llu relative relocations, %llu to own symbols, %llu to imported symbols, %llu to undefined weak symbols (null), %llu unhandled\n",
           GUEST_BASE, rel, sym_int, sym_ext, sym_weak, other);
    printf("lifted functions: %d   dynamic symbols: %d\n", fn_table_count, dyn_sym_count);
    /* close5: page protection as the loader sets it on the console: the text and read-only data segments (program headers of
     * main.elf: R-X 0x0..0x39c7e90, R-- 0x39c8000..0x4f15f60; the data segment starts at 0x4f16000) become read-only once the
     * relocations are applied (all of them land in the data segment: the image would not load on the console otherwise), so a
     * wild write into code or constants faults instead of corrupting silently. WT_NO_PROTECT=1 leaves the old mapping. */
    if (!getenv("WT_NO_PROTECT")) {
        if (!plat_protect((void *)GUEST_BASE, GUEST_RO_END, PLAT_RO)) { fprintf(stderr, "cannot protect the image's text and read-only data\n"); exit(1); }
        printf("image protection: 0x%llx..0x%llx read-only (text, read-only data), data and bss read-write\n", GUEST_BASE, GUEST_BASE + GUEST_RO_END);
    }
}
