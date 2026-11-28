#ifndef _WIN32
#include "plat_posix_internal.h"
#ifndef __APPLE__
#include <linux/userfaultfd.h>
#include <sys/ioctl.h>
#endif

#if !defined(__APPLE__) && !defined(PAGEMAP_SCAN)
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

typedef struct { uintptr_t base; size_t size; int ww; } Region;   /* ww: 0 no write watch, 1 tracked by kernel, 2 untracked */
static Region *g_regions;
static size_t g_nregions, g_cap;
static pthread_mutex_t g_reg_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_uffd = -1, g_pagemap = -1, g_ww_state;   /* g_ww_state: 0 not tried, 1 on, 2 not available */

static size_t page_up(size_t n) { return (n + 4095) & ~(size_t)4095; }

#ifdef __APPLE__
int plat_mprotect(void *p, size_t size, int prot) {
    uintptr_t hp = (uintptr_t)getpagesize() - 1, a = (uintptr_t)p, e = a + size;
    if (prot & PROT_WRITE) { a &= ~hp; e = (e + hp) & ~hp; }
    else { a = (a + hp) & ~hp; e &= ~hp; }
    return e > a ? mprotect((void *)a, e - a, prot) : 0;
}

#define GUEST_SPACE_LO 0x7100000000ull
#define GUEST_SPACE_HI 0x7580000000ull
static struct { uint64_t lo, hi; } g_guest_used[64];
static int g_guest_nused, g_guest_reserved;

void plat_guest_space(char **argv) {
    mach_vm_address_t a = GUEST_SPACE_LO;
    if (g_guest_reserved) return;
    if (mach_vm_allocate(mach_task_self(), &a, GUEST_SPACE_HI - GUEST_SPACE_LO, VM_FLAGS_FIXED) == KERN_SUCCESS) {
        mprotect((void *)(uintptr_t)GUEST_SPACE_LO, GUEST_SPACE_HI - GUEST_SPACE_LO, PROT_NONE);
        g_guest_reserved = 1;
        return;
    }
    const char *e = getenv("WT_GUEST_SPACE_TRY");
    int n = e ? atoi(e) : 0;
    char num[16], self[4096];
    if (n >= 64 || !argv || !GetModuleFileNameA(NULL, self, sizeof self)) {
        fprintf(stderr, "macOS has something of its own at the game's addresses (0x%llx..0x%llx) in %d starts in a row: start the game again\n",
                GUEST_SPACE_LO, GUEST_SPACE_HI, n + 1);
        exit(1);
    }
    snprintf(num, sizeof num, "%d", n + 1);
    setenv("WT_GUEST_SPACE_TRY", num, 1);
    fflush(NULL);
    execv(self, argv);
    perror("execv");
    exit(1);
}

