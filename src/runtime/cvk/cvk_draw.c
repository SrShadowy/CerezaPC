/*
 * CerezaPC cvk — one graphics draw: shaders, textures, buffers, descriptors, dynamic state.
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * Order (texture uploads and layout changes cannot run inside a pass): programs and variants -> pipeline -> textures
 * (outside the pass) -> pass -> buffers and descriptors -> state -> draw.
 * Textures, buffers and descriptor sets: cvk_bind.c.
 * Orientation (lesson 4): the viewport is flipped (y + h, -h) on every target; NVN's front face is used as it is.
 */
#include <stdlib.h>
#include <string.h>

#include "cvk_draw.h"

void cvk_uitrace(const CvkDrawState *s, const CvkDrawArgs *a, const CvkBound *b);   /* cvk_uitrace.c (header at budget) */
int cvk_uitrace_armed(void);

static long g_draws, g_skipped_prog, g_skipped_pipe, g_skipped_pass;

long cvk_draw_total(void) { return g_draws; }

static int index_data(const CvkDrawArgs *a, CvkSpan *out, VkIndexType *type, uint32_t *count) {
    uint32_t n = a->count, isz = a->index_type == 0 ? 1 : a->index_type == 1 ? 2 : 4;
    int quads = a->mode == 7, loop = a->mode == 2;
    const uint8_t *src = a->index_addr ? (const uint8_t *)(uintptr_t)a->index_addr : NULL;
    if (src && !quads && !loop && isz != 1) {
        *type = isz == 2 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32;
        *count = n;
        return cvk_buf_copy(a->index_addr, (uint64_t)n * isz, out);
    }
    uint32_t m = quads ? n / 4 * 6 : loop ? n + 1 : n;
    uint32_t *dst = cvk_buf_alloc((VkDeviceSize)m * 4, out);
    if (!dst) return 0;
    for (uint32_t k = 0; k < m; k++) {
        static const uint8_t quad[6] = {0, 1, 2, 0, 2, 3};
        uint32_t j = quads ? (k / 6) * 4 + quad[k % 6] : loop && k == n ? 0 : k;
        uint32_t v = a->first + j;
        if (src) v = isz == 1 ? src[j] : isz == 2 ? ((const uint16_t *)src)[j] : ((const uint32_t *)src)[j];
        dst[k] = v;
    }
    *type = VK_INDEX_TYPE_UINT32;
    *count = m;
    return 1;
}

