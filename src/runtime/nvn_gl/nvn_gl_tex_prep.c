/*
 * CerezaPC NVN OpenGL Backend — Texture Preparation & ASTC/BC7 Decode
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ================================================================ V1 step S0: the render thread's jobs in Vulkan mode
 * (plan\phases\V1_vulkan.md, section 1). Every job the entry points above hand to the render thread arrives here when
 * WT_RENDERER=vk. A job nvn_vk.c implements is done there; one it does not implement yet stops the game with the name
 * of the NVN operation (nvn_vk_missing; WT_VK_MISSING=warn: reported once, counted, skipped). A job that is not one
 * of this file's (nvn_vk.c's own, through nvn_render_run) runs as it is. Step S2 replaces this table by the RBackend
 * interface. */
void nvn_render_run(void (*fn)(void *), void *arg) { gl_run(fn, arg); }
/* Seam step S2: the OpenGL back end as an RBackend (nvn_front.h); rb_vk is in nvn_vk_draw.c. */
static void rb_gl_idle(void) { gl_housekeeping(); }
const RBackend rb_gl = {"gl", job_submit, job_submit_async, job_present, job_fence, job_sync_wait, job_server_wait, job_sync_drop, job_flush, job_finish,
                        job_write_texels, job_read_texels, job_housekeeping, job_reset_status, job_grid, rb_gl_idle};

/* ---- front-end services for the Vulkan back end (nvn_front.h). Until step S3 splits this file they are thin doors to
 * the statics above; nothing here calls OpenGL. Render thread only, except where the callee has its own lock. */
int nvn_front_fmt(int nvn_format, Fmt *f) { return fmt_get(nvn_format, f); }
uint8_t *nvn_front_list(uint64_t handle, size_t *len) { return list_lookup(handle, len); }
/* Track V session 4, step-aligned comparison of the two renderers: with WT_SHOT_STEPS=1 the scripted input (nnhid.c)
 * asks for a screenshot when a key step of WT_SEQ begins; the next presented frame is saved as step_<n>.bmp in
 * WT_SHOT_DIR by whichever back end runs. Counted in input polls, so both renderers save the same game frame. */
static volatile LONG g_step_shot;
void nvn_front_shot_step(int step) { static int on = -1; if (on < 0) on = getenv("WT_SHOT_STEPS") != NULL; if (on) InterlockedExchange(&g_step_shot, step + 1); }
int nvn_front_take_step_shot(void) { return g_step_shot ? (int)InterlockedExchange(&g_step_shot, 0) : 0; }
void nvn_front_batch_begin(void) { g_serial++; }
void nvn_front_barrier_texmem(void) { g_serial++; }
int nvn_front_tex_layers(const Tex *t) { return tex_layers(&t->b); }
int nvn_front_tex_levels(const Tex *t) {
    const TexBuilder *b = &t->b;
    int w = b->width > 0 ? b->width : 1, h = b->height > 0 ? b->height : 1, d = b->depth > 0 ? b->depth : 1, levels = b->levels > 0 ? b->levels : 1, maxdim = w > h ? w : h, maxl = 1;
    if (b->target == 2 && d > maxdim) maxdim = d;
    while ((maxdim >> maxl) > 0) maxl++;
    return b->samples > 1 ? 1 : levels > maxl ? maxl : levels;
}
/* [Recomps#1] finding 145, TEST ONLY: WT_VK_TEXLOG=<first>,<last>[,<file>]: every texture check that asks write-watch in
 * those frames (frame, batch serial, gen, address, bytes, result: 0 unchanged, 1 written with the same hash, 2 changed;
 * +4 memory not write-watched), written to <file> (texlog.txt) after the last frame */
