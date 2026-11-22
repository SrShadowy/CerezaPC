/*
 * CerezaPC NVN OpenGL Backend — Compute Shader Execution & Buffer Writeback
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---------------------------------------------------------------- compute
 * nvnCommandBufferDispatchCompute(cmdbuf, groupsX, groupsY, groupsZ) runs the program bound to the compute stage with the
 * uniform buffers, storage buffers, textures and images bound to that stage. The game skins its fighter meshes this way:
 * per mesh one dispatch reads bind-pose vertices and bone matrices and writes posed vertices into a storage buffer that later
 * draws bind as a vertex buffer. Storage buffers are guest memory: a buffer the program writes is copied into a GL buffer,
 * the dispatch runs, and the result is copied back to guest memory, where the CPU and later draws read it.
 * Debug aids: WT_NOCOMPUTE=1 skips every dispatch (the state before this was implemented); the draw log (WT_DRAWLOG)
 * also lists every dispatch of the frame with its buffers, and marks vertex buffers that a dispatch of the frame wrote. */
static int g_dbg_nocompute;
static struct { int serial; LONG64 calls, run, groups; } g_chist[64];
/* Storage buffers written by dispatches live in GL buffers of their own from the first dispatch that writes them until the next
 * command that reads guest memory (a draw, a copy, the end of the batch): compute_flush() then copies the written ones back to
 * guest memory, once, however many dispatches wrote into them (a fighter's meshes are skinned by ~10 dispatches into one buffer). */
typedef struct { uint64_t addr, size; GLuint buf; int dirty, live; } CBuf;
static CBuf g_cbuf[64];
static int g_cbuf_live;
static CBuf *cbuf_find(uint64_t addr, uint64_t size) {
    for (int k = 0; k < 64; k++) if (g_cbuf[k].live && g_cbuf[k].addr == addr && g_cbuf[k].size == size) return &g_cbuf[k];
    return NULL;
}
static int cbuf_conflict(uint64_t addr, uint64_t size) {      /* overlaps a buffer held in GL without being that buffer */
    for (int k = 0; k < 64; k++)
        if (g_cbuf[k].live && addr < g_cbuf[k].addr + g_cbuf[k].size && g_cbuf[k].addr < addr + size && !(g_cbuf[k].addr == addr && g_cbuf[k].size == size)) return 1;
    return 0;
}
static void compute_flush(void) {
    int any = 0;
    if (!g_cbuf_live) return;
    for (int k = 0; k < 64; k++) {
        CBuf *b = &g_cbuf[k];
        if (!b->live) continue;
        if (b->dirty) { LONG64 pf0 = pf_now(); HS_IN("compute read-back (glGetNamedBufferSubData)", 0); glGetNamedBufferSubData(b->buf, 0, (ptrdiff_t)b->size, P(b->addr)); HS_OUT(); pf_add(PF_CFLUSH, pf0); g_pf_cflush_bytes += (LONG64)b->size; g_st.compute_bytes += (LONG64)b->size; any = 1; }
        b->live = b->dirty = 0;
    }
    g_cbuf_live = 0;
    nvn_front_ccmp_landed();
    if (any) g_arena_gen++;                      /* guest memory changed: later draws must stream it again */
}
static CBuf *cbuf_get(uint64_t addr, uint64_t size) {
    CBuf *b = cbuf_find(addr, size);
    if (b) return b;
    for (int k = 0; k < 64 && !b; k++) if (!g_cbuf[k].live) b = &g_cbuf[k];
    if (!b) { compute_flush(); b = &g_cbuf[0]; }
    if (!b->buf) glCreateBuffers(1, &b->buf);
    glNamedBufferData(b->buf, (ptrdiff_t)size, P(addr), 0x88EA /* DYNAMIC_COPY */);
    b->addr = addr; b->size = size; b->live = 1; b->dirty = 0;
    g_cbuf_live++;
    return b;
}
static int crange_hit(uint64_t addr, uint64_t size) {
    for (int k = 0; k < g_ncrange; k++) if (addr < g_crange[k].addr + g_crange[k].size && g_crange[k].addr < addr + size) return k;
    return -1;
}
static void mem_stats(const char *what, uint64_t addr, uint64_t size) {
    const uint8_t *p = P(addr);
    const float *f = P(addr);
    size_t nz = 0, n = size > (8u << 20) ? (8u << 20) : (size_t)size;
    for (size_t q = 0; q < n; q++) nz += p[q] != 0;
    printf("    %s %llx+%llu: %zu of %zu bytes non-zero, hash %016llx, first:", what, (unsigned long long)addr, (unsigned long long)size, nz, n, (unsigned long long)mem_hash(p, n, 1));
    for (unsigned k = 0; k < 12 && k * 4 + 4 <= size; k++) printf(" %g", f[k]);
    printf("\n");
}
#define WMASK_BINDING 90                   /* storage block that collects which storage buffers a translated compute program wrote */
static Tex *image_tex(int stage, int k, View *v) {            /* NVN image handle = texture ID in the texture pool (nvnDeviceGetImageHandle) */
    uint32_t tid = (uint32_t)S.nvn_img[stage][k];
    Tex *t = NULL;
    if (!S.tpool || !tid) return NULL;
    AcquireSRWLockShared(&g_pool_lock);
    if (tid < (uint32_t)S.tpool->count) { t = S.tpool->e[tid].tex; *v = S.tpool->e[tid].view; }
    ReleaseSRWLockShared(&g_pool_lock);
    return t && !t->dead ? t : NULL;
}
/* The GLSL program of a compute stage given as machine code (translated again when the integer-ness of a texture it samples or
 * the format of an image it loads changes); 0 when it cannot be translated or the driver refuses it. */
