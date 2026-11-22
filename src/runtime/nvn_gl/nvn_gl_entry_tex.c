/*
 * CerezaPC NVN OpenGL Backend — NVN Textures & Small State Objects
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */


/* ---- textures */
#define TB ((TexBuilder *)P(A0))
static void texb_defaults(Ctx *c) {
    TexBuilder b;
    memset(&b, 0, sizeof b);
    b.target = 1; b.levels = 1;                        /* [sdk 0x427610]: target 1, size 0 x 0 x 0, 1 level, format 0, 0 samples, swizzle 2 3 4 5 */
    b.swz[0] = 2; b.swz[1] = 3; b.swz[2] = 4; b.swz[3] = 5;
    memcpy(P(A0), &b, sizeof b);
}
static void texb_flags(Ctx *c) { TB->flags = (int)A1; }
static void texb_target(Ctx *c) { TB->target = (int)A1; }
static void texb_format(Ctx *c) { TB->format = (int)A1; }
static void texb_width(Ctx *c) { TB->width = (int)A1; }
static void texb_height(Ctx *c) { TB->height = (int)A1; }
static void texb_depth(Ctx *c) { TB->depth = (int)A1; }
static void texb_size1d(Ctx *c) { TB->width = (int)A1; TB->height = 1; TB->depth = 1; }     /* [sdk 0x4276a0] */
static void texb_size2d(Ctx *c) { TB->width = (int)A1; TB->height = (int)A2; TB->depth = 1; }     /* [sdk 0x4276b0] */
static void texb_size3d(Ctx *c) { TB->width = (int)A1; TB->height = (int)A2; TB->depth = (int)A3; }
static void texb_levels(Ctx *c) { TB->levels = (int)A1; }
static void texb_samples(Ctx *c) { TB->samples = (int)A1; }
static void texb_swizzle(Ctx *c) { TB->swz[0] = (uint8_t)A1; TB->swz[1] = (uint8_t)A2; TB->swz[2] = (uint8_t)A3; TB->swz[3] = (uint8_t)A4; }
static void texb_dsmode(Ctx *c) { TB->dsmode = (int)A1; }
static void texb_storage(Ctx *c) { TB->pool = A1; TB->offset = A2; }
static void texb_packaged(Ctx *c) { TB->packaged = A1; }
static void texb_stride(Ctx *c) { TB->stride = (int64_t)A1; }
static void texb_layout(Ctx *c) {
    static int nlog;
    if (!A1) return;
    memcpy(TB->layout, P(A1), 8);
    TB->has_layout = 1;
    Fmt f;
    int hb = fmt_get(TB->format, &f) ? (TB->height + f.bh - 1) / f.bh : TB->height;
    logf_limited(&nlog, 40, "nvn_gl: packaged texture layout %02x %02x %02x %02x %02x %02x %02x %02x for %dx%dx%d format 0x%x target %d levels %d (block height by rule: %d)\n", TB->layout[0], TB->layout[1],
                 TB->layout[2], TB->layout[3], TB->layout[4], TB->layout[5], TB->layout[6], TB->layout[7], TB->width, TB->height, TB->depth, TB->format, TB->target, TB->levels, 1 << tex_rule_block_height_log2(hb));
}
/* Storage size and alignment are the SDK's own code (nvn_sdk.c: [sdk 0x428760] and [sdk 0x4278b0] lifted, with the GPU
 * memory-kind choice they end in). The size this file's own layout needs (tex_storage_size) is only compared with it. */
static void texb_sdk(const TexBuilder *b, NvnSdkTexBuilder *r) {
    memset(r, 0, sizeof *r);
    r->flags = (uint32_t)b->flags; r->target = (uint32_t)b->target; r->width = (uint32_t)b->width; r->height = (uint32_t)b->height; r->depth = (uint32_t)b->depth;
    r->levels = (uint32_t)b->levels; r->format = (uint32_t)b->format; r->samples = (uint32_t)b->samples; r->stride = (uint32_t)b->stride; r->glname = b->glname;
    r->has_layout = (uint32_t)b->has_layout; memcpy(&r->layout, b->layout, 4);
}
static void texb_storage_size(Ctx *c) {
    static int nlog;
    TexBuilder b = *TB;
    NvnSdkTexBuilder r;
    texb_sdk(&b, &r);
    uint64_t real = nvn_sdk_texture_storage_size(c, &r);
    size_t own = nvn_sdk_format_known(r.format) && !b.glname ? tex_storage_size(&b) : 0;
    if (own > real) logf_limited(&nlog, 40, "nvn_gl: texture layout of this file needs 0x%llx bytes, the SDK's storage size is 0x%llx (%dx%dx%d format 0x%x target %d levels %d samples %d flags 0x%x)\n",
                                 (unsigned long long)own, (unsigned long long)real, b.width, b.height, b.depth, b.format, b.target, b.levels, b.samples, b.flags);
    RET(real);
}
static void texb_storage_align(Ctx *c) {
    NvnSdkTexBuilder r;
    texb_sdk(TB, &r);
    RET(nvn_sdk_texture_storage_alignment(c, &r));
}
static void texb_get_flags(Ctx *c) { RET(TB->flags); }
static void texb_get_target(Ctx *c) { RET(TB->target); }
static void texb_get_format(Ctx *c) { RET(TB->format); }
static void texb_get_width(Ctx *c) { RET(TB->width); }
static void texb_get_height(Ctx *c) { RET(TB->height); }
static void texb_get_depth(Ctx *c) { RET(TB->depth); }
static void texb_get_levels(Ctx *c) { RET(TB->levels); }
static void texb_get_samples(Ctx *c) { RET(TB->samples); }

