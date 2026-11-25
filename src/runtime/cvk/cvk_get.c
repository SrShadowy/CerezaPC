/*
 * CerezaPC cvk — the rest of the NVN surface: queries of state objects, views, pools and builders; events; timestamps;
 * and the entries that have no effect here (debug labels and markers, checkpoints, hints, syncs of a queue that runs
 * synchronously). With them, every name the game fetches has an answer.
 * Linux First: POSIX / C11. Budget: <= 350 lines (domain module).
 *
 * State object layouts: nvn_vk_state.c (the setters): blend {target, src, dst, src alpha, dst alpha, op, op alpha},
 * color {blend enables, logic op, alpha test}, channel mask (4 bits per target), polygon {cull, face, mode, offsets},
 * depth-stencil bit fields, multisample {enable, a2c, dither, -, samples, raster samples}.
 */
#include <string.h>
#include <time.h>

#include "cvk_internal.h"
#include "nvn_sdk.h"

#define G8(a, o) rd8((a) + (o))
#define OUT32(p, v) do { if ((p) >= 0x1000) wr32((p), (uint32_t)(v)); } while (0)
#define OUT8(p, v) do { if ((p) >= 0x1000) wr8((p), (uint8_t)(v)); } while (0)
#define OUT64(p, v) do { if ((p) >= 0x1000) wr64((p), (uint64_t)(v)); } while (0)

static void g_nop(Ctx *c) { (void)c; }
static void g_zero(Ctx *c) { RET(0); }
static void g_one(Ctx *c) { RET(1); }

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* ---- fixed-function state objects */
static void blend_target(Ctx *c) { RET(G8(A0, 0) & 7); }
static void blend_func(Ctx *c) { OUT32(A1, G8(A0, 1)); OUT32(A2, G8(A0, 2)); OUT32(A3, G8(A0, 3)); OUT32(c->x[4], G8(A0, 4)); }
static void blend_eq(Ctx *c) { OUT32(A1, G8(A0, 5)); OUT32(A2, G8(A0, 6)); }
static void color_blend_enable(Ctx *c) { RET(A1 < 8 ? (G8(A0, 0) >> A1) & 1 : 0); }
static void color_logic_op(Ctx *c) { RET(G8(A0, 1)); }
static void color_alpha_test(Ctx *c) { RET(G8(A0, 2)); }
static void chanmask_get(Ctx *c) {                       /* (state, target, bool *r, *g, *b, *a) */
    uint32_t m = A1 < 8 ? (rd32(A0) >> (4 * A1)) & 15 : 0;
    OUT8(A2, m & 1);
    OUT8(A3, (m >> 1) & 1);
    OUT8(c->x[4], (m >> 2) & 1);
    OUT8(c->x[5], (m >> 3) & 1);
}
static void poly_cull(Ctx *c) { RET(G8(A0, 0)); }
static void poly_face(Ctx *c) { RET(G8(A0, 1)); }
static void poly_mode(Ctx *c) { RET(G8(A0, 2)); }
static void poly_offsets(Ctx *c) { RET(G8(A0, 3)); }
static void ds_depth_test(Ctx *c) { RET(rd64(A0) & 1); }
static void ds_depth_write(Ctx *c) { RET((rd64(A0) >> 1) & 1); }
static void ds_stencil_test(Ctx *c) { RET((rd64(A0) >> 2) & 1); }
static void ds_depth_func(Ctx *c) { RET((rd64(A0) >> 4) & 15); }
static void ds_stencil_func(Ctx *c) { RET((rd64(A0) >> (A1 == 2 ? 12 : 8)) & 15); }   /* face 1 front, 2 back */
static void ds_stencil_op(Ctx *c) {                      /* (state, face, *fail, *depth fail, *depth pass) */
    uint64_t d = rd64(A0);
    int base = A1 == 2 ? 28 : 16;
    OUT32(A2, (d >> base) & 15);
    OUT32(A3, (d >> (base + 4)) & 15);
    OUT32(c->x[4], (d >> (base + 8)) & 15);
}
static void ms_raster_samples(Ctx *c) { RET(G8(A0, 5)); }
static void ms_grid(Ctx *c) { OUT32(A1, 1); OUT32(A2, 1); }