static void texlog(const uint8_t *src, size_t n, uint32_t gen, int res) {
    static long long a = -2, b;
    static char path[260];
    static struct { long long f; uint32_t s, g; uint64_t addr, n; int res; } *rec;
    static int nrec, done;
    if (a == -2) {
        const char *e = getenv("WT_VK_TEXLOG"), *c;
        a = -1;
        if (e) { a = atoll(e); c = strchr(e, ','); b = c ? atoll(c + 1) : a; c = c ? strchr(c + 1, ',') : NULL; snprintf(path, sizeof path, "%s", c ? c + 1 : "texlog.txt"); rec = malloc(sizeof *rec * 200000); }
    }
    if (a < 0 || done || !rec) return;
    long long f = (long long)g_st.frames + 1;
    if (f < a) return;
    if (f > b || nrec == 200000) {
        FILE *fp = fopen(path, "w");
        if (fp) { for (int i = 0; i < nrec; i++) fprintf(fp, "%lld %u %u %llx %llu %d\n", rec[i].f, rec[i].s, rec[i].g, (unsigned long long)rec[i].addr, (unsigned long long)rec[i].n, rec[i].res); fclose(fp); }
        done = 1;
        return;
    }
    rec[nrec].f = f; rec[nrec].s = g_serial; rec[nrec].g = gen; rec[nrec].addr = (uint64_t)(uintptr_t)src; rec[nrec].n = n; rec[nrec].res = res; nrec++;
}
/* The decision of tex_sync without its OpenGL calls (the same rule, the same fields of Tex). gen: the back end's count of
 * its own writes into guest memory (finding 145: a texture's region is asked again after each). */
int nvn_front_tex_changed(Tex *t, uint32_t gen) {
    Fmt f;
    if (t->checked == g_serial) return 0;
    t->checked = g_serial;
    const uint8_t *src = t->b.packaged ? P(t->b.packaged) : t->mem;
    if (t->gpu_written || !src || t->b.samples > 1 || !fmt_get(t->b.format, &f) || (f.kind >= 1 && f.kind <= 3)) return 0;
    if (!t->b.packaged && t->limit && src + t->data_size > t->limit) return 0;
    if (t->b.packaged && t->uploaded) return 0;
    LONG64 pf0 = pf_now();
    uint64_t newest = ww_tex_newest(src, t->data_size, t->uploaded && !t->dirty && t->ww_hashed ? t->ww_seen : 0, &t->ww_at, gen);
    if (newest) {
        if (t->uploaded && !t->dirty && t->ww_hashed && newest <= t->ww_seen) { g_ww_clean++; pf_add(PF_TEXHASH, pf0); texlog(src, t->data_size, gen, 0); return 0; }
        t->ww_seen = newest;
        g_ww_dirty++;
    } else g_ww_unwatched++;
    uint64_t h = mem_hash(src, t->data_size, newest != 0 || (t->b.flags & 0x10) != 0);
    int same = t->uploaded && !t->dirty && h == t->hash && (!newest || t->ww_hashed);
    t->ww_hashed = newest != 0;
    pf_add(PF_TEXHASH, pf0); g_pf_hash_bytes += (LONG64)t->data_size;
    texlog(src, t->data_size, gen, (same ? 1 : 2) | (newest ? 0 : 4));
    if (same) return 0;
    t->hash = h; t->uploaded = 1; t->dirty = 0;
    g_st.tex_uploads++;
    return 1;
}
/* #54: the BC7 pack (tex_pack.c): bc7_textures in graphics.ini, on by default (WT_BC7_TEXTURES=0 or 1 wins), when
 * `wtbuild textures` has made one. */
