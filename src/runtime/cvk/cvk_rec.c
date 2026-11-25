/*
 * CerezaPC cvk — recording of the NVN binds, state and draws (replayed by cvk_exec.c into CvkDrawState).
 * Linux First: POSIX / C11. Budget: <= 350 lines (domain module).
 *
 * Argument orders as the Eden bridge's dispatcher (eden_vk_cmd_dispatch.cpp), which renders the game: SetViewport and
 * SetScissor take integers (x, y, w, h), SetDepthRange two floats, the plural forms (first, count, array).
 * Stages are NVNshaderStage (0 vertex 1 fragment 2 geometry 3 tess control 4 tess eval 5 compute).
 */
#include <stddef.h>
#include <string.h>

#include "cvk_draw.h"

#define OFF(field) offsetof(CvkDrawState, field)
#define GUEST(a) ((const void *)(uintptr_t)(a))

static void set(Ctx *c, size_t off, const void *bytes, size_t n) {
    if (!n || off + n > sizeof(CvkDrawState)) return;
    uint64_t a[1] = {off};
    cvk_rec_op(A0, CVK_OP_SET, a, 1, bytes, (uint32_t)n);
}

/* `count` entries of `size` bytes at index `first` of an array field with `max` entries */
static void set_array(Ctx *c, size_t base, size_t size, int max, int first, int count, const void *src) {
    if (first < 0 || first >= max || count <= 0 || !src) return;
    if (count > max - first) count = max - first;
    set(c, base + (size_t)first * size, src, (size_t)count * size);
}

static void defer(Ctx *c, size_t base, size_t size, int max, int first, int count, uint64_t addr) {
    if (first < 0 || first >= max || count <= 0 || addr < 0x1000) return;
    if (count > max - first) count = max - first;
    uint64_t a[3] = {base + (size_t)first * size, addr, (uint64_t)count * size};
    cvk_rec_op(A0, CVK_OP_DEFER, a, 3, NULL, 0);
}

static int stage_ok(uint64_t s) { return s < 6; }

/* ---- program and fixed-function state objects */
static void bind_program(Ctx *c) {                      /* (cmd, program, stage bits) */
    CvkProgram *p = A1 >= 0x1000 ? nvn_hobj(A1, CVK_K_PROG) : NULL;
    for (int s = 0; s < 6; s++) {
        if (A2 >> s & 1) set(c, OFF(prog) + (size_t)s * sizeof p, &p, sizeof p);
    }
}
static void bind_blend(Ctx *c) {
    if (A1 < 0x1000) return;
    const uint8_t *b = GUEST(A1);
    set(c, OFF(blend) + (size_t)(b[0] & 7) * 8, b, 8);
}
static void bind_color(Ctx *c) { if (A1 >= 0x1000) set(c, OFF(color), GUEST(A1), 4); }
static void bind_chanmask(Ctx *c) { if (A1 >= 0x1000) set(c, OFF(chanmask), GUEST(A1), 4); }
static void bind_polygon(Ctx *c) { if (A1 >= 0x1000) set(c, OFF(poly), GUEST(A1), 4); }
static void bind_ds(Ctx *c) { if (A1 >= 0x1000) set(c, OFF(ds), GUEST(A1), 8); }
static void bind_ms(Ctx *c) { if (A1 >= 0x1000) set(c, OFF(ms), GUEST(A1), 24); }

static void bind_vattr(Ctx *c) {                        /* (cmd, count, attribs): the attributes past count are off */
    uint32_t v[16];
    memset(v, 0, sizeof v);
    int n = (int)A1 < 16 ? (int)A1 : 16;
    if (A2 >= 0x1000 && n > 0) memcpy(v, GUEST(A2), (size_t)n * 4);
    set(c, OFF(vattr), v, sizeof v);
}
static void bind_vstream(Ctx *c) { set_array(c, OFF(vstream), 8, 16, 0, (int)A1, A2 >= 0x1000 ? GUEST(A2) : NULL); }

/* ---- buffers and textures */
static void bind_vb(Ctx *c) { CvkRange r = {A2, A3}; set_array(c, OFF(vb), 16, 16, (int)A1, 1, &r); }
static void bind_vbs(Ctx *c) { set_array(c, OFF(vb), 16, 16, (int)A1, (int)A2, A3 >= 0x1000 ? GUEST(A3) : NULL); }

