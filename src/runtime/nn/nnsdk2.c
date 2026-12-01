/* Entry point of the SDK families added on 2026-10-08, and their registration.
 *
 *   sdklift_rt.c / sdklift_gen.c   code lifted out of the real SDK module
 *   nnmii.c      nn::mii Database (service side driven by lifted SDK code)
 *   nnnet.c      nn::ssl C API, nn::socket leftovers, nn::bcat, nn::friends, nn::account
 *   nnfsdir.c    nn::fs directory functions
 *
 * Linux First: zero <windows.h> leakage. Test harness moved to tests/runtime_selftests.c. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdklift.h"
#include "os_sync.h"
#include "os_file.h"
#include "plat.h"                  /* plat_alloc/plat_reserve/plat_protect: mmap no Linux, VirtualAlloc no PE */

__attribute__((weak)) void run_all_sdk_selftests(void);

void register_nnmii_imports(void);
void register_nnfsdir_imports(void);
void nnnet_register_final(void);

#define P(v) ((uint64_t)(uintptr_t)(v))

static ImportFn handler(const char *name) {
    ImportFn f = import_lookup(name);
    if (!f) {
        printf("  no handler registered for %s\n", name);
        report_and_exit(3);
    }
    return f;
}

/* WT_DUMP_UNREG2 */
static void dump_unregistered(void) {
    const char *path = getenv("WT_DUMP_UNREG2");
    if (!path || !path[0]) return;
    FILE *f = fopen(path, "w");
    if (!f) return;
    for (int i = 0; i < dyn_sym_count; i++) {
        const char *n = dyn_syms[i].name;
        if (dyn_syms[i].defined || !n[0] || import_lookup(n)) continue;
        if (strstr(n, "lua2cpp") || strstr(n, "L2C")) continue;
        if (strncmp(n, "_ZN2nn", 6) && strncmp(n, "_ZNK2nn", 7) && strncmp(n, "nn", 2) && strncmp(n, "glslc", 5)) continue;
        int is_data = 0;
        for (int k = 0; k < sdk_data_count; k++) {
            if (strcmp(sdk_data[k].name, n) == 0) is_data = 1;
        }
        if (!is_data) fprintf(f, "%s\n", n);
    }
    fclose(f);
}

/* Under lifted nn::mem::StandardAllocator overrides */
static void pt_once(Ctx *c) {
    volatile int32_t *ctl = (volatile int32_t *)(uintptr_t)c->x[0];
    uint64_t fn = c->x[1];
    for (;;) {
        int32_t v = os_atomic_cmpxchg32(ctl, 0, 1);
        if (v == 2) break;
        if (v == 0) {
            call_guest(c, fn);
            __atomic_store_n(ctl, 2, __ATOMIC_SEQ_CST);
            break;
        }
        os_yield();
    }
    c->x[0] = 0;
}

static void pt_key_create(Ctx *c) {
    uint64_t key = c->x[0];
    handler("_ZN2nn2os15AllocateTlsSlotEPNS0_7TlsSlotEPFvmE")(c);
    (void)key;
    c->x[0] = 0;
}

static void pt_getspecific(Ctx *c) {
    c->x[0] &= 0xffffffffu;
    handler("_ZN2nn2os11GetTlsValueENS0_7TlsSlotE")(c);
}

static void pt_setspecific(Ctx *c) {
    c->x[0] &= 0xffffffffu;
    handler("_ZN2nn2os11SetTlsValueENS0_7TlsSlotEm")(c);
    c->x[0] = 0;
}

static void os_AllocateMemoryBlock(Ctx *c) {
    size_t sz = (size_t)c->x[1];
    void *p = plat_alloc(sz);
    if (p) {
        wr64(c->x[0], P(p));
        c->x[0] = 0;
    } else {
        c->x[0] = 0x1003;
    }
}

static void os_FreeMemoryBlock(Ctx *c) {
    /* par de plat_alloc: munmap(p, size) no Linux, VirtualFree(MEM_RELEASE) no PE */
    plat_free((void *)(uintptr_t)c->x[0], (size_t)c->x[1]);
}