static void dynamic_state(VkCommandBuffer cmd, const CvkDrawState *s, VkExtent2D ext, uint32_t topo_mode, float sx,
                          float sy) {
    float x = s->vp[0][0] * sx, y = s->vp[0][1] * sy, w = s->vp[0][2] * sx, h = s->vp[0][3] * sy;   /* game -> image pixels */
    if (w <= 0 || h <= 0) {
        x = y = 0;
        w = (float)ext.width;
        h = (float)ext.height;
    }
    VkViewport vp = {x, y + h, w, -h, s->dr[0][0], s->dr[0][1]};
    vkCmdSetViewportWithCount(cmd, 1, &vp);
    VkRect2D sc = {{0, 0}, ext};
    if (s->sc[0][2] > 0 && s->sc[0][3] > 0) {
        int32_t gx0 = s->sc[0][0] > 0 ? s->sc[0][0] : 0, gy0 = s->sc[0][1] > 0 ? s->sc[0][1] : 0;
        int32_t x0 = (int32_t)((float)gx0 * sx + 0.5f), y0 = (int32_t)((float)gy0 * sy + 0.5f);
        int32_t x1 = (int32_t)((float)(s->sc[0][0] + s->sc[0][2]) * sx + 0.5f);
        int32_t y1 = (int32_t)((float)(s->sc[0][1] + s->sc[0][3]) * sy + 0.5f);
        if (x1 > (int32_t)ext.width) x1 = (int32_t)ext.width;
        if (y1 > (int32_t)ext.height) y1 = (int32_t)ext.height;
        sc.offset = (VkOffset2D){x0, y0};
        sc.extent = (VkExtent2D){x1 > x0 ? (uint32_t)(x1 - x0) : 0, y1 > y0 ? (uint32_t)(y1 - y0) : 0};
    }
    vkCmdSetScissorWithCount(cmd, 1, &sc);
    vkCmdSetLineWidth(cmd, g_cvk.has_wide_lines && s->line_width > 0 ? s->line_width : 1.0f);
    vkCmdSetDepthBias(cmd, s->poly_offset[1], s->poly_offset[2], s->poly_offset[0]);
    int bias_bit = s->poly[2] == 0 ? 1 : s->poly[2] == 1 ? 2 : 4;
    vkCmdSetDepthBiasEnable(cmd, (s->poly[3] & bias_bit) != 0);
    vkCmdSetBlendConstants(cmd, s->blend_color);
    for (int f = 0; f < 2; f++) {
        VkStencilFaceFlags face = f ? VK_STENCIL_FACE_BACK_BIT : VK_STENCIL_FACE_FRONT_BIT;
        vkCmdSetStencilCompareMask(cmd, face, s->stencil_vmask[f]);
        vkCmdSetStencilWriteMask(cmd, face, s->stencil_mask[f]);
        vkCmdSetStencilReference(cmd, face, s->stencil_ref[f]);
        uint64_t d = s->ds;
        uint32_t func = (uint32_t)(d >> (f ? 12 : 8)) & 15, base = f ? 28 : 16;
        uint32_t fail = (uint32_t)(d >> base) & 15, zfail = (uint32_t)(d >> (base + 4)) & 15, zpass = (uint32_t)(d >> (base + 8)) & 15;
        vkCmdSetStencilOp(cmd, face, fail ? (VkStencilOp)(fail - 1) : VK_STENCIL_OP_KEEP,
                          zpass ? (VkStencilOp)(zpass - 1) : VK_STENCIL_OP_KEEP,
                          zfail ? (VkStencilOp)(zfail - 1) : VK_STENCIL_OP_KEEP,
                          func ? (VkCompareOp)(func - 1) : VK_COMPARE_OP_ALWAYS);
    }
    if (g_cvk.has_dyn_clamp) {                   /* VK_EXT_extended_dynamic_state3: not in the pipeline (cvk_pipe.c) */
        static PFN_vkCmdSetDepthClampEnableEXT set_clamp;
        if (!set_clamp) set_clamp = (PFN_vkCmdSetDepthClampEnableEXT)vkGetDeviceProcAddr(g_cvk.dev, "vkCmdSetDepthClampEnableEXT");
        if (set_clamp) set_clamp(cmd, s->depth_clamp != 0);
    }
    vkCmdSetCullMode(cmd, (VkCullModeFlags)(s->poly[0] & 3));
    vkCmdSetFrontFace(cmd, s->poly[1] == 0 ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE);
    uint32_t dfunc = (uint32_t)(s->ds >> 4) & 15;
    vkCmdSetDepthTestEnable(cmd, s->ds & 1);
    vkCmdSetDepthWriteEnable(cmd, (s->ds >> 1) & 1);
    vkCmdSetDepthCompareOp(cmd, dfunc ? (VkCompareOp)(dfunc - 1) : VK_COMPARE_OP_LESS);
    vkCmdSetStencilTestEnable(cmd, (s->ds >> 2) & 1);
    int strip = topo_mode == 3 || topo_mode == 5 || topo_mode == 6 || topo_mode == 8 || topo_mode == 9;
    vkCmdSetPrimitiveRestartEnable(cmd, strip && s->prim_restart_on);
    vkCmdSetRasterizerDiscardEnable(cmd, s->rasterizer_discard != 0);
    if (g_cvk.has_depth_bounds) {
        vkCmdSetDepthBoundsTestEnable(cmd, s->depth_bounds_on);
        vkCmdSetDepthBounds(cmd, s->depth_bounds[0], s->depth_bounds[1]);
    }
}

static CvkShader *stage_shader(CvkProgram *p, int st) {
    if (!p || !cvk_shq_wait(p)) return NULL;
    CvkShader *sh = p->sh[st];
    return sh && sh->state == CVK_SH_READY ? sh : NULL;
}

