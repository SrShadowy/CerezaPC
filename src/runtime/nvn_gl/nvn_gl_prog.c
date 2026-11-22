/*
 * CerezaPC NVN OpenGL Backend — Shader Program Stages & GLSL Translation
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---------------------------------------------------------------- programs */
static const GLenum k_prog_target[6] = {GL_VERTEX_PROGRAM_ARB_, GL_FRAGMENT_PROGRAM_ARB_, GL_GEOMETRY_PROGRAM_NV_, GL_TESS_CONTROL_PROGRAM_NV_, GL_TESS_EVALUATION_PROGRAM_NV_, GL_COMPUTE_PROGRAM_NV_};
static const GLenum k_pbuf_target[6] = {0x8DA2, 0x8DA4, 0x8DA3, 0x8C74, 0x8C75, 0x90FC};
static const char *const k_stage_name[6] = {"vertex", "fragment", "geometry", "tess-control", "tess-eval", "compute"};
#define TEXTURE_HANDLE_BUFFER 14           /* program.buffer[14] of a stage holds the 64-bit handles set with BindTexture, 8 bytes per unit */
static int g_max_pbuf;

static int stage_of(const char *text, int len) {
    static const char *const tag[6] = {"!!NVvp", "!!NVfp", "!!NVgp", "!!NVtcp", "!!NVtep", "!!NVcp"};
    for (int i = 0; i < 6; i++) if (len > 8 && !memcmp(text, tag[i], strlen(tag[i]))) return i;
    return -1;
}
/* Keeps a copy of the program text with program.buffer[n] renumbered to slots 0,1,2.. in order of appearance. */
static void prog_add_stage(Prog *p, const char *text, int len, int serial) {
    static int nlog;
    len = (int)strnlen(text, (size_t)len);
    int s = stage_of(text, len);
    if (s < 0) { logf_limited(&nlog, 10, "nvn_gl: program #%d: shader text of unknown kind '%.12s'\n", serial, text); return; }
    Stage *st = &p->st[s];
    char *out = malloc((size_t)len + 64);
    int o = 0;
    st->nbuf = 0; st->storage = 0;
    for (int i = 0; i < len;) {
        if (len - i > 16 && !memcmp(text + i, "program.buffer[", 15)) {
            int n = 0, slot;
            i += 15;
            while (i < len && text[i] >= '0' && text[i] <= '9') n = n * 10 + (text[i++] - '0');
            for (slot = 0; slot < st->nbuf && st->map[slot] != n; slot++) {}
            if (slot == st->nbuf && st->nbuf < 16) st->map[st->nbuf++] = (uint8_t)n;
            o += sprintf(out + o, "program.buffer[%d", slot);
            InterlockedIncrement(&g_bufhist[s][n & 31]);
            continue;
        }
        if (len - i > 17 && !memcmp(text + i, "program.storage[", 16)) {
            int n = atoi(text + i + 16);
            st->storage |= 1u << (n & 31);
            InterlockedIncrement(&g_storhist[n & 31]);
        }
        out[o++] = text[i++];
    }
    out[o] = 0;
    st->storage_w = 0;
    {   /* storage buffers the program writes: STB / ATOMB / CSWAPB lines name "sbo_bufK", declared as STORAGE sbo_bufK[] = { program.storage[n] } */
        int8_t decl[32];
        memset(decl, -1, sizeof decl);
        for (const char *q = out; (q = strstr(q, "STORAGE sbo_buf")) != NULL; q += 15) {
            int k = atoi(q + 15);
            const char *r = strstr(q, "program.storage[");
            if (r && k >= 0 && k < 32) decl[k] = (int8_t)(atoi(r + 16) & 31);
        }
        for (const char *q = out; q && *q; q = strchr(q, 10), q = q ? q + 1 : NULL) {
            if (strncmp(q, "STB", 3) && strncmp(q, "ATOM", 4) && strncmp(q, "CSWAP", 5)) continue;
            const char *eol = strchr(q, 10), *r = strstr(q, "sbo_buf");
            if (r && (!eol || r < eol)) { int k = atoi(r + 7); if (k >= 0 && k < 32 && decl[k] >= 0) st->storage_w |= 1u << decl[k]; }
        }
    }
    free(st->text);
    st->text = out; st->len = o; st->state = 1;
    const char *dir = getenv("WT_SHADERDUMP");
    if (dir) {
        char path[260];
        snprintf(path, sizeof path, "%s/p%05d_%s.txt", dir, serial, k_stage_name[s]);
        FILE *f = fopen(path, "wb");
        if (f) { fwrite(text, 1, (size_t)len, f); fclose(f); }
    }
}
static int stage_ready(Prog *p, int s) {
    static int nlog;
    Stage *st = &p->st[s];
    if (st->state == 2) return 1;
    if (st->state != 1) return 0;
    GLint pos = -1;
    glGenProgramsARB(1, &st->gl);
    glBindProgramARB(k_prog_target[s], st->gl);
    while (glGetError()) {}
    glProgramStringARB(k_prog_target[s], GL_PROGRAM_FORMAT_ASCII_ARB_, st->len, st->text);
    glGetIntegerv(GL_PROGRAM_ERROR_POSITION_ARB_, &pos);
    if (pos != -1 || glGetError()) {
        st->state = 3;
        g_st.prog_fail++;
        if (nlog < 12) {
            char path[64];
            snprintf(path, sizeof path, "shader_fail_%02d.txt", nlog);
            FILE *f = fopen(path, "wb");
            if (f) { fwrite(st->text, 1, (size_t)st->len, f); fclose(f); }
        }
        logf_limited(&nlog, 40, "nvn_gl: program #%d %s stage REJECTED at %d (%d buffers): %s\n", p->serial, k_stage_name[s], pos, st->nbuf, (const char *)glGetString(GL_PROGRAM_ERROR_STRING_ARB_));
        return 0;
    }
    st->state = 2;
    g_st.prog_ok++;
    free(st->text);
    st->text = NULL;
    return 1;
}

