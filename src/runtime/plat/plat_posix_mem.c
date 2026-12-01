/* VirtualAlloc and friends over mmap, the same on every POSIX system: the region table, reserve / commit / decommit,
 * protections and write watch. What differs between Linux and macOS is in plat_posix_mem_linux.c and
 * plat_posix_mem_apple.c (contract: plat_posix_mem_internal.h). */
#ifndef _WIN32
#include "plat_posix_mem_internal.h"

typedef struct { uintptr_t base; size_t size; int ww; } Region;   /* ww: 0 no write watch, 1 tracked by kernel, 2 untracked */
static Region *g_regions;
static size_t g_nregions, g_cap;
pthread_mutex_t plat_mem_lock = PTHREAD_MUTEX_INITIALIZER;

static size_t page_up(size_t n) { return (n + 4095) & ~(size_t)4095; }

static int to_prot(DWORD p) {
    switch (p & 0xff) {
    case PAGE_READONLY: return PROT_READ;
    case PAGE_READWRITE: return PROT_READ | PROT_WRITE;
    case PAGE_EXECUTE_READ: return PROT_READ | PROT_EXEC;
    case PAGE_EXECUTE_READWRITE: return PROT_READ | PROT_WRITE | PROT_EXEC;
    default: return PROT_NONE;
    }
}

int plat_mem_ww_of(uintptr_t a, size_t n) {
    int ww = 0;
    pthread_mutex_lock(&plat_mem_lock);
    for (size_t i = 0; i < g_nregions && !ww; i++) {
        if (a >= g_regions[i].base && a + n <= g_regions[i].base + g_regions[i].size) ww = g_regions[i].ww;
    }
    pthread_mutex_unlock(&plat_mem_lock);
    return ww;
}

LPVOID VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD prot) {
    size = page_up(size);
    if (!(type & MEM_RESERVE)) {
        uintptr_t a = (uintptr_t)addr & ~(uintptr_t)4095;
        size_t n = page_up((uintptr_t)addr + size - a);
        if (plat_ww_rearm(a, n, to_prot(prot))) return addr;
        if (plat_mprotect((void *)a, n, to_prot(prot))) return NULL;
        if (plat_mem_ww_of(a, n) == 1) plat_ww_protect(a, n);
        return addr;
    }
    void *p = plat_mem_map(addr, size, (type & MEM_COMMIT) ? to_prot(prot) : PROT_NONE);
    if (p == MAP_FAILED || (addr && p != addr)) { if (p != MAP_FAILED) munmap(p, size); return NULL; }
    int ww = 0;
    if (type & MEM_WRITE_WATCH) {
        ww = plat_ww_start((uintptr_t)p, size) ? 1 : 2;
    }
    pthread_mutex_lock(&plat_mem_lock);
    if (g_nregions == g_cap) {
        g_cap = g_cap ? g_cap * 2 : 256;
        g_regions = realloc(g_regions, g_cap * sizeof *g_regions);
    }
    g_regions[g_nregions++] = (Region){ (uintptr_t)p, size, ww };
    pthread_mutex_unlock(&plat_mem_lock);
    return p;
}

BOOL VirtualFree(LPVOID addr, SIZE_T size, DWORD type) {
    if (type & MEM_DECOMMIT) {
        uintptr_t a = (uintptr_t)addr & ~(uintptr_t)4095;
        size_t n = page_up((uintptr_t)addr + size - a);
        return plat_mem_decommit(a, n);
    }
    pthread_mutex_lock(&plat_mem_lock);
    for (size_t i = 0; i < g_nregions; i++) {
        if (g_regions[i].base == (uintptr_t)addr) {
            Region r = g_regions[i];
            g_regions[i] = g_regions[--g_nregions];
            pthread_mutex_unlock(&plat_mem_lock);
            if (r.ww == 1) plat_ww_stop(r.base);
            return munmap(addr, r.size) == 0;
        }
    }
    pthread_mutex_unlock(&plat_mem_lock);
    errno = EINVAL;
    return FALSE;
}

BOOL VirtualProtect(LPVOID addr, SIZE_T size, DWORD prot, DWORD *old) {
    MEMORY_BASIC_INFORMATION mi;
    if (old) *old = VirtualQuery(addr, &mi, sizeof mi) ? mi.Protect : PAGE_NOACCESS;
    uintptr_t a = (uintptr_t)addr & ~(uintptr_t)4095;
    size_t n = page_up((uintptr_t)addr + size - a);
    if (plat_ww_unprotect(a, n, to_prot(prot))) return TRUE;
    return plat_mprotect((void *)a, n, to_prot(prot)) == 0;
}

BOOL IsBadReadPtr(const void *p, UINT_PTR n) {
    if (!p) return TRUE;
    MEMORY_BASIC_INFORMATION mi;
    for (uintptr_t a = (uintptr_t)p, end = a + (n ? n : 1); a < end; a = (uintptr_t)mi.BaseAddress + mi.RegionSize) {
        if (!VirtualQuery((void *)a, &mi, sizeof mi) || mi.State != MEM_COMMIT || mi.Protect == PAGE_NOACCESS) return TRUE;
    }
    return FALSE;
}

UINT GetWriteWatch(DWORD flags, PVOID base, SIZE_T size, PVOID *addrs, ULONG_PTR *count, ULONG *gran) {
    uintptr_t start = (uintptr_t)base & ~(uintptr_t)4095, end = page_up((uintptr_t)base + size);
    int ww = size ? plat_mem_ww_of(start, end - start) : 0;
    if (!ww) return 1;
    *gran = 4096;
    ULONG_PTR cap = *count, n = 0;
    if (ww == 1 && plat_ww_collect(start, end, (flags & WRITE_WATCH_FLAG_RESET) != 0, addrs, cap, &n)) { *count = n; return 0; }
    n = 0;                                           /* untracked: every page counts as written */
    for (uintptr_t pg = start; pg < end && n < cap; pg += 4096) addrs[n++] = (void *)pg;
    *count = n;
    return 0;
}

UINT ResetWriteWatch(LPVOID base, SIZE_T size) {
    uintptr_t a = (uintptr_t)base & ~(uintptr_t)4095, n = page_up((uintptr_t)base + size) - a;
    int ww = size ? plat_mem_ww_of(a, n) : 0;
    if (!ww) return 1;
    return ww == 1 && !plat_ww_protect(a, n);
}
#endif
