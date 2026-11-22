/*
 * CerezaPC NVN OpenGL Backend — NVN Samplers, Textures & State Getters
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */


/* ---- samplers: NVNsamplerBuilder and NVNsampler both hold a SamplerParams */
static void smpb_border_i(Ctx *c) { if (A1) { memcpy(SMP->border, P(A1), 16); SMP->border_kind = strstr(hostfn_current_name(), "ui") ? 1 : 2; } }
static void smpb_border_f(Ctx *c) { if (A1) { memcpy(SMP->border, P(A1), 16); SMP->border_kind = 0; } }
static void smpb_lod_snap(Ctx *c) { SMP->lod_snap = F0; }
static void smp_get_minmag(Ctx *c) { if (A1) wr32(A1, SMP->min); if (A2) wr32(A2, SMP->mag); }
static void smp_get_wrap(Ctx *c) { if (A1) wr32(A1, SMP->ws); if (A2) wr32(A2, SMP->wt); if (A3) wr32(A3, SMP->wr); }
static void smp_get_lodclamp(Ctx *c) { if (A1) memcpy(P(A1), &SMP->lodmin, 4); if (A2) memcpy(P(A2), &SMP->lodmax, 4); }
static void smp_get_lodbias(Ctx *c) { F0 = SMP->bias; }
static void smp_get_compare(Ctx *c) { if (A1) wr32(A1, SMP->cmode); if (A2) wr32(A2, SMP->cfunc); }
static void smp_get_border(Ctx *c) { if (A1) memcpy(P(A1), SMP->border, 16); }
static void smp_get_aniso(Ctx *c) { F0 = SMP->aniso; }
static void smp_get_reduction(Ctx *c) { RET(SMP->reduction); }
static void smp_get_lod_snap(Ctx *c) { F0 = SMP->lod_snap; }
static void smp_compare(Ctx *c) { RET(A0 && A1 && !memcmp(P(A0), P(A1), sizeof(SamplerParams))); }
static void smp_finalize(Ctx *c) { nvn_label_drop(A0); }      /* the parameters live in the guest object; OpenGL sampler objects are shared by value */
static void spool_finalize(Ctx *c) {
    gl_barrier();
    SamplerPool *sp = hobj(A0, K_SPOOL);
    if (!sp) return;
    AcquireSRWLockExclusive(&g_pool_lock);
    sp->count = 0;                                      /* the record itself stays: recorded SetSamplerPool commands may still name it */
    ReleaseSRWLockExclusive(&g_pool_lock);
    wr32(A0 + 8, 0);
    nvn_label_drop(A0);
}
static void spool_get_pool(Ctx *c) { SamplerPool *sp = hobj(A0, K_SPOOL); RET(sp ? sp->mempool : 0); }
static void spool_get_offset(Ctx *c) { SamplerPool *sp = hobj(A0, K_SPOOL); RET(sp ? sp->offset : 0); }
static void spool_get_size(Ctx *c) { SamplerPool *sp = hobj(A0, K_SPOOL); RET(sp ? sp->count : 0); }

