/*
 * CerezaPC NVN Vulkan 1.3 Backend — Fixed Function & Pipeline State
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 300 lines.
 */

#include "nvn_vk_state.h"
#include "cereza_log.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define A4 (c->x[4])
#define A5 (c->x[5])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define P(a) ((void *)(uintptr_t)(a))

static void s_nop(Ctx *c) { (void)c; }
static void s_one(Ctx *c) { RET(1); }
static void s_zero(Ctx *c) { RET(0); }

/* Device Builder */
static void devb_defaults(Ctx *c) { memset(P(A0), 0, 0x40); }
static void devb_set_flags(Ctx *c) { wr32(A0, (uint32_t)A1); }
static void devb_get_flags(Ctx *c) { RET(rd32(A0)); }

/* Queue Builder */
static void qb_defaults(Ctx *c) {
    memset(P(A0), 0, 0x40);
    wr64(A0 + 0x10, 65536);
    wr64(A0 + 0x18, 262144);
    wr64(A0 + 0x20, 16384);
    wr64(A0 + 0x28, 0);
    wr32(A0 + 0x34, 100);
}
static void qb_set_flags(Ctx *c) { wr32(A0 + 0x30, (uint32_t)A1); }
static void qb_set_cmd(Ctx *c) { wr64(A0 + 0x10, A1); }
static void qb_set_compute(Ctx *c) { wr64(A0 + 0x18, A1); }
static void qb_set_control(Ctx *c) { wr64(A0 + 0x20, A1); }
static void qb_set_threshold(Ctx *c) { wr64(A0 + 0x28, A1); }
static void qb_set_priority(Ctx *c) { wr32(A0 + 0x34, (uint32_t)A1); }
static void qb_set_memory(Ctx *c) { wr64(A0, A1); wr64(A0 + 8, A2); }
static void qb_get_flags(Ctx *c) { RET(rd32(A0 + 0x30)); }
static void qb_get_cmd(Ctx *c) { RET(rd64(A0 + 0x10)); }
static void qb_get_compute(Ctx *c) { RET(rd64(A0 + 0x18)); }
static void qb_get_control(Ctx *c) { RET(rd64(A0 + 0x20)); }
static void qb_get_threshold(Ctx *c) { RET(rd64(A0 + 0x28)); }
static void qb_get_priority(Ctx *c) { RET(rd32(A0 + 0x34)); }
static void qb_get_memory(Ctx *c) { RET(rd64(A0)); }
static void qb_get_queue_memory_size(Ctx *c) {
    uint64_t total = rd64(A0 + 0x10) + rd64(A0 + 0x18) + rd64(A0 + 0x20);
    RET((total + 0xfff) & ~0xfffull);
}

/* Blend State */
static void blend_target(Ctx *c) { wr8(A0, (uint8_t)((rd8(A0) & ~7u) | ((uint8_t)A1 & 7))); }
static void blend_func(Ctx *c) {
    wr8(A0 + 1, (uint8_t)A1);
    wr8(A0 + 2, (uint8_t)A2);
    wr8(A0 + 3, (uint8_t)A3);
    wr8(A0 + 4, (uint8_t)A4);
}
static void blend_equation(Ctx *c) { wr8(A0 + 5, (uint8_t)A1); wr8(A0 + 6, (uint8_t)A2); }
static void blend_defaults(Ctx *c) {
    static const uint8_t d[8] = {0, 2, 1, 2, 1, 1, 1, 0};
    memcpy(P(A0), d, 8);
}

/* Color State */
static void color_defaults(Ctx *c) { static const uint8_t d[4] = {0, 3, 8, 0}; memcpy(P(A0), d, 4); }
static void color_blend_enable(Ctx *c) {
    uint8_t v = rd8(A0), bit = (uint8_t)(1u << (A1 & 7));
    wr8(A0, (uint8_t)((A2 & 1) ? v | bit : v & ~bit));
}
static void color_logic_op(Ctx *c) { wr8(A0 + 1, (uint8_t)A1); }
static void color_alpha_test(Ctx *c) { wr8(A0 + 2, (uint8_t)A1); }

/* Channel Mask */
static void chanmask_defaults(Ctx *c) { wr32(A0, 0xffffffffu); }
static void chanmask_set(Ctx *c) {
    uint32_t v = rd32(A0), sh = ((uint32_t)A1 & 7) * 4;
    uint32_t m = (uint32_t)((A2 & 1) | (A3 & 1) << 1 | (A4 & 1) << 2 | (A5 & 1) << 3);
    wr32(A0, (v & ~(15u << sh)) | (m << sh));
}

