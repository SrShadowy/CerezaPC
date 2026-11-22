/* Host implementations of the Nintendo SDK functions the game imports.
 * Grown one function at a time from what the boot trace asks for. Each entry
 * names the mangled symbol; behaviour follows the public SDK semantics.
 * Linux First: zero <windows.h> leakage. Primitives via os_sync.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime.h"
#include "hostrt.h"
#include "gfx_options.h"
#include "os_sync.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define A4 (c->x[4])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define P(n) ((void *)(uintptr_t)c->x[n])

static void keep(Ctx *c) { (void)c; }                   /* returns its first argument (this) unchanged */
static void ret0(Ctx *c) { RET(0); }                    /* nn::Result success, false, or null */

/* ---- nn::os: time. The Switch system tick runs at 19.2 MHz. */
void host_clock_caller(const char *what, uint64_t lr) {
    static int on = -1, n;
    static uint64_t seen[512];
    if (on < 0) on = getenv("WT_TICK_CALLERS") != NULL;
    if (!on) return;
    for (int i = 0; i < n && i < 512; i++) {
        if (seen[i] == lr) return;
    }
    if (n < 512) {
        seen[n++] = lr;
        printf("clock caller: %s from %llx\n", what, (unsigned long long)lr);
    }
}

static void os_GetSystemTick(Ctx *c) {
    host_clock_caller("GetSystemTick", c->x[30]);
    RET(os_get_system_tick());
}

static void os_GetSystemTickFrequency(Ctx *c) {
    RET(os_get_system_tick_freq());
}

/* ---- nn::os: thread-local storage slots (single guest thread for now) */
static uint64_t g_tls_values[64];
static uint32_t g_tls_next;
static void os_AllocateTlsSlot(Ctx *c) {
    wr32(A0, g_tls_next < 63 ? g_tls_next++ : 63);
    RET(0);
}
static void os_GetTlsValue(Ctx *c) { RET(g_tls_values[A0 & 63]); }
static void os_SetTlsValue(Ctx *c) { g_tls_values[A0 & 63] = A1; }

/* ---- nn::os: mutexes. One guest thread runs, so locking always succeeds. */
static void os_InitializeMutex(Ctx *c) { memset(P(0), 0, 0x20); }
static void os_TryLock(Ctx *c) { RET(1); }

/* ---- libc bits that live in the SDK */
static int g_errno;
static void c_errno_location(Ctx *c) { RET(&g_errno); }

static void c_strtol(Ctx *c) {
    char *end = NULL;
    long long v = strtoll(P(0), &end, (int)A2);
    if (A1) wr64(A1, (uint64_t)end);
    RET(v);
}

/* ---- nn::os: current thread (one guest thread for now) */
static uint8_t g_main_thread[0x400];
static void os_GetCurrentThread(Ctx *c) { RET(g_main_thread); }

/* ---- nn::oe: operating environment. Fixed answers: docked, Italian. */
static void oe_GetOperationMode(Ctx *c) {
    static int mode = -1;
    if (mode < 0) {
        mode = gfx_options()->handheld ? 0 : 1;
        printf("nn::oe::GetOperationMode: %s (graphics.ini console_mode), first asked from %llx\n",
               mode ? "docked" : "handheld", (unsigned long long)c->x[30]);
    }
    RET(mode);
}
static void oe_GetDesiredLanguage(Ctx *c) { RET(0x7469); }           /* LanguageCode "it" */
static void settings_LanguageEquals(Ctx *c) { RET(rd32(A1) == 4); }   /* nn::settings::Language_Italian */

/* ---- nn::fs: start-up query */
static void fs_QueryMountRomCacheSize(Ctx *c) { wr64(A0, 0x10000); RET(0); }

/* True when a printf format has a floating-point conversion */
static int format_has_float(const char *fmt) {
    for (const char *p = fmt; *p; p++) {
        if (*p != '%') continue;
        p++;
        if (*p == '%') continue;
        while (*p && strchr("-+ #0123456789.*hlLqjzt", *p)) p++;
        if (*p && strchr("fFeEgGaA", *p)) return 1;
        if (!*p) break;
    }
    return 0;
}

static void util_ReferSymbol(Ctx *c) { (void)c; }