static int stage_glsl_compute(Prog *p) {
    static int nfail, nlink;
    Stage *st = &p->st[5];
    MxIn in;
    MxOut out;
    uint16_t ifmt[8];
    if (!st->code || st->glsl_state == 2) return 0;
    for (int k = 0; k < 8; k++) {
        View v;
        Fmt f;
        Tex *t = image_tex(5, k, &v);
        ifmt[k] = t && fmt_get((v.set & 0x84) == 0x84 && v.format ? v.format : t->b.format, &f) ? f.internal : 0;
    }
    if (st->glsl_state == 1 && ((S.tex_int[5] ^ st->glsl_key[2]) & st->glsl_tex) == 0 && ((S.tex_sint[5] ^ st->glsl_key[3]) & st->glsl_tex) == 0) {
        int same = 1;
        for (int k = 0; k < 8; k++) if ((st->glsl_images >> k & 1) && st->glsl_img_key[k] != ifmt[k]) same = 0;
        if (same) return 1;
    }
    if (st->glsl) { glDeleteProgram(st->glsl); st->glsl = 0; }
    memset(&in, 0, sizeof in);
    in.stage = MX_COMPUTE; in.code = st->code; in.code_len = st->code_len;
    if (st->ctl[3] && st->ctl[4]) { in.cdata = st->code + st->ctl[4]; in.cdata_size = st->ctl[3]; }
    in.int_tex = S.tex_int[5]; in.sint_tex = S.tex_sint[5];
    in.binding_base = 0; in.ssbo_base = 40;        /* the bindings of the vertex stage: every draw and every dispatch binds what it uses */
    memcpy(in.local_size, st->local, sizeof in.local_size);
    in.smem_bytes = st->smem_bytes; in.lmem_bytes = st->lmem_bytes;
    in.image_base = 0; memcpy(in.image_format, ifmt, sizeof ifmt);
    in.track_writes = 1; in.wmask_binding = WMASK_BINDING;
    if (!mx_translate(&in, &out)) {
        st->glsl_state = 2;
        g_st.glsl_fail++;
        logf_limited(&nfail, 60, "nvn_gl: program #%d compute stage: machine code not translated: %s\n", p->serial, out.why);
        return 0;
    }
    const char *dir = getenv("WT_SHADERDUMP");
    if (dir) {
        char path[260];
        snprintf(path, sizeof path, "%s/b%05d_compute.glsl", dir, p->serial);
        FILE *f = fopen(path, "wb");
        if (f) { fputs(out.glsl, f); fclose(f); }
    }
    const char *srcs[1] = {out.glsl};
    GLint ok = 0;
    {   /* P3 round 2: compute stages go through the binary cache as well (a first dispatch cost 0.1-3.3 s, hitch log) */
        size_t clen = strlen(out.glsl);
        HS_IN("shader compile or load, compute stage", 0);
        if (g_shd_mode > 0) st->glsl = shader_build(0x91B9 /* COMPUTE_SHADER */, out.glsl, clen, sh_hash(0x9E3779B97F4A7C15ULL ^ 5u, out.glsl, clen), &ok);
        if (g_shd_mode > 0 && ok) prec_note_compute(sh_hash(0x9E3779B97F4A7C15ULL ^ 5u, out.glsl, clen), clen);
        else { st->glsl = glCreateShaderProgramv(0x91B9, 1, srcs); glGetProgramiv(st->glsl, 0x8B82, &ok); }
        HS_OUT();
    }
    if (!ok) {
        char log[2000] = "";
        glGetProgramInfoLog(st->glsl, sizeof log - 1, NULL, log);
        if (nlink < 4) {
            char path[64];
            snprintf(path, sizeof path, "shader_fail_glsl_c%d.txt", nlink);
            FILE *f = fopen(path, "wb");
            if (f) { fputs(out.glsl, f); fclose(f); }
        }
        logf_limited(&nlink, 20, "nvn_gl: program #%d compute stage: the driver refuses the translated GLSL:\n%s\n", p->serial, log);
        glDeleteProgram(st->glsl);
        st->glsl = 0; st->glsl_state = 2;
        g_st.glsl_fail++;
        free(out.glsl);
        return 0;
    }
    free(out.glsl);
    st->glsl_state = 1;
    st->glsl_key[2] = S.tex_int[5]; st->glsl_key[3] = S.tex_sint[5];
    memcpy(st->glsl_img_key, ifmt, sizeof ifmt); memcpy(st->glsl_img_fmt, out.image_gl_format, sizeof st->glsl_img_fmt);
    st->glsl_cbufs = out.cbufs; st->glsl_ssbos = out.ssbos; st->glsl_ssbo_w = out.ssbo_written; st->glsl_tex = out.tex_units;
    st->glsl_images = out.images; st->glsl_images_w = out.images_written; st->glsl_images_r = out.images_read;
    g_st.glsl_ok++;
    return 1;
}
static GLuint g_wmask_buf;
static void compute_bind_glsl(Prog *p) {
    static int nlog;
    Stage *st = &p->st[5];
    pair_off();
    glBindProgramPipeline(g_pipeline);
    glUseProgramStages(g_pipeline, 0x20 /* COMPUTE_SHADER_BIT */, st->glsl);
    for (unsigned n = 0; n < 18; n++) {
        Range r = {0, 0};
        if (!(st->glsl_cbufs >> n & 1)) continue;
        if (n == 0) { logf_limited(&nlog, 10, "nvn_gl: compute program #%d reads the driver's constant buffer 0 outside the storage buffer descriptors: not provided\n", p->serial); continue; }
        if (n == 2) { bind_handle_table(5, GL_SHADER_STORAGE_BUFFER_, n, 0); continue; }
        if (n == 1) { r.addr = (uint64_t)(uintptr_t)(st->code + st->ctl[4]); r.size = st->ctl[3]; } else r = S.ubo[5][n - 3];
        if (r.addr && r.size) {
            size_t off = arena_put(r.addr, r.size);
            glBindBufferRange(GL_SHADER_STORAGE_BUFFER_, n, g_arena, (ptrdiff_t)off, (ptrdiff_t)r.size);
        }
    }
    for (int k = 0; k < 8; k++) {
        View v;
        Fmt f;
        Tex *t;
        if (!(st->glsl_images >> k & 1)) continue;
        if (!(t = image_tex(5, k, &v))) { logf_limited(&nlog, 10, "nvn_gl: compute program #%d uses image %d but none is bound\n", p->serial, k); continue; }
        tex_sync(t);
        int level = (v.set & 0x81) == 0x81 ? v.lvl0 : 0, w = (st->glsl_images_w >> k & 1) != 0;
        GLenum fmt = st->glsl_img_fmt[k] ? st->glsl_img_fmt[k] : fmt_get(t->b.format, &f) ? f.internal : 0x8058;
        glBindImageTexture((GLuint)k, tex_view_obj(t, &v)->gl, level, GL_TRUE, 0, w ? ((st->glsl_images_r >> k & 1) ? 0x88BA : 0x88B9) : 0x88B8, fmt);
        if (w) { t->gpu_written = 1; t->uploaded = 1; }
    }
    if (st->glsl_ssbo_w) {
        static const uint32_t zero;
        if (!g_wmask_buf) glCreateBuffers(1, &g_wmask_buf);
        glNamedBufferData(g_wmask_buf, 4, &zero, 0x88EA);
        glBindBufferRange(GL_SHADER_STORAGE_BUFFER_, WMASK_BINDING, g_wmask_buf, 0, 4);
    }
}
static void compute_dispatch(unsigned gx, unsigned gy, unsigned gz) {
    static int nlog;
    Prog *p = S.prog[5];
    int log = drawlog_now(), h;
    g_st.dispatches++; g_frame_dispatch++;
    for (h = 0; h < 63 && g_chist[h].serial && g_chist[h].serial != (p ? p->serial : -1); h++) {}
    g_chist[h].serial = p ? p->serial : -1; g_chist[h].calls++; g_chist[h].groups += (LONG64)gx * gy * gz;
    if (!p) { logf_limited(&nlog, 10, "nvn_gl: DispatchCompute with no compute program bound\n"); return; }
    Stage *st = &p->st[5];
    int text = st->state == 1 || st->state == 2, glsl = 0;
    if (st->state == 4 && g_chist[h].calls <= 2) log = 1;         /* the first dispatches of every machine-code program are always described */
    uint32_t used = 0, written = 0;
    { static int mc = -1; if (mc < 0) mc = getenv("WT_COMPUTE_MC") != NULL; if (mc && text && st->code) text = 0; }      /* run the translated machine code instead of the text */
    if (text && !g_dbg_nocompute && !stage_ready(p, 5)) text = 0;
    if (text) { used = st->storage; written = st->storage_w; }
    else if (!g_dbg_nocompute && stage_glsl_compute(p)) { glsl = 1; used = st->glsl_ssbos; written = st->glsl_ssbo_w; }
    else if (st->state == 1 || st->state == 2) { used = st->storage; written = st->storage_w; }
    if (log) {
        printf("dispatch %lld: compute program #%d (%s) groups %u x %u x %u, storage used 0x%x written 0x%x\n", (long long)g_frame_dispatch - 1, p->serial,
               st->state == 1 || st->state == 2 ? "assembly text" : st->code ? "machine code" : "nothing usable", gx, gy, gz, used, written);
        for (int n = 0; n < 16; n++)
            if (S.ubo[5][n].addr) {
                const uint32_t *w = P(S.ubo[5][n].addr);
                printf("    uniform %d %llx+%llu:", n, (unsigned long long)S.ubo[5][n].addr, (unsigned long long)S.ubo[5][n].size);
                for (unsigned k = 0; k < 20 && k * 4 + 4 <= S.ubo[5][n].size; k++) printf(w[k] < 0x100000 ? " %u" : " %08x", w[k]);
                printf("\n");
            }
        for (int n = 0; n < 32; n++) if (S.ssbo[5][n].addr) { char tag[40]; snprintf(tag, sizeof tag, "storage %d%s before", n, written >> n & 1 ? " (written)" : ""); mem_stats(tag, S.ssbo[5][n].addr, S.ssbo[5][n].size); }
        for (int n = 0; n < 8; n++) if (S.nvn_tex[5][n]) printf("    texture %d: %llx\n", n, (unsigned long long)S.nvn_tex[5][n]);
        for (int n = 0; n < 8; n++) if (S.nvn_img[5][n]) printf("    image %d: %llx\n", n, (unsigned long long)S.nvn_img[5][n]);
    }
    for (int n = 0; n < 32; n++)
        if ((written >> n & 1) && S.ssbo[5][n].addr && g_ncrange < 1024) { g_crange[g_ncrange].addr = S.ssbo[5][n].addr; g_crange[g_ncrange].size = S.ssbo[5][n].size; g_crange[g_ncrange].prog = p->serial; g_crange[g_ncrange++].n = n; }
    if (g_dbg_nocompute) return;
    if (!text && !glsl) { logf_limited(&nlog, 20, "nvn_gl: DispatchCompute skipped: compute program #%d cannot be used (state %d, machine code %d bytes)\n", p->serial, st->state, st->code_len); g_st.dispatch_skipped++; return; }
    if (!gx || !gy || !gz) return;
    /* storage buffers: read-only ones are streamed like any other buffer (unless an earlier dispatch wrote them and they are still
     * held in GL); written ones get a GL buffer of their own (see compute_flush) */
    CBuf *held[32];
    memset(held, 0, sizeof held);
    for (int n = 0; n < 32; n++) {
        Range r = S.ssbo[5][n];
        if ((used >> n & 1) && r.addr && r.size && cbuf_conflict(r.addr, r.size)) { compute_flush(); break; }
    }
    for (int n = 0; n < 16; n++) if (S.ubo[5][n].addr && cbuf_conflict(S.ubo[5][n].addr, S.ubo[5][n].size)) { compute_flush(); break; }
    for (int n = 0; n < 16; n++) if (S.ubo[5][n].addr && cbuf_find(S.ubo[5][n].addr, S.ubo[5][n].size)) { compute_flush(); break; }
    for (int n = 0; n < 32; n++) {
        Range r = S.ssbo[5][n];
        GLuint binding = text ? (GLuint)n : 40 + (GLuint)n;
        if (!(used >> n & 1) || !r.addr || !r.size) continue;
        held[n] = written >> n & 1 ? cbuf_get(r.addr, r.size) : cbuf_find(r.addr, r.size);
        if (held[n]) glBindBufferRange(GL_SHADER_STORAGE_BUFFER_, binding, held[n]->buf, 0, (ptrdiff_t)r.size);
        else {
            size_t off = arena_put(r.addr, r.size);
            glBindBufferRange(GL_SHADER_STORAGE_BUFFER_, binding, g_arena, (ptrdiff_t)off, (ptrdiff_t)r.size);
        }
    }
    if (text) {
        pair_off();
        glBindProgramPipeline(0);
        glEnable(GL_COMPUTE_PROGRAM_NV_);
        glBindProgramARB(GL_COMPUTE_PROGRAM_NV_, st->gl);
        for (int i = 0; i < st->nbuf; i++) {
            int n = st->map[i];
            /* a parameter buffer binding of an assembly program must start at offset 0 of its buffer object (the driver answers
             * INVALID_VALUE "<offset> must be zero" otherwise), so each one gets a buffer of its own instead of a range of the stream */
            static GLuint param[16];
            if (!param[i]) glCreateBuffers(1, &param[i]);
            if (n == TEXTURE_HANDLE_BUFFER) glNamedBufferData(param[i], 256, (const uint8_t *)S.gl_tex[5] + 32, GL_STREAM_DRAW_);
            else if (n < 16 && S.ubo[5][n].addr && S.ubo[5][n].size) glNamedBufferData(param[i], (ptrdiff_t)S.ubo[5][n].size, P(S.ubo[5][n].addr), GL_STREAM_DRAW_);
            else continue;
            glBindBufferRange(k_pbuf_target[5], (GLuint)i, param[i], 0, n == TEXTURE_HANDLE_BUFFER ? 256 : (ptrdiff_t)S.ubo[5][n].size);
        }
    } else {
        glDisable(GL_COMPUTE_PROGRAM_NV_);
        compute_bind_glsl(p);
    }
    nvn_front_ccmp_dispatch(S.ubo[5], S.ssbo[5], written, st->code, st->code_len, gx, gy, gz);      /* WT_COMPUTE_CMP */
    glDispatchCompute(gx, gy, gz);
    if (glsl && st->glsl_images_w) glMemoryBarrier(0xffffffffu);
    if (written) {
        glMemoryBarrier(0x200 /* BUFFER_UPDATE_BARRIER_BIT */);
        if (glsl) {                              /* a translated program reports which storage buffers it really wrote */
            uint32_t wm = 0;
            glGetNamedBufferSubData(g_wmask_buf, 0, 4, &wm);
            written &= wm;
            if (log) printf("    storage buffers written by this dispatch: 0x%x\n", wm);
        }
        for (int n = 0; n < 32; n++) if ((written >> n & 1) && held[n]) held[n]->dirty = 1;
        if (log) {
            compute_flush();
            for (int n = 0; n < 32; n++) if ((written >> n & 1) && held[n]) { char tag[40]; snprintf(tag, sizeof tag, "storage %d after ", n); mem_stats(tag, S.ssbo[5][n].addr, S.ssbo[5][n].size); }
        }
    }
    if (text) glDisable(GL_COMPUTE_PROGRAM_NV_);
    g_chist[h].run++;
    g_st.dispatch_run++;
}



typedef struct { uint64_t cmd_size, compute_size, control_size, flush_threshold; int flags, priority; volatile LONG64 cmd_used, control_used, compute_used; } QueueObj;
static uint64_t now_ns(void);
static void fence_now(SyncObj *o, int flags);
static void event_signal_at(uint64_t a, int mode, uint32_t value);
