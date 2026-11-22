/*
 * CerezaPC NVN OpenGL Backend — GPU State Machine & Rasterizer Setup
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---------------------------------------------------------------- GPU state as left by the commands executed so far */
static struct {
    TexPool *tpool; SamplerPool *spool;
    Prog *prog[6];
    Range ubo[6][16], ssbo[6][32], vbuf[32];
    uint64_t nvn_img[6][8];                       /* image handles (nvnCommandBufferBindImage) */
    uint64_t nvn_tex[6][32], gl_tex[6][112];      /* constant buffer 2 as the shaders see it (mx_translate.h): 32 bytes reserved, one 64-bit handle per unit,
                                                     8 image handle slots (bytes 288..351, not read: images go to image units), then from byte 384
                                                     four words per unit: width, height, depth or layers, levels | is3d << 16 */
    uint32_t tex_int[6], tex_sint[6];             /* units holding integer formats (and which are signed) */
    int tex_dirty[6]; size_t tex_off[6]; uint32_t tex_gen[6];
    uint32_t vattr[32]; int nattr;
    struct { uint32_t stride, divisor; } vstream[32];
    uint64_t ds;
    uint32_t chanmask;
    int sref[2], svmask[2], swmask[2], stencil_dirty;
    float alpha_ref; int alpha_func;
    int have_fbo, fbo_w, fbo_h; GLuint fbo;
    Tex *color0, *color[8];
    int64_t row_stride, image_stride;
    int attr_enabled[16];
    uint8_t ms[24]; unsigned ms_ext;              /* the bound multisample state, and which of its extensions are on in OpenGL */
    int sc0[4], render_off, debug_depth, sample_shading;
} S;

static GLenum nvn_func(unsigned f) { return GL_NEVER + (f >= 1 && f <= 8 ? f - 1 : 7); }
static GLenum blend_func(unsigned f) {
    if (f >= 3 && f <= 0xB) return 0x300 + f - 3;
    switch (f) { case 1: return GL_ZERO; case 2: return GL_ONE; case 0x10: return 0x88F9; case 0x11: return 0x88FA; case 0x12: return 0x8589; case 0x13: return 0x88FB;
                 case 0x61: return 0x8001; case 0x62: return 0x8002; case 0x63: return 0x8003; case 0x64: return 0x8004; }
    return GL_ONE;
}
/* NVNdrawPrimitive has the OpenGL values for 0..9 (points .. polygon); adjacency 10..13 and patches 14 map to the GL enums.
 * Winding: glClipControl(GL_UPPER_LEFT) keeps OpenGL's rule (facing is decided as with a lower-left origin), and NVN is taken to
 * behave the same; WT_FLIPFACE inverts it for experiments (WT_DRAWLOG shows the samples each draw produces). */
static GLenum nvn_prim(unsigned p) {
    static const GLenum m[15] = {GL_POINTS, GL_LINES, GL_LINE_LOOP, GL_LINE_STRIP, GL_TRIANGLES, GL_TRIANGLE_STRIP, GL_TRIANGLE_FAN, GL_QUADS, GL_QUAD_STRIP, GL_POLYGON,
                                 0x000A, 0x000B, 0x000C, 0x000D, 0x000E};
    return p < 15 ? m[p] : GL_TRIANGLES;
}
static GLenum blend_eq(unsigned e) { static const GLenum m[6] = {0x8006, 0x8006, 0x800A, 0x800B, 0x8007, 0x8008}; return m[e < 6 ? e : 1]; }
static GLenum stencil_op(unsigned o) { static const GLenum m[9] = {GL_KEEP, GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT, 0x8507, 0x8508}; return m[o < 9 ? o : 1]; }