static void c_sprintf(Ctx *c) {
    const char *fmt = (const char *)(uintptr_t)A1;
    if (format_has_float(fmt)) {
        guest_trap("sprintf with a floating-point conversion is not supported", c->x[30] - 4);
    }
    int n = snprintf((char *)(uintptr_t)A0, 4096, fmt, (unsigned long long)A2, (unsigned long long)A3,
                     (unsigned long long)A4, (unsigned long long)c->x[5], (unsigned long long)c->x[6], (unsigned long long)c->x[7]);
    RET((int64_t)n);
}

static void c_snprintf(Ctx *c) {
    const char *fmt = (const char *)(uintptr_t)A2;
    if (format_has_float(fmt)) {
        guest_trap("snprintf with a floating-point conversion is not supported", c->x[30] - 4);
    }
    int n = snprintf((char *)(uintptr_t)A0, (size_t)A1, fmt, (unsigned long long)A3, (unsigned long long)A4,
                     (unsigned long long)c->x[5], (unsigned long long)c->x[6], (unsigned long long)c->x[7]);
    RET((int64_t)n);
}

/* ---- nn::bcat delivery cache */
#define BCAT_INVALID_ARGUMENT 0x27au
#define BCAT_ALREADY_MOUNTED 0x87au
#define BCAT_INTERNET_REQUEST_NOT_ACCEPTED 0x107au

volatile int32_t g_bcat_mounted;

static void bcat_Mount(Ctx *c) {
    if (os_atomic_cmpxchg32(&g_bcat_mounted, 0, 1) != 0) {
        RET(BCAT_ALREADY_MOUNTED);
        return;
    }
    trace_printf("     nn::bcat::MountDeliveryCacheStorage -> mounted (empty delivery cache)\n");
    RET(0);
}

static void bcat_Unmount(Ctx *c) {
    if (os_atomic_cmpxchg32(&g_bcat_mounted, 1, 0) != 1) {
        guest_trap("nn::bcat::UnmountDeliveryCacheStorage without a mounted storage", c->x[30] - 4);
    }
}

static void bcat_Enumerate(Ctx *c) {
    if (!g_bcat_mounted) {
        guest_trap("nn::bcat::EnumerateDeliveryCacheDirectory without a mounted storage", c->x[30] - 4);
    }
    wr32(A0, 0);
    RET(0);
}

