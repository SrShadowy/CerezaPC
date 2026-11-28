/*
 * CerezaPC cvk — which guest pages the CPU wrote (lesson 6 of cvk.h).
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 *
 * The game heap is made with MEM_WRITE_WATCH (r2_imports.c); GetWriteWatch (plat_posix.c: userfaultfd write protection
 * + PAGEMAP_SCAN) lists the pages written since the last reset. A reset is global, so every page it reports gets the
 * next epoch in a table of our own: two textures on one page both see the write, whichever asks first.
 * A texture holds epoch `seen` (when its image got the texels); it is stale once a page of it has a later epoch.
 * Memory outside the watched range answers "written" (correct, only slower) and is counted.
 */
#include <stdlib.h>

#include "cvk_internal.h"

/* GetWriteWatch (plat_posix.c / Windows), declared with the same widths as plat.h (no Windows header here) */
uint32_t GetWriteWatch(uint32_t flags, void *base, size_t size, void **addrs, uint64_t *count, uint32_t *gran);
#define CVK_WW_RESET 1u

/* the guest range NVN memory lives in */
#define CVK_WW_LO 0x7100000000ull
#define CVK_WW_HI 0x7300000000ull
#define CVK_WW_PAGE_SHIFT 12
#define CVK_WW_BATCH 1024

static uint32_t *g_epoch_of;        /* per 4 KiB page of [LO, HI): 8 MiB, touched by the OS only where written */
static uint32_t g_now = 1;
static long g_queries, g_unwatched, g_pages, g_marks;

static int table(void) {
    if (g_epoch_of) return 1;
    g_epoch_of = calloc((CVK_WW_HI - CVK_WW_LO) >> CVK_WW_PAGE_SHIFT, sizeof *g_epoch_of);
    if (!g_epoch_of) LOG_E("CVK", "write watch: no memory for the page table: every texture counts as written");
    return g_epoch_of != NULL;
}

static int in_range(uint64_t addr, uint64_t size) {
    return addr >= CVK_WW_LO && size <= CVK_WW_HI - addr;
}

uint32_t cvk_watch_epoch(void) {
    return __atomic_load_n(&g_now, __ATOMIC_ACQUIRE);
}

/* Takes the writes the kernel saw in [addr, addr+size) into the table. 0, or -1 for memory that is not watched. */
static int take_writes(uint64_t addr, uint64_t size) {
    void *pages[CVK_WW_BATCH];
    uint64_t end = addr + size;
    while (addr < end) {
        uint64_t n = CVK_WW_BATCH;
        uint32_t gran = 0;
        if (GetWriteWatch(CVK_WW_RESET, (void *)(uintptr_t)addr, (size_t)(end - addr), pages, &n, &gran)) return -1;
        if (!n) return 0;
        uint32_t e = __atomic_add_fetch(&g_now, 1, __ATOMIC_ACQ_REL);
        for (uint64_t i = 0; i < n; i++) {
            g_epoch_of[((uint64_t)(uintptr_t)pages[i] - CVK_WW_LO) >> CVK_WW_PAGE_SHIFT] = e;
        }
        g_pages += (long)n;
        if (n < CVK_WW_BATCH) return 0;
        addr = (uint64_t)(uintptr_t)pages[n - 1] + 4096;      /* the batch was full: go on after its last page */
    }
    return 0;
}

/* shortcut: walks every page of the range at each question; a per-texture summary comes if M4 measures it */
int cvk_watch_written(uint64_t addr, uint64_t size, uint32_t since) {
    if (!size) return 0;
    g_queries++;
    if (!table() || !in_range(addr, size) || take_writes(addr, size) < 0) {
        g_unwatched++;
        return 1;
    }
    uint64_t first = (addr - CVK_WW_LO) >> CVK_WW_PAGE_SHIFT;
    uint64_t last = (addr + size - 1 - CVK_WW_LO) >> CVK_WW_PAGE_SHIFT;
    for (uint64_t p = first; p <= last; p++) {
        if (g_epoch_of[p] > since) return 1;
    }
    return 0;
}

/* the range is inside the watched memory: a question about it is answered by the watch, not "written" by default */
int cvk_watch_covers(uint64_t addr, uint64_t size) {
    return size && in_range(addr, size);
}

void cvk_watch_mark(uint64_t addr, uint64_t size) {
    if (!size || !table() || !in_range(addr, size)) return;
    uint32_t e = __atomic_add_fetch(&g_now, 1, __ATOMIC_ACQ_REL);
    uint64_t first = (addr - CVK_WW_LO) >> CVK_WW_PAGE_SHIFT;
    uint64_t last = (addr + size - 1 - CVK_WW_LO) >> CVK_WW_PAGE_SHIFT;
    for (uint64_t p = first; p <= last; p++) g_epoch_of[p] = e;
    g_marks++;
}

void cvk_watch_report(FILE *out) {
    fprintf(out, "cvk: write watch: %ld questions, %ld pages written, %ld marks, %ld answered unwatched (epoch %u)\n",
            g_queries, g_pages, g_marks, g_unwatched, cvk_watch_epoch());
}