/* ---- texture views and textures */
#define TV(a) ((const NvnVkTexView *)(uintptr_t)(a))
static void view_levels(Ctx *c) { OUT32(A1, TV(A0)->lvl0); OUT32(A2, TV(A0)->nlvl); RET(TV(A0)->set & 1); }
static void view_layers(Ctx *c) { OUT32(A1, TV(A0)->lay0); OUT32(A2, TV(A0)->nlay); RET((TV(A0)->set >> 1) & 1); }
static void view_format(Ctx *c) { OUT32(A1, TV(A0)->format); RET((TV(A0)->set >> 2) & 1); }
static void view_swizzle(Ctx *c) {
    for (int i = 0; i < 4; i++) OUT32(c->x[1 + i], TV(A0)->swz[i]);
    RET((TV(A0)->set >> 3) & 1);
}
static void view_dsmode(Ctx *c) { OUT32(A1, TV(A0)->dsmode); RET((TV(A0)->set >> 4) & 1); }
static void view_target(Ctx *c) { OUT32(A1, TV(A0)->target); RET((TV(A0)->set >> 5) & 1); }
static void view_compare(Ctx *c) { RET(A0 >= 0x1000 && A1 >= 0x1000 && !memcmp(TV(A0), TV(A1), sizeof(NvnVkTexView))); }

static void tex_compare(Ctx *c) {
    CvkTex *a = cvk_tex_of(A0), *b = cvk_tex_of(A1);
    RET(a && b && (a == b || !memcmp(&a->b, &b->b, sizeof a->b)));
}

static uint32_t storage_class(Ctx *c, const NvnVkTexBuilder *b) {
    NvnSdkTexBuilder r;
    memset(&r, 0, sizeof r);
    r.flags = (uint32_t)b->flags;
    r.target = (uint32_t)b->target;
    r.width = (uint32_t)b->width;
    r.height = (uint32_t)b->height;
    r.depth = (uint32_t)b->depth;
    r.levels = (uint32_t)b->levels;
    r.format = (uint32_t)b->format;
    r.samples = (uint32_t)b->samples;
    r.stride = (uint32_t)b->stride;
    r.has_layout = (uint32_t)b->has_layout;
    memcpy(&r.layout, b->layout, 4);
    return nvn_sdk_texture_storage_class(c, &r);
}
#define TB(a) ((NvnVkTexBuilder *)(uintptr_t)(a))
static void tex_storage_class(Ctx *c) { CvkTex *t = cvk_tex_of(A0); RET(t ? storage_class(c, &t->b) : 0); }
static void texb_storage_class(Ctx *c) { RET(storage_class(c, TB(A0))); }
static void texb_samples(Ctx *c) { RET(TB(A0)->samples); }
static void texb_gl_name(Ctx *c) { RET(TB(A0)->glname); }
static void texb_set_gl_name(Ctx *c) { TB(A0)->glname = (uint32_t)A1; }
static void sparse_layout(Ctx *c) { if (A1 >= 0x1000) memset((void *)(uintptr_t)A1, 0, 16); RET(0); }
static void get_device(Ctx *c) { RET(cvk_device_guest()); }

/* ---- pools, builders */
static void tpool_pool(Ctx *c) { CvkTexPool *p = nvn_hobj(A0, CVK_K_TPOOL); RET(p ? p->pool : 0); }
static void tpool_offset(Ctx *c) { CvkTexPool *p = nvn_hobj(A0, CVK_K_TPOOL); RET(p ? p->offset : 0); }
static void tpool_size(Ctx *c) { CvkTexPool *p = nvn_hobj(A0, CVK_K_TPOOL); RET(p ? p->count : 0); }
static void spool_pool(Ctx *c) { CvkSmpPool *p = nvn_hobj(A0, CVK_K_SPOOL); RET(p ? p->pool : 0); }
static void spool_offset(Ctx *c) { CvkSmpPool *p = nvn_hobj(A0, CVK_K_SPOOL); RET(p ? p->offset : 0); }
static void spool_size(Ctx *c) { CvkSmpPool *p = nvn_hobj(A0, CVK_K_SPOOL); RET(p ? p->count : 0); }
static void smpb_lod_snap(Ctx *c) { c->v[0].f[0] = ((const NvnVkSamplerParams *)(uintptr_t)A0)->lod_snap; }
static void qb_memory(Ctx *c) { RET(rd64(A0)); }
static void qb_memory_size(Ctx *c) { RET(rd64(A0 + 8)); }