#define STAGE_ARRAY(field, n, size) (OFF(field) + (size_t)A1 * (n) * (size))
static void bind_ub(Ctx *c) {
    CvkRange r = {A3, c->x[4]};
    if (stage_ok(A1)) set_array(c, STAGE_ARRAY(ubo, 14, 16), 16, 14, (int)A2, 1, &r);
}
static void bind_ubs(Ctx *c) {
    if (stage_ok(A1)) set_array(c, STAGE_ARRAY(ubo, 14, 16), 16, 14, (int)A2, (int)A3, c->x[4] >= 0x1000 ? GUEST(c->x[4]) : NULL);
}
static void bind_ubs_def(Ctx *c) { if (stage_ok(A1)) defer(c, STAGE_ARRAY(ubo, 14, 16), 16, 14, (int)A2, (int)A3, c->x[4]); }
static void bind_sb(Ctx *c) {
    CvkRange r = {A3, c->x[4]};
    if (stage_ok(A1)) set_array(c, STAGE_ARRAY(ssbo, 16, 16), 16, 16, (int)A2, 1, &r);
}
static void bind_sbs(Ctx *c) {
    if (stage_ok(A1)) set_array(c, STAGE_ARRAY(ssbo, 16, 16), 16, 16, (int)A2, (int)A3, c->x[4] >= 0x1000 ? GUEST(c->x[4]) : NULL);
}
static void bind_sbs_def(Ctx *c) { if (stage_ok(A1)) defer(c, STAGE_ARRAY(ssbo, 16, 16), 16, 16, (int)A2, (int)A3, c->x[4]); }
static void bind_tex(Ctx *c) { if (stage_ok(A1)) set_array(c, STAGE_ARRAY(tex, 32, 8), 8, 32, (int)A2, 1, &A3); }
static void bind_texs(Ctx *c) {
    if (stage_ok(A1)) set_array(c, STAGE_ARRAY(tex, 32, 8), 8, 32, (int)A2, (int)A3, c->x[4] >= 0x1000 ? GUEST(c->x[4]) : NULL);
}
static void bind_texs_def(Ctx *c) { if (stage_ok(A1)) defer(c, STAGE_ARRAY(tex, 32, 8), 8, 32, (int)A2, (int)A3, c->x[4]); }
static void bind_img(Ctx *c) { if (stage_ok(A1)) set_array(c, STAGE_ARRAY(img, 8, 8), 8, 8, (int)A2, 1, &A3); }
static void bind_imgs(Ctx *c) {
    if (stage_ok(A1)) set_array(c, STAGE_ARRAY(img, 8, 8), 8, 8, (int)A2, (int)A3, c->x[4] >= 0x1000 ? GUEST(c->x[4]) : NULL);
}

static void set_tpool(Ctx *c) { CvkTexPool *p = A1 >= 0x1000 ? nvn_hobj(A1, CVK_K_TPOOL) : NULL; set(c, OFF(tpool), &p, sizeof p); }
static void set_spool(Ctx *c) { CvkSmpPool *p = A1 >= 0x1000 ? nvn_hobj(A1, CVK_K_SPOOL) : NULL; set(c, OFF(spool), &p, sizeof p); }

/* ---- viewports and other dynamic state */
static void set_viewport(Ctx *c) {
    float v[4] = {(float)(int32_t)A1, (float)(int32_t)A2, (float)(int32_t)A3, (float)(int32_t)c->x[4]};
    set(c, OFF(vp), v, sizeof v);
}
static void set_viewports(Ctx *c) { set_array(c, OFF(vp), 16, 16, (int)A1, (int)A2, A3 >= 0x1000 ? GUEST(A3) : NULL); }
static void set_scissor(Ctx *c) {
    int32_t v[4] = {(int32_t)A1, (int32_t)A2, (int32_t)A3, (int32_t)c->x[4]};
    set(c, OFF(sc), v, sizeof v);
}
static void set_scissors(Ctx *c) { set_array(c, OFF(sc), 16, 16, (int)A1, (int)A2, A3 >= 0x1000 ? GUEST(A3) : NULL); }
static void set_depth_range(Ctx *c) { float v[2] = {c->v[0].f[0], c->v[1].f[0]}; set(c, OFF(dr), v, sizeof v); }
static void set_depth_ranges(Ctx *c) { set_array(c, OFF(dr), 8, 16, (int)A1, (int)A2, A3 >= 0x1000 ? GUEST(A3) : NULL); }
static void set_blend_color(Ctx *c) { if (A1 >= 0x1000) set(c, OFF(blend_color), GUEST(A1), 16); }
static void set_alpha_ref(Ctx *c) { set(c, OFF(alpha_ref), &c->v[0].f[0], 4); }
static void set_line_width(Ctx *c) { set(c, OFF(line_width), &c->v[0].f[0], 4); }