static int pack_on(void) {
    static volatile LONG on = -1;
    if (on < 0) {
        static SRWLOCK lock;
        AcquireSRWLockExclusive(&lock);
        if (on < 0) {
            int want = getenv("WT_BC7_TEXTURES") ? atoi(getenv("WT_BC7_TEXTURES")) != 0 : gfx_options()->bc7_textures, n = want ? tex_pack_open("../cache/bc7") : 0;
            if (want) printf(n ? "nvn_vk_tex: bc7_textures: %d converted textures in ../cache/bc7\n" : "nvn_vk_tex: bc7_textures is on, but there is no pack in ../cache/bc7 (%d): textures are decoded as without it\n", n);
            on = n > 0;
        }
        ReleaseSRWLockExclusive(&lock);
    }
    return on;
}
static LONG64 g_pack_hit, g_pack_miss, g_pack_ns, g_pack_redo, g_pack_lowq;
static double g_pack_worst = 99;
/* The pack's entry for these bytes of `t`. */
static const TexPackEntry *pack_find(const Tex *t, const uint8_t *src) {
    const TexBuilder *b = &t->b;
    return tex_pack_find(tex_pack_hash(src, t->data_size), t->data_size, b->format, b->width, b->height, nvn_front_tex_levels(t), nvn_front_tex_layers(t));
}

/* #45, #54: ASTC textures decoded to BC3 ahead of their first draw, on threads of their own. At the draw a decode stops the
 * frame: 5.5 s of the render thread in 100 s of the chapter 3 ride, 629 textures in one frame, though 94 % of them were known
 * 30 frames before. A job copies the texture's bytes first and keeps the copy: nvn_front_tex_read uses the result only if the
 * memory still equals it, so what the game writes later is never missed. Whichever of worker and render thread lets go of a
 * job second frees it (owner). With the BC7 pack a job finds the texture there instead (bc7 = 1: out holds BC7 blocks).
 * WT_TEXPREP_THREADS=<n> (default 3, 0 = at the draw, as before); WT_TEXPREP_CHECK=1 (test) decodes again at the draw and
 * compares; WT_TEXPACK_CHECK=1 (test) compares the pack's texels with the decode and prints the worst level. */
