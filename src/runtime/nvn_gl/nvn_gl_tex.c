/*
 * CerezaPC NVN OpenGL Backend — Texture Upload, Samplers & Handles
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* [witchtime] A texture level decoded on the CPU (ASTC: the GPU here has none) is split into bands of block rows that a few
 * worker threads decode with this one: a 1024x1024 ASTC 10x10 level took 15-20 ms on the render thread, and a new area or
 * effect brings several at once (frames of 60-170 ms in Tokyo). A band of block rows is itself an image tex_decode_rgba8
 * decodes. The caller waits until every woken worker has left the job, so no worker reads the next job half written.
 * WT_TEXDEC_THREADS=<n> workers (default 6, 0 = all on the calling thread); single-threaded while WT_ASTC_DUMP /
 * WT_ASTC_LOG are set (their per-image output). The decoder's counters (tex_astc_bad_blocks ...) may then lose an
 * increment: informational. */
#define DEC_MAX 16
static struct { int nf, w, h, bh, rows, nbands; size_t srow, drow; const uint8_t *src; uint8_t *dst, *bc; volatile LONG next, left; } g_dj;      /* bc: also BC3 (issue 22) */
static HANDLE g_dec_go[DEC_MAX], g_dec_fin;
static int g_dec_n = -1;
static void dec_bands(void) {
    LONG i;
    while ((i = InterlockedIncrement(&g_dj.next) - 1) < g_dj.nbands) {
        int y0 = i * g_dj.rows, h = g_dj.h - y0 * g_dj.bh;
        if (h > g_dj.rows * g_dj.bh) h = g_dj.rows * g_dj.bh;
        tex_decode_rgba8(g_dj.nf, g_dj.src + (size_t)y0 * g_dj.srow, g_dj.w, h, g_dj.dst + (size_t)y0 * g_dj.bh * g_dj.drow);
        if (g_dj.bc) tex_encode_bc3(g_dj.dst + (size_t)y0 * g_dj.bh * g_dj.drow, g_dj.w, h, g_dj.bc + (size_t)y0 * g_dj.bh / 4 * ((g_dj.w + 3) / 4) * 16);      /* bands start on a multiple of 4 texel rows */
    }
}
static DWORD WINAPI dec_worker(LPVOID a) {
    for (;;) {
        WaitForSingleObject(g_dec_go[(intptr_t)a], INFINITE);
        dec_bands();
        if (InterlockedDecrement(&g_dj.left) == 0) SetEvent(g_dec_fin);
    }
    return 0;
}
static void decode_par(int nf, const void *src, int w, int h, uint8_t *dst, uint8_t *bc) {      /* bc: also encoded to BC3 there, when not NULL */
    const TexFormat *tf = tex_format(nf);
    if (g_dec_n < 0) {
        const char *e = getenv("WT_TEXDEC_THREADS");
        g_dec_n = e ? atoi(e) : 6;
        if (g_dec_n > DEC_MAX) g_dec_n = DEC_MAX;
        if (getenv("WT_ASTC_DUMP") || getenv("WT_ASTC_LOG") || g_dec_n < 0) g_dec_n = 0;
        if (g_dec_n) g_dec_fin = CreateEventA(NULL, FALSE, FALSE, NULL);
        for (int k = 0; k < g_dec_n; k++) { g_dec_go[k] = CreateEventA(NULL, FALSE, FALSE, NULL); CloseHandle(CreateThread(NULL, 0, dec_worker, (LPVOID)(intptr_t)k, 0, NULL)); }
    }
    int wb = tf ? (w + tf->bw - 1) / tf->bw : 0, hb = tf ? (h + tf->bh - 1) / tf->bh : 0;
    static volatile LONG busy;
    if (!g_dec_n || !tf || (size_t)wb * hb < 2048 || InterlockedExchange(&busy, 1)) { tex_decode_rgba8(nf, src, w, h, dst); if (bc) tex_encode_bc3(dst, w, h, bc); return; }      /* small (under about 0.5 ms), or another thread's job runs */
    g_dj.nf = nf; g_dj.w = w; g_dj.h = h; g_dj.bh = tf->bh; g_dj.srow = (size_t)wb * tf->bpb; g_dj.drow = (size_t)w * 4;
    g_dj.src = (const uint8_t *)src; g_dj.dst = dst; g_dj.bc = bc;
    g_dj.rows = (hb + (g_dec_n + 1) * 4 - 1) / ((g_dec_n + 1) * 4);
    if (bc) g_dj.rows = (g_dj.rows + 3) & ~3;      /* rows * bh texel rows: a multiple of 4, whole BC3 blocks per band */
    g_dj.nbands = (hb + g_dj.rows - 1) / g_dj.rows;
    g_dj.left = g_dec_n;
    InterlockedExchange(&g_dj.next, 0);                         /* last: the job is complete before anyone takes a band */
    for (int k = 0; k < g_dec_n; k++) SetEvent(g_dec_go[k]);
    dec_bands();
    WaitForSingleObject(g_dec_fin, INFINITE);
    InterlockedExchange(&busy, 0);
    {   /* TEST ONLY: WT_TEXDEC_CHECK=1: each job decoded once more on this thread and compared */
        static int chk = -1; static long jobs, bad;
        if (chk < 0) chk = getenv("WT_TEXDEC_CHECK") != NULL;
        if (chk) {
            uint8_t *ref = malloc((size_t)w * h * 4);
            tex_decode_rgba8(nf, src, w, h, ref);
            jobs++; bad += memcmp(ref, dst, (size_t)w * h * 4) != 0;
            free(ref);
            if (jobs % 100 == 1 || bad == 1) printf("tex_decode: TEST: parallel decode check: %ld jobs, %ld differ from one thread's\n", jobs, bad);
        }
    }
}
static void tex_upload_memory(Tex *t, const Fmt *f) {
    static uint8_t *tmp;
    static size_t tmp_cap;
    static int nlog;
    TexBuilder *b = &t->b;
    const uint8_t *src = b->packaged ? P(b->packaged) : t->mem;
    if (b->flags & 0x10) {                         /* linear: plain rows with a stride */
        int64_t stride = b->stride ? b->stride : (int64_t)b->width * f->bpb;
        if (f->kind == 4) return;
        glPixelStorei(GL_UNPACK_ROW_LENGTH_, (GLint)(stride / f->bpb));
        tex_put(t, f, 0, 0, 0, 0, 0, b->width, b->height, 1, src);
        glPixelStorei(GL_UNPACK_ROW_LENGTH_, 0);
        g_st.tex_bytes += stride * b->height;
        return;
    }
    TexLayout L;
    const TexFormat *tf = tex_format(b->format);
    Fmt sw = *f;
    tex_lay(b, &L);
    if (tf && tf->sw_decode) { sw.kind = 0; sw.format = 0x1908; sw.type = 0x1401; sw.bw = sw.bh = 1; sw.bpb = 4; }     /* decoded in software to RGBA8 */
    for (int layer = 0; layer < L.layers; layer++) {
        for (int l = 0; l < t->glevels && l < L.levels; l++) {
            const uint8_t *p = tex_level_ptr(&L, src, l, layer);
            size_t lin = L.lvl_linear_size[l], need = lin + (tf && tf->sw_decode ? (size_t)L.lvl_w[l] * L.lvl_h[l] * 4 : 0);
            if (!b->packaged && t->limit && p + L.lvl_size[l] > t->limit) {
                logf_limited(&nlog, 20, "nvn_gl: texture %dx%d format 0x%x level %d layer %d runs past its memory pool; not uploaded\n", b->width, b->height, b->format, l, layer);
                return;
            }
            if (need > tmp_cap) { tmp_cap = need * 2; tmp = realloc(tmp, tmp_cap); }
            tex_deswizzle_level(&L, l, p, tmp);
            if (tf && tf->sw_decode) {
                decode_par(b->format, tmp, L.lvl_w[l], L.lvl_h[l], tmp + lin, NULL);
                tex_put(t, &sw, l, layer, 0, 0, 0, L.lvl_w[l], L.lvl_h[l], 1, tmp + lin);
            } else tex_put(t, f, l, layer, 0, 0, 0, L.lvl_w[l], L.lvl_h[l], L.lvl_d[l], tmp);
            g_st.tex_bytes += (LONG64)lin;
        }
    }
}