/* ---- textures */
static void texb_get_swizzle(Ctx *c) { for (int i = 0; i < 4; i++) if (c->x[1 + i]) wr32(c->x[1 + i], TB->swz[i]); }
static void texb_get_dsmode(Ctx *c) { RET(TB->dsmode); }
static void texb_get_pool(Ctx *c) { RET(TB->pool); }
static void texb_get_offset(Ctx *c) { RET(TB->offset); }
static void texb_get_packaged(Ctx *c) { RET(TB->packaged); }
static void texb_get_layout(Ctx *c) { if (A1) memcpy(P(A1), TB->layout, 8); }
static void texb_get_stride(Ctx *c) { RET(TB->stride); }
static void texb_set_glname(Ctx *c) { TB->glname = (uint32_t)A1; }
static void texb_get_glname(Ctx *c) { RET(TB->glname); }
static void tex_get_swizzle(Ctx *c) { Tex *t = hobj(A0, K_TEX); for (int i = 0; t && i < 4; i++) if (c->x[1 + i]) wr32(c->x[1 + i], t->b.swz[i]); }
TEXGET(tex_get_pool, t->b.pool)
static void tex_compare(Ctx *c) {                       /* two textures are the same when they describe the same storage the same way */
    Tex *a = hobj(A0, K_TEX), *b = hobj(A1, K_TEX);
    RET(a && b && (a == b || !memcmp(&a->b, &b->b, sizeof a->b)));
}
static void view_offset(Ctx *c, TexBuilder *b) {       /* (texture or builder, view): where the view's first level and layer start in the storage */
    View v;
    TexLayout L;
    if (!b || !A1 || (b->flags & 0x10)) { RET(0); return; }
    memcpy(&v, P(A1), sizeof v);
    tex_lay(b, &L);
    int level = (v.set & 0x81) == 0x81 ? v.lvl0 : 0, layer = (v.set & 0x82) == 0x82 ? v.lay0 : 0;
    if (level < 0 || level >= L.levels || layer < 0 || layer >= L.layers) { RET(0); return; }
    RET((uint64_t)(tex_level_ptr(&L, (const uint8_t *)0x1000, level, layer) - (const uint8_t *)0x1000));
}
static void tex_view_offset(Ctx *c) { Tex *t = hobj(A0, K_TEX); view_offset(c, t ? &t->b : NULL); }
static void texb_view_offset(Ctx *c) { TexBuilder b = *TB; view_offset(c, &b); }   /* NVN 55 */
/* ReadJob: nvn_front.h (V1 session 5: the Vulkan back end reads texels too) */
/* nvnTextureReadTexels: texels of a region as tightly packed rows (or with the given strides). nvnTextureInvalidateTexels: what
 * the GPU rendered or copied into the texture becomes readable in its pool memory, in the texture's own (block-linear) layout. */
