/*
 * CerezaPC NVN OpenGL Backend — AOT Shader Compilation & Disk Cache
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---- compiling ahead of the first draw (P3)
 * The game hands over a program's shaders (nvnProgramSetShaders) when it loads a fighter, a stage or an effect, usually
 * long before the first draw that uses it. Worker threads, each with a small OpenGL context of its own (nothing shared
 * with the render thread's context), translate those stages at once and put the driver's binary into the disk cache; when
 * the first draw comes, the render thread finds the binary there. Nothing is drawn differently: a stage whose binary is
 * not ready is compiled by the render thread exactly as before. The workers assume the common case for what a stage's
 * text can depend on (no integer vertex inputs or textures); a draw with another combination compiles its own text.
 * WT_SHADER_WORKERS=<n> (default 3, 0 = none). */
typedef struct ShJob { struct ShJob *next; int stage, code_len; uint32_t cdata_size; uint32_t key[4]; uint8_t data[1]; } ShJob;
/* P3 round 2: which text variants of a stage were needed. A stage's GLSL depends on which vertex inputs and textures hold
 * integers at the draw (the four key words); the workers used to compile the variant with none only, so a stage first
 * drawn with another combination was compiled by the render thread in the middle of a frame (0.3-1.3 s for a vertex
 * stage, hitch log). Every key the render thread had to compile for is appended to <cache>/variants.txt as
 * "<hash of code and constants> <stage> <key words>"; at the next start the workers compile those variants as well, as
 * soon as the game hands the stage over. Nothing is drawn differently: this only decides what is compiled ahead. */
typedef struct ShVar { uint64_t h; int stage; uint32_t key[4]; struct ShVar *next; } ShVar;
static ShVar *g_shv[4096];
static CRITICAL_SECTION g_shw_lock;
static LONG64 g_shv_loaded, g_shv_added, g_shv_queued;
static volatile LONG64 g_shw_held, g_shw_held_ticks;
static void shv_put(uint64_t h, int stage, const uint32_t *key) {
    ShVar *e = calloc(1, sizeof *e);
    e->h = h; e->stage = stage; memcpy(e->key, key, 16); e->next = g_shv[h & 4095]; g_shv[h & 4095] = e;
}
static int shv_has(uint64_t h, int stage, const uint32_t *key) {
    for (ShVar *e = g_shv[h & 4095]; e; e = e->next) if (e->h == h && e->stage == stage && !memcmp(e->key, key, 16)) return 1;
    return 0;
}
static void shv_load(void) {                       /* render thread, before the workers start */
    char path[260], line[200];
    snprintf(path, sizeof path, "%s/variants.txt", g_shd_dir);
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        unsigned long long h; int stage; uint32_t k[4];
        if (sscanf(line, "%llx %d %x %x %x %x", &h, &stage, &k[0], &k[1], &k[2], &k[3]) == 6 && stage >= 0 && stage < 2 && !shv_has(h, stage, k)) { shv_put(h, stage, k); g_shv_loaded++; }
    }
    fclose(f);
}
static void shv_record(uint64_t h, int stage, const uint32_t *key) {      /* render thread: this key had to be compiled here */
    char path[260];
    if (g_shd_mode <= 0 || !(key[0] | key[1] | key[2] | key[3])) return;
    EnterCriticalSection(&g_shw_lock);
    int known = shv_has(h, stage, key);
    if (!known) shv_put(h, stage, key);
    LeaveCriticalSection(&g_shw_lock);
    if (known) return;
    snprintf(path, sizeof path, "%s/variants.txt", g_shd_dir);
    FILE *f = fopen(path, "a");
    if (f) { fprintf(f, "%016llx %d %x %x %x %x\n", (unsigned long long)h, stage, key[0], key[1], key[2], key[3]); fclose(f); g_shv_added++; }
}
static CRITICAL_SECTION g_shw_lock;
static ShJob *g_shw_head, *g_shw_tail;
static HANDLE g_shw_sem;
static uint64_t g_shw_seen[16384];
static int g_shw_n;
/* ---- P3 round 4: the driver's work at the first draw of a shader pair, done ahead by the workers
 * What the driver does (measured with tools_p3/p4lab.c, P3_performance.md section 13): a program loaded with
 * glProgramBinary (or linked) is not ready to run; at the FIRST draw call that uses a (vertex, fragment) combination the
 * driver generates its code, 40-190 ms, without any debug message, under a lock that also stops the draw calls of every
 * other context of the process. It keeps the result in its own cache: in memory for the process (keyed by the CONTENT
 * of the two programs: other program objects, other contexts and other threads get it), and on disk in a file per
 * executable NAME (a copy of the exe under another name starts cold, the same name in another folder or relinked is
 * warm). Our program binaries do not contain it (read back after the draw and loaded under a new name: cold again).
 * So: a worker thread, in its small context of its own, loads the two programs and draws ONE point with the rasterizer
 * off into its own 8x8 window. Nothing of the game's frame is involved; when the render thread later draws with its
 * own program objects of the same binaries, the driver finds the pair in its memory cache (1 ms instead of 65).
 * Which pairs: (1) every pair a draw used in an earlier run (<cache>/pairs.txt), queued at start; (2) the vertex and
 * fragment stage of a program the game hands over (nvnProgramSetShaders) after start-up, or always with
 * WT_PAIR_WARM=2; the caller is held until its program is ready, as the stage compile already did.
 * When: the driver's lock means this work cannot hide behind the game (a 65 ms stall per cold pair on the render
 * thread), so while COLD work is pending (a warm draw or a compile took more than 8 ms) the render thread holds the
 * next present until the workers are done: the cost is paid as loading time, before the frames that need it.
 * With a warm driver cache a pair costs the workers about 2 ms and nothing is held. */
