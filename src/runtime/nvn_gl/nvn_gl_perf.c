/*
 * CerezaPC NVN OpenGL Backend — Performance Metrics & GL Debug Callback
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---------------------------------------------------------------- statistics and diagnostics */
static struct {
    LONG64 frames, submits, lists, draws, draws_skipped, clears, stale, tex_created, tex_uploads, tex_bytes, views, handles,
           prog_ok, prog_fail, binary_used, glsl_ok, glsl_fail, glsl_draws, fbo_made, fbo_bad, gl_errors, copies, unknown_fmt, arena_bytes,
           dispatches, dispatch_run, dispatch_skipped, compute_bytes, draws_from_compute;
} g_st;
static LONG64 g_frame_draws, g_frame_skipped, g_frame_clears;
static int g_debug, g_logn;
static const char *g_cur_op = "";
static volatile LONG g_setshaders_calls, g_with_text, g_without_text;
static LONG g_bufhist[6][32], g_storhist[32];

/* ---- timing scopes (plan\phases\P3_performance.md). Always on: two QueryPerformanceCounter calls per scope.
 * Printed with the frame-rate line every 300 frames as milliseconds per frame. Scopes nest (PREP contains ARENA and
 * TEXSYNC; SUBMIT contains everything the render thread does for a batch); WAIT_* are measured on the calling guest
 * thread (how long it was blocked in gl_run), PACE is the sleep of display_pace. */
enum { PF_SUBMIT, PF_PREP, PF_DRAWCALL, PF_ARENA, PF_TEXHASH, PF_TEXUP, PF_HANDLE, PF_DISPATCH, PF_CFLUSH, PF_COPY, PF_PRESENT, PF_SWAP,
       PF_OTHERJOB, PF_WAIT_SUBMIT, PF_WAIT_PRESENT, PF_WAIT_OTHER, PF_PACE, PF_XLATE, PF_GLCOMPILE, PF_N };
static const char *const k_pf_name[PF_N] = {"submit", "prep", "drawcall", "arena", "texhash", "texupload", "handle", "dispatch", "cflush", "copy", "present", "swap",
                                            "otherjob", "wait-submit", "wait-present", "wait-other", "pace", "shader-translate", "shader-compile"};
static volatile LONG64 g_pf[PF_N], g_pfn[PF_N];
static LONG64 g_pf_arena_bytes, g_pf_cflush_bytes, g_pf_hash_bytes;
/* WT_GLSTATS=1: one more line every 300 frames with per-frame counts (render-thread waits of guest threads, compute
 * read-backs, objects created, shader work, and how many per-draw GL settings repeat the value of the previous draw). */
static LONG64 g_gs_draws, g_gs_prog_same, g_gs_attr_set, g_gs_attr_same, g_gs_vbuf_bind, g_gs_buf_bind;
static GLuint g_gs_last_prog[2];
static uint32_t g_gs_last_attr[16];
static inline LONG64 pf_now(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
static inline void pf_add(int k, LONG64 t0) { InterlockedExchangeAdd64(&g_pf[k], pf_now() - t0); InterlockedIncrement64(&g_pfn[k]); }
void nvn_pf_pace(LONG64 ticks) { InterlockedExchangeAdd64(&g_pf[PF_PACE], ticks); InterlockedIncrement64(&g_pfn[PF_PACE]); }     /* display.c */

static void logf_limited(int *counter, int limit, const char *fmt, ...) {
    if (*counter >= limit) return;
    (*counter)++;
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    fflush(stdout);
}

/* P3 round 4, WT_FDLOG=1 (diagnostics): every message of the driver is kept with its time (ring of 64) and counted
 * per id; hitch_draw prints the ones that arrived during a slow draw call, nvn_gl_report the table. */
static int g_fdlog;
static unsigned g_fd_prim, g_fd_poly, g_fd_dclamp, g_fd_rdisc, g_fd_count;
static struct { LONG64 t; GLuint id; GLenum type, sev; char text[232]; } g_fd_ring[64];
static unsigned g_fd_ring_n;
static struct { GLuint id; GLenum type, sev; LONG64 n; char text[200]; } g_fd_ids[64];
static void fd_note(GLenum type, GLuint id, GLenum severity, const char *message) {
    unsigned k = g_fd_ring_n++ & 63;
    g_fd_ring[k].t = pf_now(); g_fd_ring[k].id = id; g_fd_ring[k].type = type; g_fd_ring[k].sev = severity;
    snprintf(g_fd_ring[k].text, sizeof g_fd_ring[k].text, "%s", message ? message : "");
    for (int i = 0; i < 64; i++) {
        if (g_fd_ids[i].n && g_fd_ids[i].id != id) continue;
        if (!g_fd_ids[i].n) { g_fd_ids[i].id = id; g_fd_ids[i].type = type; g_fd_ids[i].sev = severity; snprintf(g_fd_ids[i].text, sizeof g_fd_ids[i].text, "%s", message ? message : ""); }
        g_fd_ids[i].n++;
        break;
    }
}
static void APIENTRY debug_cb(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length, const char *message, const void *user) {
    static int n;
    (void)source; (void)length; (void)user;
    if (g_fdlog) fd_note(type, id, severity, message);
    if (severity == 0x826B) return;                       /* notifications */
    if (type != 0x824C && !g_debug) return;               /* errors always; the rest only with WT_GLDEBUG */
    logf_limited(&n, g_debug ? 3000 : 60, "GL debug (type %x id %u) during %s / %s: %s\n", type, id, g_cur_op, (const char *)g_hitch_rt, message);
}

