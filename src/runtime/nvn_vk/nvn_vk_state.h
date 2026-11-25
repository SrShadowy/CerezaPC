/*
 * CerezaPC NVN Vulkan 1.3 Backend — State & Builders Header
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 120 lines.
 */

#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "runtime.h"
#include "hostrt.h"

enum {
    K_NVN_TPOOL = 0x5054564e,
    K_NVN_SPOOL = 0x5053564e
};

typedef struct NvnVkTexBuilder {
    int32_t flags, target, format, width, height, depth, levels, samples, dsmode, has_layout;
    uint8_t swz[4], layout[8];
    uint64_t pool, offset, packaged;
    int64_t stride;
    uint32_t glname;
} NvnVkTexBuilder;

typedef struct NvnVkTexView {
    uint8_t set, target, dsmode, pad;
    uint16_t format;
    int16_t lvl0, nlvl, lay0, nlay;
    uint8_t swz[4];
} NvnVkTexView;

typedef struct NvnVkSamplerParams {
    uint8_t min, mag, ws, wt, wr, cmode, cfunc, reduction;
    float lodmin, lodmax, bias, aniso, border[4];
    uint8_t border_kind, pad[3];
    float lod_snap;
} NvnVkSamplerParams;

static inline void *nvn_hnew(uint64_t g, uint32_t kind, size_t size) {
    void *p = calloc(1, size);
    wr64(g, (uint64_t)(uintptr_t)p);
    wr32(g + 8, kind);
    return p;
}

static inline void *nvn_hobj(uint64_t g, uint32_t kind) {
    return (g >= 0x1000 && rd32(g + 8) == kind) ? (void *)(uintptr_t)rd64(g) : NULL;
}

#ifdef __cplusplus
extern "C" {
#endif
ImportFn nvn_vk_pick_state(const char *name);
ImportFn nvn_vk_pick_builder(const char *name);
#ifdef __cplusplus
}
#endif