/* ---- command buffers: memory is the host's own here; plenty is free */
#define CVK_CMD_MEMORY (16u << 20)
static void cmd_mem_size(Ctx *c) { RET(CVK_CMD_MEMORY); }
static void cmd_mem_free(Ctx *c) { RET(CVK_CMD_MEMORY); }
static void cmd_get_callback(Ctx *c) { CvkCmdBuf *cb = cvk_cmd_of(A0); RET(cb ? cb->mem_callback : 0); }
static void cmd_get_callback_data(Ctx *c) { CvkCmdBuf *cb = cvk_cmd_of(A0); RET(cb ? cb->mem_callback_data : 0); }
static void cmd_set_callback(Ctx *c) { CvkCmdBuf *cb = cvk_cmd_of(A0); if (cb) cb->mem_callback = A1; }
static void cmd_set_callback_data(Ctx *c) { CvkCmdBuf *cb = cvk_cmd_of(A0); if (cb) cb->mem_callback_data = A1; }

/* ---- events: a 32-bit word in a memory pool (builder {pool, offset}) */
typedef struct { uint64_t pool, offset, addr; } CvkEvent;
static void evb_defaults(Ctx *c) { wr64(A0, 0); wr64(A0 + 8, 0); }
static void evb_storage(Ctx *c) { wr64(A0, A1); wr64(A0 + 8, A2); }
static void evb_get_storage(Ctx *c) { OUT64(A1, rd64(A0)); OUT64(A2, rd64(A0 + 8)); }
static void evb_pool(Ctx *c) { RET(rd64(A0)); }
static void evb_offset(Ctx *c) { RET(rd64(A0 + 8)); }
static void ev_initialize(Ctx *c) {
    CvkEvent *e = nvn_hnew(A0, CVK_K_EVENT, sizeof *e);
    uint64_t mem = 0, size = 0;
    e->pool = rd64(A1);
    e->offset = rd64(A1 + 8);
    if (e->pool >= 0x1000 && nvn_pool_range(e->pool, &mem, &size) && e->offset + 4 <= size) e->addr = mem + e->offset;
    RET(e->addr != 0);
}
uint64_t cvk_event_storage(uint64_t event) {
    CvkEvent *e = event >= 0x1000 ? nvn_hobj(event, CVK_K_EVENT) : NULL;
    return e ? e->addr : 0;
}
static void ev_value(Ctx *c) { uint64_t a = cvk_event_storage(A0); RET(a ? rd32(a) : 0); }
static void ev_signal(Ctx *c) {                          /* (event, mode 0 write / 1 add, value) */
    uint64_t a = cvk_event_storage(A0);
    if (a) wr32(a, A1 ? rd32(a) + (uint32_t)A2 : (uint32_t)A2);
}
static void ev_pool(Ctx *c) { CvkEvent *e = nvn_hobj(A0, CVK_K_EVENT); RET(e ? e->pool : 0); }
static void ev_offset(Ctx *c) { CvkEvent *e = nvn_hobj(A0, CVK_K_EVENT); RET(e ? e->offset : 0); }

/* ---- device */
static uint32_t g_domain;
static void dev_domain(Ctx *c) { RET(__atomic_add_fetch(&g_domain, 1, __ATOMIC_RELAXED)); }
static void dev_now_ns(Ctx *c) { RET(now_ns()); }
static void dev_ts_ns(Ctx *c) { RET(A1 >= 0x1000 ? rd64(A1 + 8) : 0); }   /* counters hold nanoseconds (cvk_xfer.c) */

