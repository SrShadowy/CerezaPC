/*
 * CerezaPC NVN Vulkan 1.3 Backend — Descriptor & Builder Subsystem
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 300 lines.
 */

#include "nvn_vk_state.h"
#include "nvn_sdk.h"
#include "cereza_log.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define A4 (c->x[4])
#define F0 (c->v[0].f[0])
#define F1 (c->v[1].f[0])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define P(a) ((void *)(uintptr_t)(a))

static void b_nop(Ctx *c) { (void)c; }
static void b_one(Ctx *c) { RET(1); }
static void b_zero(Ctx *c) { RET(0); }

/* Texture Builder */
#define TB ((NvnVkTexBuilder *)P(A0))
static void texb_defaults(Ctx *c) {
    NvnVkTexBuilder b;
    memset(&b, 0, sizeof(b));
    b.target = 1;
    b.levels = 1;
    b.swz[0] = 2; b.swz[1] = 3; b.swz[2] = 4; b.swz[3] = 5;
    memcpy(P(A0), &b, sizeof(b));
}
static void texb_flags(Ctx *c) { TB->flags = (int)A1; }
static void texb_target(Ctx *c) { TB->target = (int)A1; }
static void texb_format(Ctx *c) { TB->format = (int)A1; }
static void texb_width(Ctx *c) { TB->width = (int)A1; }
static void texb_height(Ctx *c) { TB->height = (int)A1; }
static void texb_depth(Ctx *c) { TB->depth = (int)A1; }
static void texb_size1d(Ctx *c) { TB->width = (int)A1; TB->height = 1; TB->depth = 1; }
static void texb_size2d(Ctx *c) { TB->width = (int)A1; TB->height = (int)A2; TB->depth = 1; }
static void texb_size3d(Ctx *c) { TB->width = (int)A1; TB->height = (int)A2; TB->depth = (int)A3; }
static void texb_levels(Ctx *c) { TB->levels = (int)A1; }
static void texb_samples(Ctx *c) { TB->samples = (int)A1; }
static void texb_swizzle(Ctx *c) { TB->swz[0] = (uint8_t)A1; TB->swz[1] = (uint8_t)A2; TB->swz[2] = (uint8_t)A3; TB->swz[3] = (uint8_t)A4; }
static void texb_dsmode(Ctx *c) { TB->dsmode = (int)A1; }
static void texb_storage(Ctx *c) { TB->pool = A1; TB->offset = A2; }
static void texb_packaged(Ctx *c) { TB->packaged = A1; }
static void texb_stride(Ctx *c) { TB->stride = (int64_t)A1; }
static void texb_layout(Ctx *c) { if (A1) { memcpy(TB->layout, P(A1), 8); TB->has_layout = 1; } }

static void texb_conv(const NvnVkTexBuilder *b, NvnSdkTexBuilder *r) {
    memset(r, 0, sizeof(*r));
    r->flags = (uint32_t)b->flags;
    r->target = (uint32_t)b->target;
    r->width = (uint32_t)b->width;
    r->height = (uint32_t)b->height;
    r->depth = (uint32_t)b->depth;
    r->levels = (uint32_t)b->levels;
    r->format = (uint32_t)b->format;
    r->samples = (uint32_t)b->samples;
    r->stride = (uint32_t)b->stride;
    r->glname = b->glname;
    r->has_layout = (uint32_t)b->has_layout;
    memcpy(&r->layout, b->layout, 4);
}
static void texb_storage_size(Ctx *c) { NvnSdkTexBuilder r; texb_conv(TB, &r); RET(nvn_sdk_texture_storage_size(c, &r)); }
static void texb_storage_align(Ctx *c) { NvnSdkTexBuilder r; texb_conv(TB, &r); RET(nvn_sdk_texture_storage_alignment(c, &r)); }
static void texb_get_flags(Ctx *c) { RET(TB->flags); }
static void texb_get_target(Ctx *c) { RET(TB->target); }
static void texb_get_format(Ctx *c) { RET(TB->format); }
static void texb_get_width(Ctx *c) { RET(TB->width); }
static void texb_get_height(Ctx *c) { RET(TB->height); }
static void texb_get_depth(Ctx *c) { RET(TB->depth); }
static void texb_get_levels(Ctx *c) { RET(TB->levels); }
static void texb_get_swizzle(Ctx *c) { for (int i = 0; i < 4; i++) if (c->x[1 + i]) wr32(c->x[1 + i], TB->swz[i]); }
static void texb_get_dsmode(Ctx *c) { RET(TB->dsmode); }
static void texb_get_pool(Ctx *c) { RET(TB->pool); }
static void texb_get_offset(Ctx *c) { RET(TB->offset); }
static void texb_get_packaged(Ctx *c) { RET(TB->packaged); }
static void texb_get_layout(Ctx *c) { if (A1) memcpy(P(A1), TB->layout, 8); }
static void texb_get_stride(Ctx *c) { RET(TB->stride); }