typedef struct TexPrep { struct TexPrep *next; Tex *t; const uint8_t *src; size_t size, bytes; uint8_t *snap, *out; volatile LONG owner; int ok, bc7; } TexPrep;
static TexPrep *g_tp_head, *g_tp_tail;
static CRITICAL_SECTION g_tp_lock;
static HANDLE g_tp_go;
static int g_tp_n = -1;
static volatile LONG64 g_tp_held;                  /* bytes in finished jobs: a texture made at its use later than this is decoded there */
static LONG64 g_tp_hit, g_tp_stale, g_tp_late, g_tp_diff;
#define TP_HELD_MAX (512ll << 20)
static void tp_free(TexPrep *j) { if (j->ok) InterlockedAdd64(&g_tp_held, -(LONG64)(j->bytes + j->size)); free(j->snap); free(j->out); free(j); }
static void tp_decode(TexPrep *j) {
    Tex *t = j->t;
    TexLayout L;
    size_t total = 0, tmp_n = 0;
    tex_lay(&t->b, &L);
    int levels = nvn_front_tex_levels(t);
    for (int l = 0; l < levels && l < L.levels; l++) {
        size_t lin = L.lvl_linear_size[l], rgba = (size_t)L.lvl_w[l] * L.lvl_h[l] * 4;
        total += (size_t)L.layers * ((L.lvl_w[l] + 3) / 4) * ((L.lvl_h[l] + 3) / 4) * 16;
        if (lin + rgba > tmp_n) tmp_n = lin + rgba;
    }
    uint8_t *tmp = malloc(tmp_n), *o;
    j->snap = malloc(j->size); o = j->out = malloc(total);
    if (!tmp || !j->snap || !o) { free(tmp); return; }
    memcpy(j->snap, j->src, j->size);
    if (pack_on()) {
        const TexPackEntry *e = pack_find(t, j->snap);
        if (e && e->raw == total && tex_pack_read(e, o)) {
            free(tmp);
            InterlockedIncrement64(&g_pack_hit);
            j->bytes = total; j->bc7 = j->ok = 1;
            InterlockedAdd64(&g_tp_held, (LONG64)(total + j->size));
            return;
        }
        InterlockedIncrement64(&g_pack_miss);
    }
    for (int layer = 0; layer < L.layers; layer++)
        for (int l = 0; l < levels && l < L.levels; l++) {
            const uint8_t *p = tex_level_ptr(&L, j->snap, l, layer);
            if (p + L.lvl_size[l] > j->snap + j->size) { free(tmp); return; }
            tex_deswizzle_level(&L, l, p, tmp);
            tex_decode_rgba8(t->b.format, tmp, L.lvl_w[l], L.lvl_h[l], tmp + L.lvl_linear_size[l]);
            tex_encode_bc3(tmp + L.lvl_linear_size[l], L.lvl_w[l], L.lvl_h[l], o);
            o += (size_t)((L.lvl_w[l] + 3) / 4) * ((L.lvl_h[l] + 3) / 4) * 16;
        }
    free(tmp);
    j->bytes = total; j->ok = 1;
    InterlockedAdd64(&g_tp_held, (LONG64)(total + j->size));
}
static DWORD WINAPI tp_worker(LPVOID a) {
    (void)a;
    for (;;) {
        WaitForSingleObject(g_tp_go, INFINITE);
        for (;;) {
            EnterCriticalSection(&g_tp_lock);
            TexPrep *j = g_tp_head;
            if (j && !(g_tp_head = j->next)) g_tp_tail = NULL;
            LeaveCriticalSection(&g_tp_lock);
            if (!j) break;
            if (!j->owner) { LONG64 t0 = pf_now(); tp_decode(j); InterlockedAdd64(&g_pack_ns, pf_now() - t0); }
            if (InterlockedExchange(&j->owner, 1)) tp_free(j);
        }
    }
    return 0;
}
int nvn_front_tex_prep(Tex *t, size_t *bytes) {
    TexPrep *j = t->prep;
    if (j) {
        if (!j->owner) return 0;
        if (!j->ok) return -1;
        *bytes = j->bytes;
        return 1;
    }
    if (g_tp_n < 0) {
        const char *e = getenv("WT_TEXPREP_THREADS");
        g_tp_n = e ? atoi(e) : 3;
        if (getenv("WT_ASTC_DUMP") || getenv("WT_ASTC_LOG") || getenv("WT_TEX_RAWDUMP") || g_tp_n < 0) g_tp_n = 0;
        if (g_tp_n) { InitializeCriticalSection(&g_tp_lock); g_tp_go = CreateEventA(NULL, FALSE, FALSE, NULL); }
        for (int k = 0; k < g_tp_n; k++) { HANDLE h = CreateThread(NULL, 0, tp_worker, NULL, 0, NULL); SetThreadPriority(h, THREAD_PRIORITY_BELOW_NORMAL); CloseHandle(h); }
    }
    const uint8_t *src = t->b.packaged ? P(t->b.packaged) : t->mem;
    if (!g_tp_n || !src || !t->data_size || (!t->b.packaged && t->limit && src + t->data_size > t->limit)) return -1;
    if (g_tp_held > TP_HELD_MAX) return 0;
    j = calloc(1, sizeof *j);
    if (!j) return -1;
    j->t = t; j->src = src; j->size = t->data_size;
    t->prep = j;
    EnterCriticalSection(&g_tp_lock);
    if (g_tp_tail) g_tp_tail->next = j; else g_tp_head = j;
    g_tp_tail = j;
    LeaveCriticalSection(&g_tp_lock);
    SetEvent(g_tp_go);
    for (int k = 1; k < g_tp_n && g_tp_head; k++) SetEvent(g_tp_go);
    return 0;
}
/* A new image: 1 = it takes BC7, because the pack has this texture. What a finished job found holds; a read at the use then
 * finds the same bytes, or (the game wrote them meanwhile) tex_encode_bc7 makes the blocks. */