typedef struct PwSeen { uint64_t vh, fh; uint32_t vl, fl, mask; struct PwSeen *next; } PwSeen;
static PwSeen *g_pw_seen[4096];
static uint64_t g_pw_qseen[16384];
static CRITICAL_SECTION g_pw_stripe[64];
static volatile LONG g_pw_cold, g_shw_ctx_failed;
static volatile LONG64 g_pw_named, g_pw_progs, g_pw_warmed, g_pw_cold_n, g_pw_ticks, g_pw_missing, g_pw_dup, g_pw_gate_ticks, g_pw_gates, g_pw_compiled;
static int pw_mode(void) { static int m = -1; if (m < 0) { const char *e = getenv("WT_PAIR_WARM"); m = e ? atoi(e) : 1; } return m; }
static int pw_seen(uint64_t vh, uint32_t vl, uint64_t fh, uint32_t fl, uint32_t mask) {
    unsigned k = (unsigned)((vh ^ fh * 0x9E3779B97F4A7C15ULL) >> 20) & 4095;
    int found = 0;
    EnterCriticalSection(&g_shw_lock);
    for (PwSeen *e = g_pw_seen[k]; e && !found; e = e->next) found = e->vh == vh && e->fh == fh && e->vl == vl && e->fl == fl && e->mask == mask;
    if (!found) { PwSeen *e = calloc(1, sizeof *e); e->vh = vh; e->vl = vl; e->fh = fh; e->fl = fl; e->mask = mask; e->next = g_pw_seen[k]; g_pw_seen[k] = e; }
    LeaveCriticalSection(&g_shw_lock);
    return found;
}
static void pw_cold_mark(LONG64 t0) {
    static LONG64 freq;
    if (!freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart; }
    if ((pf_now() - t0) * 125 > freq) InterlockedExchange(&g_pw_cold, 1);          /* more than 8 ms */
}
/* Worker: the program for a stage text, from its binary; compiled (and saved) when there is none and the text is given. */
static GLuint pw_load(int stage, uint64_t th, size_t tl, const char *src) {
    char path[320];
    GLuint q = 0;
    GLint ok = 0;
    shd_path(path, sizeof path, th, tl);
    EnterCriticalSection(&g_pw_stripe[th & 63]);
    FILE *f = fopen(path, "rb");
    if (f) {
        uint32_t head[2] = {0, 0};
        if (fread(head, 4, 2, f) == 2 && head[1] > 0 && head[1] < (64u << 20)) {
            void *data = malloc(head[1]);
            if (fread(data, 1, head[1], f) == head[1]) {
                q = glCreateProgram();
                glProgramParameteri(q, 0x8258 /* PROGRAM_SEPARABLE */, 1);
                glProgramBinary(q, head[0], data, (GLsizei)head[1]);
                glGetProgramiv(q, 0x8B82, &ok);
                if (!ok) { glDeleteProgram(q); q = 0; }
            }
            free(data);
        }
        fclose(f);
    }
    if (!q && src) {
        int saved = 0;
        LONG64 t0 = pf_now();
        q = shd_compile_save(stage == 0 ? 0x8B31 : 0x8B30, src, path, &ok, &saved);
        if (q && !ok) { glDeleteProgram(q); q = 0; }
        if (saved) { InterlockedIncrement64(&g_shw_compiled); InterlockedIncrement64(&g_pw_compiled); }
        pw_cold_mark(t0);
    }
    LeaveCriticalSection(&g_pw_stripe[th & 63]);
    while (glGetError()) {}
    return q;
}
static char *pw_translate(int stage, const uint8_t *code, int code_len, const uint8_t *cdata, uint32_t cdata_size, uint32_t *in_attr) {
    MxIn in;
    MxOut out;
    memset(&in, 0, sizeof in);
    in.stage = stage; in.code = code; in.code_len = code_len;
    if (cdata_size) { in.cdata = cdata; in.cdata_size = cdata_size; }
    in.binding_base = (unsigned)stage * 20; in.ssbo_base = 40 + (unsigned)stage * 16;
    in.fragdebug = getenv("WT_FRAGDEBUG") != NULL;
    if (!mx_translate(&in, &out)) return NULL;
    if (in_attr) *in_attr = out.in_attr;
    return out.glsl;
}
/* <cache>/progs.txt: one line per program (hash of the machine code of its stages, as pw_queue_prog computes it) whose
 * pair a worker has made ready and written to pairs.txt. Read at start into the table pw_queue_prog looks at. */
