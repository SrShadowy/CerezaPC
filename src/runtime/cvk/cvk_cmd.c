/*
 * CerezaPC cvk — NVN command buffers: recording, and the entry points not implemented yet ("pending").
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * A command buffer is a byte stream of CvkOp headers, each followed by its blob. nvnCommandBufferEndRecording returns
 * the command buffer's own guest address as the handle (the content of its last recording), as the game expects.
 * A pending entry accepts the call, does nothing and is counted by name: cvk_report lists what is still missing.
 */
#include <stdlib.h>
#include <string.h>

#include "cvk_ops.h"

CvkCmdBuf *cvk_cmd_of(uint64_t guest) {
    return (CvkCmdBuf *)nvn_hobj(guest, CVK_K_CMD);
}

static void rec(CvkCmdBuf *cb, uint32_t op, const uint64_t *a, int na, const void *blob, uint32_t nblob) {
    if (!cb || !cb->recording) return;
    size_t need = sizeof(CvkOp) + ((nblob + 7u) & ~7u);
    if (cb->len + need > cb->cap) {
        size_t cap = cb->cap ? cb->cap * 2 : 4096;
        while (cap < cb->len + need) cap *= 2;
        uint8_t *d = realloc(cb->data, cap);
        if (!d) return;
        cb->data = d;
        cb->cap = cap;
    }
    CvkOp *o = (CvkOp *)(cb->data + cb->len);
    memset(o, 0, sizeof *o);
    o->op = op;
    o->blob = nblob;
    for (int i = 0; i < na && i < 6; i++) o->a[i] = a[i];
    if (nblob) memcpy(o + 1, blob, nblob);
    cb->len += need;
}

/* ---- lifecycle */
static void cmd_initialize(Ctx *c) { nvn_hnew(A0, CVK_K_CMD, sizeof(CvkCmdBuf)); RET(1); }

static void cmd_begin(Ctx *c) {
    CvkCmdBuf *cb = cvk_cmd_of(A0);
    if (!cb) return;
    cb->len = 0;
    cb->recording = 1;
}

static void cmd_end(Ctx *c) {
    CvkCmdBuf *cb = cvk_cmd_of(A0);
    if (cb) cb->recording = 0;
    RET(A0);
}

static void cmd_is_recording(Ctx *c) { CvkCmdBuf *cb = cvk_cmd_of(A0); RET(cb ? cb->recording : 0); }

static void cmd_call(Ctx *c) {                           /* (cmd, count, const NVNcommandHandle *): Call and Copy */
    uint32_t n = (uint32_t)A1;
    if (A2 < 0x1000 || n == 0 || n > 4096) return;
    uint64_t a[1] = {n};
    rec(cvk_cmd_of(A0), CVK_OP_CALL, a, 1, (const void *)(uintptr_t)A2, n * 8u);
}

/* ---- render targets and clears */

static void cmd_set_rts(Ctx *c) {                        /* (cmd, count, NVNtexture **, NVNtextureView **, depth, dview) */
    CvkRtsBlob b;
    memset(&b, 0, sizeof b);
    b.count = (int)A1 < 8 ? (int)A1 : 8;
    for (int i = 0; i < b.count && A2 >= 0x1000; i++) {
        b.col[i] = cvk_tex_of(rd64(A2 + (uint64_t)i * 8));
        uint64_t vp = A3 >= 0x1000 ? rd64(A3 + (uint64_t)i * 8) : 0;
        if (vp >= 0x1000) {
            b.cview[i] = *(const NvnVkTexView *)(uintptr_t)vp;
            b.has_cview[i] = 1;
        }
    }
    b.depth = cvk_tex_of(c->x[4]);
    if (c->x[5] >= 0x1000) {
        b.dview = *(const NvnVkTexView *)(uintptr_t)c->x[5];
        b.has_dview = 1;
    }
    rec(cvk_cmd_of(A0), CVK_OP_SET_RTS, NULL, 0, &b, sizeof b);
}