int bcat_dirname_valid(const char *s) {
    int n = 0;
    for (; n < 32 && s[n]; n++) {
        unsigned char ch = (unsigned char)s[n];
        if (!((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '_' || ch == '-')) {
            return 0;
        }
    }
    return n != 0 && n != 32;
}

static uint32_t bcat_sync_common(Ctx *c) {
    if (g_bcat_mounted) {
        guest_trap("nn::bcat::RequestSyncDeliveryCache while delivery cache storage is mounted", c->x[30] - 4);
    }
    return BCAT_INTERNET_REQUEST_NOT_ACCEPTED;
}

static void bcat_RequestSync(Ctx *c) { RET(bcat_sync_common(c)); }
static void bcat_RequestSyncDir(Ctx *c) {
    const char *name = (const char *)(uintptr_t)A1;
    if (strnlen(name, 32) >= 32 || !bcat_dirname_valid(name)) {
        RET(BCAT_INVALID_ARGUMENT);
        return;
    }
    RET(bcat_sync_common(c));
}

/* Selftest test hooks for tests/runtime_selftests.c */
void bcat_Mount_test(Ctx *c) { bcat_Mount(c); }
void bcat_Unmount_test(Ctx *c) { bcat_Unmount(c); }
void bcat_Enumerate_test(Ctx *c) { bcat_Enumerate(c); }
void bcat_RequestSync_test(Ctx *c) { bcat_RequestSync(c); }
void bcat_RequestSyncDir_test(Ctx *c) { bcat_RequestSyncDir(c); }

/* ---- nn::mem::StandardAllocator: backed by host heap */
static void *host_aligned_alloc(size_t size, size_t alignment) {
    void *ptr = NULL;
    size_t align = alignment < sizeof(void *) ? sizeof(void *) : alignment;
    if (posix_memalign(&ptr, align, size ? size : 1) != 0) return NULL;
    return ptr;
}

static void stdalloc_Initialize(Ctx *c) { (void)c; }
static void stdalloc_Allocate(Ctx *c) { RET(host_aligned_alloc((size_t)A1, 16)); }
static void stdalloc_AllocateAligned(Ctx *c) { RET(host_aligned_alloc((size_t)A1, (size_t)A2)); }
static void stdalloc_Free(Ctx *c) { free((void *)(uintptr_t)A1); }
static void stdalloc_Reallocate(Ctx *c) {
    size_t sz = A2 ? (size_t)A2 : 1;
    void *newp = host_aligned_alloc(sz, 16);
    if (newp && A1) {
        memcpy(newp, (void *)(uintptr_t)A1, sz);
        free((void *)(uintptr_t)A1);
    }
    RET(newp);
}

static const ImportDef sdk_imports[] = {
    {"_ZN2nn7friends12UserPresenceC1Ev", keep},
    {"_ZN2nn7friends12UserPresence10InitializeERKNS_7account3UidE", ret0},
    {"_ZN2nn3mem17StandardAllocator10InitializeEPvm", stdalloc_Initialize},
    {"_ZN2nn3mem17StandardAllocator10InitializeEPvmb", stdalloc_Initialize},
    {"_ZN2nn3mem17StandardAllocator8FinalizeEv", keep},
    {"_ZN2nn3mem17StandardAllocator8AllocateEm", stdalloc_Allocate},
    {"_ZN2nn3mem17StandardAllocator8AllocateEmm", stdalloc_AllocateAligned},
    {"_ZN2nn3mem17StandardAllocator4FreeEPv", stdalloc_Free},
    {"_ZN2nn3mem17StandardAllocator10ReallocateEPvm", stdalloc_Reallocate},
    {"_ZN2nn4util11ReferSymbolEPKv", util_ReferSymbol},
    {"sprintf", c_sprintf}, {"snprintf", c_snprintf},
    {"_ZN2nn2oe27SetPerformanceConfigurationENS0_15PerformanceModeEi", keep},
    {"_ZN2nn2oe20SetFocusHandlingModeENS0_17FocusHandlingModeE", keep},
    {"_ZN2nn2oe16DisableRecordingEv", keep},
    {"_ZN2nn2oe16GetOperationModeEv", oe_GetOperationMode},
    {"_ZN2nn2oe18GetDesiredLanguageEv", oe_GetDesiredLanguage},
    {"_ZN2nn8settingseqERKNS0_12LanguageCodeERKNS0_8LanguageE", settings_LanguageEquals},
    {"_ZN2nn2fs22QueryMountRomCacheSizeEPm", fs_QueryMountRomCacheSize},
    {"_ZN2nn2fs8MountRomEPKcPvm", ret0},
    {"_ZN2nn4time13IsInitializedEv", ret0},
    {"_ZN2nn4time10InitializeEv", ret0},
    {"_ZN2nn2os16GetCurrentThreadEv", os_GetCurrentThread},
    {"_ZN2nn2os20GetCurrentCoreNumberEv", ret0},
    {"strtol", c_strtol}, {"strtoll", c_strtol},
    {"_ZN2nn3mem17StandardAllocatorC1Ev", keep},
    {"_ZN2nn2os13GetSystemTickEv", os_GetSystemTick},
    {"_ZN2nn2os22GetSystemTickFrequencyEv", os_GetSystemTickFrequency},
    {"_ZN2nn2os18SdkAllocateTlsSlotEPNS0_7TlsSlotEPFvmE", os_AllocateTlsSlot},
    {"_ZN2nn2os15AllocateTlsSlotEPNS0_7TlsSlotEPFvmE", os_AllocateTlsSlot},
    {"_ZN2nn2os11GetTlsValueENS0_7TlsSlotE", os_GetTlsValue},
    {"_ZN2nn2os11SetTlsValueENS0_7TlsSlotEm", os_SetTlsValue},
    {"_ZN2nn2os15InitializeMutexEPNS0_9MutexTypeEbi", os_InitializeMutex},
    {"_ZN2nn2os13FinalizeMutexEPNS0_9MutexTypeE", keep},
    {"_ZN2nn2os9LockMutexEPNS0_9MutexTypeE", keep},
    {"_ZN2nn2os11UnlockMutexEPNS0_9MutexTypeE", keep},
    {"_ZN2nn2os12TryLockMutexEPNS0_9MutexTypeE", os_TryLock},
    {"pthread_mutex_lock", ret0}, {"pthread_mutex_unlock", ret0},
    {"pthread_mutex_init", ret0}, {"pthread_mutex_destroy", ret0},
    {"__errno_location", c_errno_location},
    {"_ZNSt3__15mutex4lockEv", keep},
    {"_ZNSt3__15mutex6unlockEv", keep},
    {"_ZNSt3__15mutexD1Ev", keep},
};

void register_sdk_imports(void) {
    register_imports(sdk_imports, (int)(sizeof sdk_imports / sizeof sdk_imports[0]));
}