static void job_read_texels(void *arg) {
    ReadJob *j = arg;
    Tex *t = j->tex;
    Fmt f;
    static uint8_t *tmp;
    static size_t tmp_cap;
    static int nlog;
    if (!fmt_get(t->b.format, &f)) return;
    tex_sync(t);
    while (glGetError()) {}
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    int level = j->has_view && (j->view.set & 0x81) == 0x81 ? j->view.lvl0 : 0, layer0 = j->has_view && (j->view.set & 0x82) == 0x82 ? j->view.lay0 : 0;
    GLenum fo = f.kind == 1 ? 0x1902 : f.kind == 2 ? GL_STENCIL_INDEX_ : f.format;
    if (!j->to_pool) {
        const int *r = j->region;
        int d = r[5] > 0 ? r[5] : 1, z = t->b.target == 2 ? r[2] : layer0 + r[2];
        size_t rows = (size_t)(r[4] + f.bh - 1) / f.bh, rowb = j->row_stride ? (size_t)j->row_stride : ((size_t)(r[3] + f.bw - 1) / f.bw) * f.bpb;
        size_t bytes = (j->image_stride ? (size_t)j->image_stride : rowb * rows) * (size_t)d;
        if (j->row_stride && f.kind != 4) glPixelStorei(0x0D02 /* PACK_ROW_LENGTH */, (GLint)(j->row_stride / f.bpb));
        if (j->image_stride && j->row_stride && f.kind != 4) glPixelStorei(0x806C /* PACK_IMAGE_HEIGHT */, (GLint)(j->image_stride / j->row_stride));
        if (f.kind == 4) glGetCompressedTextureSubImage(t->o.gl, level, r[0], r[1], z, r[3], r[4], d, (GLsizei)bytes, j->out);
        else glGetTextureSubImage(t->o.gl, level, r[0], r[1], z, r[3], r[4], d, fo, f.type, (GLsizei)bytes, j->out);
        glPixelStorei(0x0D02, 0); glPixelStorei(0x806C, 0);
    } else if (t->mem && t->gpu_written && !t->b.packaged) {
        const TexFormat *tf = tex_format(t->b.format);
        TexLayout L;
        if (tf && tf->sw_decode) { logf_limited(&nlog, 5, "nvn_gl: InvalidateTexels on a texture of format 0x%x that is kept decoded: its pool memory is not rewritten\n", t->b.format); return; }
        if (t->b.samples > 1) { logf_limited(&nlog, 5, "nvn_gl: InvalidateTexels on a multisample texture: its pool memory is not rewritten\n"); return; }
        if (t->b.flags & 0x10) {
            int64_t stride = t->b.stride ? t->b.stride : (int64_t)t->b.width * f.bpb;
            if (f.kind == 4 || t->mem + stride * t->b.height > t->limit) return;
            glPixelStorei(0x0D02, (GLint)(stride / f.bpb));
            glGetTextureSubImage(t->o.gl, 0, 0, 0, 0, t->b.width, t->b.height, 1, fo, f.type, (GLsizei)(stride * t->b.height), t->mem);
            glPixelStorei(0x0D02, 0);
        } else {
            tex_lay(&t->b, &L);
            if (level >= L.levels || level >= t->glevels) return;
            for (int layer = 0; layer < L.layers; layer++) {
                uint8_t *dst = (uint8_t *)(uintptr_t)tex_level_ptr(&L, t->mem, level, layer);
                size_t lin = L.lvl_linear_size[level];
                if (t->limit && dst + L.lvl_size[level] > t->limit) return;
                if (lin > tmp_cap) { tmp_cap = lin * 2; tmp = realloc(tmp, tmp_cap); }
                int is3d = t->b.target == 2;
                if (f.kind == 4) glGetCompressedTextureSubImage(t->o.gl, level, 0, 0, is3d ? 0 : layer, L.lvl_w[level], L.lvl_h[level], is3d ? L.lvl_d[level] : 1, (GLsizei)lin, tmp);
                else glGetTextureSubImage(t->o.gl, level, 0, 0, is3d ? 0 : layer, L.lvl_w[level], L.lvl_h[level], is3d ? L.lvl_d[level] : 1, fo, f.type, (GLsizei)lin, tmp);
                tex_swizzle_level(&L, level, tmp, dst);
            }
        }
        t->hash = mem_hash(t->mem, t->data_size, t->ww_hashed || (t->b.flags & 0x10) != 0);
    }
    GLenum e = glGetError();
    if (e) logf_limited(&nlog, 10, "nvn_gl: reading texels of texture %dx%dx%d format 0x%x failed: GL error 0x%x\n", t->b.width, t->b.height, t->b.depth, t->b.format, e);
}
static void tex_read_texels(Ctx *c) {                   /* (texture, view, region, out) [, rowStride, imageStride] */
    ReadJob j;
    memset(&j, 0, sizeof j);
    j.tex = hobj(A0, K_TEX); j.out = P(A3);
    if (!j.tex || !A2 || !A3) return;
    if (A1) { memcpy(&j.view, P(A1), sizeof j.view); j.has_view = 1; }
    memcpy(j.region, P(A2), 24);
    if (strstr(hostfn_current_name(), "Strided")) { j.row_stride = (int64_t)A4; j.image_stride = (int64_t)A5; }
    gl_run(g_rb->read_texels, &j);
}
static void tex_invalidate_texels(Ctx *c) {             /* (texture, view, region) */
    ReadJob j;
    memset(&j, 0, sizeof j);
    j.tex = hobj(A0, K_TEX); j.to_pool = 1;
    if (!j.tex) return;
    if (A1) { memcpy(&j.view, P(A1), sizeof j.view); j.has_view = 1; }
    gl_run(g_rb->read_texels, &j);
}
static void view_get_levels(Ctx *c) { if (A1) wr32(A1, (uint32_t)TV->lvl0); if (A2) wr32(A2, (uint32_t)TV->nlvl); RET((TV->set & 0x81) == 0x81); }
static void view_get_layers(Ctx *c) { if (A1) wr32(A1, (uint32_t)TV->lay0); if (A2) wr32(A2, (uint32_t)TV->nlay); RET((TV->set & 0x82) == 0x82); }
static void view_get_format(Ctx *c) { if (A1) wr32(A1, TV->format); RET((TV->set & 0x84) == 0x84); }
static void view_get_swizzle(Ctx *c) { for (int i = 0; i < 4; i++) if (c->x[1 + i]) wr32(c->x[1 + i], TV->swz[i]); RET((TV->set & 0x88) == 0x88); }
static void view_get_dsmode(Ctx *c) { if (A1) wr32(A1, TV->dsmode); RET((TV->set & 0x90) == 0x90); }
static void view_get_target(Ctx *c) { if (A1) wr32(A1, TV->target); RET((TV->set & 0xa0) == 0xa0); }
static void view_compare(Ctx *c) { RET(A0 && A1 && !memcmp(P(A0), P(A1), sizeof(View))); }
static void tpool_finalize(Ctx *c) {
    gl_barrier();
    TexPool *tp = hobj(A0, K_TPOOL);
    if (!tp) return;
    AcquireSRWLockExclusive(&g_pool_lock);
    tp->count = 0;                                      /* the record itself stays: recorded SetTexturePool commands may still name it */
    ReleaseSRWLockExclusive(&g_pool_lock);
    wr32(A0 + 8, 0);
    nvn_label_drop(A0);
}
static void tpool_get_pool(Ctx *c) { TexPool *tp = hobj(A0, K_TPOOL); RET(tp ? tp->mempool : 0); }
static void tpool_get_offset(Ctx *c) { TexPool *tp = hobj(A0, K_TPOOL); RET(tp ? tp->offset : 0); }
static void tpool_get_size(Ctx *c) { TexPool *tp = hobj(A0, K_TPOOL); RET(tp ? tp->count : 0); }