/* Make the GL texture exist and hold what the guest memory holds. */
static void tex_sync(Tex *t) {
    Fmt f;
    if (!t->o.gl) tex_realize(t);
    if (t->label_dirty && t->o.gl) { t->label_dirty = 0; if (glObjectLabel) glObjectLabel(0x1702 /* TEXTURE */, t->o.gl, -1, nvn_label_get(t->guest)); }
    if (t->checked == g_serial) return;
    t->checked = g_serial;
    const uint8_t *src = t->b.packaged ? P(t->b.packaged) : t->mem;
    if (t->gpu_written || !src || t->b.samples > 1 || !fmt_get(t->b.format, &f) || (f.kind >= 1 && f.kind <= 3)) return;
    if (!t->b.packaged && t->limit && src + t->data_size > t->limit) return;
    if (t->b.packaged && t->uploaded) return;      /* packaged data is consumed once at creation */
    LONG64 pf0 = pf_now();
    HS_IN("texture check (write watch, hash)", 0);
    uint64_t newest = ww_newest(src, t->data_size);
    if (newest) {
        if (t->uploaded && !t->dirty && t->ww_hashed && newest <= t->ww_seen) { g_ww_clean++; pf_add(PF_TEXHASH, pf0); HS_OUT(); return; }      /* not written since the last look */
        t->ww_seen = newest;
        g_ww_dirty++;
    } else g_ww_unwatched++;
    uint64_t h = mem_hash(src, t->data_size, newest != 0 || (t->b.flags & 0x10) != 0);
    int same = t->uploaded && !t->dirty && h == t->hash && (!newest || t->ww_hashed);
    t->ww_hashed = newest != 0;                    /* t->hash is the hash of every word (needed to compare the next time) */
    pf_add(PF_TEXHASH, pf0); g_pf_hash_bytes += (LONG64)t->data_size;
    HS_OUT();
    if (same) return;
    while (glGetError()) {}
    pf0 = pf_now();
    { HS_IN("texture upload (deswizzle, decode, glTexSubImage)", 0); tex_upload_memory(t, &f); HS_OUT(); }
    pf_add(PF_TEXUP, pf0);
    GLenum e = glGetError();
    static int nlog;
    if (e) logf_limited(&nlog, 20, "nvn_gl: upload of texture %dx%d format 0x%x target %d failed with GL error 0x%x\n", t->b.width, t->b.height, t->b.format, t->b.target, e);
    t->hash = h; t->uploaded = 1; t->dirty = 0;
    g_st.tex_uploads++;
}