/* A shader that came without assembly text: Maxwell machine code (program header + 64-bit instruction words). */
static void dump_binary(Prog *p, int s) {
    const char *dir = getenv("WT_SHADERDUMP");
    char path[260];
    if (!dir) return;
    snprintf(path, sizeof path, "%s/b%05d_%s.bin", dir, p->serial, k_stage_name[s]);
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(p->st[s].ctl, 1, 32, f); fwrite(p->st[s].code, 1, (size_t)p->st[s].code_len, f); fclose(f); }
}
static GLuint g_pipeline;
/* The GLSL program for a stage given as machine code; 0 when it cannot be translated or the driver refuses it. */
/* key: integer vertex inputs (all, signed) and integer textures (all, signed) as seen at this draw; a stage is translated
 * again when the bits it depends on change. */
/* P3: translated vertex / fragment stages are shared and kept (WT_NO_SHADERCACHE=1 turns this off).
 *   level 1: (stage, machine code, constants, the four key words) -> the translation's result and its GL program:
 *            a program object the game creates again from the same shader binary, or a stage that alternates between two
 *            keys, costs a table look-up instead of a translation and a driver compile;
 *   level 2: generated GLSL text -> GL program: two keys that lead to the same text share the program.
 * Shared GL programs are never deleted (a few thousand at most: the game has about 6,900 distinct stages). Per-draw state
 * of a program (the alpha-test uniform) is set at every draw that uses it, so sharing does not change what is drawn.
 * Entries are found by 64-bit hashes of the contents (plus length, stage and key compared exactly). */
typedef struct ShEnt { uint64_t h; int stage, code_len; uint32_t key[4]; GLuint prog; uint32_t cbufs, ssbos, in_attr, tex_units, ssbo_written; int uses_alpha; struct ShEnt *next; } ShEnt;
typedef struct ShSrc { uint64_t h; size_t len; GLuint prog; struct ShSrc *next; char *text; } ShSrc;
static ShSrc *g_prog_src[65536];                 /* P3 round 3: GL stage program -> its text record (pair programs) */
static GLuint g_pair_cur;                        /* the linked pair program in use (glUseProgram), 0 = none */
static void pair_off(void);
static ShEnt *g_shc[4096];
static ShSrc *g_shs[4096];
static int g_shc_off = -1;
static LONG64 g_shc_hit, g_shc_src_hit, g_shc_compiled;
static uint64_t sh_hash(uint64_t h, const void *data, size_t n) {
    const uint8_t *b = data;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, b + i, 8); h = (h ^ w) * 0x100000001B3ULL; h ^= h >> 31; }
    for (; i < n; i++) h = (h ^ b[i]) * 0x100000001B3ULL;
    return h;
}
/* P3: the driver's compiled form of a translated stage is kept on disk. The driver needs 100-300 ms to compile one of
 * these stages (measured: about 500 new stages in a 200 s run with a battle, 8-60 ms per frame on average while they
 * arrive), which is what makes the frame time jump whenever something new comes on screen. With the binary on disk the
 * second and later runs load it in about a millisecond.
 *   file: <dir>/<hash of the GLSL text>_<text length>_<hash of GL_VENDOR, GL_RENDERER, GL_VERSION>.bin = format, size, bytes
 *   The key is the generated TEXT, so a change of the translator can never pick up an old binary; another driver or GPU
 *   gets other file names, and a binary the driver refuses (glProgramBinary leaves the program unlinked) is compiled again
 *   and rewritten. Files are written under a temporary name and renamed, so several running copies can share the folder.
 *   WT_SHADER_CACHE=<dir> chooses the folder (default: ..\\cache\\shaders, i.e. Documents\\SSBU\\cache\\shaders), WT_SHADER_CACHE=0
 *   turns it off (every stage is then compiled with glCreateShaderProgramv, as before). */