static void cmd_clear_color(Ctx *c) {                    /* (cmd, index, const float/int/uint *color, mask) */
    if (A2 < 0x1000) return;
    uint64_t a[2] = {A1, A3};
    rec(cvk_cmd_of(A0), CVK_OP_CLEAR_COLOR, a, 2, (const void *)(uintptr_t)A2, 16);
}

static void cmd_clear_ds(Ctx *c) {                       /* (cmd, float depth [v0], depthMask, stencil, stencilMask) */
    uint32_t depth_bits;
    memcpy(&depth_bits, &c->v[0].f[0], 4);
    uint64_t a[4] = {depth_bits, A1, A2, A3};
    rec(cvk_cmd_of(A0), CVK_OP_CLEAR_DS, a, 4, NULL, 0);
}

/* ---- Maxwell-only hints (tiled cache, color reduction, ZCull save / restore): no Vulkan equivalent, no effect */
static void cmd_hint(Ctx *c) { (void)c; }

/* ---- pending: accepted, counted, no effect yet (the milestone that implements each is in the plan) */
#define CVK_PENDING_LIST(X) \
    X(nvnCommandBufferBindProgram) X(nvnCommandBufferBindVertexBuffer) X(nvnCommandBufferBindVertexBuffers) \
    X(nvnCommandBufferBindUniformBuffer) X(nvnCommandBufferBindUniformBuffers) X(nvnCommandBufferBindUniformBuffersDeferred) \
    X(nvnCommandBufferBindStorageBuffer) X(nvnCommandBufferBindStorageBuffers) X(nvnCommandBufferBindStorageBuffersDeferred) \
    X(nvnCommandBufferBindTexture) X(nvnCommandBufferBindTextures) X(nvnCommandBufferBindTexturesDeferred) \
    X(nvnCommandBufferBindSeparateTexture) X(nvnCommandBufferBindSeparateTextures) X(nvnCommandBufferBindSeparateTexturesDeferred) \
    X(nvnCommandBufferBindSeparateSampler) X(nvnCommandBufferBindSeparateSamplers) X(nvnCommandBufferBindSeparateSamplersDeferred) \
    X(nvnCommandBufferBindImage) X(nvnCommandBufferBindImages) X(nvnCommandBufferBindImagesDeferred) \
    X(nvnCommandBufferBindBlendState) X(nvnCommandBufferBindChannelMaskState) X(nvnCommandBufferBindColorState) \
    X(nvnCommandBufferBindDepthStencilState) X(nvnCommandBufferBindMultisampleState) X(nvnCommandBufferBindPolygonState) \
    X(nvnCommandBufferBindVertexAttribState) X(nvnCommandBufferBindVertexStreamState) \
    X(nvnCommandBufferSetViewport) X(nvnCommandBufferSetViewports) X(nvnCommandBufferSetScissor) X(nvnCommandBufferSetScissors) \
    X(nvnCommandBufferSetDepthRange) X(nvnCommandBufferSetDepthRanges) X(nvnCommandBufferSetTexturePool) \
    X(nvnCommandBufferSetSamplerPool) X(nvnCommandBufferSetBlendColor) X(nvnCommandBufferSetAlphaRef) \
    X(nvnCommandBufferSetStencilRef) X(nvnCommandBufferSetStencilMask) X(nvnCommandBufferSetStencilValueMask) \
    X(nvnCommandBufferSetLineWidth) X(nvnCommandBufferSetDepthClamp) X(nvnCommandBufferSetPolygonOffsetClamp) \
    X(nvnCommandBufferSetPrimitiveRestart) X(nvnCommandBufferSetDepthBounds) X(nvnCommandBufferSetCopyRowStride) \
    X(nvnCommandBufferSetCopyImageStride) X(nvnCommandBufferSetShaderScratchMemory) \
    X(nvnCommandBufferDrawArrays) X(nvnCommandBufferDrawElements) X(nvnCommandBufferDrawArraysInstanced) \
    X(nvnCommandBufferDrawElementsBaseVertex) X(nvnCommandBufferDrawElementsInstanced) X(nvnCommandBufferDispatchCompute) \
    X(nvnCommandBufferBarrier) X(nvnCommandBufferFenceSync) X(nvnCommandBufferWaitSync) \
    X(nvnCommandBufferCopyBufferToBuffer) X(nvnCommandBufferCopyBufferToTexture) X(nvnCommandBufferCopyTextureToTexture) \
    X(nvnCommandBufferCopyTextureToBuffer) X(nvnCommandBufferClearBuffer) X(nvnCommandBufferClearTexture) \
    X(nvnCommandBufferClearTexturei) X(nvnCommandBufferClearTextureui) X(nvnCommandBufferUpdateUniformBuffer) \
    X(nvnTextureWriteTexels) X(nvnTextureWriteTexelsStrided) X(nvnTextureFlushTexels) X(nvnTextureReadTexels) \
    X(nvnTextureInvalidateTexels)