/* ---- programs */
static void prog_sample_shading(Ctx *c) { Prog *p = hobj(A0, K_PROG); if (p) p->sample_shading = (int)A1; }    /* 0 as the shader says, 1 forced on, 2 forced off */

/* ---- window */
static void wb_defaults(Ctx *c) { memset(P(A0), 0, 0x40); wr8(A0 + 4, 1); }
static void wb_native(Ctx *c) { wr64(A0 + 56, A1); }
static void wb_interval(Ctx *c) { wr8(A0 + 4, (uint8_t)A1); }
static void wb_num_active(Ctx *c) { wr8(A0 + 5, (uint8_t)A1); }
static void wb_get_native(Ctx *c) { RET(rd64(A0 + 56)); }
static void wb_get_interval(Ctx *c) { RET(rd8(A0 + 4)); }
static void wb_get_num_textures(Ctx *c) { RET(rd32(A0) & 0xff); }
static void wb_get_num_active(Ctx *c) { RET(rd8(A0 + 5) ? rd8(A0 + 5) : (rd32(A0) & 0xff)); }
static void wb_get_texture(Ctx *c) { RET((uint32_t)A1 < 6 ? rd64(A0 + 8 + (A1 & 7) * 8) : 0); }
static void win_finalize(Ctx *c) { gl_barrier(); Window *w = hobj(A0, K_WIN); if (w) { wr32(A0 + 8, 0); w->count = 0; } nvn_label_drop(A0); }
static void win_set_interval(Ctx *c) { Window *w = hobj(A0, K_WIN); if (w) { if (w->interval != (int)A1) printf("nvn: nvnWindowSetPresentInterval %d (was %d), frame %lld, from %llx\n", (int)A1, w->interval, nvn_front_frame_next(), (unsigned long long)c->x[30]); w->interval = (int)A1; display_set_interval((int)A1); } }   /* [Recomps#1] logged */
static void win_get_interval(Ctx *c) { Window *w = hobj(A0, K_WIN); RET(w ? w->interval : 1); }
static void win_get_native(Ctx *c) { Window *w = hobj(A0, K_WIN); RET(w ? w->native : 0); }
static void win_get_num_textures(Ctx *c) { Window *w = hobj(A0, K_WIN); RET(w ? w->count : 0); }
static void win_get_num_active(Ctx *c) { Window *w = hobj(A0, K_WIN); RET(w ? (w->nactive ? w->nactive : w->count) : 0); }
static void win_set_num_active(Ctx *c) { Window *w = hobj(A0, K_WIN); if (w && (int)A1 >= 1 && (int)A1 <= w->count) w->nactive = (int)A1; }
static void win_get_crop(Ctx *c) {                      /* (window, NVNrectangle *): the crop set, or the whole texture */
    Window *w = hobj(A0, K_WIN);
    if (!w || !A1) return;
    if (w->crop[2] > 0 && w->crop[3] > 0) memcpy(P(A1), w->crop, 16);
    else { int r[4] = {0, 0, w->count && w->tex[0] ? w->tex[0]->b.width : 0, w->count && w->tex[0] ? w->tex[0]->b.height : 0}; memcpy(P(A1), r, 16); }
}