void prompts_texture(uint8_t *mem, const uint8_t *limit, int format, int width, int height);   /* prompts.c */
void prompts_texture_gone(const uint8_t *mem);
static void tex_initialize(Ctx *c) {                   /* (texture, builder) */
    Tex *t = hnew(A0, K_TEX, sizeof *t);
    uint64_t mem = 0, size = 0;
    memcpy(&t->b, P(A1), sizeof t->b);
    if (t->b.pool && nvn_pool_range(t->b.pool, &mem, &size) && mem) { t->mem = (uint8_t *)P(mem) + t->b.offset; t->limit = (uint8_t *)P(mem) + size; }
    t->storage = tex_storage_size2(&t->b, &t->data_size);
    t->guest = A0;
    prompts_texture(t->mem, t->limit, t->b.format, t->b.width, t->b.height);
    do { t->all_next = g_all_tex; } while (InterlockedCompareExchangePointer((void *volatile *)&g_all_tex, t, t->all_next) != t->all_next);
    RET(1);
}
static void tex_finalize(Ctx *c) {
    gl_barrier();
    Tex *t = hobj(A0, K_TEX);
    if (!t) return;
    prompts_texture_gone(t->mem);
    InterlockedExchange(&t->dead, 1);
    InterlockedIncrement(&g_tex_dead_gen);              /* nvn_gl_memory_written's index drops it */
    wr32(A0 + 8, 0);
    nvn_label_drop(A0);
    defer_free(K_TEX, t);
}
#define TEXGET(name, expr) static void name(Ctx *c) { Tex *t = hobj(A0, K_TEX); RET(t ? (expr) : 0); }
TEXGET(tex_get_flags, t->b.flags)
TEXGET(tex_get_target, t->b.target)
TEXGET(tex_get_format, t->b.format)
TEXGET(tex_get_width, t->b.width)
TEXGET(tex_get_height, t->b.height)
TEXGET(tex_get_depth, t->b.depth)
TEXGET(tex_get_levels, t->b.levels)
TEXGET(tex_get_samples, t->b.samples)
TEXGET(tex_get_stride, t->b.stride)
static void tex_get_storage_size(Ctx *c);       /* below: the SDK's value [sdk 0x429720], not this file's own layout size (t->storage) */
TEXGET(tex_get_memory_offset, t->b.offset)
TEXGET(tex_get_address, (uint64_t)(uintptr_t)t->mem)
TEXGET(tex_get_dsmode, t->b.dsmode)
/* Storage class (raw, and 0x100 | GPU memory kind) and sparse tile layout: the SDK's own code, lifted (nvn_sdk.c: [sdk 0x427a10],
 * [0x427b30], [0x428c00], [0x429870], [0x4290b0], [0x429150]). NVNtextureSparseTileLayout = the 16 bytes [sdk 0x411090] writes.
 * The texture forms run on the NVNtexture that nvnTextureInitialize [sdk 0x4287d0] would have built from this texture's builder. */
static void texb_storage_class(Ctx *c) { NvnSdkTexBuilder r; texb_sdk(TB, &r); RET(nvn_sdk_texture_storage_class(c, &r)); }
static void texb_raw_storage_class(Ctx *c) { NvnSdkTexBuilder r; texb_sdk(TB, &r); RET(nvn_sdk_texture_raw_storage_class(c, &r)); }
static void texb_sparse_layout(Ctx *c) { uint64_t out = A1; uint32_t v[4]; NvnSdkTexBuilder r; texb_sdk(TB, &r); nvn_sdk_texture_sparse_layout(c, &r, v); if (out) memcpy(P(out), v, 16); }
static int tex_sdk(Ctx *c, NvnSdkTexBuilder *r, const char *fn) {
    Tex *t = hobj(A0, K_TEX);
    if (t && !t->b.glname) { texb_sdk(&t->b, r); return 1; }
    printf("nvn: stopping: %s on %s: the SDK object cannot be modelled\n", fn, t ? "a texture made from an OpenGL texture name" : "a texture that was never initialized");
    fflush(stdout);
    report_and_exit(6);
    return 0;
}
static void tex_storage_class(Ctx *c) { NvnSdkTexBuilder r; uint32_t v = 0; if (tex_sdk(c, &r, "nvnTextureGetStorageClass")) nvn_sdk_tex_storage_class(c, &r, &v); RET(v); }
static void tex_raw_storage_class(Ctx *c) { NvnSdkTexBuilder r; uint32_t v = 0; if (tex_sdk(c, &r, "nvnTextureGetRawStorageClass")) nvn_sdk_tex_raw_storage_class(c, &r, &v); RET(v); }
/* nvnTextureGetStorageSize [sdk 0x429720] = the 32-bit word +0x78 of the NVNtexture = the SDK layout's size (nvn_sdk.c). Until close5
 * this answered t->storage, the size of this file's own layout, which is not rounded to the GPU page as the SDK's is. */
