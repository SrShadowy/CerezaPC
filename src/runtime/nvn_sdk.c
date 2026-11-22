/* [witchtime] NVN texture storage rules answered by SDK's own code, ported to Bayonetta 3's sdk.
 * Linux First: zero <windows.h> leakage. Primitives via os_sync.h.
 * Selftest harness isolated in tests/runtime_selftests.c. */
#include <stdio.h>
#include <string.h>
#include "sdklift.h"
#include "nvn_sdk.h"
#include "nvn_c4.h"
#include "nvn_c5.h"
#include "nvn_sdk_addrs.h"
#include "os_sync.h"

#define SDK(a) (SDK_BASE + (uint64_t)(a))
#define P(v) ((uint64_t)(uintptr_t)(v))
#define FMT_REC 0x30ull

static uint8_t g_dev[0x1c00];                 /* NVNdevice model */
static uint64_t g_gpu_dev[0x100 / 8];         /* NvRmNvgpuDevice: vtable, HAL object at +0xf0 */
static uint64_t g_hal[0x38 / 8];              /* NvRmGpu_HwHalFunctions_GM200_Base */
static volatile int32_t g_state;              /* 0 not built, 1 building, 2 ready */

static void build_model(void) {
    if (!sdk_image_ready()) {
        printf("\nnvn_sdk: sdk.elf is not mapped; texture storage rules cannot be answered without it.\n");
        report_and_exit(3);
    }
    g_hal[0] = SDK(SDKA_vt_hal_gm200);
    g_hal[1] = SDK(SDKA_chip_descriptor);
    g_gpu_dev[0] = SDK(SDKA_vt_nvgpu_device);
    g_gpu_dev[0xf0 / 8] = P(g_hal);
    *(uint32_t *)(g_dev + 0xcc) = 0x10000;
    *(uint64_t *)(g_dev + 0x998) = P(g_gpu_dev);
    *(uint32_t *)(g_dev + 0x1a10) = 0;
    *(uint32_t *)(g_dev + 0x1a14) = 0;
    *(uint32_t *)(g_dev + 0x1b30) = 0;
    g_dev[0x1b34] = 1;
}

static void model(void) {
    for (;;) {
        int32_t s = os_atomic_cmpxchg32(&g_state, 0, 1);
        if (s == 2) return;
        if (s == 0) {
            build_model();
            __atomic_store_n(&g_state, 2, __ATOMIC_SEQ_CST);
            return;
        }
        os_yield();
    }
}

static const uint8_t *fmt_rec(uint32_t format) {
    return (const uint8_t *)(uintptr_t)(SDK(SDKA_format_table) + FMT_REC * (format < SDKA_format_count ? format : 0));
}

static void real_builder(uint8_t *rb, const NvnSdkTexBuilder *b) {
    memset(rb, 0, 0x80);
    *(uint64_t *)(rb + 8) = P(g_dev);
    *(uint32_t *)(rb + 0x20) = b->flags;
    *(uint32_t *)(rb + 0x24) = b->target;
    *(uint32_t *)(rb + 0x28) = b->width;
    *(uint32_t *)(rb + 0x2c) = b->height;
    *(uint32_t *)(rb + 0x30) = b->depth;
    *(uint32_t *)(rb + 0x34) = b->levels;
    *(uint32_t *)(rb + 0x38) = b->format;
    *(uint32_t *)(rb + 0x3c) = b->samples;
    if (b->has_layout) {
        *(uint16_t *)(rb + 0x54) = (uint16_t)(1u | ((b->layout & 0xfffu) << 4));
    }
    *(uint32_t *)(rb + 0x58) = b->stride;
    *(uint32_t *)(rb + 0x5c) = b->glname;
}

static uint64_t run(Ctx *c, uint64_t fn, const NvnSdkTexBuilder *b, uint64_t x1) {
    uint8_t rb[0x80];
    model();
    real_builder(rb, b);
    c->x[0] = P(rb);
    c->x[1] = x1;
    sdk_dispatch(c, SDK(fn));
    return c->x[0];
}

