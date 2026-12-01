/* nn::os threading and synchronisation on top of Win32: orchestrator. Registers the imports of every module (the same
 * entries as the original single table; names are unique, so the order does not matter) and keeps the two calls that belong to none of them (ConvertToTimeSpan,
 * GenerateRandomBytes). The modules and what each holds: os_threads_internal.h. */
#include "os_threads_internal.h"

#define TICK_HZ 19200000ULL

static void os_ConvertToTimeSpan(Ctx *c) { RET((uint64_t)((double)(int64_t)A0 * 1e9 / (double)TICK_HZ)); }
/* The console fills the buffer from a generator seeded with kernel entropy: unpredictable bytes. Same here, from the
 * system generator (RtlGenRandom). */
BOOLEAN NTAPI SystemFunction036(PVOID buffer, ULONG length);
/* Test switch WT_FIXED_SEED=<n>: the bytes come from a splitmix64 stream seeded with n instead, so
 * that a scripted match meets the same random stage / CPU fighter in every run. Each call is logged (first 16). */
int host_fixed_random(void *buffer, uint64_t size, const char *who, uint64_t lr) {
    static int mode = -1;
    static volatile LONG lock, calls;
    static uint64_t state;
    if (mode < 0) { const char *e = getenv("WT_FIXED_SEED"); if (e && *e) { state = strtoull(e, NULL, 0) * 0x9E3779B97F4A7C15ull + 1; mode = 1; } else mode = 0; }
    if (!mode) return 0;
    while (InterlockedExchange(&lock, 1)) YieldProcessor();
    for (uint64_t i = 0; i < size; i += 8) {
        uint64_t z = (state += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull; z = (z ^ (z >> 27)) * 0x94D049BB133111EBull; z ^= z >> 31;
        memcpy((uint8_t *)buffer + i, &z, size - i < 8 ? (size_t)(size - i) : 8);
    }
    LONG n = ++calls;
    InterlockedExchange(&lock, 0);
    if (n <= 16) printf("fixed seed: %s call %ld, %llu bytes, caller %llx\n", who, (long)n, (unsigned long long)size, (unsigned long long)lr);
    return 1;
}
static void os_GenerateRandomBytes(Ctx *c) {
    uint8_t *p = (uint8_t *)(uintptr_t)A0;
    if (host_fixed_random(p, A1, "nn::os::GenerateRandomBytes", c->x[30] - 4)) return;
    for (uint64_t done = 0; done < A1;) {
        ULONG n = A1 - done > 0x10000000 ? 0x10000000 : (ULONG)(A1 - done);
        if (!SystemFunction036(p + done, n)) guest_trap("nn::os::GenerateRandomBytes: the system random generator failed", c->x[30] - 4);
        done += n;
    }
}

#define OS(n) "_ZN2nn2os" n
static const ImportDef misc_imports[] = {
    {OS("17ConvertToTimeSpanENS0_4TickE"), os_ConvertToTimeSpan},
    {OS("19GenerateRandomBytesEPvm"), os_GenerateRandomBytes},
};

void register_thread_imports(void) {
    os_register_thread_obj_imports();     /* threads, core masks, TLS slots */
    os_register_sched_imports();          /* YieldThread, SleepThread */
    os_register_sync_imports();           /* mutexes, events, condition variables, semaphores, MultiWait */
    os_register_fiber_imports();          /* fibers */
    register_imports(misc_imports, (int)(sizeof misc_imports / sizeof misc_imports[0]));
}