int cvk_draw(VkCommandBuffer cmd, CvkPass *pass, const CvkDrawState *s, const CvkDrawArgs *a) {
    CvkProgram *vp = s->prog[0], *fp = s->prog[1];
    CvkShader *vs = stage_shader(vp, 0), *fs = stage_shader(fp, 1);
    if (!vs || (fp && !fs)) {
        g_skipped_prog++;
        return 0;
    }
    static CvkBound b;                                   /* large: kept out of the stack (one draw at a time, under the lock) */
    uint32_t int_tex, sint_tex, unused_i, unused_s;
    uint32_t armed = cvk_uitrace_armed() ? 0xffffffffu : 0u;
    cvk_bind_resolve(s, 0, armed | vs->meta.tex_units, armed | vs->meta.images, &b, &unused_i, &unused_s);
    cvk_bind_resolve(s, 1, armed | (fs ? fs->meta.tex_units : 0u), armed | (fs ? fs->meta.images : 0u), &b, &int_tex, &sint_tex);
    cvk_uitrace(s, a, &b);                               /* CVK_UI_TRACE (cvk_uitrace.c): RE aid, off by default */
    VkVertexInputAttributeDescription attr[16];
    VkVertexInputBindingDescription bind[17];
    uint32_t nattr, nbind, int_attrs, sint_attrs;
    cvk_vertex_input(vs, s, attr, &nattr, bind, &nbind, &int_attrs, &sint_attrs);
    uint32_t force = fs ? fs->meta.in_attr : 0;
    if ((int_attrs & vs->meta.int_dep) || (force & ~vs->meta.out_attr))
        vs = cvk_shader_variant(vp, 0, int_attrs & vs->meta.int_dep, sint_attrs & vs->meta.int_dep, 0, 0, force);
    if (fs && (int_tex & fs->meta.int_dep)) fs = cvk_shader_variant(fp, 1, 0, 0, int_tex & fs->meta.int_dep, sint_tex & fs->meta.int_dep, 0);
    CvkPipeIn pin = {vs, fs, {0}, VK_FORMAT_UNDEFINED, 0, 1, a->mode};
    cvk_pass_formats(pass, &pin);
    const CvkPipe *pp = vs && (!fp || fs) ? cvk_pipe_get(&pin, s) : NULL;
    if (!pp) {
        g_skipped_pipe++;
        return 0;
    }
    const CvkShader *sh[6] = {vs, fs};
    cvk_bind_prepare(cmd, pass, pp->lay, &b);
    if (!cvk_pass_begin(cmd, pass)) {
        g_skipped_pass++;
        return 0;
    }
    CvkProgram *const prog[6] = {vp, fp};
    VkDescriptorSet sets[CVK_SETS];
    if (!cvk_bind_sets(pp->lay, s, prog, sh, &b, sets)) return 0;
    for (uint32_t i = 0; i < nbind; i++) {
        uint32_t st = bind[i].binding;
        CvkSpan sp;
        VkDeviceSize size = VK_WHOLE_SIZE;
        if (st >= 16) {                                  /* unbound attributes read (0, 0, 0, 1), as Maxwell's constant */
            float *one = cvk_buf_alloc(16, &sp);
            if (one) {
                one[0] = one[1] = one[2] = 0.0f;
                one[3] = 1.0f;
            } else {
                cvk_buf_dummy(&sp);
            }
        } else if (!cvk_buf_copy(s->vb[st].addr, s->vb[st].size, &sp)) {
            cvk_buf_dummy(&sp);
        } else {
            size = s->vb[st].size;                       /* a vertex past it reads zero (robustBufferAccess), as on Maxwell */
        }
        vkCmdBindVertexBuffers2(cmd, st, 1, &sp.buf, &sp.off, &size, NULL);
    }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pp->pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pp->lay->layout, 0, (uint32_t)pp->lay->nsets, sets, 0, NULL);
    float sx, sy;
    cvk_pass_scale(pass, &sx, &sy);
    /* the translator's MXPC block: alpha test, point size, then game pixels per image pixel (gl_FragCoord, screen_scale) */
    struct { uint32_t alpha[2]; float point_size, fcs, fcs_y, pad; } pc = {{s->color[2], 0}, s->point_size > 0 ? s->point_size : 1.0f,
                                                                           1.0f / sx, 1.0f / sy, 0};
    memcpy(&pc.alpha[1], &s->alpha_ref, 4);
    vkCmdPushConstants(cmd, pp->lay->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    dynamic_state(cmd, s, cvk_pass_extent(pass), a->mode, sx, sy);
    if (a->index_addr || a->mode == 7 || a->mode == 2) {
        CvkSpan ib;
        VkIndexType it;
        uint32_t n;
        if (!index_data(a, &ib, &it, &n)) return 0;
        vkCmdBindIndexBuffer(cmd, ib.buf, ib.off, it);
        vkCmdDrawIndexed(cmd, n, a->instances, 0, a->index_addr ? a->base_vertex : 0, a->base_instance);
    } else {
        vkCmdDraw(cmd, a->count, a->instances, a->first, a->base_instance);
    }
    cvk_bind_done(pp->lay, sh, &b);
    g_draws++;
    return 1;
}

void cvk_draw_report(FILE *out) {
    fprintf(out, "cvk: draws %ld; skipped: %ld program not ready / failed, %ld pipeline, %ld no target\n", g_draws,
            g_skipped_prog, g_skipped_pipe, g_skipped_pass);
}
