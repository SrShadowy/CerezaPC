/*
 * CerezaPC NVN OpenGL Backend — Linked Shader Pairs Cache & Replay
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---- P3 round 3: linked program pairs (WT_PAIR=1; default off until measured)
 * The two stages of a draw are separable programs in one pipeline object, and this driver does its last piece of work
 * for a (vertex, fragment) combination inside the first draw call that uses it (50-90 ms; it keeps the result in a
 * cache of its own that depends on the name of the executable). Here the same two TEXTS are also linked into one
 * program; its binary goes into our cache folder under the hash of both texts (file <hash>_<total length>_<driver>.bin,
 * same folder and driver key as the stage binaries, nothing in it depends on the executable). A draw uses the linked
 * program when it is there (same shaders, same bindings: every binding is fixed by a layout qualifier in the text; the
 * only uniform, the alpha test at location 0, is set on whichever program is in use); when the binary is not on disk
 * yet the draw goes through the pipeline exactly as before and the pair is linked for the next time. */
static int pair_mode(void) { static int m = -1; if (m < 0) { const char *e = getenv("WT_PAIR"); m = e ? atoi(e) : 0; } return m; }
typedef struct { uint64_t key; GLuint prog; int state; } PairEnt;      /* state 0 = free, 1 = ready, 2 = no linked program (pipeline) */
static PairEnt g_pairs[16384];
static LONG64 g_pair_loaded, g_pair_linked, g_pair_failed, g_pair_draws, g_pair_refused;
static void pair_off(void) { if (g_pair_cur) { glUseProgram(0); g_pair_cur = 0; } }
static GLuint pair_link(const char *vs, const char *fs, const char *path, int *saved) {
    GLint ok = 0, n = 0;
    GLuint sh[2] = {glCreateShader(0x8B31), glCreateShader(0x8B30)}, q = glCreateProgram();
    const char *src[2] = {vs, fs};
    *saved = 0;
    for (int i = 0; i < 2; i++) { glShaderSource(sh[i], 1, &src[i], NULL); glCompileShader(sh[i]); glAttachShader(q, sh[i]); }
    glProgramParameteri(q, 0x8257 /* PROGRAM_BINARY_RETRIEVABLE_HINT */, 1);
    glLinkProgram(q);
    for (int i = 0; i < 2; i++) { glDetachShader(q, sh[i]); glDeleteShader(sh[i]); }
    glGetProgramiv(q, 0x8B82, &ok);
    if (!ok) {
        static int nlog;
        char log[600] = "";
        glGetProgramInfoLog(q, sizeof log - 1, NULL, log);
        logf_limited(&nlog, 6, "nvn_gl: pair program not linked (the pipeline is used for this pair): %s\n", log);
        glDeleteProgram(q);
        return 0;
    }
    glGetProgramiv(q, 0x8741 /* PROGRAM_BINARY_LENGTH */, &n);
    if (n > 0) {
        char tmp[360];
        uint32_t head[2] = {0, 0};
        GLsizei got = 0;
        GLenum fmt = 0;
        void *data = malloc((size_t)n);
        while (glGetError()) {}
        glGetProgramBinary(q, n, &got, &fmt, data);
        if (!glGetError() && got > 0) {
            snprintf(tmp, sizeof tmp, "%s.%lu.%lu.tmp", path, (unsigned long)GetCurrentProcessId(), (unsigned long)GetCurrentThreadId());
            FILE *f = fopen(tmp, "wb");
            if (f) {
                head[0] = fmt; head[1] = (uint32_t)got;
                int good = fwrite(head, 4, 2, f) == 2 && fwrite(data, 1, (size_t)got, f) == (size_t)got;
                fclose(f);
                if (good && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) *saved = 1; else DeleteFileA(tmp);
            }
        }
        free(data);
    }
    return q;
}
/* Render thread, at a draw: the linked program for these two stage programs, 0 = use the pipeline. */
static GLuint pair_get(GLuint vs, GLuint fs, const char *fs_text_fixed) {
    uint64_t key = ((uint64_t)vs << 32) | fs;
    unsigned h = (unsigned)((key * 0x9E3779B97F4A7C15ULL) >> 50);
    PairEnt *e = NULL;
    for (int probe = 0; probe < 64; probe++, h = (h + 1) & 16383) { if (g_pairs[h].state && g_pairs[h].key == key) return g_pairs[h].prog; if (!g_pairs[h].state) { e = &g_pairs[h]; break; } }
    if (!e || g_shd_mode <= 0) return 0;
    e->key = key; e->state = 2; e->prog = 0;
    ShSrc *a = vs < 65536 ? g_prog_src[vs] : NULL, *b = fs_text_fixed ? NULL : fs < 65536 ? g_prog_src[fs] : NULL;
    const char *ft = fs_text_fixed ? fs_text_fixed : b ? b->text : NULL;
    if (!a || !a->text || !ft) return 0;
    size_t flen = strlen(ft);
    char path[320];
    uint64_t ph = sh_hash(sh_hash(0x50414953ULL, a->text, a->len) ^ a->len, ft, flen);
    shd_path(path, sizeof path, ph, a->len + flen);
    FILE *f = fopen(path, "rb");
    if (f) {
        uint32_t head[2] = {0, 0};
        if (fread(head, 4, 2, f) == 2 && head[1] > 0 && head[1] < (64u << 20)) {
            void *data = malloc(head[1]);
            if (fread(data, 1, head[1], f) == head[1]) {
                GLint ok = 0;
                GLuint q = glCreateProgram();
                while (glGetError()) {}
                HS_IN("pair program binary from disk (glProgramBinary)", 0);
                glProgramBinary(q, head[0], data, (GLsizei)head[1]);
                glGetProgramiv(q, 0x8B82, &ok);
                HS_OUT();
                while (glGetError()) {}
                if (ok) { e->prog = q; e->state = 1; g_pair_loaded++; } else { glDeleteProgram(q); g_pair_refused++; }
            }
            free(data);
        }
        fclose(f);
        if (e->state == 1) return e->prog;
    }
    if (pair_mode() == 1) {            /* 1: link here, at the first draw (measurement of the idea); 2: only use what is on disk */
        int saved = 0;
        /* Both stage texts name their buffer blocks CB<n> / SB<n> (mx_translate.c) with different bindings; in ONE program
         * blocks of the same name are the same block, so the fragment stage's are renamed FB<n> / TB<n> for the link
         * (block names are not used anywhere else in the text; the members c<n> / s<n> belong to each stage's own block). */
        char *ft2 = _strdup(ft);
        for (char *p = ft2; (p = strstr(p, " buffer CB")) != NULL; p += 9) p[8] = 'F';
        for (char *p = ft2; (p = strstr(p, " buffer SB")) != NULL; p += 9) p[8] = 'T';
        /* ... and so are their members: the translator writes them only as c<n>[ and s<n>[ (whole identifiers), and no
         * identifier of the text starts with K or Q; an unnamed block's member is a global name of the whole program. */
        for (char *p = ft2 + 1; *p; p++) {
            if ((*p != 'c' && *p != 's') || p[1] < '0' || p[1] > '9') continue;
            char b = p[-1];
            if ((b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || (b >= '0' && b <= '9') || b == '_' || b == '.') continue;
            char *e = p + 1;
            while (*e >= '0' && *e <= '9') e++;
            if (*e == '[') *p = *p == 'c' ? 'K' : 'Q';
        }
        HS_IN("pair program compile + link (driver)", 0);
        GLuint q = pair_link(a->text, ft2, path, &saved);
        HS_OUT();
        free(ft2);
        while (glGetError()) {}
        if (q) { e->prog = q; e->state = 1; g_pair_linked++; } else g_pair_failed++;
    }
    return e->prog;
}
/* ---- P3 round 4: the list of shader pairs that were drawn (<cache>/pairs.txt)
 * One line per (vertex text, fragment text, enabled arrays) combination a draw used: "<vs hash> <vs length> <fs hash>
 * <fs length> <mask>": the names the two stage binaries have in the cache folder (fragment 0 0 = the empty fragment
 * shader of a depth-only pass) and which of the vertex attribute arrays the vertex stage reads were enabled (the
 * driver's code for a pair depends on exactly that, p4lab mode M). Read at start (prec_load), appended to when a draw
 * uses a combination that is not in it. */
typedef struct PairRec { uint64_t vh, fh; uint32_t vl, fl, mask; struct PairRec *next; } PairRec;
static PairRec *g_prec[4096];
static LONG64 g_prec_loaded, g_prec_added;
static int g_prec_off = -1;
static int prec_has(uint64_t vh, uint32_t vl, uint64_t fh, uint32_t fl, uint32_t mask, int add) {
    unsigned k = (unsigned)((vh ^ fh * 0x9E3779B97F4A7C15ULL) >> 20) & 4095;
    for (PairRec *e = g_prec[k]; e; e = e->next) if (e->vh == vh && e->fh == fh && e->vl == vl && e->fl == fl && e->mask == mask) return 1;
    if (add) { PairRec *e = calloc(1, sizeof *e); e->vh = vh; e->vl = vl; e->fh = fh; e->fl = fl; e->mask = mask; e->next = g_prec[k]; g_prec[k] = e; }
    return 0;
}
/* Render thread, at a draw through the pipeline: note the pair of GL stage programs (fs_empty: depth-only pass). */
static void prec_note(GLuint vs, GLuint fs, int fs_empty, uint32_t mask) {
    static uint64_t seen[1 << 15];
    if (g_prec_off < 0) g_prec_off = getenv("WT_NO_PAIR_LIST") != NULL || g_shd_mode <= 0;
    if (g_prec_off || fs >= 65536) return;
    uint64_t pair = ((uint64_t)vs << 32) | (uint64_t)(mask & 0xffff) << 16 | fs | 1ull << 63;
    unsigned h = (unsigned)((pair * 0x9E3779B97F4A7C15ULL) >> 49);
    for (int probe = 0; probe < 64; probe++, h = (h + 1) & 0x7fff) { if (seen[h] == pair) return; if (!seen[h]) { seen[h] = pair; break; } }
    ShSrc *a = vs < 65536 ? g_prog_src[vs] : NULL, *b = fs_empty ? NULL : fs < 65536 ? g_prog_src[fs] : NULL;
    if (!a || (!b && !fs_empty)) return;
    if (prec_has(a->h, (uint32_t)a->len, b ? b->h : 0, b ? (uint32_t)b->len : 0, mask, 1)) return;
    char path[260];
    snprintf(path, sizeof path, "%s/pairs.txt", g_shd_dir);
    FILE *f = fopen(path, "a");
    if (f) { fprintf(f, "%016llx %x %016llx %x %x\n", (unsigned long long)a->h, (unsigned)a->len, (unsigned long long)(b ? b->h : 0), b ? (unsigned)b->len : 0, (unsigned)mask); fclose(f); g_prec_added++; }
}
/* Render thread: a compute program was built (its first dispatch follows). List line: <hash> <length> 0 0 10000. */
static void prec_note_compute(uint64_t h, size_t len) {
    char path[260];
    if (g_prec_off < 0) g_prec_off = getenv("WT_NO_PAIR_LIST") != NULL || g_shd_mode <= 0;
    if (g_prec_off || prec_has(h, (uint32_t)len, 0, 0, 0x10000, 1)) return;
    snprintf(path, sizeof path, "%s/pairs.txt", g_shd_dir);
    FILE *f = fopen(path, "a");
    if (f) { fprintf(f, "%016llx %x %016llx %x %x\n", (unsigned long long)h, (unsigned)len, 0ull, 0u, 0x10000u); fclose(f); g_prec_added++; }
}
/* Render thread, start: the stage program of a listed pair is loaded from its binary now, not at its first draw. */
static LONG64 g_pre_n, g_pre_ticks;
static void prec_preload(int stage, uint64_t h, uint32_t len) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("WT_PAIR_PRELOAD"); off = (e && !strcmp(e, "0")) || g_shc_off > 0 || getenv("WT_NO_SHADERCACHE") != NULL; }
    if (off || !len) return;
    for (ShSrc *e = g_shs[h & 4095]; e; e = e->next) if (e->h == h && e->len == len) return;
    LONG64 t0 = pf_now();
    GLuint q = pw_load(stage, h, len, NULL);
    g_pre_ticks += pf_now() - t0;
    if (!q) return;
    ShSrc *e = calloc(1, sizeof *e);
    e->h = h; e->len = len; e->prog = q; e->next = g_shs[h & 4095]; g_shs[h & 4095] = e;
    if (q < 65536) g_prog_src[q] = e;
    g_pre_n++; g_shd_loaded++;
}
static void prec_load(void) {                      /* render thread, once (shd_init) */
    char path[260], line[200];
    if (g_prec_off < 0) g_prec_off = getenv("WT_NO_PAIR_LIST") != NULL || g_shd_mode <= 0;
    if (g_prec_off) return;
    snprintf(path, sizeof path, "%s/pairs.txt", g_shd_dir);
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        unsigned long long vh, fh; unsigned vl, fl, mask;
        if (sscanf(line, "%llx %x %llx %x %x", &vh, &vl, &fh, &fl, &mask) == 5 && !prec_has(vh, vl, fh, fl, mask, 1)) {
            g_prec_loaded++;
            pw_queue_named(vh, vl, fh, fl, mask);
            if (!(mask & 0x10000)) { prec_preload(0, vh, vl); prec_preload(1, fh, fl); }
        }
    }
    fclose(f);
    pw_progs_load();
    { LARGE_INTEGER q; QueryPerformanceFrequency(&q); printf("nvn_gl: %lld programs known by their machine code (progs.txt)%c", (long long)g_pw_progs_known, 10); }
    { LARGE_INTEGER q; QueryPerformanceFrequency(&q); printf("nvn_gl: %lld listed shader pairs queued for the workers; %lld stage binaries loaded ahead in %.0f ms%c", (long long)g_prec_loaded, (long long)g_pre_n, (double)g_pre_ticks * 1000.0 / (double)q.QuadPart, 10); }
}
static int stage_glsl(Prog *p, int s, const uint32_t *key) {
    static int nfail, nlink;
    Stage *st = &p->st[s];
    MxIn in;
    MxOut out;
    if (!st->code || s > 1) return 0;
    if (!st->dumped) { st->dumped = 1; g_st.binary_used++; dump_binary(p, s); }
    if (st->glsl_state == 2) return 0;
    uint32_t dep_a = s == 0 ? st->glsl_dep : 0;
    if (st->glsl_state == 1 && ((key[0] ^ st->glsl_key[0]) & dep_a) == 0 && ((key[1] ^ st->glsl_key[1]) & dep_a) == 0 &&
        ((key[2] ^ st->glsl_key[2]) & st->glsl_tex) == 0 && ((key[3] ^ st->glsl_key[3]) & st->glsl_tex) == 0) return 1;
    if (g_shc_off < 0) g_shc_off = getenv("WT_NO_SHADERCACHE") != NULL;
    if (st->glsl && g_shc_off) glDeleteProgram(st->glsl);
    st->glsl = 0;
    memset(&in, 0, sizeof in);
    in.stage = s; in.code = st->code; in.code_len = st->code_len;
    if (st->ctl[3] && st->ctl[4]) { in.cdata = st->code - 0x30 + st->ctl[4]; in.cdata_size = st->ctl[3]; }
    uint64_t h1 = 0, h0 = 0;
    if (!g_shc_off) {
        h1 = sh_hash(0xcbf29ce484222325ULL ^ (uint64_t)s, st->code, (size_t)st->code_len);
        if (in.cdata) h1 = sh_hash(h1 ^ in.cdata_size, in.cdata, in.cdata_size);
        h0 = h1 ? h1 : 1;                           /* the workers' name for this stage (shd_prewarm) */
        h1 = sh_hash(h1, key, 16);
        for (ShEnt *e = g_shc[h1 & 4095]; e; e = e->next)
            if (e->h == h1 && e->stage == s && e->code_len == st->code_len && !memcmp(e->key, key, 16)) {
                st->glsl = e->prog; st->glsl_state = 1;
                memcpy(st->glsl_key, key, sizeof st->glsl_key);
                st->glsl_cbufs = e->cbufs; st->glsl_ssbos = e->ssbos; st->glsl_dep = e->in_attr; st->glsl_tex = e->tex_units; st->glsl_alpha = e->uses_alpha; st->glsl_ssbo_w = e->ssbo_written;
                g_shc_hit++;
                return 1;
            }
    }
    in.int_attrs = key[0]; in.sint_attrs = key[1]; in.int_tex = key[2]; in.sint_tex = key[3];
    in.binding_base = (unsigned)s * 20; in.ssbo_base = 40 + (unsigned)s * 16;
    in.fragdebug = getenv("WT_FRAGDEBUG") != NULL;
    LONG64 pf0 = pf_now();
    int xl;
    { HS_IN("shader translate (machine code to GLSL)", 0); xl = mx_translate(&in, &out); HS_OUT(); }
    pf_add(PF_XLATE, pf0);
    if (!xl) {
        st->glsl_state = 2;
        g_st.glsl_fail++;
        logf_limited(&nfail, 60, "nvn_gl: program #%d %s stage: machine code not translated: %s\n", p->serial, k_stage_name[s], out.why);
        return 0;
    }
    char *src = out.glsl;
    const char *dir = getenv("WT_SHADERDUMP");
    if (dir) {
        char path[260];
        snprintf(path, sizeof path, "%s/b%05d_%s.glsl", dir, p->serial, k_stage_name[s]);
        FILE *f = fopen(path, "wb");
        if (f) { fputs(src, f); fclose(f); }
    }
    const char *srcs[1] = {src};
    GLint ok = 0;
    size_t src_len = strlen(src);
    uint64_t h2 = g_shc_off ? 0 : sh_hash(0x9E3779B97F4A7C15ULL ^ (uint64_t)s, src, src_len);
    ShSrc *hit = NULL;
    for (ShSrc *e = g_shc_off ? NULL : g_shs[h2 & 4095]; e && !hit; e = e->next) if (e->h == h2 && e->len == src_len) hit = e;
    if (hit) { st->glsl = hit->prog; ok = 1; g_shc_src_hit++; }
    else {
        pf0 = pf_now();
        LONG64 saved0 = g_shd_saved;
        st->glsl = g_shc_off ? glCreateShaderProgramv(s == 0 ? 0x8B31 : 0x8B30, 1, srcs) : shader_build(s == 0 ? 0x8B31 : 0x8B30, src, src_len, h2, &ok);
        if (g_shc_off) glGetProgramiv(st->glsl, 0x8B82, &ok);
        pf_add(PF_GLCOMPILE, pf0);
        if (g_shd_saved != saved0 && h0) shv_record(h0, s, key);
        g_shc_compiled++;
        if (ok && !g_shc_off) { ShSrc *e = calloc(1, sizeof *e); e->h = h2; e->len = src_len; e->prog = st->glsl; e->next = g_shs[h2 & 4095]; g_shs[h2 & 4095] = e;
            if (st->glsl < 65536) { if (pair_mode()) e->text = _strdup(src); g_prog_src[st->glsl] = e; } }
    }
    if (!ok) {
        char log[2000] = "";
        glGetProgramInfoLog(st->glsl, sizeof log - 1, NULL, log);
        if (nlink < 8) {
            char path[64];
            snprintf(path, sizeof path, "shader_fail_glsl_%02d.txt", nlink);
            FILE *f = fopen(path, "wb");
            if (f) { fputs(src, f); fclose(f); }
        }
        logf_limited(&nlink, 20, "nvn_gl: program #%d %s stage: the driver refuses the translated GLSL:\n%s\n", p->serial, k_stage_name[s], log);
        glDeleteProgram(st->glsl);
        st->glsl = 0; st->glsl_state = 2;
        g_st.glsl_fail++;
        free(src);
        return 0;
    }
    free(src);
    st->glsl_state = 1;
    memcpy(st->glsl_key, key, sizeof st->glsl_key);
    st->glsl_cbufs = out.cbufs; st->glsl_ssbos = out.ssbos; st->glsl_dep = out.in_attr; st->glsl_tex = out.tex_units; st->glsl_alpha = out.uses_alpha; st->glsl_ssbo_w = out.ssbo_written;
    if (out.ssbo_written) { static int nw; logf_limited(&nw, 5, "nvn_gl: program #%d %s stage writes storage buffers (mask 0x%x): results are not copied back to guest memory\n", p->serial, k_stage_name[s], out.ssbo_written); }
    if (!g_shc_off) {
        ShEnt *e = calloc(1, sizeof *e);
        e->h = h1; e->stage = s; e->code_len = st->code_len; memcpy(e->key, key, 16); e->prog = st->glsl;
        e->cbufs = out.cbufs; e->ssbos = out.ssbos; e->in_attr = out.in_attr; e->tex_units = out.tex_units; e->ssbo_written = out.ssbo_written; e->uses_alpha = out.uses_alpha;
        e->next = g_shc[h1 & 4095]; g_shc[h1 & 4095] = e;
    }
    g_st.glsl_ok++;
    return 1;
}