/* Polygon State */
static void poly_defaults(Ctx *c) { static const uint8_t d[4] = {0, 1, 2, 0}; memcpy(P(A0), d, 4); }
static void poly_cull(Ctx *c) { wr8(A0, (uint8_t)A1); }
static void poly_front(Ctx *c) { wr8(A0 + 1, (uint8_t)A1); }
static void poly_mode(Ctx *c) { wr8(A0 + 2, (uint8_t)A1); }
static void poly_offset(Ctx *c) { wr8(A0 + 3, (uint8_t)A1); }

/* Multisample State */
static void ms_defaults(Ctx *c) {
    memset(P(A0), 0, 0x18);
    wr8(A0, 1);
    wr8(A0 + 2, 1);
    memset(P(A0 + 8), 0x88, 16);
}
static void ms_enable(Ctx *c) { wr8(A0, (uint8_t)(A1 & 1)); }
static void ms_a2c(Ctx *c) { wr8(A0 + 1, (uint8_t)(A1 & 1)); }
static void ms_a2c_dither(Ctx *c) { wr8(A0 + 2, (uint8_t)(A1 & 1)); }
static void ms_samples(Ctx *c) { wr8(A0 + 4, (uint8_t)A1); }
static void ms_raster_samples(Ctx *c) { wr8(A0 + 5, (uint8_t)A1); }

/* Depth-Stencil State */
static void ds_bits(uint64_t a, int shift, uint64_t mask, uint64_t v) {
    wr64(a, (rd64(a) & ~(mask << shift)) | ((v & mask) << shift));
}
static void ds_defaults(Ctx *c) { wr64(A0, 0x1111118822ULL); }
static void ds_depth_test(Ctx *c) { ds_bits(A0, 0, 1, A1); }
static void ds_depth_write(Ctx *c) { ds_bits(A0, 1, 1, A1); }
static void ds_stencil_test(Ctx *c) { ds_bits(A0, 2, 1, A1); }
static void ds_depth_func(Ctx *c) { ds_bits(A0, 4, 15, A1); }
static void ds_stencil_func(Ctx *c) {
    if (A1 & 1) ds_bits(A0, 8, 15, A2);
    if (A1 & 2) ds_bits(A0, 12, 15, A2);
}
static void ds_stencil_op(Ctx *c) {
    uint64_t v = (A2 & 15) | (A3 & 15) << 4 | (A4 & 15) << 8;
    if (A1 & 1) ds_bits(A0, 16, 0xfff, v);
    if (A1 & 2) ds_bits(A0, 28, 0xfff, v);
}

/* Vertex State */
static void vattr_defaults(Ctx *c) { wr64(A0, 0); }
static void vattr_format(Ctx *c) { wr32(A0, (rd32(A0) & 0x1f00u) | ((uint32_t)A1 & 0xff) | ((uint32_t)A2 << 14)); }
static void vattr_stream(Ctx *c) { wr32(A0, (rd32(A0) & ~0x1f00u) | (((uint32_t)A1 & 31) << 8)); }
static void vattr_get_format(Ctx *c) { if (A1) wr32(A1, rd32(A0) & 0xff); if (A2) wr64(A2, rd32(A0) >> 14); }
static void vattr_get_stream(Ctx *c) { RET((rd32(A0) >> 8) & 31); }
static void vstream_defaults(Ctx *c) { wr64(A0, 0); }
static void vstream_stride(Ctx *c) { wr32(A0, (uint32_t)A1); }
static void vstream_divisor(Ctx *c) { wr32(A0 + 4, (uint32_t)A1); }
static void vstream_get_stride(Ctx *c) { RET(rd32(A0)); }
static void vstream_get_divisor(Ctx *c) { RET(rd32(A0 + 4)); }