static void apply_stencil(void) {
    if (!S.stencil_dirty) return;
    S.stencil_dirty = 0;
    glStencilFuncSeparate(GL_FRONT, nvn_func((unsigned)(S.ds >> 8) & 15), S.sref[0], (GLuint)S.svmask[0]);
    glStencilFuncSeparate(GL_BACK, nvn_func((unsigned)(S.ds >> 12) & 15), S.sref[1], (GLuint)S.svmask[1]);
    glStencilMaskSeparate(GL_FRONT, (GLuint)S.swmask[0]);
    glStencilMaskSeparate(GL_BACK, (GLuint)S.swmask[1]);
}
static void apply_chanmask(void) {
    for (unsigned i = 0; i < 8; i++) { unsigned m = S.chanmask >> (i * 4); glColorMaski(i, m & 1, (m >> 1) & 1, (m >> 2) & 1, (m >> 3) & 1); }
}

static void set_targets(int n, const TargetRef *col, const TargetRef *depth) {
    FboKey k;
    Fmt f;
    memset(&k, 0, sizeof k);
    S.have_fbo = 0; S.color0 = NULL; S.fbo_w = S.fbo_h = 0;
    memset(S.color, 0, sizeof S.color);
    for (int i = 0; i < n && i < 8; i++) {
        Tex *t = col[i].tex;
        if (!t || t->dead) continue;
        tex_sync(t);
        t->gpu_written = 1;
        k.color[i] = tex_view_obj(t, &col[i].view)->gl;
        k.n = i + 1;
        if (!S.fbo_w) { int l = (col[i].view.set & 0x81) == 0x81 ? col[i].view.lvl0 : 0; S.fbo_w = lvl(t->b.width, l); S.fbo_h = lvl(t->b.height, l); }
        if (i == 0) S.color0 = t;
        S.color[i] = t;
    }
    if (depth && depth->tex && !depth->tex->dead) {
        Tex *t = depth->tex;
        tex_sync(t);
        t->gpu_written = 1;
        k.depth = tex_view_obj(t, &depth->view)->gl;
        k.dkind = fmt_get(t->b.format, &f) ? f.kind : 1;
        if (!S.fbo_w) { S.fbo_w = t->b.width; S.fbo_h = t->b.height; }
    }
    if (!k.n && !k.depth) { glBindFramebuffer(GL_FRAMEBUFFER_, 0); return; }
    S.fbo = fbo_get(&k);
    S.have_fbo = 1;
    glBindFramebuffer(GL_FRAMEBUFFER_, S.fbo);
}