/* (cmd, faces: 1 front 2 back 3 both, value) */
static void set_faces(Ctx *c, size_t field) {
    uint32_t v = (uint32_t)A2;
    if (A1 & 1) set(c, field, &v, 4);
    if (A1 & 2) set(c, field + 4, &v, 4);
}
static void set_stencil_ref(Ctx *c) { set_faces(c, OFF(stencil_ref)); }
static void set_stencil_mask(Ctx *c) { set_faces(c, OFF(stencil_mask)); }
static void set_stencil_vmask(Ctx *c) { set_faces(c, OFF(stencil_vmask)); }
static void set_depth_clamp(Ctx *c) { uint32_t v = (uint32_t)(A1 & 1); set(c, OFF(depth_clamp), &v, 4); }
static void set_poly_offset(Ctx *c) { float v[3] = {c->v[0].f[0], c->v[1].f[0], c->v[2].f[0]}; set(c, OFF(poly_offset), v, sizeof v); }
static void set_depth_bounds(Ctx *c) {
    uint32_t on = (uint32_t)(A1 & 1);
    float v[2] = {c->v[0].f[0], c->v[1].f[0]};
    set(c, OFF(depth_bounds_on), &on, 4);
    set(c, OFF(depth_bounds), v, sizeof v);
}
static void set_point_size(Ctx *c) { set(c, OFF(point_size), &c->v[0].f[0], 4); }
static void set_sample_mask(Ctx *c) { uint32_t v = (uint32_t)A1; set(c, OFF(sample_mask), &v, 4); }
static void set_raster_discard(Ctx *c) { uint32_t v = (uint32_t)(A1 & 1); set(c, OFF(rasterizer_discard), &v, 4); }
static void set_render_enable(Ctx *c) { uint32_t v = !(A1 & 1); set(c, OFF(render_off), &v, 4); }
static void bind_imgs_def(Ctx *c) { if (stage_ok(A1)) defer(c, STAGE_ARRAY(img, 8, 8), 8, 8, (int)A2, (int)A3, c->x[4]); }
static void set_prim_restart(Ctx *c) { uint32_t v[2] = {(uint32_t)(A1 & 1), (uint32_t)A2}; set(c, OFF(prim_restart_on), v, sizeof v); }

/* ---- draws */
static void draw(Ctx *c, uint32_t mode, uint32_t type, uint32_t first, uint32_t count, uint64_t ia, int32_t bv,
                 uint32_t bi, uint32_t inst) {
    CvkDrawArgs d = {mode, type, first, count, ia, bv, bi, inst ? inst : 1};
    if (count) cvk_rec_op(A0, CVK_OP_DRAW, NULL, 0, &d, sizeof d);
}
static void draw_arrays(Ctx *c) { draw(c, (uint32_t)A1, 0, (uint32_t)A2, (uint32_t)A3, 0, 0, 0, 1); }
static void draw_arrays_inst(Ctx *c) {
    draw(c, (uint32_t)A1, 0, (uint32_t)A2, (uint32_t)A3, 0, 0, (uint32_t)c->x[4], (uint32_t)c->x[5]);
}
static void draw_elements(Ctx *c) { draw(c, (uint32_t)A1, (uint32_t)A2, 0, (uint32_t)A3, c->x[4], 0, 0, 1); }
static void draw_elements_bv(Ctx *c) { draw(c, (uint32_t)A1, (uint32_t)A2, 0, (uint32_t)A3, c->x[4], (int32_t)c->x[5], 0, 1); }
static void draw_elements_inst(Ctx *c) {
    draw(c, (uint32_t)A1, (uint32_t)A2, 0, (uint32_t)A3, c->x[4], (int32_t)c->x[5], (uint32_t)c->x[6], (uint32_t)c->x[7]);
}