void *plat_map_at(uint64_t addr, size_t size, int prot) {
    mach_vm_address_t a = addr;
    uintptr_t hp = (uintptr_t)getpagesize() - 1;
    if (g_guest_reserved && !(addr & hp) && addr >= GUEST_SPACE_LO && addr + size <= GUEST_SPACE_HI) {
        uint64_t hi = addr + ((size + hp) & ~(uint64_t)hp);
        void *p = NULL;
        pthread_mutex_lock(&g_reg_lock);
        int free_ = g_guest_nused < 64;
        for (int i = 0; i < g_guest_nused; i++) {
            if (addr < g_guest_used[i].hi && g_guest_used[i].lo < hi) free_ = 0;
        }
        if (free_ && mmap((void *)(uintptr_t)addr, hi - addr, prot, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != MAP_FAILED) {
            g_guest_used[g_guest_nused].lo = addr;
            g_guest_used[g_guest_nused++].hi = hi;
            p = (void *)(uintptr_t)addr;
        }
        pthread_mutex_unlock(&g_reg_lock);
        return p;
    }
    if ((addr & hp) || mach_vm_allocate(mach_task_self(), &a, (size + hp) & ~hp, VM_FLAGS_FIXED) != KERN_SUCCESS) {
        MEMORY_BASIC_INFORMATION mi;
        for (uint64_t q = addr; q < addr + size && VirtualQuery((void *)(uintptr_t)q, &mi, sizeof mi);
             q = (uint64_t)(uintptr_t)mi.BaseAddress + mi.RegionSize) {
            if (mi.State != MEM_FREE) {
                fprintf(stderr, "plat: 0x%llx (+0x%zx) is not free: 0x%llx..0x%llx is mapped (protection %u)\n",
                        (unsigned long long)addr, size, (unsigned long long)(uintptr_t)mi.AllocationBase,
                        (unsigned long long)((uintptr_t)mi.BaseAddress + mi.RegionSize), (unsigned)mi.Protect);
                break;
            }
        }
        return NULL;
    }
    if (prot != (PROT_READ | PROT_WRITE)) mprotect((void *)(uintptr_t)addr, (size + hp) & ~hp, prot);
    return (void *)(uintptr_t)addr;
}

static void drop_pages(uintptr_t a, size_t n) {
    uintptr_t hp = (uintptr_t)getpagesize() - 1, lo = (a + hp) & ~hp, hi = (a + n) & ~hp;
    if (hi <= lo) { memset((void *)a, 0, n); return; }
    if (lo > a) memset((void *)a, 0, lo - a);
    if (a + n > hi) memset((void *)hi, 0, a + n - hi);
    mmap((void *)lo, hi - lo, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
}
#endif

static int to_prot(DWORD p) {
    switch (p & 0xff) {
    case PAGE_READONLY: return PROT_READ;
    case PAGE_READWRITE: return PROT_READ | PROT_WRITE;
    case PAGE_EXECUTE_READ: return PROT_READ | PROT_EXEC;
    case PAGE_EXECUTE_READWRITE: return PROT_READ | PROT_WRITE | PROT_EXEC;
    default: return PROT_NONE;
    }
}

#ifdef __APPLE__
#include <signal.h>
typedef struct { uintptr_t base; size_t size; uint8_t *bits; volatile int lock; } WwRegion;
static WwRegion g_ww[8];
static volatile int g_nww;
static struct sigaction g_ww_old[2];
static void ww_lock(WwRegion *w)   { while (__atomic_exchange_n(&w->lock, 1, __ATOMIC_ACQUIRE)) YieldProcessor(); }
static void ww_unlock(WwRegion *w) { __atomic_store_n(&w->lock, 0, __ATOMIC_RELEASE); }

static WwRegion *ww_region(uintptr_t a) {
    for (int i = 0, n = g_nww; i < n; i++) if (a - g_ww[i].base < g_ww[i].size) return &g_ww[i];
    return NULL;
}

static void ww_signal(int sig, siginfo_t *si, void *uc) {
    uintptr_t a = (uintptr_t)si->si_addr, hs = (uintptr_t)getpagesize();
    WwRegion *w = ww_region(a);
    if (w) {
        int e = errno;
        ww_lock(w);
        w->bits[(a - w->base) / hs] = 0xff;
        mprotect((void *)(a & ~(hs - 1)), hs, PROT_READ | PROT_WRITE);
        ww_unlock(w);
        errno = e;
        return;
    }
    struct sigaction *old = &g_ww_old[sig == SIGBUS];
    if ((old->sa_flags & SA_SIGINFO) && old->sa_sigaction) old->sa_sigaction(sig, si, uc);
    else if (old->sa_handler != SIG_DFL && old->sa_handler != SIG_IGN) old->sa_handler(sig);
    else signal(sig, SIG_DFL);
}

void plat_ww_touch(uintptr_t a, size_t n) {
    uintptr_t hs = (uintptr_t)getpagesize();
    WwRegion *w = n ? ww_region(a) : NULL;
    if (!w) return;
    uintptr_t lo = a & ~(hs - 1), hi = (a + n + hs - 1) & ~(hs - 1);
    if (hi > w->base + w->size) hi = w->base + w->size;
    ww_lock(w);
    memset(w->bits + (lo - w->base) / hs, 0xff, (hi - lo) / hs);
    mprotect((void *)lo, hi - lo, PROT_READ | PROT_WRITE);
    ww_unlock(w);
}

static int ww_track(uintptr_t p, size_t size) {
    const char *e = getenv("WT_WW");
    uintptr_t hs = (uintptr_t)getpagesize();
    pthread_mutex_lock(&g_reg_lock);
    int ok = !(e && !atoi(e)) && g_nww < 8 && !(p & (hs - 1));
    if (ok && !g_ww_state) {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_sigaction = ww_signal; sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGSEGV, &sa, &g_ww_old[0]); sigaction(SIGBUS, &sa, &g_ww_old[1]);
    }
    WwRegion *w = &g_ww[g_nww];
    if (ok && (w->bits = calloc((size + hs - 1) / hs, 1)) != NULL) {
        w->base = p; w->size = (size + hs - 1) & ~(hs - 1); w->lock = 0;
        mprotect((void *)p, w->size, PROT_READ);
        __atomic_store_n(&g_nww, g_nww + 1, __ATOMIC_RELEASE);
    } else ok = 0;
    if (!g_ww_state || (!ok && g_ww_state == 1)) {
        printf(ok ? "plat: write watch tracked by write faults (macOS: watched pages are read-only until written)\n"
                  : "plat: write watch NOT tracked (WT_WW=0, or no room): every watched page counts as written\n");
    }
    g_ww_state = ok ? 1 : 2;
    pthread_mutex_unlock(&g_reg_lock);
    return ok;
}

static void ww_untrack(uintptr_t p) {
    WwRegion *w = ww_region(p);
    if (w && w->base == p) { ww_lock(w); w->size = 0; ww_unlock(w); }
}

static int ww_take(uintptr_t a, size_t n, int reset, PVOID *addrs, ULONG_PTR cap, ULONG_PTR *count) {
    uintptr_t hs = (uintptr_t)getpagesize(), end = a + n;
    WwRegion *w = ww_region(a);
    ULONG_PTR k = 0;
    if (!w) return 0;
    if (end > w->base + w->size) end = w->base + w->size;
    ww_lock(w);
    for (uintptr_t hp = a & ~(hs - 1), run = 0; ; hp += hs) {
        int cleared = 0, more = hp < end && (!addrs || k < cap);
        for (uintptr_t g = hp; more && g < hp + hs; g += 4096) {
            uint8_t bit = (uint8_t)(1u << ((g - hp) / 4096)), *b = &w->bits[(hp - w->base) / hs];
            if (g + 4096 <= a || g >= end || !(*b & bit)) continue;
            if (addrs) { if (k == cap) break; addrs[k++] = (PVOID)g; }
            if (reset) { *b &= (uint8_t)~bit; cleared = 1; }
        }
        if (cleared && !run) run = hp;
        if (run && !cleared) { mprotect((void *)run, hp - run, PROT_READ); run = 0; }
        if (!more) break;
    }
    ww_unlock(w);
    if (count) *count = k;
    return 1;
}
static int ww_protect(uintptr_t a, size_t n) { return ww_take(a, n, 1, NULL, 0, NULL); }
#else
static int ww_available(void) {
    pthread_mutex_lock(&g_reg_lock);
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
    pthread_mutex_unlock(&g_reg_lock);
    return on;
}

static int ww_protect(uintptr_t a, size_t n) {
    struct uffdio_writeprotect wp = { .range = { a, n }, .mode = UFFDIO_WRITEPROTECT_MODE_WP };
    return ioctl(g_uffd, UFFDIO_WRITEPROTECT, &wp) == 0;
}
#endif

static int ww_of(uintptr_t a, size_t n) {
    int ww = 0;
    pthread_mutex_lock(&g_reg_lock);
    for (size_t i = 0; i < g_nregions && !ww; i++) {
        if (a >= g_regions[i].base && a + n <= g_regions[i].base + g_regions[i].size) ww = g_regions[i].ww;
    }
    pthread_mutex_unlock(&g_reg_lock);
    return ww;
}

LPVOID VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD prot) {
    size = page_up(size);
    if (!(type & MEM_RESERVE)) {
        uintptr_t a = (uintptr_t)addr & ~(uintptr_t)4095;
        size_t n = page_up((uintptr_t)addr + size - a);
#ifdef __APPLE__
        if (ww_of(a, n) == 1 && (to_prot(prot) & PROT_WRITE)) {
            WwRegion *w = ww_region(a);
            uintptr_t hs = (uintptr_t)getpagesize(), lo = a & ~(hs - 1), hi = (a + n + hs - 1) & ~(hs - 1);
            ww_lock(w);
            for (uintptr_t g = a; g < a + n; g += 4096) w->bits[(g - w->base) / hs] &= (uint8_t)~(1u << ((g & (hs - 1)) / 4096));
            mprotect((void *)lo, hi - lo, PROT_READ);
            ww_unlock(w);
            return addr;
        }
#endif
        if (plat_mprotect((void *)a, n, to_prot(prot))) return NULL;
        if (ww_of(a, n) == 1) ww_protect(a, n);
        return addr;
    }
#ifdef __APPLE__
    void *p = addr ? plat_map_at((uintptr_t)addr, size, (type & MEM_COMMIT) ? to_prot(prot) : PROT_NONE)
                   : mmap(NULL, size, (type & MEM_COMMIT) ? to_prot(prot) : PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (!p) p = MAP_FAILED;
#else
    int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | (addr ? MAP_FIXED_NOREPLACE : 0);
    void *p = mmap(addr, size, (type & MEM_COMMIT) ? to_prot(prot) : PROT_NONE, flags, -1, 0);
#endif
    if (p == MAP_FAILED || (addr && p != addr)) { if (p != MAP_FAILED) munmap(p, size); return NULL; }
    int ww = 0;
    if (type & MEM_WRITE_WATCH) {
#ifdef __APPLE__
        ww = ww_track((uintptr_t)p, size) ? 1 : 2;
#else
        struct uffdio_register reg = { .range = { (uintptr_t)p, size }, .mode = UFFDIO_REGISTER_MODE_WP };
        ww = ww_available() && ioctl(g_uffd, UFFDIO_REGISTER, &reg) == 0 && ww_protect((uintptr_t)p, size) ? 1 : 2;
#endif
    }
    pthread_mutex_lock(&g_reg_lock);
    if (g_nregions == g_cap) {
        g_cap = g_cap ? g_cap * 2 : 256;
        g_regions = realloc(g_regions, g_cap * sizeof *g_regions);
    }
    g_regions[g_nregions++] = (Region){ (uintptr_t)p, size, ww };
    pthread_mutex_unlock(&g_reg_lock);
    return p;
}

BOOL VirtualFree(LPVOID addr, SIZE_T size, DWORD type) {
    if (type & MEM_DECOMMIT) {
        uintptr_t a = (uintptr_t)addr & ~(uintptr_t)4095;
        size_t n = page_up((uintptr_t)addr + size - a);
#ifdef __APPLE__
        drop_pages(a, n);
        return TRUE;
#else
        madvise((void *)a, n, MADV_DONTNEED);
        return mprotect((void *)a, n, PROT_NONE) == 0;
#endif
    }
    pthread_mutex_lock(&g_reg_lock);
    for (size_t i = 0; i < g_nregions; i++) {
        if (g_regions[i].base == (uintptr_t)addr) {
            Region r = g_regions[i];
            g_regions[i] = g_regions[--g_nregions];
            pthread_mutex_unlock(&g_reg_lock);
#ifdef __APPLE__
            if (r.ww == 1) ww_untrack(r.base);
#endif
            return munmap(addr, r.size) == 0;
        }
    }
    pthread_mutex_unlock(&g_reg_lock);
    errno = EINVAL;
    return FALSE;
}

BOOL VirtualProtect(LPVOID addr, SIZE_T size, DWORD prot, DWORD *old) {
    MEMORY_BASIC_INFORMATION mi;
    if (old) *old = VirtualQuery(addr, &mi, sizeof mi) ? mi.Protect : PAGE_NOACCESS;
    uintptr_t a = (uintptr_t)addr & ~(uintptr_t)4095;
#ifdef __APPLE__
    if ((to_prot(prot) & PROT_WRITE) && ww_region(a)) { plat_ww_touch(a, page_up((uintptr_t)addr + size - a)); return TRUE; }
#endif
    return plat_mprotect((void *)a, page_up((uintptr_t)addr + size - a), to_prot(prot)) == 0;
}

/* shortcut: reads /proc/self/maps on every call (fine for the runtime's diagnostics; cache it if a hot path calls it) */
SIZE_T VirtualQuery(LPCVOID addr, MEMORY_BASIC_INFORMATION *mi, SIZE_T len) {
    if (len < sizeof *mi) return 0;
    memset(mi, 0, sizeof *mi);
    uintptr_t a = (uintptr_t)addr, page = a & ~(uintptr_t)4095;
#ifdef __APPLE__
    mach_vm_address_t lo = a;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t bi;
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t obj = MACH_PORT_NULL;
    mi->BaseAddress = (void *)page; mi->State = MEM_FREE; mi->Protect = PAGE_NOACCESS; mi->RegionSize = 4096;
    if (mach_vm_region(mach_task_self(), &lo, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&bi, &count, &obj) != KERN_SUCCESS) return sizeof *mi;
    if (obj != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), obj);
    if (a < lo) { mi->RegionSize = (uintptr_t)lo - page; return sizeof *mi; }
    int r = (bi.protection & VM_PROT_READ) != 0, w = (bi.protection & VM_PROT_WRITE) != 0, x = (bi.protection & VM_PROT_EXECUTE) != 0;
    mi->AllocationBase = (void *)(uintptr_t)lo; mi->RegionSize = (uintptr_t)(lo + size) - page;
    mi->Protect = !r ? PAGE_NOACCESS : x ? (w ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ) : w ? PAGE_READWRITE : PAGE_READONLY;
    mi->AllocationProtect = mi->Protect;
    mi->State = r ? MEM_COMMIT : MEM_RESERVE;
    mi->Type = 0x20000;
    return sizeof *mi;
#else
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
#endif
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
    int ww = size ? ww_of(start, end - start) : 0;
    if (!ww) return 1;
    *gran = 4096;
    ULONG_PTR cap = *count, n = 0;
#ifndef __APPLE__
    if (ww == 1) {
        struct page_region vec[256];
        while (start < end && n < cap) {
            struct pm_scan_arg a = {
                .size = sizeof a,
                .flags = PM_SCAN_CHECK_WPASYNC | ((flags & WRITE_WATCH_FLAG_RESET) ? PM_SCAN_WP_MATCHING : 0),
                .start = start, .end = end, .vec = (uintptr_t)vec, .vec_len = 256, .max_pages = cap - n,
                .category_mask = PAGE_IS_WRITTEN, .return_mask = PAGE_IS_WRITTEN
            };
            long k = ioctl(g_pagemap, PAGEMAP_SCAN, &a);
            if (k < 0) { ww = 2; n = 0; break; }
            for (long i = 0; i < k; i++) {
                for (uint64_t pg = vec[i].start; pg < vec[i].end && n < cap; pg += 4096) addrs[n++] = (void *)(uintptr_t)pg;
            }
            if (a.walk_end <= start) break;
            start = a.walk_end;
        }
        if (ww == 1) { *count = n; return 0; }
        start = (uintptr_t)base & ~(uintptr_t)4095;
    }
#else
    if (ww == 1 && ww_take(start, end - start, (flags & WRITE_WATCH_FLAG_RESET) != 0, addrs, cap, &n)) { *count = n; return 0; }
#endif
    for (uintptr_t pg = start; pg < end && n < cap; pg += 4096) addrs[n++] = (void *)pg;
    *count = n;
    return 0;
}

UINT ResetWriteWatch(LPVOID base, SIZE_T size) {
    uintptr_t a = (uintptr_t)base & ~(uintptr_t)4095, n = page_up((uintptr_t)base + size) - a;
    int ww = size ? ww_of(a, n) : 0;
    if (!ww) return 1;
    return ww == 1 && !ww_protect(a, n);
}
#endif
