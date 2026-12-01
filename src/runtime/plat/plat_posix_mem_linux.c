/* Guest memory, Linux back end (contract: plat_posix_mem_internal.h): fixed addresses with MAP_FIXED_NOREPLACE, the
 * write watch tracked by the kernel (userfaultfd async write-protect, read back with PAGEMAP_SCAN) and VirtualQuery
 * from /proc/self/maps. macOS: plat_posix_mem_apple.c. */
#if !defined(_WIN32) && !defined(__APPLE__)
#include "plat_posix_mem_internal.h"
#include <linux/userfaultfd.h>
#include <sys/ioctl.h>

#ifndef PAGEMAP_SCAN
#define PAGEMAP_SCAN _IOWR('f', 16, struct pm_scan_arg)
#define PAGE_IS_WRITTEN (1 << 1)
#define PM_SCAN_WP_MATCHING (1 << 0)
#define PM_SCAN_CHECK_WPASYNC (1 << 1)
struct page_region { __u64 start, end, categories; };
struct pm_scan_arg {
    __u64 size, flags, start, end, walk_end, vec, vec_len, max_pages;
    __u64 category_inverted, category_mask, category_anyof_mask, return_mask;
};
#endif
#ifndef UFFD_FEATURE_WP_UNPOPULATED
#define UFFD_FEATURE_WP_UNPOPULATED (1 << 13)
#endif
#ifndef UFFD_FEATURE_WP_ASYNC
#define UFFD_FEATURE_WP_ASYNC (1 << 15)
#endif

static int g_uffd = -1, g_pagemap = -1, g_ww_state;   /* g_ww_state: 0 not tried, 1 on, 2 not available */

void *plat_mem_map(void *addr, size_t size, int prot) {
    int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | (addr ? MAP_FIXED_NOREPLACE : 0);
    return mmap(addr, size, prot, flags, -1, 0);
}

BOOL plat_mem_decommit(uintptr_t a, size_t n) {
    madvise((void *)a, n, MADV_DONTNEED);
    return mprotect((void *)a, n, PROT_NONE) == 0;
}

static int ww_available(void) {
    pthread_mutex_lock(&plat_mem_lock);
    if (!g_ww_state) {
        struct uffdio_api api = { .api = UFFD_API, .features = UFFD_FEATURE_WP_ASYNC | UFFD_FEATURE_WP_UNPOPULATED };
        g_uffd = (int)syscall(SYS_userfaultfd, O_CLOEXEC | O_NONBLOCK | UFFD_USER_MODE_ONLY);
        if (g_uffd >= 0 && ioctl(g_uffd, UFFDIO_API, &api) == 0) g_pagemap = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
        g_ww_state = g_pagemap >= 0 ? 1 : 2;
        if (g_ww_state == 2) {
            printf("plat: write watch NOT tracked (userfaultfd async write-protect / PAGEMAP_SCAN: %s): every watched page counts as written\n", strerror(errno));
            if (g_uffd >= 0) close(g_uffd);
        } else {
            printf("plat: write watch tracked by the kernel (userfaultfd async write-protect, PAGEMAP_SCAN)\n");
        }
    }
    int on = g_ww_state == 1;
    pthread_mutex_unlock(&plat_mem_lock);
    return on;
}

int plat_ww_protect(uintptr_t a, size_t n) {
    struct uffdio_writeprotect wp = { .range = { a, n }, .mode = UFFDIO_WRITEPROTECT_MODE_WP };
    return ioctl(g_uffd, UFFDIO_WRITEPROTECT, &wp) == 0;
}

int plat_ww_start(uintptr_t p, size_t size) {
    struct uffdio_register reg = { .range = { p, size }, .mode = UFFDIO_REGISTER_MODE_WP };
    return ww_available() && ioctl(g_uffd, UFFDIO_REGISTER, &reg) == 0 && plat_ww_protect(p, size);
}

/* the kernel keeps the written bits itself: freeing, committing and VirtualProtect need nothing extra here */
void plat_ww_stop(uintptr_t base) { (void)base; }
int plat_ww_rearm(uintptr_t a, size_t n, int prot) { (void)a; (void)n; (void)prot; return 0; }
int plat_ww_unprotect(uintptr_t a, size_t n, int prot) { (void)a; (void)n; (void)prot; return 0; }

int plat_ww_collect(uintptr_t start, uintptr_t end, int reset, PVOID *addrs, ULONG_PTR cap, ULONG_PTR *n) {
    struct page_region vec[256];
    ULONG_PTR k = 0;
    while (start < end && k < cap) {
        struct pm_scan_arg a = {
            .size = sizeof a,
            .flags = PM_SCAN_CHECK_WPASYNC | (reset ? PM_SCAN_WP_MATCHING : 0),
            .start = start, .end = end, .vec = (uintptr_t)vec, .vec_len = 256, .max_pages = cap - k,
            .category_mask = PAGE_IS_WRITTEN, .return_mask = PAGE_IS_WRITTEN
        };
        long got = ioctl(g_pagemap, PAGEMAP_SCAN, &a);
        if (got < 0) return 0;                       /* the caller counts every page as written */
        for (long i = 0; i < got; i++) {
            for (uint64_t pg = vec[i].start; pg < vec[i].end && k < cap; pg += 4096) addrs[k++] = (void *)(uintptr_t)pg;
        }
        if (a.walk_end <= start) break;
        start = a.walk_end;
    }
    *n = k;
    return 1;
}

/* shortcut: reads /proc/self/maps on every call (fine for the runtime's diagnostics; cache it if a hot path calls it) */
SIZE_T VirtualQuery(LPCVOID addr, MEMORY_BASIC_INFORMATION *mi, SIZE_T len) {
    if (len < sizeof *mi) return 0;
    memset(mi, 0, sizeof *mi);
    uintptr_t a = (uintptr_t)addr, page = a & ~(uintptr_t)4095;
    FILE *f = fopen("/proc/self/maps", "r");
    if (!f) return 0;
    char line[512], perm[8];
    unsigned long lo, hi;
    int found = 0;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%lx-%lx %4s", &lo, &hi, perm) != 3) continue;
        if (a < lo) { mi->BaseAddress = (void *)page; mi->RegionSize = lo - page; mi->State = MEM_FREE; mi->Protect = PAGE_NOACCESS; found = 1; break; }
        if (a < hi) {
            int r = perm[0] == 'r', w = perm[1] == 'w', x = perm[2] == 'x';
            mi->BaseAddress = (void *)page; mi->AllocationBase = (void *)lo; mi->RegionSize = hi - page;
            mi->Protect = !r ? PAGE_NOACCESS : x ? (w ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ) : w ? PAGE_READWRITE : PAGE_READONLY;
            mi->AllocationProtect = mi->Protect;
            mi->State = r ? MEM_COMMIT : MEM_RESERVE;
            mi->Type = 0x20000;
            found = 1;
            break;
        }
    }
    fclose(f);
    if (!found) { mi->BaseAddress = (void *)page; mi->State = MEM_FREE; mi->Protect = PAGE_NOACCESS; mi->RegionSize = 4096; }
    return sizeof *mi;
}
#endif
