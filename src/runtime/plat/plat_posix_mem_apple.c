/* Guest memory, macOS back end (contract: plat_posix_mem_internal.h): the game's address range reserved through Mach
 * at start, 16 KB host pages under 4 KB guest pages (plat_mprotect), the write watch tracked by write faults (watched
 * pages read-only until written, SIGSEGV/SIGBUS) and VirtualQuery through mach_vm_region. Linux: plat_posix_mem_linux.c. */
#if defined(__APPLE__) && !defined(_WIN32)
#include "plat_posix_mem_internal.h"
#include <signal.h>

static int g_ww_state;   /* 0 not tried, 1 on, 2 not available */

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
        pthread_mutex_lock(&plat_mem_lock);
        int free_ = g_guest_nused < 64;
        for (int i = 0; i < g_guest_nused; i++) {
            if (addr < g_guest_used[i].hi && g_guest_used[i].lo < hi) free_ = 0;
        }
        if (free_ && mmap((void *)(uintptr_t)addr, hi - addr, prot, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != MAP_FAILED) {
            g_guest_used[g_guest_nused].lo = addr;
            g_guest_used[g_guest_nused++].hi = hi;
            p = (void *)(uintptr_t)addr;
        }
        pthread_mutex_unlock(&plat_mem_lock);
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
    pthread_mutex_lock(&plat_mem_lock);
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
    pthread_mutex_unlock(&plat_mem_lock);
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
int plat_ww_protect(uintptr_t a, size_t n) { return ww_take(a, n, 1, NULL, 0, NULL); }

void *plat_mem_map(void *addr, size_t size, int prot) {
    void *p = addr ? plat_map_at((uintptr_t)addr, size, prot) : mmap(NULL, size, prot, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p ? p : MAP_FAILED;
}

BOOL plat_mem_decommit(uintptr_t a, size_t n) {
    drop_pages(a, n);
    return TRUE;
}

int plat_ww_start(uintptr_t p, size_t size) { return ww_track(p, size); }
void plat_ww_stop(uintptr_t base) { ww_untrack(base); }

/* commit with write access inside a tracked region: the pages start unwritten (read-only again, their bits cleared) */
int plat_ww_rearm(uintptr_t a, size_t n, int prot) {
    if (plat_mem_ww_of(a, n) != 1 || !(prot & PROT_WRITE)) return 0;
    WwRegion *w = ww_region(a);
    uintptr_t hs = (uintptr_t)getpagesize(), lo = a & ~(hs - 1), hi = (a + n + hs - 1) & ~(hs - 1);
    ww_lock(w);
    for (uintptr_t g = a; g < a + n; g += 4096) w->bits[(g - w->base) / hs] &= (uint8_t)~(1u << ((g & (hs - 1)) / 4096));
    mprotect((void *)lo, hi - lo, PROT_READ);
    ww_unlock(w);
    return 1;
}

/* write access inside a tracked region: counted as written (the page stays writable without a fault) */
int plat_ww_unprotect(uintptr_t a, size_t n, int prot) {
    if (!(prot & PROT_WRITE) || !ww_region(a)) return 0;
    plat_ww_touch(a, n);
    return 1;
}

int plat_ww_collect(uintptr_t start, uintptr_t end, int reset, PVOID *addrs, ULONG_PTR cap, ULONG_PTR *n) {
    return ww_take(start, end - start, reset, addrs, cap, n);
}

SIZE_T VirtualQuery(LPCVOID addr, MEMORY_BASIC_INFORMATION *mi, SIZE_T len) {
    if (len < sizeof *mi) return 0;
    memset(mi, 0, sizeof *mi);
    uintptr_t a = (uintptr_t)addr, page = a & ~(uintptr_t)4095;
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
}
#endif