static void pw_prog_known(const ShJob *j) {
    char path[260];
    uint64_t h;
    if (j->stage != 3 || getenv("WT_NO_PAIR_LIST")) return;
    memcpy(&h, &j->key[2], 8);
    snprintf(path, sizeof path, "%s/progs.txt", g_shd_dir);
    EnterCriticalSection(&g_shw_lock);
    FILE *f = fopen(path, "a");
    if (f) { fprintf(f, "%016llx\n", (unsigned long long)h); fclose(f); }
    LeaveCriticalSection(&g_shw_lock);
}
static LONG64 g_pw_progs_known;
static void pw_progs_load(void) {                  /* render thread, start, only when pairs.txt was read */
    char path[260], line[64];
    snprintf(path, sizeof path, "%s/progs.txt", g_shd_dir);
    FILE *f = fopen(path, "r");
    if (!f) return;
    EnterCriticalSection(&g_shw_lock);
    while (fgets(line, sizeof line, f)) {
        unsigned long long h = 0;
        if (sscanf(line, "%llx", &h) != 1 || !h) continue;
        unsigned k = (unsigned)(h >> 20) & 16383;
        for (int probe = 0; probe < 64; probe++, k = (k + 1) & 16383) { if (g_pw_qseen[k] == h) break; if (!g_pw_qseen[k]) { g_pw_qseen[k] = h; g_pw_progs_known++; break; } }
    }
    LeaveCriticalSection(&g_shw_lock);
    fclose(f);
}
/* Worker: one pair job. stage 2 = named by the two text hashes (data: vh, fh, vl, fl); stage 3 = the machine code of a
 * program's vertex stage (code_len, cdata_size) and fragment stage (key[0], key[1]; 0 = none: depth-only). */