/* ---- command buffers: state kept while recording */
static void cmd_set_callback(Ctx *c) { cb_get(A0)->callback = A1; }
static void cmd_set_callback_data(Ctx *c) { cb_get(A0)->callback_data = A1; }
static void cmd_get_callback(Ctx *c) { RET(cb_get(A0)->callback); }
static void cmd_get_callback_data(Ctx *c) { RET(cb_get(A0)->callback_data); }
static void cmd_callback_enabled(Ctx *c) { cb_get(A0)->callback_off = !(A1 & 1); }
static void cmd_get_command_used(Ctx *c) { RET(cb_get(A0)->cmd_used); }
static void cmd_get_control_used(Ctx *c) { RET(cb_get(A0)->ctrl_used); }
static void cmd_get_command_free(Ctx *c) { CmdBuf *cb = cb_get(A0); RET(cb->cmd_size > cb->cmd_used ? cb->cmd_size - cb->cmd_used : 0); }
static void cmd_get_control_free(Ctx *c) { CmdBuf *cb = cb_get(A0); RET(cb->ctrl_size > cb->ctrl_used ? cb->ctrl_size - cb->ctrl_used : 0); }
static void cmd_get_row_stride(Ctx *c) { RET(cb_get(A0)->row_stride); }
static void cmd_get_image_stride(Ctx *c) { RET(cb_get(A0)->image_stride); }
static void cmd_image_stride(Ctx *c) { cb_get(A0)->image_stride = (int64_t)A1; rec(c, OP_IMAGESTRIDE, 0); }
static void cmd_depth_bounds(Ctx *c) { float v[2] = {F0, F1}; Cmd *m = rec(c, OP_DEPTHBOUNDS, 0); memcpy(&m->a[1], v, 8); }       /* (cmdbuf, enable, near [v0], far [v1]) */
static void cmd_cons_raster(Ctx *c) { rec(c, OP_CONSRASTER, 0); }
static void cmd_cons_dilate(Ctx *c) { float v = F0; Cmd *m = rec(c, OP_CONSDILATE, 0); memcpy(&m->a[0], &v, 4); }
static void cmd_subpixel_bias(Ctx *c) { rec(c, OP_SUBPIXEL, 0); }
static void cmd_viewport_swizzles(Ctx *c) { int n = (int)A2; uint64_t src = A3; Cmd *m = rec(c, OP_VPSWIZZLE, (size_t)n * 16); if (n > 0 && src) memcpy(BLOB(m), P(src), (size_t)n * 16); }
static void cmd_tess_levels(Ctx *c) {                   /* (cmdbuf, const float *levels): 2 inner or 4 outer */
    int outer = strstr(hostfn_current_name(), "Outer") != NULL;
    uint64_t src = A1;
    Cmd *m = rec(c, OP_TESSLEVELS, 16);
    m->a[0] = (uint64_t)outer;
    memset(BLOB(m), 0, 16);
    if (src) memcpy(BLOB(m), P(src), outer ? 16 : 8);
}
static void cmd_barrier(Ctx *c) { rec(c, OP_BARRIER, 0); }
static void cmd_discard_color(Ctx *c) { rec(c, OP_DISCARD, 0); }
static void cmd_discard_ds(Ctx *c) { rec(c, OP_DISCARD, 0)->a[0] = ~0ull; }
static void cmd_clear_color_typed(Ctx *c) {             /* ClearColori / ClearColorui (cmdbuf, index, const int *, mask) */
    uint64_t src = A2;
    int kind = strstr(hostfn_current_name(), "ui") ? 2 : 1;
    Cmd *m = rec(c, OP_CLEARCOLOR, 16);
    m->a[5] = (uint64_t)kind;
    if (src) memcpy(BLOB(m), P(src), 16); else memset(BLOB(m), 0, 16);
}
static void cmd_clear_texture(Ctx *c) {                 /* (cmdbuf, texture, view, region, color, mask); the i / ui variants pass integers */
    uint64_t view = A2, region = A3, color = A4, mask = A5;
    const char *name = hostfn_current_name();
    int kind = strstr(name, "Textureui") ? 2 : strstr(name, "Texturei") ? 1 : 0;
    Tex *t = hobj(A1, K_TEX);
    Cmd *m = rec(c, OP_CLEARTEX, 64);
    m->a[0] = (uint64_t)(uintptr_t)t; m->a[4] = mask; m->a[5] = (uint64_t)kind;
    memset(BLOB(m), 0, 64);
    if (view) memcpy(BLOB(m), P(view), sizeof(View));
    if (region) memcpy(BLOB(m) + 24, P(region), 24); else m->a[6] = 1;
    if (color) memcpy(BLOB(m) + 48, P(color), 16);
}
static void cmd_downsample_view(Ctx *c) {               /* (cmdbuf, src, srcView, dst, dstView) */
    uint64_t sv = A2, dv = A4;
    Tex *s = hobj(A1, K_TEX), *d = hobj(A3, K_TEX);
    Cmd *m = rec(c, OP_DOWNSAMPLE_VIEW, 48);
    m->a[0] = (uint64_t)(uintptr_t)s; m->a[1] = (uint64_t)(uintptr_t)d;
    memset(BLOB(m), 0, 48);
    if (sv) memcpy(BLOB(m), P(sv), sizeof(View));
    if (dv) memcpy(BLOB(m) + 24, P(dv), sizeof(View));
}
static void cmd_draw_arrays_indirect(Ctx *c) { Cmd *m = rec(c, OP_DRAW_INDIRECT, 0); m->a[6] = 0; m->a[4] = 1; m->a[5] = 0; m->a[3] = m->a[1]; m->a[1] = 0; m->a[2] = 0; }      /* (cmdbuf, mode, indirect) */
static void cmd_draw_elements_indirect(Ctx *c) { Cmd *m = rec(c, OP_DRAW_INDIRECT, 0); m->a[6] = 1; m->a[4] = 1; m->a[5] = 0; }   /* (cmdbuf, mode, type, indexBuffer, indirect) */
static void cmd_multi_draw_arrays_indirect(Ctx *c) {    /* (cmdbuf, mode, indirect, parameter, maxDrawCount, stride) */
    uint64_t indirect = A2, param = A3, maxn = A4, stride = A5;
    Cmd *m = rec(c, OP_DRAW_INDIRECT, 8);
    m->a[1] = 0; m->a[2] = 0; m->a[3] = indirect; m->a[4] = maxn; m->a[5] = stride; m->a[6] = 2;
    memcpy(BLOB(m), &param, 8);
}
static void cmd_multi_draw_elements_indirect(Ctx *c) {  /* (cmdbuf, mode, type, indexBuffer, indirect, parameter, maxDrawCount, stride) */
    uint64_t indirect = A4, param = A5, maxn = A6, stride = A7, index = A3;
    Cmd *m = rec(c, OP_DRAW_INDIRECT, 8);
    m->a[2] = index; m->a[3] = indirect; m->a[4] = maxn; m->a[5] = stride; m->a[6] = 3;
    memcpy(BLOB(m), &param, 8);
}
static void cmd_dispatch_indirect(Ctx *c) { cb_get(A0)->dispatches++; rec(c, OP_DISPATCH_INDIRECT, 0); }       /* (cmdbuf, address of three group counts) */
static void cmd_render_enable(Ctx *c) { Cmd *m = rec(c, OP_RENDER_ENABLE, 0); m->a[1] = 0; m->a[2] = 0; }                      /* (cmdbuf, enable) */
static void cmd_render_enable_cond(Ctx *c) { Cmd *m = rec(c, OP_RENDER_ENABLE, 0); m->a[2] = m->a[1]; m->a[1] = m->a[0] + 1; }   /* (cmdbuf, mode, counter address) */
static void cmd_reset_counter(Ctx *c) { rec(c, OP_COUNTER_RESET, 0); }
static void cmd_report_counter(Ctx *c) { rec(c, OP_COUNTER_REPORT, 0); }
static void cmd_report_value(Ctx *c) { rec(c, OP_REPORT_VALUE, 0); }
static void cmd_fence_sync(Ctx *c) { SyncObj *o = hobj(A1, K_SYNC); if (o) InterlockedIncrement(&o->posted); rec(c, OP_FENCE, 0)->a[0] = (uint64_t)(uintptr_t)o; }      /* (cmdbuf, sync, condition, flags); posted: finding 138 */
static void cmd_wait_sync(Ctx *c) { SyncObj *o = hobj(A1, K_SYNC); rec(c, OP_WAITSYNC, 0)->a[0] = (uint64_t)(uintptr_t)o; }
static void cmd_signal_event(Ctx *c) { uint64_t a = A1 ? rd64(A1 + 16) : 0; rec(c, OP_EVENT_SIGNAL, 0)->a[0] = a; }            /* (cmdbuf, event, mode, location, flags, value) */
static void cmd_wait_event(Ctx *c) { uint64_t a = A1 ? rd64(A1 + 16) : 0; rec(c, OP_EVENT_WAIT, 0)->a[0] = a; }                /* (cmdbuf, event, waitMode, value) */
/* nvnCommandBufferDrawTexture(cmdbuf, textureHandle, dstRegion, srcRegion) [sdk 0x438210]: see nvn_c4.c. The handle is the one
 * nvnDeviceGetTextureHandle gives (texture ID | sampler ID << 20, bit 32 set). An empty destination records nothing, as the
 * real encoder writes nothing [0x43827c]. */