/* Texture View */
#define TV ((NvnVkTexView *)P(A0))
static void view_defaults(Ctx *c) { memset(P(A0), 0, sizeof(NvnVkTexView)); TV->set = 0x80; }
static void view_levels(Ctx *c) { TV->lvl0 = (int16_t)A1; TV->nlvl = (int16_t)A2; TV->set |= 0x81; }
static void view_layers(Ctx *c) { TV->lay0 = (int16_t)A1; TV->nlay = (int16_t)A2; TV->set |= 0x82; }
static void view_format(Ctx *c) { TV->format = (uint16_t)A1; TV->set |= 0x84; }
static void view_swizzle(Ctx *c) {
    TV->swz[0] = (uint8_t)A1; TV->swz[1] = (uint8_t)A2;
    TV->swz[2] = (uint8_t)A3; TV->swz[3] = (uint8_t)A4;
    TV->set |= 0x88;
}
static void view_dsmode(Ctx *c) { TV->dsmode = (uint8_t)A1; TV->set |= 0x90; }
static void view_target(Ctx *c) { TV->target = (uint8_t)A1; TV->set |= 0xa0; }

/* Sampler Builder */
#define SMP ((NvnVkSamplerParams *)P(A0))
static void smpb_defaults(Ctx *c) {
    NvnVkSamplerParams p;
    memset(&p, 0, sizeof(p));
    p.min = 1; p.mag = 1; p.ws = p.wt = p.wr = 7;
    p.lodmax = 1000.0f; p.aniso = 1.0f; p.cfunc = 2;
    memcpy(P(A0), &p, sizeof(p));
}
static void smpb_minmag(Ctx *c) { SMP->min = (uint8_t)A1; SMP->mag = (uint8_t)A2; }
static void smpb_wrap(Ctx *c) { SMP->ws = (uint8_t)A1; SMP->wt = (uint8_t)A2; SMP->wr = (uint8_t)A3; }
static void smpb_lodclamp(Ctx *c) { SMP->lodmin = F0; SMP->lodmax = F1; }
static void smpb_lodbias(Ctx *c) { SMP->bias = F0; }
static void smpb_compare(Ctx *c) { SMP->cmode = (uint8_t)A1; SMP->cfunc = (uint8_t)A2; }
static void smpb_border(Ctx *c) { if (A1) memcpy(SMP->border, P(A1), 16); }
static void smpb_aniso(Ctx *c) { SMP->aniso = F0; }
static void smpb_reduction(Ctx *c) { SMP->reduction = (uint8_t)A1; }
static void smp_init(Ctx *c) { memcpy(P(A0), P(A1), sizeof(NvnVkSamplerParams)); RET(1); }
static void smp_get_minmag(Ctx *c) { if (A1) wr32(A1, SMP->min); if (A2) wr32(A2, SMP->mag); }
static void smp_get_wrap(Ctx *c) { if (A1) wr32(A1, SMP->ws); if (A2) wr32(A2, SMP->wt); if (A3) wr32(A3, SMP->wr); }
static void smp_get_lodclamp(Ctx *c) { if (A1) memcpy(P(A1), &SMP->lodmin, 4); if (A2) memcpy(P(A2), &SMP->lodmax, 4); }
static void smp_get_lodbias(Ctx *c) { F0 = SMP->bias; }
static void smp_get_compare(Ctx *c) { if (A1) wr32(A1, SMP->cmode); if (A2) wr32(A2, SMP->cfunc); }
static void smp_get_border(Ctx *c) { if (A1) memcpy(P(A1), SMP->border, 16); }
static void smp_get_aniso(Ctx *c) { F0 = SMP->aniso; }
static void smp_get_reduction(Ctx *c) { RET(SMP->reduction); }
static void smp_compare(Ctx *c) { RET(A0 && A1 && !memcmp(P(A0), P(A1), sizeof(NvnVkSamplerParams))); }