ImportFn cvk_pick_get(const char *name) {
    static const struct { const char *n; ImportFn fn; } tab[] = {
        {"nvnBlendStateGetBlendTarget", blend_target}, {"nvnBlendStateGetBlendFunc", blend_func},
        {"nvnBlendStateGetBlendEquation", blend_eq}, {"nvnBlendStateGetAdvancedMode", g_zero},
        {"nvnBlendStateGetAdvancedOverlap", g_zero}, {"nvnBlendStateGetAdvancedPremultipliedSrc", g_one},
        {"nvnBlendStateGetAdvancedNormalizedDst", g_one}, {"nvnBlendStateSetAdvancedOverlap", g_nop},
        {"nvnBlendStateSetAdvancedPremultipliedSrc", g_nop}, {"nvnBlendStateSetAdvancedNormalizedDst", g_nop},
        {"nvnColorStateGetBlendEnable", color_blend_enable}, {"nvnColorStateGetLogicOp", color_logic_op},
        {"nvnColorStateGetAlphaTest", color_alpha_test}, {"nvnChannelMaskStateGetChannelMask", chanmask_get},
        {"nvnPolygonStateGetCullFace", poly_cull}, {"nvnPolygonStateGetFrontFace", poly_face},
        {"nvnPolygonStateGetPolygonMode", poly_mode}, {"nvnPolygonStateGetPolygonOffsetEnables", poly_offsets},
        {"nvnDepthStencilStateGetDepthTestEnable", ds_depth_test}, {"nvnDepthStencilStateGetDepthWriteEnable", ds_depth_write},
        {"nvnDepthStencilStateGetStencilTestEnable", ds_stencil_test}, {"nvnDepthStencilStateGetDepthFunc", ds_depth_func},
        {"nvnDepthStencilStateGetStencilFunc", ds_stencil_func}, {"nvnDepthStencilStateGetStencilOp", ds_stencil_op},
        {"nvnMultisampleStateGetRasterSamples", ms_raster_samples}, {"nvnMultisampleStateGetSampleLocationsGrid", ms_grid},
        {"nvnMultisampleStateGetCoverageModulationMode", g_zero}, {"nvnMultisampleStateGetCoverageToColorEnable", g_zero},
        {"nvnMultisampleStateGetCoverageToColorOutput", g_zero}, {"nvnMultisampleStateGetSampleLocationsEnable", g_zero},
        {"nvnMultisampleStateGetSampleLocationsGridEnable", g_zero},
        {"nvnTextureViewGetLevels", view_levels}, {"nvnTextureViewGetLayers", view_layers},
        {"nvnTextureViewGetFormat", view_format}, {"nvnTextureViewGetSwizzle", view_swizzle},
        {"nvnTextureViewGetDepthStencilMode", view_dsmode}, {"nvnTextureViewGetTarget", view_target},
        {"nvnTextureViewCompare", view_compare}, {"nvnTextureCompare", tex_compare}, {"nvnTextureGetDebugID", g_zero},
        {"nvnTextureGetStorageClass", tex_storage_class}, {"nvnTextureGetRawStorageClass", tex_storage_class},
        {"nvnTextureGetSparseTileLayout", sparse_layout}, {"nvnTextureBuilderGetDevice", get_device},
        {"nvnTextureBuilderGetSamples", texb_samples}, {"nvnTextureBuilderGetStorageClass", texb_storage_class},
        {"nvnTextureBuilderGetRawStorageClass", texb_storage_class}, {"nvnTextureBuilderGetSparseTileLayout", sparse_layout},
        {"nvnTextureBuilderGetGLTextureName", texb_gl_name}, {"nvnTextureBuilderSetGLTextureName", texb_set_gl_name},
        {"nvnTexturePoolGetMemoryPool", tpool_pool}, {"nvnTexturePoolGetMemoryOffset", tpool_offset},
        {"nvnTexturePoolGetSize", tpool_size}, {"nvnTexturePoolFinalize", g_nop},
        {"nvnSamplerPoolGetMemoryPool", spool_pool}, {"nvnSamplerPoolGetMemoryOffset", spool_offset},
        {"nvnSamplerPoolGetSize", spool_size}, {"nvnSamplerPoolFinalize", g_nop},
        {"nvnSamplerBuilderGetDevice", get_device}, {"nvnSamplerBuilderGetLodSnap", smpb_lod_snap},
        {"nvnSamplerGetDebugID", g_zero}, {"nvnSamplerSetDebugLabel", g_nop},
        {"nvnQueueBuilderGetDevice", get_device}, {"nvnQueueBuilderGetMemory", qb_memory},
        {"nvnQueueBuilderGetMemorySize", qb_memory_size}, {"nvnQueueGetError", g_zero},
        {"nvnQueueGetTotalCommandMemoryUsed", g_zero}, {"nvnQueueGetTotalComputeMemoryUsed", g_zero},
        {"nvnQueueGetTotalControlMemoryUsed", g_zero}, {"nvnQueueResetMemoryUsageCounts", g_nop},
        {"nvnQueueSetDebugLabel", g_nop}, {"nvnWindowBuilderGetDevice", get_device}, {"nvnWindowGetNativeWindow", g_zero},
        {"nvnWindowSetDebugLabel", g_nop}, {"nvnProgramGetSubtileSize", ms_grid}, {"nvnProgramSetDebugLabel", g_nop},
        {"nvnProgramSetSampleShading", g_nop}, {"nvnProgramSetSubroutineLinkage", g_one},
        {"nvnSyncCreateGLSync", g_zero}, {"nvnSyncInitializeFromFencedGLSync", g_zero}, {"nvnSyncSetDebugLabel", g_nop},
        {"nvnEventBuilderSetDefaults", evb_defaults}, {"nvnEventBuilderSetStorage", evb_storage},
        {"nvnEventBuilderGetStorage", evb_get_storage}, {"nvnEventBuilderGetMemoryPool", evb_pool},
        {"nvnEventBuilderGetMemoryOffset", evb_offset}, {"nvnEventInitialize", ev_initialize}, {"nvnEventFinalize", g_nop},
        {"nvnEventGetValue", ev_value}, {"nvnEventSignal", ev_signal}, {"nvnEventGetMemoryPool", ev_pool},
        {"nvnEventGetMemoryOffset", ev_offset},
        {"nvnDeviceFinalize", g_nop}, {"nvnDeviceFinalizeCommandHandle", g_nop}, {"nvnDeviceGenerateDebugDomainId", dev_domain},
        {"nvnDeviceGetCurrentTimestampInNanoseconds", dev_now_ns}, {"nvnDeviceGetTimestampInNanoseconds", dev_ts_ns},
        {"nvnDeviceInstallDebugCallback", g_nop}, {"nvnDeviceIsExternalDebuggerAttached", g_zero},
        {"nvnDeviceRegisterFastClearColori", g_nop}, {"nvnDeviceRegisterFastClearColorui", g_nop},
        {"nvnDeviceSetAutomaticCheckpointsByDebugGroup", g_nop}, {"nvnDeviceSetAutomaticCheckpointsEnable", g_nop},
        {"nvnDeviceSetAutomaticCheckpointsMask", g_nop}, {"nvnDeviceSetAutomaticCheckpointsSamplingInterval", g_nop},
        {"nvnDeviceSetCheckpointCallStacksEnable", g_nop}, {"nvnDeviceSetCheckpointMaxCallStacksDepth", g_nop},
        {"nvnDeviceSetDebugLabel", g_nop}, {"nvnDeviceSetIntermediateShaderCache", g_nop},
        {"nvnDeviceWalkDebugDatabase", g_nop},
        {"nvnCommandBufferGetCommandMemorySize", cmd_mem_size}, {"nvnCommandBufferGetCommandMemoryUsed", g_zero},
        {"nvnCommandBufferGetCommandMemoryFree", cmd_mem_free}, {"nvnCommandBufferGetControlMemorySize", cmd_mem_size},
        {"nvnCommandBufferGetControlMemoryUsed", g_zero}, {"nvnCommandBufferGetControlMemoryFree", cmd_mem_free},
        {"nvnCommandBufferGetMemoryCallback", cmd_get_callback}, {"nvnCommandBufferGetMemoryCallbackData", cmd_get_callback_data},
        {"nvnCommandBufferSetMemoryCallback", cmd_set_callback}, {"nvnCommandBufferSetMemoryCallbackData", cmd_set_callback_data},
        {"nvnCommandBufferSetCommandMemoryCallbackEnabled", g_nop},
        {"nvnCommandBufferSetDebugLabel", g_nop}, {"nvnCommandBufferInsertDebugMarker", g_nop},
        {"nvnCommandBufferInsertDebugMarkerDynamic", g_nop}, {"nvnCommandBufferInsertDebugMarkerStatic", g_nop},
        {"nvnCommandBufferPushDebugGroup", g_nop}, {"nvnCommandBufferPushDebugGroupDynamic", g_nop},
        {"nvnCommandBufferPushDebugGroupStatic", g_nop}, {"nvnCommandBufferPopDebugGroup", g_nop},
        {"nvnCommandBufferPopDebugGroupId", g_nop}, {"nvnCommandBufferInsertCheckpointDynamic", g_nop},
        {"nvnCommandBufferInsertCheckpointStatic", g_nop},
        /* the queue runs each submit to the end before it returns: every fence is signalled, every wait satisfied */
        {"nvnCommandBufferFenceSync", g_nop}, {"nvnCommandBufferWaitSync", g_nop}, {"nvnCommandBufferWaitEvent", g_nop},
        {"nvnCommandBufferResetCounter", g_nop},
        /* hints of the Maxwell rasterizer, no Vulkan equivalent */
        {"nvnCommandBufferDiscardColor", g_nop}, {"nvnCommandBufferDiscardDepthStencil", g_nop},
        {"nvnCommandBufferSetStencilCullCriteria", g_nop}, {"nvnCommandBufferOverrideSubtileSize", g_nop},
        {"nvnCommandBufferSetZCullZF32CompressionEnable", g_nop},
    };
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++) {
        if (strcmp(name, tab[i].n) == 0) return tab[i].fn;
    }
    return NULL;
}