static void tex_get_storage_size(Ctx *c) { NvnSdkTexBuilder r; uint32_t v = 0; if (tex_sdk(c, &r, "nvnTextureGetStorageSize")) nvn_sdk_tex_storage_size(c, &r, &v); RET(v); }
static void tex_sparse_layout(Ctx *c) { uint64_t out = A1; uint32_t v[4] = {0, 0, 0, 0}; NvnSdkTexBuilder r; if (tex_sdk(c, &r, "nvnTextureGetSparseTileLayout")) nvn_sdk_tex_sparse_layout(c, &r, v); if (out) memcpy(P(out), v, 16); }

static void tex_write_texels(Ctx *c) {                 /* (texture, view, region, data) [, rowStride, imageStride] */
    Tex *t = hobj(A0, K_TEX);
    WriteJob j;
    if (!t || !A2 || !A3) return;
    memset(&j, 0, sizeof j);
    j.tex = t; j.data = P(A3);
    if (A1) { memcpy(&j.view, P(A1), sizeof j.view); j.has_view = 1; }
    memcpy(j.region, P(A2), 24);
    if (strstr(hostfn_current_name(), "Strided")) j.row_stride = (int64_t)A4;
    gl_run(g_rb->write_texels, &j);
}
static void tex_flush_texels(Ctx *c) { Tex *t = hobj(A0, K_TEX); if (t) t->dirty = 1; }

#define TV ((View *)P(A0))
static void view_defaults(Ctx *c) { memset(P(A0), 0, sizeof(View)); TV->set = 0x80; }
static void view_levels(Ctx *c) { TV->lvl0 = (int16_t)A1; TV->nlvl = (int16_t)A2; TV->set |= 0x81; }
static void view_layers(Ctx *c) { TV->lay0 = (int16_t)A1; TV->nlay = (int16_t)A2; TV->set |= 0x82; }
static void view_format(Ctx *c) { TV->format = (uint16_t)A1; TV->set |= 0x84; }
static void view_swizzle(Ctx *c) { TV->swz[0] = (uint8_t)A1; TV->swz[1] = (uint8_t)A2; TV->swz[2] = (uint8_t)A3; TV->swz[3] = (uint8_t)A4; TV->set |= 0x88; }
static void view_dsmode(Ctx *c) { TV->dsmode = (uint8_t)A1; TV->set |= 0x90; }
static void view_target(Ctx *c) { TV->target = (uint8_t)A1; TV->set |= 0xa0; }

static void tpool_initialize(Ctx *c) {                 /* (pool, memoryPool, offset, numDescriptors) */
    TexPool *tp = hnew(A0, K_TPOOL, sizeof *tp);
    tp->count = (int)A3 > 0 ? (int)A3 : 0; tp->mempool = A1; tp->offset = A2;
    tp->e = calloc((size_t)tp->count + 1, sizeof *tp->e);
    RET(1);
}
static void tpool_register(Ctx *c) {                   /* (pool, id, texture, view) */
    gl_barrier();
    TexPool *tp = hobj(A0, K_TPOOL);
    TexPoolEnt e;
    if (!tp || (uint32_t)A1 >= (uint32_t)tp->count) return;
    memset(&e, 0, sizeof e);
    e.tex = hobj(A2, K_TEX);
    if (A3) memcpy(&e.view, P(A3), sizeof e.view);
    AcquireSRWLockExclusive(&g_pool_lock);
    tp->e[(uint32_t)A1] = e;
    ReleaseSRWLockExclusive(&g_pool_lock);
}