/* Pools & Window Builder */
static void tpool_init(Ctx *c) { nvn_hnew(A0, K_NVN_TPOOL, 32); RET(1); }
static void spool_init(Ctx *c) { nvn_hnew(A0, K_NVN_SPOOL, 32); RET(1); }
static void wb_native(Ctx *c) { wr64(A0 + 56, A1); }
static void wb_interval(Ctx *c) { wr8(A0 + 4, (uint8_t)A1); }
static void wb_num_active(Ctx *c) { wr8(A0 + 5, (uint8_t)A1); }
static void wb_get_native(Ctx *c) { RET(rd64(A0 + 56)); }
static void wb_get_interval(Ctx *c) { RET(rd8(A0 + 4)); }
static void wb_get_num_textures(Ctx *c) { RET(rd32(A0) & 0xff); }
static void wb_get_num_active(Ctx *c) { RET(rd8(A0 + 5) ? rd8(A0 + 5) : (rd32(A0) & 0xff)); }
static void wb_get_texture(Ctx *c) { RET((uint32_t)A1 < 6 ? rd64(A0 + 8 + (A1 & 7) * 8) : 0); }

ImportFn nvn_vk_pick_builder(const char *name) {
    static const struct { const char *n; ImportFn fn; } tab[] = {
        {"nvnTextureBuilderSetDefaults", texb_defaults},
        {"nvnTextureBuilderSetDevice", b_nop},
        {"nvnTextureBuilderSetFlags", texb_flags},
        {"nvnTextureBuilderSetTarget", texb_target},
        {"nvnTextureBuilderSetFormat", texb_format},
        {"nvnTextureBuilderSetWidth", texb_width},
        {"nvnTextureBuilderSetHeight", texb_height},
        {"nvnTextureBuilderSetDepth", texb_depth},
        {"nvnTextureBuilderSetSize1D", texb_size1d},
        {"nvnTextureBuilderSetSize2D", texb_size2d},
        {"nvnTextureBuilderSetSize3D", texb_size3d},
        {"nvnTextureBuilderSetLevels", texb_levels},
        {"nvnTextureBuilderSetSamples", texb_samples},
        {"nvnTextureBuilderSetSwizzle", texb_swizzle},
        {"nvnTextureBuilderSetDepthStencilMode", texb_dsmode},
        {"nvnTextureBuilderSetStorage", texb_storage},
        {"nvnTextureBuilderSetPackagedTextureData", texb_packaged},
        {"nvnTextureBuilderSetPackagedTextureLayout", texb_layout},
        {"nvnTextureBuilderSetStride", texb_stride},
        {"nvnTextureBuilderGetStorageSize", texb_storage_size},
        {"nvnTextureBuilderGetStorageAlignment", texb_storage_align},
        {"nvnTextureBuilderGetFlags", texb_get_flags},
        {"nvnTextureBuilderGetTarget", texb_get_target},
        {"nvnTextureBuilderGetFormat", texb_get_format},
        {"nvnTextureBuilderGetWidth", texb_get_width},
        {"nvnTextureBuilderGetHeight", texb_get_height},
        {"nvnTextureBuilderGetDepth", texb_get_depth},
        {"nvnTextureBuilderGetLevels", texb_get_levels},
        {"nvnTextureBuilderGetSwizzle", texb_get_swizzle},
        {"nvnTextureBuilderGetDepthStencilMode", texb_get_dsmode},
        {"nvnTextureBuilderGetMemoryPool", texb_get_pool},
        {"nvnTextureBuilderGetMemoryOffset", texb_get_offset},
        {"nvnTextureBuilderGetPackagedTextureData", texb_get_packaged},
        {"nvnTextureBuilderGetPackagedTextureLayout", texb_get_layout},
        {"nvnTextureBuilderGetStride", texb_get_stride},
        {"nvnTextureBuilderGetZCullStorageSize", b_zero},
        {"nvnTextureGetZCullStorageSize", b_zero},
        {"nvnTextureBuilderGetViewOffset", b_zero},
        {"nvnBufferInvalidateMappedRange", b_nop},
        {"nvnMemoryPoolInvalidateMappedRange", b_nop},
        {"nvnTextureViewSetDefaults", view_defaults},
        {"nvnTextureViewSetLevels", view_levels},
        {"nvnTextureViewSetLayers", view_layers},
        {"nvnTextureViewSetFormat", view_format},
        {"nvnTextureViewSetSwizzle", view_swizzle},
        {"nvnTextureViewSetDepthStencilMode", view_dsmode},
        {"nvnTextureViewSetTarget", view_target},
        {"nvnSamplerBuilderSetDefaults", smpb_defaults},
        {"nvnSamplerBuilderSetDevice", b_nop},
        {"nvnSamplerBuilderSetMinMagFilter", smpb_minmag},
        {"nvnSamplerBuilderSetWrapMode", smpb_wrap},
        {"nvnSamplerBuilderSetLodClamp", smpb_lodclamp},
        {"nvnSamplerBuilderSetLodBias", smpb_lodbias},
        {"nvnSamplerBuilderSetCompare", smpb_compare},
        {"nvnSamplerBuilderSetBorderColor", smpb_border},
        {"nvnSamplerBuilderSetBorderColori", smpb_border},
        {"nvnSamplerBuilderSetBorderColorui", smpb_border},
        {"nvnSamplerBuilderSetMaxAnisotropy", smpb_aniso},
        {"nvnSamplerBuilderSetReductionFilter", smpb_reduction},
        {"nvnSamplerBuilderSetLodSnap", b_nop},
        {"nvnSamplerBuilderGetMinMagFilter", smp_get_minmag},
        {"nvnSamplerBuilderGetWrapMode", smp_get_wrap},
        {"nvnSamplerBuilderGetLodClamp", smp_get_lodclamp},
        {"nvnSamplerBuilderGetLodBias", smp_get_lodbias},
        {"nvnSamplerBuilderGetCompare", smp_get_compare},
        {"nvnSamplerBuilderGetBorderColor", smp_get_border},
        {"nvnSamplerBuilderGetBorderColori", smp_get_border},
        {"nvnSamplerBuilderGetBorderColorui", smp_get_border},
        {"nvnSamplerBuilderGetMaxAnisotropy", smp_get_aniso},
        {"nvnSamplerBuilderGetReductionFilter", smp_get_reduction},
        {"nvnSamplerGetMinMagFilter", smp_get_minmag},
        {"nvnSamplerGetWrapMode", smp_get_wrap},
        {"nvnSamplerGetLodClamp", smp_get_lodclamp},
        {"nvnSamplerGetLodBias", smp_get_lodbias},
        {"nvnSamplerGetCompare", smp_get_compare},
        {"nvnSamplerGetBorderColor", smp_get_border},
        {"nvnSamplerGetBorderColori", smp_get_border},
        {"nvnSamplerGetBorderColorui", smp_get_border},
        {"nvnSamplerGetMaxAnisotropy", smp_get_aniso},
        {"nvnSamplerGetReductionFilter", smp_get_reduction},
        {"nvnSamplerCompare", smp_compare},
        {"nvnSamplerInitialize", smp_init},
        {"nvnTexturePoolInitialize", tpool_init},
        {"nvnTexturePoolRegisterTexture", b_nop},
        {"nvnTexturePoolRegisterImage", b_nop},
        {"nvnSamplerPoolInitialize", spool_init},
        {"nvnSamplerPoolRegisterSampler", b_nop},
        {"nvnSamplerPoolRegisterSamplerBuilder", b_nop},
        {"nvnTextureFinalize", b_nop},
        {"nvnSamplerFinalize", b_nop},
        {"nvnWindowFinalize", b_nop},
        {"nvnWindowBuilderSetNativeWindow", wb_native},
        {"nvnWindowBuilderSetPresentInterval", wb_interval},
        {"nvnWindowBuilderSetNumActiveTextures", wb_num_active},
        {"nvnWindowBuilderGetNativeWindow", wb_get_native},
        {"nvnWindowBuilderGetPresentInterval", wb_get_interval},
        {"nvnWindowBuilderGetNumTextures", wb_get_num_textures},
        {"nvnWindowBuilderGetNumActiveTextures", wb_get_num_active},
        {"nvnWindowBuilderGetTexture", wb_get_texture},
        {"nvnWindowSetCrop", b_nop},
        {"nvnWindowGetCrop", b_nop},
        {"nvnWindowGetPresentInterval", b_one},
        {"nvnWindowGetNumTextures", b_one},
        {"nvnWindowGetNumActiveTextures", b_one},
        {"nvnWindowSetNumActiveTextures", b_nop},
    };
    for (size_t i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
        if (strcmp(name, tab[i].n) == 0) return tab[i].fn;
    }
    return NULL;
}