/* indirect: the arguments are read from guest memory when the commands run (shortcut: arguments a shader writes in the
 * same submit are not seen yet; none seen) */
static void draw_arrays_indirect(Ctx *c) {               /* (cmd, mode, indirect address) */
    CvkDrawArgs d = {.mode = (uint32_t)A1, .count = 1, .instances = 1, .indirect = A2};
    if (A2 >= 0x1000) cvk_rec_op(A0, CVK_OP_DRAW, NULL, 0, &d, sizeof d);
}
static void draw_elements_indirect(Ctx *c) {             /* (cmd, mode, index type, index address, indirect address) */
    CvkDrawArgs d = {.mode = (uint32_t)A1, .index_type = (uint32_t)A2, .count = 1, .index_addr = A3, .instances = 1,
                     .indirect = c->x[4]};
    if (c->x[4] >= 0x1000 && A3 >= 0x1000) cvk_rec_op(A0, CVK_OP_DRAW, NULL, 0, &d, sizeof d);
}
static void dispatch_indirect(Ctx *c) {                  /* (cmd, indirect address): x, y, z work groups */
    uint64_t a[4] = {0, 0, 0, A1};
    if (A1 >= 0x1000) cvk_rec_op(A0, CVK_OP_DISPATCH, a, 4, NULL, 0);
}

/* (cmd, buffer address, buffer size, offset, data size, data): the bytes land in the buffer when the commands run */
static void update_ubo(Ctx *c) {
    if (c->x[5] < 0x1000 || !c->x[4] || c->x[4] > 65536 || A3 + c->x[4] > A2) return;
    uint64_t a[1] = {A1 + A3};
    cvk_rec_op(A0, CVK_OP_UBO_UPDATE, a, 1, GUEST(c->x[5]), (uint32_t)c->x[4]);
}
static void dispatch(Ctx *c) {                         /* (cmd, groups x, y, z) */
    uint64_t a[3] = {(uint32_t)A1, (uint32_t)A2, (uint32_t)A3};
    if (a[0] && a[1] && a[2]) cvk_rec_op(A0, CVK_OP_DISPATCH, a, 3, NULL, 0);
}
static void barrier(Ctx *c) { uint64_t a[1] = {A1}; cvk_rec_op(A0, CVK_OP_BARRIER, a, 1, NULL, 0); }
static void no_effect(Ctx *c) { (void)c; }       /* scratch memory: the translated shaders keep their locals themselves */