static void cmd_draw_texture(Ctx *c) {
    uint64_t h = A1, dst = A2, src = A3;
    float d[4], s[4];
    NvnC4DrawTexture w;
    memcpy(d, P(dst), 16); memcpy(s, P(src), 16);
    if (!nvn_c4_draw_texture_words(d, s, &w)) return;
    w.src_texture = (uint32_t)h & 0xfffff; w.src_sampler = (uint32_t)h >> 20;   /* [sdk 0x4382f0, 0x4382f4] */
    Cmd *m = rec(c, OP_DRAW_TEXTURE, sizeof w);
    m->a[0] = h;
    memcpy(BLOB(m), &w, sizeof w);
}
static void cmd_covmod_table(Ctx *c) { uint64_t src = A1; Cmd *m = rec(c, OP_COVMODTABLE, 64); m->a[0] = src != 0; if (src) memcpy(BLOB(m), P(src), 64); }
static void rec_debug(Ctx *c, int kind, uint64_t id, uint64_t text) {
    size_t n = text ? strnlen(P(text), 255) : 0;
    Cmd *m = rec(c, OP_DEBUG, n + 1);
    m->a[0] = (uint64_t)kind; m->a[1] = id;
    if (n) memcpy(BLOB(m), P(text), n);
    BLOB(m)[n] = 0;
}
static void cmd_push_group(Ctx *c) { rec_debug(c, 0, A1, A2); }               /* (cmdbuf, domain, description) */
static void cmd_pop_group(Ctx *c) { rec_debug(c, 1, 0, 0); }
static void cmd_marker(Ctx *c) { rec_debug(c, 2, 0, A1); }                    /* (cmdbuf, description) */
static void cmd_marker_id(Ctx *c) { rec_debug(c, 2, A1, A2); }                /* (cmdbuf, domain, description) */
static void cmd_set_label(Ctx *c) { cb_get(A0); any_set_label(c); }

static void job_finalize_handle(void *arg) {
    uint64_t h = *(uint64_t *)arg;
    uint32_t i = (uint32_t)h - 1;
    AcquireSRWLockExclusive(&g_list_lock);
    if (h && i < (uint32_t)g_list_count && g_lists[i].data && (g_lists[i].gen & 0x7fffffff) == (uint32_t)(h >> 32)) g_lists[i].finalized = 1;
    ReleaseSRWLockExclusive(&g_list_lock);
}
static void dev_finalize_command_handle(Ctx *c) {       /* (device, handle): the recorded commands of that handle are released (by the render thread, at the next present) */
    uint64_t h = A1;
    if (gl_async_on() && g_async_pending) gl_post(job_finalize_handle, &h, sizeof h);     /* after the submits already queued, which may still use it */
    else job_finalize_handle(&h);
}