int nvn_front_tex_bc7(Tex *t) {
    if (!pack_on()) return 0;
    TexPrep *j = t->prep;
    if (j && j->owner && j->ok) return j->bc7;
    const uint8_t *src = t->b.packaged ? P(t->b.packaged) : t->mem;
    return src && t->data_size && (t->b.packaged || !t->limit || src + t->data_size <= t->limit) && pack_find(t, src) != NULL;
}
void nvn_front_tex_prep_drop(Tex *t) {
    TexPrep *j = t->prep;
    if (!j) return;
    t->prep = NULL;
    if (InterlockedExchange(&j->owner, 1)) tp_free(j);
}
/* The finished job of this texture, if the memory still holds what it decoded. */
static TexPrep *tp_take(Tex *t, const uint8_t *src) {
    TexPrep *j = t->prep;
    if (!j) return NULL;
    t->prep = NULL;
    if (!InterlockedExchange(&j->owner, 1)) { g_tp_late++; return NULL; }
    if (j->ok && j->src == src && !memcmp(j->snap, src, j->size)) { g_tp_hit++; return j; }
    g_tp_stale++;
    tp_free(j);
    return NULL;
}
void nvn_front_tex_prep_report(void) {
    if (pack_on()) printf("nvn_vk_tex: bc7_textures: %lld textures from the pack, %lld not in it, %lld read again after the game changed them\n", (long long)g_pack_hit, (long long)g_pack_miss, (long long)g_pack_redo);
    if (getenv("WT_TEXPACK_CHECK")) printf("nvn_vk_tex: TEST: pack against decode: worst level %.1f dB, %lld levels under 30 dB\n", g_pack_worst, (long long)g_pack_lowq);
    if (g_tp_n > 0) { LARGE_INTEGER q; QueryPerformanceFrequency(&q); printf("nvn_vk_tex: workers %.1f ms in all\n", (double)g_pack_ns * 1000.0 / (double)q.QuadPart); }
    if (g_tp_n > 0) printf("nvn_vk_tex: decoded ahead by %d threads: %lld used, %lld stale (the memory changed), %lld not finished at their use\n", g_tp_n, (long long)g_tp_hit, (long long)g_tp_stale, (long long)g_tp_late);
    if (getenv("WT_TEXPREP_CHECK")) printf("nvn_vk_tex: TEST: %lld levels decoded ahead differ from a decode at the use\n", (long long)g_tp_diff);
}
/* tex_upload_memory with the texels handed to the caller instead of glTexSubImage. */
int nvn_front_tex_read(Tex *t, int decode, nvn_front_put_fn *put) {
    static uint8_t *tmp;
    static size_t tmp_cap;
    Fmt f;
    TexBuilder *b = &t->b;
    const uint8_t *src = b->packaged ? P(b->packaged) : t->mem;
    if (!src || !fmt_get(b->format, &f)) return 0;
    if (b->flags & 0x10) {                         /* linear: plain rows with a stride */
        int64_t stride = b->stride ? b->stride : (int64_t)b->width * f.bpb;
        if (f.kind == 4) return 0;
        put(t, 0, 0, b->width, b->height, 1, src, (size_t)stride * (size_t)b->height, 0, stride);
        g_st.tex_bytes += stride * b->height;
        return 1;
    }
    TexLayout L;
    tex_lay(b, &L);
    int levels = nvn_front_tex_levels(t);
    TexPrep *pj = decode >= 2 ? tp_take(t, src) : NULL;
    if (pj && pj->bc7 != (decode == 3)) { tp_free(pj); pj = NULL; }      /* blocks of the other format: not for this image */
    const uint8_t *pb = pj ? pj->out : NULL;
    uint8_t *pack = NULL;
    {   /* TEST ONLY: WT_TEXPACK_REDO=1: every second texture as if the game had changed it after the image was made */
        static int redo = -1;
        if (redo < 0) redo = getenv("WT_TEXPACK_REDO") != NULL;
        if (redo && decode == 3 && (tex_pack_hash(src, t->data_size) >> 7 & 1)) { if (pj) { tp_free(pj); pj = NULL; } pb = NULL; g_pack_redo++; goto encode; }
    }
    if (decode == 3 && !pb) {                       /* stored as BC7 and not read ahead: from the pack, if it has these bytes */
        const TexPackEntry *e = t->data_size ? pack_find(t, src) : NULL;
        if (e && (pack = malloc(e->raw)) && tex_pack_read(e, pack)) { pb = pack; InterlockedIncrement64(&g_pack_hit); }
        else { free(pack); pack = NULL; g_pack_redo++; }
    }
encode:
    for (int layer = 0; layer < L.layers; layer++) {
        for (int l = 0; l < levels && l < L.levels; l++) {
            const uint8_t *p = tex_level_ptr(&L, src, l, layer);
            size_t lin = L.lvl_linear_size[l], rgba = (size_t)L.lvl_w[l] * L.lvl_h[l] * 4, bc3 = (size_t)((L.lvl_w[l] + 3) / 4) * ((L.lvl_h[l] + 3) / 4) * 16,
                   need = lin + (decode ? rgba : 0) + (decode >= 2 ? bc3 : 0) + (decode == 3 ? rgba : 0);
            if (pb) {
                static int chk = -1, pchk = -1;
                if (chk < 0) { chk = getenv("WT_TEXPREP_CHECK") != NULL; pchk = getenv("WT_TEXPACK_CHECK") != NULL; }
                if (chk && decode == 2) {      /* TEST ONLY */
                    if (need > tmp_cap) { tmp_cap = need * 2; tmp = realloc(tmp, tmp_cap); }
                    tex_deswizzle_level(&L, l, p, tmp);
                    decode_par(b->format, tmp, L.lvl_w[l], L.lvl_h[l], tmp + lin, tmp + lin + rgba);
                    if (memcmp(tmp + lin + rgba, pb, bc3)) g_tp_diff++;
                }
                if (pchk && decode == 3) {     /* TEST ONLY: the pack's level against the ASTC decode, RGBA */
                    if (need > tmp_cap) { tmp_cap = need * 2; tmp = realloc(tmp, tmp_cap); }
                    tex_deswizzle_level(&L, l, p, tmp);
                    decode_par(b->format, tmp, L.lvl_w[l], L.lvl_h[l], tmp + lin, NULL);
                    tex_decode_rgba8(0x4D, pb, L.lvl_w[l], L.lvl_h[l], tmp + lin + rgba);
                    double se = 0;
                    for (size_t i = 0; i < rgba; i++) { double d = (double)tmp[lin + i] - tmp[lin + rgba + i]; se += d * d; }
                    double db = se > 0 ? 10 * log10(65025.0 * (double)rgba / se) : 99;
                    if (db < g_pack_worst) g_pack_worst = db;
                    if (db < 30) { g_pack_lowq++; printf("nvn_vk_tex: TEST: format 0x%x %dx%d level %d: %.1f dB against the decode\n", b->format, L.lvl_w[l], L.lvl_h[l], l, db); }
                }
                put(t, l, layer, L.lvl_w[l], L.lvl_h[l], 1, pb, bc3, 0, 0);
                pb += bc3;
                g_st.tex_bytes += (LONG64)lin;
                continue;
            }
            if (!b->packaged && t->limit && p + L.lvl_size[l] > t->limit) return 0;
            if (need > tmp_cap) { tmp_cap = need * 2; tmp = realloc(tmp, tmp_cap); }
            {   /* TEST ONLY: WT_TEX_RAWDUMP=<dir> (with WT_ASTC_DUMP_ONLY=<format hex>): level 0 as it is in pool memory, and its layout */
                static const char *rd = (const char *)1; static int only = -2;
                if (rd == (const char *)1) { rd = getenv("WT_TEX_RAWDUMP"); only = getenv("WT_ASTC_DUMP_ONLY") ? (int)strtol(getenv("WT_ASTC_DUMP_ONLY"), NULL, 16) : -1; }
                if (rd && l == 0 && layer == 0 && (only < 0 || only == b->format) && L.lvl_w[0] >= 256) {
                    char path[600]; FILE *fp;
                    snprintf(path, sizeof path, "%s/%02x_%dx%d_lv%d_bh%d_lay%02x%02x%02x%02x%02x%02x%02x%02x_%p.raw", rd, b->format, b->width, b->height, L.levels, L.lvl_bh_log2[0],
                             b->layout[0], b->layout[1], b->layout[2], b->layout[3], b->layout[4], b->layout[5], b->layout[6], b->layout[7], (void *)t);
                    size_t n = L.lvl_size[0] * 2;
                    if (t->limit && p + n > t->limit) n = (size_t)(t->limit - p);
                    if ((fp = fopen(path, "wb"))) { fwrite(p, 1, n, fp); fclose(fp); }
                }
            }
            tex_deswizzle_level(&L, l, p, tmp);
            if (decode) {
                unsigned bad0 = tex_astc_bad_blocks;
                decode_par(b->format, tmp, L.lvl_w[l], L.lvl_h[l], tmp + lin, decode == 2 ? tmp + lin + rgba : NULL);      /* 3: tex_encode_bc7 below */
                if (tex_astc_bad_blocks != bad0 && getenv("WT_ASTC_LOG"))      /* TEST ONLY: which texture and level the rejected blocks came from */
                    printf("tex_decode: TEST: %u rejected in format 0x%x %dx%d level %d of %d layer %d, layout %02x %02x %02x %02x %02x %02x %02x %02x, flags 0x%x\n", tex_astc_bad_blocks - bad0, b->format, b->width, b->height, l, L.levels, layer,
                           b->layout[0], b->layout[1], b->layout[2], b->layout[3], b->layout[4], b->layout[5], b->layout[6], b->layout[7], (unsigned)b->flags);
                if (decode == 3) { tex_encode_bc7(tmp + lin, L.lvl_w[l], L.lvl_h[l], tmp + lin + rgba); put(t, l, layer, L.lvl_w[l], L.lvl_h[l], 1, tmp + lin + rgba, bc3, 0, 0); }      /* #54 */
                else if (decode == 2) put(t, l, layer, L.lvl_w[l], L.lvl_h[l], 1, tmp + lin + rgba, bc3, 0, 0);      /* [issue 22] BC3 blocks */
                else put(t, l, layer, L.lvl_w[l], L.lvl_h[l], 1, tmp + lin, rgba, 1, 0);
            } else put(t, l, layer, L.lvl_w[l], L.lvl_h[l], L.lvl_d[l], tmp, lin, 0, 0);
            g_st.tex_bytes += (LONG64)lin;
        }
    }
    if (pj) tp_free(pj);
    free(pack);
    return 1;
}
int nvn_front_handle(TexPool *tp, SamplerPool *sp, uint64_t nh, Tex **t, View *v, SamplerParams *p) {
    uint32_t tid = (uint32_t)nh & 0xfffff, sid = (uint32_t)(nh >> 20) & 0xfff;
    int r = 0;
    *t = NULL;
    if (!nh || !tp) return 0;
    AcquireSRWLockShared(&g_pool_lock);
    if (tid < (uint32_t)tp->count) { *t = tp->e[tid].tex; *v = tp->e[tid].view; }
    if (sp && sid < (uint32_t)sp->count && sp->used[sid]) { *p = sp->e[sid]; r |= 2; }
    ReleaseSRWLockShared(&g_pool_lock);
    if (*t && !(*t)->dead) r |= 1; else *t = NULL;
    return r;
}