ImportFn nvn_vk_pick_state(const char *name) {
    static const struct { const char *n; ImportFn fn; } tab[] = {
        {"nvnDeviceBuilderSetDefaults", devb_defaults},
        {"nvnDeviceBuilderSetFlags", devb_set_flags},
        {"nvnDeviceBuilderGetFlags", devb_get_flags},
        {"nvnQueueBuilderSetDefaults", qb_defaults},
        {"nvnQueueBuilderSetDevice", s_nop},
        {"nvnQueueBuilderSetFlags", qb_set_flags},
        {"nvnQueueBuilderSetCommandMemorySize", qb_set_cmd},
        {"nvnQueueBuilderSetComputeMemorySize", qb_set_compute},
        {"nvnQueueBuilderSetControlMemorySize", qb_set_control},
        {"nvnQueueBuilderSetCommandFlushThreshold", qb_set_threshold},
        {"nvnQueueBuilderSetQueuePriority", qb_set_priority},
        {"nvnQueueBuilderSetQueueMemory", qb_set_memory},
        {"nvnQueueBuilderGetQueueMemorySize", qb_get_queue_memory_size},
        {"nvnQueueBuilderGetFlags", qb_get_flags},
        {"nvnQueueBuilderGetCommandMemorySize", qb_get_cmd},
        {"nvnQueueBuilderGetComputeMemorySize", qb_get_compute},
        {"nvnQueueBuilderGetControlMemorySize", qb_get_control},
        {"nvnQueueBuilderGetCommandFlushThreshold", qb_get_threshold},
        {"nvnQueueBuilderGetQueuePriority", qb_get_priority},
        {"nvnQueueBuilderGetQueueMemory", qb_get_memory},
        {"nvnBlendStateSetDefaults", blend_defaults},
        {"nvnBlendStateSetBlendTarget", blend_target},
        {"nvnBlendStateSetBlendFunc", blend_func},
        {"nvnBlendStateSetBlendEquation", blend_equation},
        {"nvnBlendStateSetAdvancedMode", s_nop},
        {"nvnColorStateSetDefaults", color_defaults},
        {"nvnColorStateSetBlendEnable", color_blend_enable},
        {"nvnColorStateSetLogicOp", color_logic_op},
        {"nvnColorStateSetAlphaTest", color_alpha_test},
        {"nvnChannelMaskStateSetDefaults", chanmask_defaults},
        {"nvnChannelMaskStateSetChannelMask", chanmask_set},
        {"nvnPolygonStateSetDefaults", poly_defaults},
        {"nvnPolygonStateSetCullFace", poly_cull},
        {"nvnPolygonStateSetFrontFace", poly_front},
        {"nvnPolygonStateSetPolygonMode", poly_mode},
        {"nvnPolygonStateSetPolygonOffsetEnables", poly_offset},
        {"nvnMultisampleStateSetDefaults", ms_defaults},
        {"nvnMultisampleStateSetMultisampleEnable", ms_enable},
        {"nvnMultisampleStateSetAlphaToCoverageEnable", ms_a2c},
        {"nvnMultisampleStateSetAlphaToCoverageDither", ms_a2c_dither},
        {"nvnMultisampleStateSetSamples", ms_samples},
        {"nvnMultisampleStateSetRasterSamples", ms_raster_samples},
        {"nvnMultisampleStateSetCoverageToColorEnable", s_nop},
        {"nvnMultisampleStateSetCoverageToColorOutput", s_nop},
        {"nvnMultisampleStateSetCoverageModulationMode", s_nop},
        {"nvnMultisampleStateSetSampleLocationsEnable", s_nop},
        {"nvnMultisampleStateSetSampleLocationsGridEnable", s_nop},
        {"nvnMultisampleStateSetSampleLocations", s_nop},
        {"nvnMultisampleStateGetMultisampleEnable", s_one},
        {"nvnMultisampleStateGetAlphaToCoverageEnable", s_zero},
        {"nvnMultisampleStateGetAlphaToCoverageDither", s_one},
        {"nvnMultisampleStateGetSamples", s_one},
        {"nvnDepthStencilStateSetDefaults", ds_defaults},
        {"nvnDepthStencilStateSetDepthTestEnable", ds_depth_test},
        {"nvnDepthStencilStateSetDepthWriteEnable", ds_depth_write},
        {"nvnDepthStencilStateSetDepthFunc", ds_depth_func},
        {"nvnDepthStencilStateSetStencilTestEnable", ds_stencil_test},
        {"nvnDepthStencilStateSetStencilFunc", ds_stencil_func},
        {"nvnDepthStencilStateSetStencilOp", ds_stencil_op},
        {"nvnVertexAttribStateSetDefaults", vattr_defaults},
        {"nvnVertexAttribStateSetFormat", vattr_format},
        {"nvnVertexAttribStateSetStreamIndex", vattr_stream},
        {"nvnVertexAttribStateGetFormat", vattr_get_format},
        {"nvnVertexAttribStateGetStreamIndex", vattr_get_stream},
        {"nvnVertexStreamStateSetDefaults", vstream_defaults},
        {"nvnVertexStreamStateSetStride", vstream_stride},
        {"nvnVertexStreamStateSetDivisor", vstream_divisor},
        {"nvnVertexStreamStateGetStride", vstream_get_stride},
        {"nvnVertexStreamStateGetDivisor", vstream_get_divisor},
        {"nvnCommandBufferAddCommandMemory", s_nop},
        {"nvnCommandBufferAddControlMemory", s_nop},
        {"nvnCommandBufferFinalize", s_nop},
        {"nvnSyncFinalize", s_nop},
        {"nvnQueueFinalize", s_nop},
    };
    for (size_t i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
        if (strcmp(name, tab[i].n) == 0) return tab[i].fn;
    }
    return NULL;
}