ImportFn cvk_pick_rec(const char *name) {
    static const struct { const char *n; ImportFn fn; } tab[] = {
        {"nvnCommandBufferBindProgram", bind_program}, {"nvnCommandBufferBindBlendState", bind_blend},
        {"nvnCommandBufferBindColorState", bind_color}, {"nvnCommandBufferBindChannelMaskState", bind_chanmask},
        {"nvnCommandBufferBindPolygonState", bind_polygon}, {"nvnCommandBufferBindDepthStencilState", bind_ds},
        {"nvnCommandBufferBindMultisampleState", bind_ms}, {"nvnCommandBufferBindVertexAttribState", bind_vattr},
        {"nvnCommandBufferBindVertexStreamState", bind_vstream}, {"nvnCommandBufferBindVertexBuffer", bind_vb},
        {"nvnCommandBufferBindVertexBuffers", bind_vbs}, {"nvnCommandBufferBindUniformBuffer", bind_ub},
        {"nvnCommandBufferBindUniformBuffers", bind_ubs}, {"nvnCommandBufferBindUniformBuffersDeferred", bind_ubs_def},
        {"nvnCommandBufferBindStorageBuffer", bind_sb}, {"nvnCommandBufferBindStorageBuffers", bind_sbs},
        {"nvnCommandBufferBindStorageBuffersDeferred", bind_sbs_def}, {"nvnCommandBufferBindTexture", bind_tex},
        {"nvnCommandBufferBindTextures", bind_texs}, {"nvnCommandBufferBindTexturesDeferred", bind_texs_def},
        {"nvnCommandBufferBindImage", bind_img}, {"nvnCommandBufferBindImages", bind_imgs},
        {"nvnCommandBufferSetTexturePool", set_tpool}, {"nvnCommandBufferSetSamplerPool", set_spool},
        {"nvnCommandBufferSetViewport", set_viewport}, {"nvnCommandBufferSetViewports", set_viewports},
        {"nvnCommandBufferSetScissor", set_scissor}, {"nvnCommandBufferSetScissors", set_scissors},
        {"nvnCommandBufferSetDepthRange", set_depth_range}, {"nvnCommandBufferSetDepthRanges", set_depth_ranges},
        {"nvnCommandBufferSetBlendColor", set_blend_color}, {"nvnCommandBufferSetAlphaRef", set_alpha_ref},
        {"nvnCommandBufferSetLineWidth", set_line_width}, {"nvnCommandBufferSetStencilRef", set_stencil_ref},
        {"nvnCommandBufferSetStencilMask", set_stencil_mask}, {"nvnCommandBufferSetStencilValueMask", set_stencil_vmask},
        {"nvnCommandBufferSetDepthClamp", set_depth_clamp}, {"nvnCommandBufferSetPolygonOffsetClamp", set_poly_offset},
        {"nvnCommandBufferSetDepthBounds", set_depth_bounds}, {"nvnCommandBufferSetPrimitiveRestart", set_prim_restart},
        {"nvnCommandBufferDrawArrays", draw_arrays}, {"nvnCommandBufferDrawArraysInstanced", draw_arrays_inst},
        {"nvnCommandBufferDrawElements", draw_elements}, {"nvnCommandBufferDrawElementsBaseVertex", draw_elements_bv},
        {"nvnCommandBufferDrawElementsInstanced", draw_elements_inst},
        {"nvnCommandBufferUpdateUniformBuffer", update_ubo}, {"nvnCommandBufferBarrier", barrier},
        {"nvnCommandBufferDispatchCompute", dispatch}, {"nvnCommandBufferDispatchComputeIndirect", dispatch_indirect},
        {"nvnCommandBufferDrawArraysIndirect", draw_arrays_indirect},
        {"nvnCommandBufferDrawElementsIndirect", draw_elements_indirect},
        {"nvnCommandBufferSetPointSize", set_point_size}, {"nvnCommandBufferSetSampleMask", set_sample_mask},
        {"nvnCommandBufferSetRasterizerDiscard", set_raster_discard}, {"nvnCommandBufferSetRenderEnable", set_render_enable},
        {"nvnCommandBufferBindImagesDeferred", bind_imgs_def},
        {"nvnCommandBufferSetShaderScratchMemory", no_effect},
    };
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++) {
        if (strcmp(name, tab[i].n) == 0) return tab[i].fn;
    }
    return NULL;
}

/* NVN's defaults where a game may draw before binding a state object */
void cvk_draw_state_reset(CvkDrawState *s) {
    memset(s, 0, sizeof *s);
    for (int t = 0; t < 8; t++) {
        static const uint8_t blend_default[8] = {0, 2, 1, 2, 1, 1, 1, 0};    /* ONE, ZERO, ONE, ZERO, ADD, ADD */
        memcpy(s->blend[t], blend_default, 8);
        s->blend[t][0] = (uint8_t)t;
    }
    s->color[1] = 3;                    /* logic op COPY: off */
    s->color[2] = 8;                    /* alpha test ALWAYS */
    s->chanmask = 0xffffffffu;
    s->poly[1] = 1;                     /* front face CCW */
    s->poly[2] = 2;                     /* fill */
    s->ds = 0x1111118822ull;            /* nvn_vk_state.c ds_defaults: depth func LESS, stencil ALWAYS, ops KEEP */
    s->line_width = 1.0f;
    for (int i = 0; i < 16; i++) s->dr[i][1] = 1.0f;
    for (int f = 0; f < 2; f++) s->stencil_mask[f] = s->stencil_vmask[f] = 0xffu;
    s->depth_bounds[1] = 1.0f;
    s->point_size = 1.0f;
    s->sample_mask = 0xffffffffu;
}