static void pw_job(ShJob *j, GLuint pipe, GLuint empty_fs) {
    uint64_t vh = 0, fh = 0;
    uint32_t vl = 0, fl = 0, mask = 0;             /* mask: the vertex arrays that are enabled for the warm draw */
    char *vt = NULL, *ft = NULL;
    if (j->stage == 2) { memcpy(&vh, j->data, 8); memcpy(&fh, j->data + 8, 8); memcpy(&vl, j->data + 16, 4); memcpy(&fl, j->data + 20, 4); memcpy(&mask, j->data + 24, 4); }
    else {
        const uint8_t *vc = j->data, *vd = vc + j->code_len, *fc = vd + j->cdata_size, *fd = fc + j->key[0];
        vt = pw_translate(0, vc, j->code_len, vd, j->cdata_size, &mask);      /* a program handed over: every input the vertex stage reads comes from an array */
        mask &= 0xffff;
        if (j->key[0]) ft = pw_translate(1, fc, (int)j->key[0], fd, j->key[1], NULL);
        if (!vt || (j->key[0] && !ft)) { free(vt); free(ft); InterlockedIncrement64(&g_pw_missing); return; }
        vl = (uint32_t)strlen(vt); vh = sh_hash(0x9E3779B97F4A7C15ULL ^ 0, vt, vl);
        if (ft) { fl = (uint32_t)strlen(ft); fh = sh_hash(0x9E3779B97F4A7C15ULL ^ 1, ft, fl); }
    }
    if (pw_seen(vh, vl, fh, fl, mask)) { free(vt); free(ft); InterlockedIncrement64(&g_pw_dup); pw_prog_known(j); return; }
    if (mask & 0x10000) {                          /* a compute program: one work group with no buffer and no image bound (reads give 0, writes go nowhere) */
        GLuint cs = pw_load(5, vh, vl, NULL);
        if (cs) {
            static LONG64 freq;
            if (!freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart; }
            glUseProgramStages(pipe, 0x20 /* COMPUTE_SHADER_BIT */, cs);
            LONG64 t0 = pf_now();
            glDispatchCompute(1, 1, 1);
            glFinish();
            LONG64 dt = pf_now() - t0;
            InterlockedExchangeAdd64(&g_pw_ticks, dt); InterlockedIncrement64(&g_pw_warmed);
            if (dt * 125 > freq) { InterlockedIncrement64(&g_pw_cold_n); InterlockedExchange(&g_pw_cold, 1); }
            if (g_fdlog) printf("fd-warm: %016llx %x %016llx %x mask %x kind %d %.1f ms frame %lld%c", (unsigned long long)vh, vl, 0ull, 0u, mask, j->stage, (double)dt * 1000.0 / (double)freq, (long long)g_st.frames, 10);
            glUseProgramStages(pipe, 0x20, 0);
            glDeleteProgram(cs);
        } else InterlockedIncrement64(&g_pw_missing);
        while (glGetError()) {}
        return;
    }
    GLuint vs = pw_load(0, vh, vl, vt), fs = fl ? pw_load(1, fh, fl, ft) : empty_fs;
    free(vt); free(ft);
    if (vs && fs) {
        glUseProgramStages(pipe, 1, vs);
        glUseProgramStages(pipe, 2, fs);
        for (GLuint k = 0; k < 16; k++) { if (mask >> k & 1) glEnableVertexAttribArray(k); else glDisableVertexAttribArray(k); }
        LONG64 t0 = pf_now();
        glDrawArrays(GL_POINTS, 0, 1);
        glFinish();
        LONG64 dt = pf_now() - t0;
        static LONG64 freq;
        if (!freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart; }
        InterlockedExchangeAdd64(&g_pw_ticks, dt); InterlockedIncrement64(&g_pw_warmed);
        if (dt * 125 > freq) { InterlockedIncrement64(&g_pw_cold_n); InterlockedExchange(&g_pw_cold, 1); }
        if (g_fdlog) printf("fd-warm: %016llx %x %016llx %x mask %x kind %d %.1f ms frame %lld%c", (unsigned long long)vh, vl, (unsigned long long)fh, fl, mask, j->stage, (double)dt * 1000.0 / (double)freq, (long long)g_st.frames, 10);
        glUseProgramStages(pipe, 1, 0);
        glUseProgramStages(pipe, 2, 0);
        if (j->stage == 3 && !getenv("WT_NO_PAIR_LIST")) {          /* into <cache>/pairs.txt (same line format as prec_note) */
            char path[260];
            snprintf(path, sizeof path, "%s/pairs.txt", g_shd_dir);
            EnterCriticalSection(&g_shw_lock);
            FILE *f = fopen(path, "a");
            if (f) { fprintf(f, "%016llx %x %016llx %x %x\n", (unsigned long long)vh, (unsigned)vl, (unsigned long long)fh, (unsigned)fl, (unsigned)mask); fclose(f); }
            LeaveCriticalSection(&g_shw_lock);
            pw_prog_known(j);
        }
    } else InterlockedIncrement64(&g_pw_missing);
    if (vs) glDeleteProgram(vs);
    if (fs && fs != empty_fs) glDeleteProgram(fs);
    while (glGetError()) {}
}
static void pw_enqueue(ShJob *j) {
    j->next = NULL;
    EnterCriticalSection(&g_shw_lock);
    if (g_shw_tail) g_shw_tail->next = j; else g_shw_head = j;
    g_shw_tail = j;
    LeaveCriticalSection(&g_shw_lock);
    InterlockedIncrement64(&g_shw_queued);
    ReleaseSemaphore(g_shw_sem, 1, NULL);
}
/* Start-up (prec_load): a pair that a draw used in an earlier run. */
static void pw_queue_named(uint64_t vh, uint32_t vl, uint64_t fh, uint32_t fl, uint32_t mask) {
    if (!pw_mode() || g_shd_mode <= 0 || !g_shw_n) return;
    ShJob *j = calloc(1, sizeof *j + 28);
    j->stage = 2;
    memcpy(j->data, &vh, 8); memcpy(j->data + 8, &fh, 8); memcpy(j->data + 16, &vl, 4); memcpy(j->data + 20, &fl, 4); memcpy(j->data + 24, &mask, 4);
    g_pw_named++;
    pw_enqueue(j);
}
static volatile LONG64 g_pw_gate_t0;
/* boot.c: milliseconds presents were held for shader preparation so far (not counted by the run-time limit). */
unsigned nvn_gl_held_ms(void) {
    LARGE_INTEGER f;
    LONG64 t0 = g_pw_gate_t0, ticks = g_pw_gate_ticks + (t0 ? pf_now() - t0 : 0);
    QueryPerformanceFrequency(&f);
    return (unsigned)(ticks * 1000 / f.QuadPart);
}
/* Render thread, before a present: hold it while cold shader work is pending (see above). */
static void pw_gate(void) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("WT_PAIR_GATE"); off = (e && !strcmp(e, "0")) || !pw_mode(); }
    if (off || !g_pw_cold) return;
    if (g_shw_queued == g_shw_done || g_shw_ctx_failed) { InterlockedExchange(&g_pw_cold, 0); return; }
    LONG64 t0 = pf_now(), last = t0, freq, start_done = g_shw_done;
    char title[200] = "", text[300];
    g_pw_gate_t0 = t0;
    { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart; }
    HS_IN("shader preparation (present held while the workers prepare programs)", 0);
    while (g_shw_queued != g_shw_done) {
        Sleep(2);
        if (pf_now() - last > freq) {            /* once per second while it lasts: the log and the window title */
            if (!title[0] && !GetWindowTextA(g_hwnd, title, sizeof title)) strcpy(title, " ");
            last = pf_now();
            snprintf(text, sizeof text, "%s - preparing shaders: %lld to go", title, (long long)(g_shw_queued - g_shw_done));
            SetWindowTextA(g_hwnd, text);
            printf("nvn_gl: preparing shaders, present held for %.0f s so far: %lld jobs to go (%lld pairs made ready, %lld of them not in the driver's cache)%c", (double)(last - t0) / (double)freq,
                   (long long)(g_shw_queued - g_shw_done), (long long)g_pw_warmed, (long long)g_pw_cold_n, 10);
            fflush(stdout);
        }
    }
    HS_OUT();
    if (title[0]) SetWindowTextA(g_hwnd, title);
    InterlockedExchange(&g_pw_cold, 0);
    g_pw_gate_ticks += pf_now() - t0; g_pw_gates++;
    g_pw_gate_t0 = 0;
    printf("nvn_gl: shader preparation held the present of frame %lld for %.2f s (%lld jobs)%c", (long long)g_st.frames + 1, (double)(pf_now() - t0) / (double)freq, (long long)(g_shw_done - start_done), 10);
}
static DWORD WINAPI shd_worker(LPVOID arg) {
    PIXELFORMATDESCRIPTOR pfd;
    (void)arg;
    HWND w = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 8, 8, NULL, NULL, NULL, NULL);
    HDC dc = w ? GetDC(w) : NULL;
    memset(&pfd, 0, sizeof pfd);
    pfd.nSize = sizeof pfd; pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits = 32;
    if (!dc || !SetPixelFormat(dc, ChoosePixelFormat(dc, &pfd), &pfd)) return 0;
    HGLRC rc = wglCreateContext(dc);
    if (!rc || !wglMakeCurrent(dc, rc)) { InterlockedIncrement(&g_shw_ctx_failed); return 0; }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    GLuint pw_pipe = 0, pw_empty = 0;                  /* P3 round 4: the pair jobs draw one discarded point through this pipeline */
    if (!getenv("WT_GL_DRIVER_THREAD")) { glEnable(GL_DEBUG_OUTPUT_); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS_); }
    {   static const char *const src[1] = {"#version 450\nvoid main() {}\n"};
        static const float zero[64];
        GLuint vb = 0;
        glGenProgramPipelines(1, &pw_pipe);
        glBindProgramPipeline(pw_pipe);
        glEnable(GL_RASTERIZER_DISCARD_);
        pw_empty = glCreateShaderProgramv(0x8B30, 1, src);
        glGenBuffers(1, &vb);                          /* every vertex array reads this small buffer of zeros */
        glBindBuffer(GL_ARRAY_BUFFER_, vb);
        glBufferData(GL_ARRAY_BUFFER_, (ptrdiff_t)sizeof zero, zero, GL_STREAM_DRAW_);
        glBindVertexBuffer(0, vb, 0, 16);
        for (GLuint k = 0; k < 16; k++) { glVertexAttribFormat(k, 4, 0x1406 /* FLOAT */, 0, 0); glVertexAttribBinding(k, 0); }
    }
    for (;;) {
        WaitForSingleObject(g_shw_sem, INFINITE);
        EnterCriticalSection(&g_shw_lock);
        ShJob *j = g_shw_head;
        if (j) { g_shw_head = j->next; if (!g_shw_head) g_shw_tail = NULL; }
        LeaveCriticalSection(&g_shw_lock);
        if (!j) continue;
        if (j->stage >= 2) { pw_job(j, pw_pipe, pw_empty); InterlockedIncrement64(&g_shw_done); free(j); continue; }
        MxIn in;
        MxOut out;
        memset(&in, 0, sizeof in);
        in.stage = j->stage; in.code = j->data; in.code_len = j->code_len;
        if (j->cdata_size) { in.cdata = j->data + j->code_len; in.cdata_size = j->cdata_size; }
        in.binding_base = (unsigned)j->stage * 20; in.ssbo_base = 40 + (unsigned)j->stage * 16;
        in.int_attrs = j->key[0]; in.sint_attrs = j->key[1]; in.int_tex = j->key[2]; in.sint_tex = j->key[3];
        in.fragdebug = getenv("WT_FRAGDEBUG") != NULL;
        if (mx_translate(&in, &out)) {
            char path[320];
            size_t len = strlen(out.glsl);
            shd_path(path, sizeof path, sh_hash(0x9E3779B97F4A7C15ULL ^ (uint64_t)j->stage, out.glsl, len), len);
            if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) InterlockedIncrement64(&g_shw_present);
            else {
                GLint ok = 0;
                int saved = 0;
                GLuint q = shd_compile_save(j->stage == 0 ? 0x8B31 : 0x8B30, out.glsl, path, &ok, &saved);
                if (q) glDeleteProgram(q);
                InterlockedExchange(&g_pw_cold, 1);            /* a compile: presents wait for the workers (pw_gate) */
                if (saved) InterlockedIncrement64(&g_shw_compiled); else InterlockedIncrement64(&g_shw_failed);
                while (glGetError()) {}
            }
            free(out.glsl);
        } else InterlockedIncrement64(&g_shw_failed);
        InterlockedIncrement64(&g_shw_done);
        free(j);
    }
}
static void shd_workers_start(void) {
    const char *e = getenv("WT_SHADER_WORKERS");
    g_shw_n = e ? atoi(e) : 3;
    if (g_shw_n < 0) g_shw_n = 0;
    if (g_shw_n > 8) g_shw_n = 8;
    InitializeCriticalSection(&g_shw_lock);
    for (int i = 0; i < 64; i++) InitializeCriticalSection(&g_pw_stripe[i]);
    if (!getenv("WT_NO_SHADER_VARIANTS")) shv_load();
    g_shw_sem = CreateSemaphoreA(NULL, 0, 0x7fffffff, NULL);
    for (int i = 0; i < g_shw_n; i++) CloseHandle(CreateThread(NULL, 0, shd_worker, NULL, 0, NULL));
}
/* Guest thread, nvnProgramSetShaders: a vertex or fragment stage given as machine code. */
static void shd_prewarm(int stage, const uint8_t *code, int code_len, const uint8_t *cdata, uint32_t cdata_size) {
    if (g_shd_mode <= 0 || !g_shw_n || stage > 1 || code_len <= 0) return;
    uint64_t h = sh_hash(0xcbf29ce484222325ULL ^ (uint64_t)stage, code, (size_t)code_len);
    if (cdata) h = sh_hash(h ^ cdata_size, cdata, cdata_size);
    if (!h) h = 1;
    ShJob *j = malloc(sizeof *j + (size_t)code_len + cdata_size);
    j->next = NULL; j->stage = stage; j->code_len = code_len; j->cdata_size = cdata ? cdata_size : 0;
    memset(j->key, 0, sizeof j->key);
    memcpy(j->data, code, (size_t)code_len);
    if (cdata) memcpy(j->data + code_len, cdata, cdata_size);
    EnterCriticalSection(&g_shw_lock);
    unsigned k = (unsigned)(h >> 20) & 16383;
    int seen = 0, extra = 0;
    for (int probe = 0; probe < 64; probe++, k = (k + 1) & 16383) { if (g_shw_seen[k] == h) { seen = 1; break; } if (!g_shw_seen[k]) { g_shw_seen[k] = h; break; } }
    if (!seen) {
        if (g_shw_tail) g_shw_tail->next = j; else g_shw_head = j;
        g_shw_tail = j;
        for (ShVar *e = g_shv[h & 4095]; e; e = e->next) {         /* the variants recorded in earlier runs (variants.txt) */
            if (e->h != h || e->stage != stage) continue;
            ShJob *v = malloc(sizeof *v + (size_t)code_len + cdata_size);
            memcpy(v, j, sizeof *v + (size_t)code_len + (cdata ? cdata_size : 0));
            v->next = NULL; memcpy(v->key, e->key, 16);
            g_shw_tail->next = v; g_shw_tail = v;
            extra++;
        }
    }
    LeaveCriticalSection(&g_shw_lock);
    if (seen) { free(j); return; }
    InterlockedExchangeAdd64(&g_shw_queued, 1 + extra);
    g_shv_queued += extra;
    ReleaseSemaphore(g_shw_sem, 1 + extra, NULL);
    /* P3 round 2: nvnProgramSetShaders holds its caller while every worker is busy compiling (not during start-up, where
     * the game hands over 6,800 stages at once and nothing of them is drawn yet). A stage or fighter loaded later brings
     * stages that were never compiled on this PC; without this the game finished loading while the workers were still
     * compiling, and the first draws compiled the same stages again on the render thread, in the middle of the battle
     * (7 vertex stages, 5.3 s, tests/logs/p3b_r2a.log). On the console the program is ready when this call returns; here
     * the loading takes as long as the compiler needs, once per stage per PC. WT_SHADER_NOWAIT=1 = never hold. */
    {
        static int nowait = -1;
        if (nowait < 0) nowait = getenv("WT_SHADER_NOWAIT") != NULL;
        if (!nowait && g_st.frames >= 300 && GetCurrentThreadId() != g_render_tid && g_shw_queued - g_shw_done >= g_shw_n) {
            LONG64 t0 = pf_now(), freq = 0;
            { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart; }
            while (g_shw_queued - g_shw_done >= g_shw_n && pf_now() - t0 < 30 * freq) Sleep(1);
            InterlockedExchangeAdd64(&g_shw_held_ticks, pf_now() - t0); InterlockedIncrement64(&g_shw_held);
        }
    }
}