uint64_t nvn_sdk_texture_storage_alignment(Ctx *c, const NvnSdkTexBuilder *b) {
    return run(c, SDKA_nvnTextureBuilderGetStorageAlignment, b, 0);
}

uint64_t nvn_sdk_texture_storage_size(Ctx *c, const NvnSdkTexBuilder *b) {
    return run(c, SDKA_nvnTextureBuilderGetStorageSize, b, 0);
}

uint32_t nvn_sdk_texture_storage_class(Ctx *c, const NvnSdkTexBuilder *b) {
    return (uint32_t)run(c, SDKA_nvnTextureBuilderGetStorageClass, b, 0);
}

uint32_t nvn_sdk_texture_raw_storage_class(Ctx *c, const NvnSdkTexBuilder *b) {
    return (uint32_t)run(c, SDKA_nvnTextureBuilderGetRawStorageClass, b, 0);
}

void nvn_sdk_texture_sparse_layout(Ctx *c, const NvnSdkTexBuilder *b, uint32_t out[4]) {
    run(c, SDKA_nvnTextureBuilderGetSparseTileLayout, b, P(out));
}

static int real_texture(Ctx *c, uint8_t *rt, uint8_t *rb, const NvnSdkTexBuilder *b) {
    if (b->glname) return 0;
    model();
    real_builder(rb, b);
    memset(rt, 0, 0xc0);
    const uint8_t *fr = fmt_rec(b->format);
    *(uint64_t *)(rt + 8) = P(g_dev);
    *(uint64_t *)(rt + 0x18) = (uint64_t)(b->levels & 0xff) << 48 | (uint64_t)(b->samples & 0xff) << 56;
    *(uint64_t *)(rt + 0x20) = b->width | (uint64_t)(b->height & 0xffff) << 32 | (uint64_t)(b->depth & 0xffff) << 48;
    uint64_t h = (b->flags & 0xffffu) | (uint64_t)(b->format & 0x1ff) << 16 | (uint64_t)(b->target & 0x7f) << 25 |
                 (uint64_t)(fr[0xe] != 0) << 46 | (uint64_t)(fr[0xf] != 0) << 47;
    memcpy(rt + 0x28, &h, 6);
    c->x[0] = P(rt + 0x48);
    c->x[1] = P(rb);
    sdk_dispatch(c, SDK(SDKA_texture_layout));
    return 1;
}

static uint64_t run_tex(Ctx *c, uint64_t fn, const NvnSdkTexBuilder *b, uint64_t x1, int *ok) {
    uint8_t rb[0x80], rt[0xc0];
    *ok = real_texture(c, rt, rb, b);
    if (!*ok) return 0;
    c->x[0] = P(rt);
    c->x[1] = x1;
    sdk_dispatch(c, SDK(fn));
    return c->x[0];
}

int nvn_sdk_tex_storage_class(Ctx *c, const NvnSdkTexBuilder *b, uint32_t *out) {
    int ok = 0;
    *out = (uint32_t)run_tex(c, SDKA_nvnTextureGetStorageClass, b, 0, &ok);
    return ok;
}

int nvn_sdk_tex_raw_storage_class(Ctx *c, const NvnSdkTexBuilder *b, uint32_t *out) {
    int ok = 0;
    *out = (uint32_t)run_tex(c, SDKA_nvnTextureGetRawStorageClass, b, 0, &ok);
    return ok;
}

int nvn_sdk_tex_sparse_layout(Ctx *c, const NvnSdkTexBuilder *b, uint32_t out[4]) {
    int ok = 0;
    run_tex(c, SDKA_nvnTextureGetSparseTileLayout, b, P(out), &ok);
    return ok;
}

int nvn_sdk_tex_storage_size(Ctx *c, const NvnSdkTexBuilder *b, uint32_t *out) {
    int ok = 0;
    *out = (uint32_t)run_tex(c, SDKA_nvnTextureGetStorageSize, b, 0, &ok);
    return ok;
}

int nvn_sdk_format_known(uint32_t format) {
    model();
    return format < SDKA_format_count && (fmt_rec(format)[0] & 1);
}