static LONG64 g_shd_loaded, g_shd_saved, g_shd_refused;
static volatile LONG64 g_shw_queued, g_shw_done, g_shw_compiled, g_shw_present, g_shw_failed;
static int g_shd_mode = -1;
static char g_shd_dir[200];
static uint64_t g_shd_drv;
static void shd_workers_start(void);
static void prec_load(void);
/* Render thread, once, after the context exists. */
static void shd_init(void) {
    const char *e = getenv("WT_SHADER_CACHE");
    g_shd_mode = !(e && !strcmp(e, "0")) && glCreateShader && glShaderSource && glCompileShader && glGetShaderiv && glAttachShader && glDetachShader && glDeleteShader &&
                 glCreateProgram && glLinkProgram && glProgramParameteri && glGetProgramBinary && glProgramBinary;
    if (!g_shd_mode) return;
    const char *v[3] = {(const char *)glGetString(GL_VENDOR), (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION)};
    snprintf(g_shd_dir, sizeof g_shd_dir, "%s", e && e[0] ? e : "../cache/shaders");      /* Documents\\SSBU\\cache\\shaders when run from recomp-study */
    if (!(e && e[0])) CreateDirectoryA("../cache", NULL);
    CreateDirectoryA(g_shd_dir, NULL);
    g_shd_drv = 0x243F6A8885A308D3ULL;
    for (int i = 0; i < 3; i++) if (v[i]) g_shd_drv = sh_hash(g_shd_drv, v[i], strlen(v[i]));
    printf("nvn_gl: shader binaries are kept in %s (WT_SHADER_CACHE=0 turns this off)%c", g_shd_dir, 10);
    shd_workers_start();
    prec_load();
}
static void shd_path(char *path, size_t size, uint64_t h, size_t len) {
    snprintf(path, size, "%s/%016llx_%zx_%016llx.bin", g_shd_dir, (unsigned long long)h, len, (unsigned long long)g_shd_drv);
}
/* Compile + link as a separable program (what glCreateShaderProgramv does, plus the hint that the binary will be asked
 * for) and write the binary to `path`. Returns the program, 0 when the shader does not compile. Any thread with a context. */
static GLuint shd_compile_save(GLenum type, const char *src, const char *path, GLint *ok, int *saved) {
    char tmp[360];
    GLint cs = 0, n = 0;
    GLuint sh = glCreateShader(type), q;
    *ok = 0; *saved = 0;
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    glGetShaderiv(sh, 0x8B81 /* COMPILE_STATUS */, &cs);
    if (!cs) { glDeleteShader(sh); return 0; }
    q = glCreateProgram();
    glProgramParameteri(q, 0x8258 /* PROGRAM_SEPARABLE */, 1);
    glProgramParameteri(q, 0x8257 /* PROGRAM_BINARY_RETRIEVABLE_HINT */, 1);
    glAttachShader(q, sh);
    glLinkProgram(q);
    glDetachShader(q, sh);
    glDeleteShader(sh);
    glGetProgramiv(q, 0x8B82, ok);
    if (!*ok) return q;
    glGetProgramiv(q, 0x8741 /* PROGRAM_BINARY_LENGTH */, &n);
    if (n > 0) {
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
/* Render thread: the program for this text, from disk when its binary is there. */
static GLuint shader_build(GLenum type, const char *src, size_t len, uint64_t h, GLint *ok) {
    char path[320];
    int saved = 0;
    *ok = 0;
    if (g_shd_mode <= 0) { GLuint q = glCreateShaderProgramv(type, 1, &src); glGetProgramiv(q, 0x8B82, ok); return q; }
    shd_path(path, sizeof path, h, len);
    FILE *f = fopen(path, "rb");
    if (f) {
        uint32_t head[2] = {0, 0};
        if (fread(head, 4, 2, f) == 2 && head[1] > 0 && head[1] < (64u << 20)) {
            void *data = malloc(head[1]);
            if (fread(data, 1, head[1], f) == head[1]) {
                GLuint q = glCreateProgram();
                while (glGetError()) {}
                HS_IN("shader binary from disk (glProgramBinary)", 0);
                glProgramParameteri(q, 0x8258 /* PROGRAM_SEPARABLE */, 1);
                glProgramBinary(q, head[0], data, (GLsizei)head[1]);
                glGetProgramiv(q, 0x8B82, ok);
                HS_OUT();
                while (glGetError()) {}
                if (*ok) { free(data); fclose(f); g_shd_loaded++; return q; }
                glDeleteProgram(q);
                g_shd_refused++;
            }
            free(data);
        }
        fclose(f);
    }
    GLuint q;
    { HS_IN(type == 0x8B31 ? "shader compile + link, vertex stage (driver)" : type == 0x91B9 ? "shader compile + link, compute stage (driver)" : "shader compile + link, fragment stage (driver)", 0); q = shd_compile_save(type, src, path, ok, &saved); HS_OUT(); }
    if (!q) { q = glCreateShaderProgramv(type, 1, &src); glGetProgramiv(q, 0x8B82, ok); return q; }     /* does not compile: the old path reports it (its log holds the compiler's messages) */
    g_shd_saved += saved;
    return q;
}