static void os_SetMemoryPermission(Ctx *c) {
    uint32_t perm = (uint32_t)c->x[2];
    int prot = perm == 3 ? PLAT_RW : perm == 1 ? PLAT_RO : PLAT_NONE;
    if (perm != 0 && perm != 1 && perm != 3) guest_trap("nn::os::SetMemoryPermission: invalid permission", c->x[30] - 4);

    cxxrt_mem_changed(c->x[0], c->x[1]);
    if (!plat_protect((void *)(uintptr_t)c->x[0], (size_t)c->x[1], prot)) {
        guest_trap("nn::os::SetMemoryPermission: mprotect failed", c->x[0]);
    }
    cxxrt_mem_changed(c->x[0], c->x[1]);
}

static void os_SetMemoryAttribute(Ctx *c) { (void)c; }

static void os_FreeAddressRegion2(Ctx *c) {
    uint64_t base = c->x[0];
    cxxrt_mem_changed(base, 0);
    VirtualFree((void *)(uintptr_t)base, 0, MEM_RELEASE);
    cxxrt_mem_changed(base, 0);
    c->x[0] = 0;
}

static void os_IsVammEnabled(Ctx *c) { c->x[0] = 1; }

static void install_mem_overrides(void) {
    sdk_host_override("pthread_once", pt_once);
    sdk_host_override("pthread_key_create", pt_key_create);
    sdk_host_override("pthread_getspecific", pt_getspecific);
    sdk_host_override("pthread_setspecific", pt_setspecific);
    sdk_host_override("_ZN2nn2os19AllocateMemoryBlockEPmm", os_AllocateMemoryBlock);
    sdk_host_override("_ZN2nn2os15FreeMemoryBlockEmm", os_FreeMemoryBlock);
    sdk_host_override("_ZN2nn2os19SetMemoryPermissionEmmNS0_16MemoryPermissionE", os_SetMemoryPermission);
    sdk_host_override("_ZN2nn2os18SetMemoryAttributeEmmNS0_15MemoryAttributeE", os_SetMemoryAttribute);
    sdk_host_override("_ZN2nn2os17FreeAddressRegionEm", os_FreeAddressRegion2);
    sdk_host_override("_ZN2nn2os29IsVirtualAddressMemoryEnabledEv", os_IsVammEnabled);
}

#include "sdklift_install.h"
static void install_lifted(void) {
    int n = (int)(sizeof sdk_install_names / sizeof sdk_install_names[0]);
    int ok = 0, skipped = 0;
    const char *off = getenv("WT_LIFT_INSTALL"), *skip = getenv("WT_LIFT_SKIP");
    if (!sdk_image_ready() || (off && atoi(off) == 0)) return;
    for (int i = 0; i < n; i++) {
        int skip_this = 0;
        if (!sdk_install_names[i][0]) continue;
        if (skip && skip[0]) {
            char buf[1024];
            snprintf(buf, sizeof buf, "%s", skip);
            for (char *t = strtok(buf, ","); t; t = strtok(NULL, ",")) {
                if (strstr(sdk_install_names[i], t)) skip_this = 1;
            }
        }
        if (skip_this) { skipped++; continue; }
        if (sdk_install(sdk_install_names[i])) ok++;
        else printf("sdklift: %s is in sdklift_install.h but was not lifted\n", sdk_install_names[i]);
    }
    printf("sdklift: %d host re-implementations replaced by real SDK code (%d kept by WT_LIFT_SKIP)\n", ok, skipped);
}

void register_sdk2_imports(void) {
    register_sdklift_imports();
    register_nnfsdir_imports();
    install_mem_overrides();
    install_lifted();
    nnnet_register_final();
    dump_unregistered();
    if (getenv("WT_SDK_SELFTEST")) {
        if (run_all_sdk_selftests) {
            run_all_sdk_selftests();
        }
    }
}