static void eview_base(Tex *t, EView *e) {
    memset(e, 0, sizeof *e);
    e->target = t->b.target; e->format = t->b.format; e->nlvl = t->glevels; e->nlay = tex_layers(&t->b); e->dsmode = t->b.dsmode;
    memcpy(e->swz, t->b.swz, 4);
}
/* The GL texture object that stands for `t` seen through `v` (the texture itself when the view changes nothing). */
static TexObj *tex_view_obj(Tex *t, const View *v) {
    EView base, e;
    eview_base(t, &base);
    e = base;
    if (!v || !(v->set & 0x80)) return &t->o;
    if (v->set & 1) { e.lvl0 = v->lvl0; e.nlvl = v->nlvl; }
    if (v->set & 2) { e.lay0 = v->lay0; e.nlay = v->nlay; }
    if ((v->set & 4) && v->format) e.format = v->format;
    if (v->set & 8) memcpy(e.swz, v->swz, 4);
    if (v->set & 16) e.dsmode = v->dsmode;
    if (v->set & 32) e.target = v->target;
    if (e.lvl0 < 0 || e.lvl0 >= base.nlvl) e.lvl0 = 0;
    if (e.nlvl <= 0 || e.lvl0 + e.nlvl > base.nlvl) e.nlvl = base.nlvl - e.lvl0;
    if (e.lay0 < 0 || e.lay0 >= base.nlay) e.lay0 = 0;
    if (e.nlay <= 0 || e.lay0 + e.nlay > base.nlay) e.nlay = base.nlay - e.lay0;
    if (t->b.target == 2 || t->b.samples > 1) { e.target = base.target; e.lay0 = 0; e.nlay = base.nlay; }      /* no layer views of 3D / multisample */
    if ((e.target == 1 || e.target == 7 || e.target == 0) && e.nlay > 1) e.nlay = 1;
    if (e.target == 8 && e.nlay != 6) e.target = e.nlay == 1 ? 1 : 4;
    if (e.target == 9 && e.nlay % 6) e.target = 4;
    if (!memcmp(&e, &base, sizeof e)) return &t->o;
    for (VNode *n = t->views; n; n = n->next) if (!memcmp(&n->e, &e, sizeof e)) return &n->o;
    VNode *n = calloc(1, sizeof *n);
    Fmt f;
    static int nlog;
    n->e = e; n->next = t->views; t->views = n;
    if (!fmt_get(e.format, &f)) fmt_get(t->b.format, &f);
    GLenum tg = gl_target(e.target, t->b.samples);
    while (glGetError()) {}
    glGenTextures(1, &n->o.gl);
    glTextureView(n->o.gl, tg, t->o.gl, f.internal, (GLuint)e.lvl0, (GLuint)e.nlvl, (GLuint)e.lay0, (GLuint)e.nlay);
    GLenum err = glGetError();
    if (err) {
        logf_limited(&nlog, 30, "nvn_gl: view (target %d format 0x%x levels %d+%d layers %d+%d) of texture (target %d format 0x%x %dx%d) refused: GL error 0x%x\n",
                     e.target, e.format, e.lvl0, e.nlvl, e.lay0, e.nlay, t->b.target, t->b.format, t->b.width, t->b.height, err);
        glDeleteTextures(1, &n->o.gl);
        n->o.gl = t->o.gl; n->o.alias = 1;
        return &n->o;
    }
    glBindTexture(tg, n->o.gl);
    if (tg != GL_TEXTURE_2D_MULTISAMPLE_ && tg != GL_TEXTURE_2D_MULTISAMPLE_ARRAY_) {
        glTexParameteri(tg, GL_TEXTURE_MIN_FILTER, e.nlvl > 1 ? GL_NEAREST_MIPMAP_NEAREST : GL_NEAREST);
        glTexParameteri(tg, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        set_swizzle(tg, e.swz);
        if (e.dsmode == 1) glTexParameteri(tg, GL_DEPTH_STENCIL_TEXTURE_MODE_, GL_STENCIL_INDEX_);
    }
    g_st.views++;
    return &n->o;
}

static void texobj_free(TexObj *o) {
    for (int i = 0; i < o->nh; i++) glMakeTextureHandleNonResidentARB(o->h[i].h);
    free(o->h);
    o->h = NULL; o->nh = 0;
    if (o->gl && !o->alias) { fbo_purge(o->gl); glDeleteTextures(1, &o->gl); }
    o->gl = 0;
}
static void tex_free_gl(Tex *t) {
    for (VNode *n = t->views, *next; n; n = next) { next = n->next; texobj_free(&n->o); free(n); }
    t->views = NULL;
    texobj_free(&t->o);
}

/* GL sampler objects are shared by value and never deleted. */
static struct { SamplerParams p; GLuint gl; } g_samplers[512];
static int g_sampler_count;
static GLuint sampler_gl(const SamplerParams *p) {
    static const GLenum minf[6] = {GL_NEAREST, GL_LINEAR, GL_NEAREST_MIPMAP_NEAREST, GL_LINEAR_MIPMAP_NEAREST, GL_NEAREST_MIPMAP_LINEAR, GL_LINEAR_MIPMAP_LINEAR};
    static const GLenum wrap[8] = {GL_CLAMP, GL_REPEAT, 0x8742, 0x8743, 0x8912, 0x812D, 0x8370, 0x812F};
    for (int i = 0; i < g_sampler_count; i++) if (!memcmp(&g_samplers[i].p, p, sizeof *p)) return g_samplers[i].gl;
    GLuint s = 0;
    glGenSamplers(1, &s);
    glSamplerParameteri(s, GL_TEXTURE_MIN_FILTER, (GLint)minf[p->min < 6 ? p->min : 1]);
    glSamplerParameteri(s, GL_TEXTURE_MAG_FILTER, p->mag ? GL_LINEAR : GL_NEAREST);
    glSamplerParameteri(s, GL_TEXTURE_WRAP_S, (GLint)wrap[p->ws & 7]);
    glSamplerParameteri(s, GL_TEXTURE_WRAP_T, (GLint)wrap[p->wt & 7]);
    glSamplerParameteri(s, GL_TEXTURE_WRAP_R_, (GLint)wrap[p->wr & 7]);
    glSamplerParameterf(s, GL_TEXTURE_MIN_LOD_, p->lodmin);
    glSamplerParameterf(s, GL_TEXTURE_MAX_LOD_, p->lodmax);
    glSamplerParameterf(s, GL_TEXTURE_LOD_BIAS_, p->bias);
    {   /* ARB_bindless_texture: a sampler used for a texture handle may only have one of four border colours,
         * (0,0,0,0) (0,0,0,1) (1,1,1,0) (1,1,1,1); anything else makes glGetTextureSamplerHandleARB fail with
         * INVALID_OPERATION and the texture is then not bound at all. The nearest allowed colour is used instead. */
        float b[4] = {p->border[0], p->border[1], p->border[2], p->border[3]};
        float mx = b[0] > b[1] ? b[0] : b[1];         /* a depth or one-channel texture only looks at red: (1,0,0,0) must stay 1 */
        if (b[2] > mx) mx = b[2];
        float rgb = mx >= 0.5f ? 1.0f : 0.0f, al = b[3] >= 0.5f ? 1.0f : 0.0f;
        if (b[0] != rgb || b[1] != rgb || b[2] != rgb || b[3] != al) {
            static int said;
            if (said++ < 4) printf("nvn_gl: sampler border colour (%g, %g, %g, %g) is not usable with bindless handles: using (%g, %g, %g, %g)\n", b[0], b[1], b[2], b[3], rgb, rgb, rgb, al);
            b[0] = b[1] = b[2] = rgb; b[3] = al;
        }
        if (p->border_kind && gl_has(glSamplerParameterIiv, "glSamplerParameterIiv")) {       /* integer border colour (SetBorderColori / ui): the same four values only */
            GLint bi[4];
            memcpy(bi, p->border, 16);
            GLint rgbi = bi[0] || bi[1] || bi[2], ali = bi[3] != 0;
            bi[0] = bi[1] = bi[2] = rgbi; bi[3] = ali;
            if (p->border_kind == 1) glSamplerParameterIuiv(s, GL_TEXTURE_BORDER_COLOR, (const GLuint *)bi); else glSamplerParameterIiv(s, GL_TEXTURE_BORDER_COLOR, bi);
        } else glSamplerParameterfv(s, GL_TEXTURE_BORDER_COLOR, b);
    }
    if (p->aniso > 1.0f) glSamplerParameterf(s, GL_TEXTURE_MAX_ANISOTROPY_, p->aniso);
    if (p->reduction == 1 || p->reduction == 2) glSamplerParameteri(s, 0x9366 /* TEXTURE_REDUCTION_MODE_ARB */, p->reduction == 1 ? 0x8007 : 0x8008);   /* min / max instead of average */
    if (p->cmode == 1) {
        glSamplerParameteri(s, GL_TEXTURE_COMPARE_MODE_, GL_COMPARE_REF_TO_TEXTURE_);
        glSamplerParameteri(s, GL_TEXTURE_COMPARE_FUNC_, GL_NEVER + (p->cfunc ? p->cfunc - 1 : 7));
    }
    if (g_sampler_count < 512) { g_samplers[g_sampler_count].p = *p; g_samplers[g_sampler_count++].gl = s; }
    return s;
}

/* NVN texture handle (texture ID | sampler ID << 20, bit 32 set: dev_texture_handle, as [sdk 0x41bc80]) -> resident GL bindless handle. */
static uint64_t resolve_handle(TexPool *tp, SamplerPool *sp, uint64_t nh, uint32_t *dims, int *isint) {
    uint32_t tid = (uint32_t)nh & 0xfffff, sid = (uint32_t)(nh >> 20) & 0xfff;   /* real layout [sdk 0x41bc80]; DrawTexture splits it the same way [0x4382f0] */
    Tex *t = NULL;
    View v;
    SamplerParams p;
    int have_sampler = 0;
    if (!nh || !tp) return g_dummy_handle;
    AcquireSRWLockShared(&g_pool_lock);
    if (tid < (uint32_t)tp->count) { t = tp->e[tid].tex; v = tp->e[tid].view; }
    if (sp && sid < (uint32_t)sp->count && sp->used[sid]) { p = sp->e[sid]; have_sampler = 1; }
    ReleaseSRWLockShared(&g_pool_lock);
    if (!t || t->dead) return g_dummy_handle;
    tex_sync(t);
    TexObj *o = tex_view_obj(t, &v);
    {   /* what TXQ reports, and whether the shader must use an integer sampler */
        Fmt f;
        int l0 = (v.set & 0x81) == 0x81 ? v.lvl0 : 0, nl = (v.set & 0x81) == 0x81 && v.nlvl > 0 ? v.nlvl : t->glevels - l0, is3d = t->b.target == 2;
        int layers = (v.set & 0x82) == 0x82 && v.nlay > 0 ? v.nlay : tex_layers(&t->b);
        dims[0] = (uint32_t)lvl(t->b.width, l0); dims[1] = (uint32_t)lvl(t->b.height, l0);
        dims[2] = is3d ? (uint32_t)lvl(t->b.depth, l0) : (uint32_t)(t->b.target == 9 ? layers / 6 : layers);
        dims[3] = (uint32_t)(nl > 0 ? nl : 1) | ((uint32_t)is3d << 16);
        if (fmt_get((v.set & 0x84) == 0x84 && v.format ? v.format : t->b.format, &f) && f.kind == 0 && (f.format == 0x8D94 || f.format == 0x8228 || f.format == 0x8D98 || f.format == 0x8D99))
            *isint = f.type == 0x1400 || f.type == 0x1402 || f.type == 0x1404 ? 2 : 1;
    }
    GLuint smp = have_sampler ? sampler_gl(&p) : 0;
    for (int i = 0; i < o->nh; i++) if (o->h[i].smp == smp) return o->h[i].h;
    uint64_t h = smp ? glGetTextureSamplerHandleARB(o->gl, smp) : glGetTextureHandleARB(o->gl);
    if (!h) return g_dummy_handle;
    glMakeTextureHandleResidentARB(h);
    o->h = realloc(o->h, sizeof *o->h * (size_t)(o->nh + 1));
    o->h[o->nh].smp = smp; o->h[o->nh++].h = h;
    g_st.handles++;
    return h;
}
/* The same lookup for nvnCommandBufferDrawTexture, which needs the OpenGL names: 0 = no live texture under that ID (resolve_handle
 * gives the 1x1 dummy there; a DrawTexture of it is reported instead). */
static int resolve_names(TexPool *tp, SamplerPool *sp, uint64_t nh, GLuint *tex, GLuint *smp) {
    uint32_t tid = (uint32_t)nh & 0xfffff, sid = (uint32_t)(nh >> 20) & 0xfff;   /* real layout [sdk 0x41bc80]; DrawTexture splits it the same way [0x4382f0] */
    Tex *t = NULL;
    View v;
    SamplerParams p;
    int have_sampler = 0;
    if (!tp) return 0;
    AcquireSRWLockShared(&g_pool_lock);
    if (tid < (uint32_t)tp->count) { t = tp->e[tid].tex; v = tp->e[tid].view; }
    if (sp && sid < (uint32_t)sp->count && sp->used[sid]) { p = sp->e[sid]; have_sampler = 1; }
    ReleaseSRWLockShared(&g_pool_lock);
    if (!t || t->dead) return 0;
    tex_sync(t);
    *tex = tex_view_obj(t, &v)->gl;
    *smp = have_sampler ? sampler_gl(&p) : 0;
    return 1;
}