/* Everything a draw needs that is not plain GL state: programs, their buffers, texture handles, vertex streams. */
static void bind_handle_table(int s, GLenum target, GLuint index, int skip) {
    if (S.tex_dirty[s] || S.tex_gen[s] != g_arena_gen) {
        S.tex_off[s] = arena_put_raw(S.gl_tex[s], sizeof S.gl_tex[s]);
        S.tex_gen[s] = g_arena_gen; S.tex_dirty[s] = 0;
    }
    glBindBufferRange(target, index, g_arena, (ptrdiff_t)S.tex_off[s] + skip, skip ? (ptrdiff_t)256 : (ptrdiff_t)sizeof S.gl_tex[s]);
}
/* Debug aid WT_DRAWLOG=<frame>: state of every draw of that frame, and how many samples each draw produced. */
static LONG64 g_prev_frame_draws, g_drawlog_frame = -1, g_disp_frames, g_frame_dispatch;
static int g_drawlog_mindisp_n;     /* with WT_DRAWLOG_MIN=<n>: the first frame from <frame> on that follows a frame of at least n draws */
static int drawlog_now(void) {
    static int drawlog = -2, mindraws, mindisp;
    if (drawlog == -2) {
        drawlog = getenv("WT_DRAWLOG") ? atoi(getenv("WT_DRAWLOG")) : -1; mindraws = getenv("WT_DRAWLOG_MIN") ? atoi(getenv("WT_DRAWLOG_MIN")) : 0;
        mindisp = getenv("WT_DRAWLOG_MINDISP") ? atoi(getenv("WT_DRAWLOG_MINDISP")) : 0;
    }
    if (drawlog < 0) return 0;
    if (mindisp) {                             /* WT_DRAWLOG_MINDISP=<n>: WT_DRAWLOG then counts the frames that had at least n compute dispatches */
        if (g_drawlog_frame < 0 && g_disp_frames >= drawlog) g_drawlog_frame = g_st.frames;
        return g_st.frames == g_drawlog_frame;
    }
    if (!mindraws) return g_st.frames == drawlog;
    if (g_drawlog_frame < 0 && g_st.frames >= drawlog && g_prev_frame_draws >= mindraws) g_drawlog_frame = g_st.frames;
    return g_st.frames == g_drawlog_frame;
}
static GLuint g_dbg_query;
static struct { GLuint q; int active; uint64_t acc; } g_counter[17];
static void drawlog_begin(void) { if (!drawlog_now() || g_counter[1].active) return; if (!g_dbg_query) glGenQueries(1, &g_dbg_query); glBeginQuery(0x8914, g_dbg_query); }
static void drawlog_end(void) {
    GLuint n = 0;
    if (!drawlog_now() || g_counter[1].active) return;
    glEndQuery(0x8914);
    glGetQueryObjectuiv(g_dbg_query, 0x8866, &n);
    printf("  -> %u samples passed\n", n);
}
static int g_dbg_flipface;
static struct { uint64_t addr, size; int prog, n; } g_crange[1024];       /* storage ranges written by this frame's compute dispatches */
static int g_ncrange;
static int crange_hit(uint64_t addr, uint64_t size);
static void compute_flush(void);
static int g_dbg_noscissor, g_dbg_skipdraw = -1, g_frame_draw_index;      /* debug aids: WT_NOSCISSOR=1, WT_SKIPDRAW=<n-th draw of every frame> */
/* Audit measurement (fake audit, row "unbound or dead texture slots sample a 1x1 dummy texture"): draws whose bound
 * programs reference a texture unit (MxOut.tex_units of the translated stage) that holds the dummy texture; split by cause:
 * the game bound handle 0 to the unit / never bound it, or the handle names a texture that is gone or was never registered. */