/* ---- small state objects: contents live in the guest object */
static void blend_func_set(Ctx *c) { wr8(A0 + 1, (uint8_t)A1); wr8(A0 + 2, (uint8_t)A2); wr8(A0 + 3, (uint8_t)A3); wr8(A0 + 4, (uint8_t)A4); }
static void blend_equation(Ctx *c) { wr8(A0 + 5, (uint8_t)A1); wr8(A0 + 6, (uint8_t)A2); }
static void color_defaults(Ctx *c) { static const uint8_t d[4] = {0, 3, 8, 0}; memcpy(P(A0), d, 4); }
static void color_blend_enable(Ctx *c) { uint8_t v = rd8(A0), bit = (uint8_t)(1u << (A1 & 7)); wr8(A0, (uint8_t)((A2 & 1) ? v | bit : v & ~bit)); }
static void color_logic_op(Ctx *c) { wr8(A0 + 1, (uint8_t)A1); }
static void color_alpha_test(Ctx *c) { wr8(A0 + 2, (uint8_t)A1); }
static void chanmask_defaults(Ctx *c) { wr32(A0, 0xffffffffu); }
static void chanmask_set(Ctx *c) {                     /* (state, index, r, g, b, a) */
    uint32_t v = rd32(A0), sh = ((uint32_t)A1 & 7) * 4;
    v = (v & ~(15u << sh)) | ((uint32_t)((A2 & 1) | (A3 & 1) << 1 | (A4 & 1) << 2 | (A5 & 1) << 3) << sh);
    wr32(A0, v);
}
static void poly_defaults(Ctx *c) { static const uint8_t d[4] = {0, 1, 2, 0}; memcpy(P(A0), d, 4); }
static void poly_cull(Ctx *c) { wr8(A0, (uint8_t)A1); }
static void poly_front(Ctx *c) { wr8(A0 + 1, (uint8_t)A1); }
static void poly_mode(Ctx *c) { wr8(A0 + 2, (uint8_t)A1); }
static void poly_offset(Ctx *c) { wr8(A0 + 3, (uint8_t)A1); }
static void poly_get_cull(Ctx *c) { RET(rd8(A0)); }
static void poly_get_front(Ctx *c) { RET(rd8(A0 + 1)); }
static void poly_get_mode(Ctx *c) { RET(rd8(A0 + 2)); }
static void poly_get_offset(Ctx *c) { RET(rd8(A0 + 3)); }
/* depth-stencil: bit0 depth test, bit1 depth write, bit2 stencil test, 4..7 depth func, 8..11 / 12..15 stencil func front / back,
 * 16..27 stencil ops front (stencil fail, depth fail, depth pass), 28..39 the same for back */
static void ds_defaults(Ctx *c) { wr64(A0, 0x1111118822ULL); }
static void ds_bits(uint64_t a, int shift, uint64_t mask, uint64_t v) { wr64(a, (rd64(a) & ~(mask << shift)) | ((v & mask) << shift)); }
static void ds_depth_test(Ctx *c) { ds_bits(A0, 0, 1, A1); }
static void ds_depth_write(Ctx *c) { ds_bits(A0, 1, 1, A1); }
static void ds_stencil_test(Ctx *c) { ds_bits(A0, 2, 1, A1); }
static void ds_depth_func(Ctx *c) { ds_bits(A0, 4, 15, A1); }
static void ds_stencil_func(Ctx *c) { if (A1 & 1) ds_bits(A0, 8, 15, A2); if (A1 & 2) ds_bits(A0, 12, 15, A2); }
static void ds_stencil_op(Ctx *c) {                    /* (state, faces, stencilFail, depthFail, depthPass) */
    uint64_t v = (A2 & 15) | (A3 & 15) << 4 | (A4 & 15) << 8;
    if (A1 & 1) ds_bits(A0, 16, 0xfff, v);
    if (A1 & 2) ds_bits(A0, 28, 0xfff, v);
}
static void ds_get_depth_test(Ctx *c) { RET(rd64(A0) & 1); }
static void ds_get_depth_write(Ctx *c) { RET((rd64(A0) >> 1) & 1); }
static void ds_get_stencil_test(Ctx *c) { RET((rd64(A0) >> 2) & 1); }
static void ds_get_depth_func(Ctx *c) { RET((rd64(A0) >> 4) & 15); }
/* vertex attribute: bits 0..7 format (0 = disabled), 8..12 stream, 14..31 offset */
static void vattr_defaults(Ctx *c) { wr32(A0, 0); }
static void vattr_format(Ctx *c) { wr32(A0, (rd32(A0) & 0x1f00u) | ((uint32_t)A1 & 0xff) | ((uint32_t)A2 << 14)); }
static void vattr_stream(Ctx *c) { wr32(A0, (rd32(A0) & ~0x1f00u) | (((uint32_t)A1 & 31) << 8)); }
static void vstream_defaults(Ctx *c) { wr64(A0, 0); }
static void vstream_stride(Ctx *c) { wr32(A0, (uint32_t)A1); }
static void vstream_divisor(Ctx *c) { wr32(A0 + 4, (uint32_t)A1); }