enum {
#define X(n) PEND_##n,
    CVK_PENDING_LIST(X)
#undef X
    PEND_COUNT
};
static long g_pend[PEND_COUNT];
static const char *const g_pend_name[PEND_COUNT] = {
#define X(n) #n,
    CVK_PENDING_LIST(X)
#undef X
};
#define X(n) static void pend_##n(Ctx *c) { (void)c; __atomic_fetch_add(&g_pend[PEND_##n], 1, __ATOMIC_RELAXED); }
CVK_PENDING_LIST(X)
#undef X
static const ImportFn g_pend_fn[PEND_COUNT] = {
#define X(n) pend_##n,
    CVK_PENDING_LIST(X)
#undef X
};

ImportFn cvk_pick_pending(const char *name) {
    for (int i = 0; i < PEND_COUNT; i++) {
        if (strcmp(name, g_pend_name[i]) == 0) return g_pend_fn[i];
    }
    return NULL;
}

void cvk_pending_report(FILE *out) {
    int shown = 0;
    for (int i = 0; i < PEND_COUNT; i++) {
        if (!g_pend[i]) continue;
        fprintf(out, "%s  %s %ld", shown++ ? "," : "cvk: pending (called, not implemented yet):", g_pend_name[i] + 3, g_pend[i]);
    }
    fprintf(out, "%s\n", shown ? "" : "cvk: no pending entry was called");
}

ImportFn cvk_pick_cmd(const char *name) {
    static const struct { const char *n; ImportFn fn; } tab[] = {
        {"nvnCommandBufferInitialize", cmd_initialize}, {"nvnCommandBufferBeginRecording", cmd_begin},
        {"nvnCommandBufferEndRecording", cmd_end}, {"nvnCommandBufferIsRecording", cmd_is_recording},
        {"nvnCommandBufferCallCommands", cmd_call}, {"nvnCommandBufferCopyCommands", cmd_call},
        {"nvnCommandBufferSetRenderTargets", cmd_set_rts}, {"nvnCommandBufferClearColor", cmd_clear_color},
        {"nvnCommandBufferClearColori", cmd_clear_color}, {"nvnCommandBufferClearColorui", cmd_clear_color},
        {"nvnCommandBufferClearDepthStencil", cmd_clear_ds},
        {"nvnCommandBufferSetTiledCacheAction", cmd_hint}, {"nvnCommandBufferSetTiledCacheTileSize", cmd_hint},
        {"nvnCommandBufferSetColorReductionEnable", cmd_hint}, {"nvnCommandBufferSetColorReductionThresholds", cmd_hint},
        {"nvnCommandBufferSaveZCullData", cmd_hint}, {"nvnCommandBufferRestoreZCullData", cmd_hint},
    };
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++) {
        if (strcmp(name, tab[i].n) == 0) return tab[i].fn;
    }
    return NULL;
}