static long long g_dummy_draws, g_dummy_unbound, g_dummy_dead;
static void count_dummy_samples(void) {
    int hit = 0;
    for (int s = 0; s < 6; s++) {
        uint32_t m = S.prog[s] ? S.prog[s]->st[s].glsl_tex : 0;
        for (int u = 0; m && u < 32; u++)
            if ((m >> u & 1) && S.gl_tex[s][4 + u] == g_dummy_handle) { hit = 1; if (S.nvn_tex[s][u]) g_dummy_dead++; else g_dummy_unbound++; }
    }
    g_dummy_draws += hit;
}
static int draw_prepare(void) {
    static int nlog;
    uint32_t ints = 0, sints = 0;
    GLuint pn_vs = 0, pn_fs = 0;                /* the pair of GLSL stage programs of this draw (prec_note) */
    int pn_empty = 0;
    compute_flush();
    if (!S.have_fbo || S.render_off) return 0;
    if (g_frame_draw_index++ == g_dbg_skipdraw) return 0;
    for (int i = 0; i < 16 && i < S.nattr; i++) {
        int size, norm, integer = 0;
        GLenum type;
        if ((S.vattr[i] & 0xff) && vfmt_get((int)(S.vattr[i] & 0xff), &size, &type, &norm, &integer) && integer) {
            ints |= 1u << i;
            if (type == 0x1400 || type == 0x1402 || type == 0x1404 || type == 0x8D9F) sints |= 1u << i;
        }
    }
    uint32_t key0[4] = {ints, sints, S.tex_int[0], S.tex_sint[0]}, key1[4] = {0, 0, S.tex_int[1], S.tex_sint[1]};
    /* preferred: both stages translated from machine code to GLSL (separable programs in one pipeline) */
    /* A program with a vertex stage only is a depth-only pass (shadow maps, depth pre-pass): NVN then writes depth and
     * stencil and no colour. Here it runs with an empty fragment shader. */
    int depth_only = S.prog[0] && !S.prog[1];
    if (S.prog[0] && !S.prog[2] && !S.prog[3] && !S.prog[4] && stage_glsl(S.prog[0], 0, key0) && (depth_only || stage_glsl(S.prog[1], 1, key1))) {
        static GLuint empty_fs;
        if (depth_only && !empty_fs) {
            static const char *const src[1] = {"#version 450\nvoid main() {}\n"};
            empty_fs = glCreateShaderProgramv(0x8B30, 1, src);
            printf("nvn_gl: first draw with a vertex stage only (program #%d): depth-only pass, empty fragment shader %u\n", S.prog[0]->serial, empty_fs);
        }
        for (int s = 0; s < 5; s++) glDisable(k_prog_target[s]);
        GLuint pair = pair_mode() ? pair_get(S.prog[0]->st[0].glsl, depth_only ? empty_fs : S.prog[1]->st[1].glsl, depth_only ? "#version 450\nvoid main() {}\n" : NULL) : 0;
        if (pair) { if (g_pair_cur != pair) { glUseProgram(pair); g_pair_cur = pair; } g_pair_draws++; }
        else {
        pair_off();
        glBindProgramPipeline(g_pipeline);
        glUseProgramStages(g_pipeline, 1, S.prog[0]->st[0].glsl);
        glUseProgramStages(g_pipeline, 2, depth_only ? empty_fs : S.prog[1]->st[1].glsl);
        }
        {   GLuint now[2] = {S.prog[0]->st[0].glsl, depth_only ? empty_fs : S.prog[1]->st[1].glsl};
            g_gs_draws++; g_gs_prog_same += now[0] == g_gs_last_prog[0] && now[1] == g_gs_last_prog[1];
            g_gs_last_prog[0] = now[0]; g_gs_last_prog[1] = now[1];
            pn_vs = now[0]; pn_fs = now[1]; pn_empty = depth_only; }
        glDisable(GL_ALPHA_TEST);
        for (int s = 0; s < (depth_only ? 1 : 2); s++)
            if (S.prog[s]->label_dirty) {          /* nvnProgramSetDebugLabel: the label goes to the OpenGL programs of its stages */
                Prog *lp = S.prog[s];
                lp->label_dirty = 0;
                for (int q = 0; q < 6; q++) if (lp->st[q].glsl && glObjectLabel) glObjectLabel(0x82E2 /* PROGRAM */, lp->st[q].glsl, -1, nvn_label_get(lp->guest));
            }
        {   /* nvnProgramSetSampleShading of the fragment program: 1 = run the fragment shader per sample, 2 = never, 0 = as the shader says */
            int ss = depth_only ? 0 : S.prog[1]->sample_shading;
            if (ss != S.sample_shading) { S.sample_shading = ss; if (ss == 1 && gl_has(glMinSampleShading, "glMinSampleShading")) { glEnable(0x8C36 /* SAMPLE_SHADING */); glMinSampleShading(1.0f); } else glDisable(0x8C36); }
        }
        if (!depth_only && S.prog[1]->st[1].glsl_alpha) { uint32_t ref; memcpy(&ref, &S.alpha_ref, 4); glProgramUniform2ui(pair ? pair : S.prog[1]->st[1].glsl, 0, (GLuint)S.alpha_func, ref); }
        for (int s = 0; s < (depth_only ? 1 : 2); s++) {
            Stage *st = &S.prog[s]->st[s];
            for (unsigned n = 0; n < 16; n++)
                if ((st->glsl_ssbos >> n & 1) && S.ssbo[s][n].addr && S.ssbo[s][n].size) {
                    size_t off = arena_put(S.ssbo[s][n].addr, S.ssbo[s][n].size);
                    glBindBufferRange(GL_SHADER_STORAGE_BUFFER_, 40 + (GLuint)s * 16 + n, g_arena, (ptrdiff_t)off, (ptrdiff_t)S.ssbo[s][n].size);
                }
            /* hardware constant buffers: 1 = constants stored after the shader's code, 2 = texture handles, 3.. = the uniform buffers bound by the game */
            for (unsigned n = 1; n < 18; n++) {
                Range r = {0, 0};
                if (!(st->glsl_cbufs >> n & 1)) continue;
                if (n == 2) { bind_handle_table(s, GL_SHADER_STORAGE_BUFFER_, (GLuint)s * 20 + n, 0); continue; }
                if (n == 1) { r.addr = (uint64_t)(uintptr_t)(st->code - 0x30 + st->ctl[4]); r.size = st->ctl[3]; } else r = S.ubo[s][n - 3];
                if (r.addr && r.size) {
                    size_t off = arena_put(r.addr, r.size);
                    glBindBufferRange(GL_SHADER_STORAGE_BUFFER_, (GLuint)s * 20 + n, g_arena, (ptrdiff_t)off, (ptrdiff_t)r.size);
                    g_gs_buf_bind++;
                }
            }
        }
        g_st.glsl_draws++;
    } else {
    pair_off();
    glBindProgramPipeline(0);
    if (S.alpha_func && S.alpha_func != 8) { glEnable(GL_ALPHA_TEST); glAlphaFunc(nvn_func((unsigned)S.alpha_func), S.alpha_ref); } else glDisable(GL_ALPHA_TEST);
    if (!S.prog[0] || !stage_ready(S.prog[0], 0) || !S.prog[1] || !stage_ready(S.prog[1], 1)) {
        logf_limited(&nlog, 10, "nvn_gl: draw skipped: no usable vertex/fragment program (vertex #%d state %d, fragment #%d state %d)\n", S.prog[0] ? S.prog[0]->serial : -1,
                     S.prog[0] ? S.prog[0]->st[0].state : -1, S.prog[1] ? S.prog[1]->serial : -1, S.prog[1] ? S.prog[1]->st[1].state : -1);
        return 0;
    }
    uint32_t storage = 0;
    for (int s = 0; s < 5; s++) {
        Prog *p = S.prog[s];
        if (!p || !stage_ready(p, s)) { glDisable(k_prog_target[s]); continue; }
        Stage *st = &p->st[s];
        glEnable(k_prog_target[s]);
        glBindProgramARB(k_prog_target[s], st->gl);
        for (int i = 0; i < st->nbuf; i++) {
            int n = st->map[i];
            if (n == TEXTURE_HANDLE_BUFFER) {
                bind_handle_table(s, k_pbuf_target[s], (GLuint)i, 32);
            } else if (n < 16 && S.ubo[s][n].addr && S.ubo[s][n].size) {
                size_t off = arena_put(S.ubo[s][n].addr, S.ubo[s][n].size);
                glBindBufferRange(k_pbuf_target[s], (GLuint)i, g_arena, (ptrdiff_t)off, (ptrdiff_t)S.ubo[s][n].size);
            }
        }
        for (uint32_t m = st->storage & ~storage, n = 0; m; m >>= 1, n++)
            if ((m & 1) && S.ssbo[s][n].addr && S.ssbo[s][n].size) {
                size_t off = arena_put(S.ssbo[s][n].addr, S.ssbo[s][n].size);
                glBindBufferRange(GL_SHADER_STORAGE_BUFFER_, n, g_arena, (ptrdiff_t)off, (ptrdiff_t)S.ssbo[s][n].size);
                storage |= 1u << n;
            }
    }
    }
    for (int i = 0; i < 16; i++) {
        uint32_t a = i < S.nattr ? S.vattr[i] : 0;
        int fmt = (int)(a & 0xff), stream = (int)((a >> 8) & 31), size, norm, integer, on = 0;
        GLenum type;
        if (fmt && S.vbuf[stream].addr && S.vbuf[stream].size && vfmt_get(fmt, &size, &type, &norm, &integer)) {
            if (integer) glVertexAttribIFormat((GLuint)i, size, type, a >> 14);
            else glVertexAttribFormat((GLuint)i, size, type, (GLboolean)norm, a >> 14);
            glVertexAttribBinding((GLuint)i, (GLuint)stream);
            g_gs_attr_set++; g_gs_attr_same += g_gs_last_attr[i] == a; g_gs_last_attr[i] = a;
            on = 1;
        }
        if (on != S.attr_enabled[i]) { if (on) glEnableVertexAttribArray((GLuint)i); else glDisableVertexAttribArray((GLuint)i); S.attr_enabled[i] = on; }
    }
    if (pn_vs) {
        uint32_t mask = 0;
        for (int i = 0; i < 16; i++) mask |= (uint32_t)(S.attr_enabled[i] != 0) << i;
        prec_note(pn_vs, pn_fs, pn_empty, mask & S.prog[0]->st[0].glsl_dep);
    }
    for (int i = 0; i < 16; i++)
        if (S.vbuf[i].addr && S.vbuf[i].size) {
            size_t off = arena_put(S.vbuf[i].addr, S.vbuf[i].size);
            glBindVertexBuffer((GLuint)i, g_arena, (ptrdiff_t)off, (GLsizei)S.vstream[i].stride);
            g_gs_vbuf_bind++;
            glVertexBindingDivisor((GLuint)i, S.vstream[i].divisor);
        }
    apply_stencil();
    if (g_ncrange) {
        int hit = 0;
        for (int i = 0; i < 16 && i < S.nattr; i++) {
            int stream = (int)((S.vattr[i] >> 8) & 31);
            if ((S.vattr[i] & 0xff) && S.vbuf[stream].addr && crange_hit(S.vbuf[stream].addr, S.vbuf[stream].size) >= 0) hit = 1;
        }
        g_st.draws_from_compute += hit;
    }
    if (drawlog_now()) {                    /* debug: what the draws of one frame look like */
        GLfloat vp[4];
        GLint sc[4], dfunc = 0;
        GLboolean cm[4];
        glGetFloatv(GL_VIEWPORT, vp); glGetIntegerv(GL_SCISSOR_BOX, sc); glGetBooleanv(GL_COLOR_WRITEMASK, cm); glGetIntegerv(GL_DEPTH_FUNC, &dfunc);
        printf("draw: fbo %u (%dx%d) viewport %.0f,%.0f %.0fx%.0f scissor %d,%d %dx%d vs #%d fs #%d depth %d(func %x) stencil %d blend %d cull %d alpha %d mask %d%d%d%d\n", S.fbo, S.fbo_w, S.fbo_h,
               vp[0], vp[1], vp[2], vp[3], sc[0], sc[1], sc[2], sc[3], S.prog[0] ? S.prog[0]->serial : -1, S.prog[1] ? S.prog[1]->serial : -1, glIsEnabled(GL_DEPTH_TEST), dfunc,
               glIsEnabled(GL_STENCIL_TEST), glIsEnabled(GL_BLEND), glIsEnabled(GL_CULL_FACE), S.alpha_func, cm[0], cm[1], cm[2], cm[3]);
        for (int s = 0; s < 2; s++) {
            printf("  %s buffers:", k_stage_name[s]);
            for (int n = 0; n < 16; n++) if (S.ubo[s][n].addr) printf(" c%d=%llx+%llu", n, (unsigned long long)S.ubo[s][n].addr, (unsigned long long)S.ubo[s][n].size);
            for (int n = 0; n < 16; n++)
                if (S.ssbo[s][n].addr) {
                    const float *f = P(S.ssbo[s][n].addr);
                    printf(" storage%d=%llx+%llu%s [", n, (unsigned long long)S.ssbo[s][n].addr, (unsigned long long)S.ssbo[s][n].size, S.prog[s] && (S.prog[s]->st[s].glsl_ssbos >> n & 1) ? "(used)" : "");
                    for (unsigned k = 0; k < 16 && k * 4 < S.ssbo[s][n].size; k++) printf(" %g", f[k]);
                    printf(" ]");
                }
            printf("  textures:");
            for (int n = 0; n < 8; n++) if (S.nvn_tex[s][n]) printf(" %d:%llx%s", n, (unsigned long long)S.nvn_tex[s][n], S.gl_tex[s][4 + n] == g_dummy_handle ? "(dummy)" : "");
            printf("\n");
            for (int n = 0; n < 16; n++)
                if (S.ubo[s][n].addr && S.prog[s] && (S.prog[s]->st[s].glsl_cbufs >> (n + 3) & 1)) {
                    const float *f = P(S.ubo[s][n].addr);
                    printf("    c%d:", n);
                    static int full = -1;              /* WT_DRAWLOG_FULL=1: every float of the buffer, not the first 24 */
                    if (full < 0) full = getenv("WT_DRAWLOG_FULL") != NULL;
                    for (unsigned k = 0; k < (full ? 1024u : 24u) && k * 4 < S.ubo[s][n].size; k++) printf(" %g", f[k]);
                    printf("\n");
                }
            for (int n = 0; n < 8; n++) {
                uint32_t tid = (uint32_t)S.nvn_tex[s][n] & 0xfffff;
                Tex *t = S.tpool && tid && tid < (uint32_t)S.tpool->count ? S.tpool->e[tid].tex : NULL;
                static uint8_t seen[0x4000];
                if (!t) continue;
                printf("    texture %d: id 0x%x target %d format 0x%x %dx%dx%d levels %d flags 0x%x gl %u uploaded %d rendered %d view set 0x%x format 0x%x\n", n, tid, t->b.target, t->b.format, t->b.width,
                       t->b.height, t->b.depth, t->b.levels, t->b.flags, t->o.gl, t->uploaded, t->gpu_written, S.tpool->e[tid].view.set, S.tpool->e[tid].view.format);
                {   uint32_t sid = (uint32_t)(S.nvn_tex[s][n] >> 20) & 0xfff;
                    if (S.spool && sid < (uint32_t)S.spool->count) {
                        const SamplerParams *sp = &S.spool->e[sid];
                        printf("      sampler 0x%x: min %d mag %d wrap %d %d %d lod %g..%g border %g %g %g %g (kind %d)\n", sid, sp->min, sp->mag, sp->ws, sp->wt, sp->wr, sp->lodmin, sp->lodmax, sp->border[0], sp->border[1], sp->border[2], sp->border[3], sp->border_kind);
                    }
                }
                if (tid < sizeof seen && !seen[tid] && t->o.gl && t->b.target == 1 && t->b.samples <= 1 && t->b.width <= 4096) {
                    char path[64];
                    uint8_t *px = malloc((size_t)t->b.width * t->b.height * 4);
                    seen[tid] = 1;
                    glBindTexture(GL_TEXTURE_2D, t->o.gl);
                    glPixelStorei(GL_PACK_ALIGNMENT, 1);
                    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
                    while (glGetError()) {}
                    snprintf(path, sizeof path, "tex_%04x_%dx%d.rgba", tid, t->b.width, t->b.height);
                    FILE *fp = fopen(path, "wb");
                    if (fp) { fwrite(px, 1, (size_t)t->b.width * t->b.height * 4, fp); fclose(fp); }
                    free(px);
                }
            }
        }
        for (int i = 0; i < 16 && i < S.nattr; i++) {
            uint32_t a = S.vattr[i];
            int stream = (int)((a >> 8) & 31);
            if (!(a & 0xff)) continue;
            printf("  attr %d: format 0x%x stream %d offset %u stride %u buffer %llx+%llu", i, a & 0xff, stream, a >> 14, S.vstream[stream].stride, (unsigned long long)S.vbuf[stream].addr, (unsigned long long)S.vbuf[stream].size);
            if (S.vbuf[stream].addr && S.vbuf[stream].size >= (a >> 14) + 16) { const float *f = (const float *)((const uint8_t *)P(S.vbuf[stream].addr) + (a >> 14)); printf("  first: %g %g %g %g", f[0], f[1], f[2], f[3]); }
            { int k = S.vbuf[stream].addr ? crange_hit(S.vbuf[stream].addr, S.vbuf[stream].size) : -1; if (k >= 0) printf("  <- storage %d written by compute program #%d (%llx+%llu)", g_crange[k].n, g_crange[k].prog, (unsigned long long)g_crange[k].addr, (unsigned long long)g_crange[k].size); }
            printf("\n");
        }
    }
    return 1;
}

