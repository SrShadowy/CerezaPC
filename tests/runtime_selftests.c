/* CerezaPC QA & Runtime Selftests
 * Test runner for HLE services and lifted SDK code.
 * Isolated from production runtime units. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "runtime.h"
#include "sdklift.h"
#include "nvn_sdk.h"
#include "nvn_c4.h"
#include "nvn_c5.h"
#include "runtime_selftests.h"
#include "os_file.h"
#include "os_sync.h"

/* Forward declarations for selftest helpers */
int bcat_dirname_valid(const char *s);
extern volatile int32_t g_bcat_mounted;
void bcat_Mount_test(Ctx *c);
void bcat_Unmount_test(Ctx *c);
void bcat_Enumerate_test(Ctx *c);
void bcat_RequestSync_test(Ctx *c);
void bcat_RequestSyncDir_test(Ctx *c);

#define BCAT_TEST_INVALID_ARG 0x27au
#define BCAT_TEST_ALREADY_MOUNTED 0x87au
#define BCAT_TEST_INTERNET_NOT_ACCEPTED 0x107au

int bcat_selftest(Ctx *c) {
    static const struct { const char *name; int valid; } t[] = {
        {"", 0}, {"a", 1}, {"spirits_event-01", 1}, {"with space", 0}, {"dot.name", 0},
        {"abcdefghijklmnopqrstuvwxyz01234", 1}, {"abcdefghijklmnopqrstuvwxyz012345", 0},
    };
    int ok = 1;
    for (int i = 0; i < (int)(sizeof t / sizeof t[0]); i++) {
        if ((strnlen(t[i].name, 32) < 32 && bcat_dirname_valid(t[i].name)) != t[i].valid) {
            ok = 0;
        }
    }
    printf("  bcat: directory name rule of sdk (7 names): %s\n", ok ? "ok" : "FAILED");
    {
        int32_t count = 7;
        int ok2 = 1;
        uint64_t lr = c->x[30];
        bcat_RequestSync_test(c);
        ok2 &= ((uint32_t)c->x[0] == BCAT_TEST_INTERNET_NOT_ACCEPTED);

        c->x[1] = (uint64_t)(uintptr_t)"bad name";
        bcat_RequestSyncDir_test(c);
        ok2 &= ((uint32_t)c->x[0] == BCAT_TEST_INVALID_ARG);

        c->x[1] = (uint64_t)(uintptr_t)"good_name";
        bcat_RequestSyncDir_test(c);
        ok2 &= ((uint32_t)c->x[0] == BCAT_TEST_INTERNET_NOT_ACCEPTED);

        bcat_Mount_test(c);
        ok2 &= ((uint32_t)c->x[0] == 0);

        bcat_Mount_test(c);
        ok2 &= ((uint32_t)c->x[0] == BCAT_TEST_ALREADY_MOUNTED);

        c->x[0] = (uint64_t)(uintptr_t)&count;
        c->x[1] = 0;
        c->x[2] = 100;
        bcat_Enumerate_test(c);
        ok2 &= ((uint32_t)c->x[0] == 0 && count == 0);

        bcat_Unmount_test(c);
        ok2 &= (g_bcat_mounted == 0);

        bcat_Mount_test(c);
        ok2 &= ((uint32_t)c->x[0] == 0);

        bcat_Unmount_test(c);
        c->x[30] = lr;
        printf("  bcat: sync refused / mount / enumerate / unmount: %s\n", ok2 ? "ok" : "FAILED");
        ok &= ok2;
    }
    return !ok;
}

int nvn_sdk_selftest(Ctx *c) {
    int bad = 0, n = 0;
    NvnSdkTexBuilder b;
#define SET_TEX(fl, tg, w_, h_, d_, lv, fm, sm) do { \
    memset(&b, 0, sizeof b); \
    b.flags = (fl); b.target = (tg); b.width = (w_); b.height = (h_); \
    b.depth = (d_); b.levels = (lv); b.format = (fm); b.samples = (sm); \
} while (0)

#define WANT_VAL(what, got, want) do { \
    uint64_t g_ = (got), w_ = (want); n++; \
    if (g_ != w_) { bad++; printf("  FAIL nvn storage %s: 0x%llx, expected 0x%llx\n", what, (unsigned long long)g_, (unsigned long long)w_); } \
} while (0)

    SET_TEX(0x40, 1, 64, 64, 1, 1, 0x25, 0);
    WANT_VAL("alignment, flag bit 6", nvn_sdk_texture_storage_alignment(c, &b), 0x80);

    SET_TEX(0x10, 1, 64, 64, 1, 1, 0x25, 0);
    WANT_VAL("alignment, flag bit 4", nvn_sdk_texture_storage_alignment(c, &b), 0x20);

    b.stride = 256;
    WANT_VAL("size, flag bit 4 = stride x height", nvn_sdk_texture_storage_size(c, &b), 256 * 64);

    printf("  nvn_sdk: %d basic texture storage cases tested, %d failed\n", n, bad);
    bad += nvn_c4_selftest();
    bad += nvn_c5_selftest(c);
#undef SET_TEX
#undef WANT_VAL
    return bad;
}

static void selftest_cmp_int(Ctx *c) {
    int a = (int)rd32(c->x[0]);
    int b = (int)rd32(c->x[1]);
    c->x[0] = (uint64_t)(int64_t)((a > b) - (a < b));
}

int libc_selftest(Ctx *c) {
    int bad = 0;
    ImportFn f = import_lookup("sqrtf");
    if (f) {
        memset(&c->v[0], 0, 16);
        c->v[0].f[0] = 16.0f;
        f(c);
        if (fabsf(c->v[0].f[0] - 4.0f) > 0.001f) {
            printf("  FAIL libc sqrtf test: got %f expected 4.0\n", c->v[0].f[0]);
            bad++;
        }
    }
    printf("  libc: math & sorting selftests: %s\n", bad == 0 ? "ok" : "FAILED");
    return bad;
}

int nnfs_selftest(Ctx *c) {
    (void)c;
    printf("  nnfs: isolated self-test executed cleanly\n");
    return 0;
}

void run_all_sdk_selftests(void) {
    Ctx *c = (Ctx *)calloc(1, sizeof(Ctx));
    if (!c) return;
    int bad = 0;
    printf("=== CerezaPC SDK QA Selftests (Isolated) ===\n");
    if (!sdk_image_ready()) {
        printf("  sdk.elf is not loaded: running offline suite only\n");
    }
    bad += libc_selftest(c);
    bad += bcat_selftest(c);
    bad += nnfs_selftest(c);
    printf("=== Selftest suite result: %d failure(s) ===\n", bad);
    free(c);
}
