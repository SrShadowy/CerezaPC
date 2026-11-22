/*
 * CerezaPC NVN OpenGL Backend — Queries, Counters & Blit Helpers
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---- counters (nvnCommandBufferResetCounter / ReportCounter): OpenGL queries that run from one report to the next */
static GLenum counter_target(int type) {
    static const GLenum m[16] = {0, 0x8914 /* SAMPLES_PASSED */, 0x82EE /* VERTICES_SUBMITTED */, 0x82EF /* PRIMITIVES_SUBMITTED */, 0x82F0 /* VERTEX_SHADER_INVOCATIONS */,
                                 0x82F1 /* TESS_CONTROL_SHADER_PATCHES */, 0x82F2 /* TESS_EVALUATION_SHADER_INVOCATIONS */, 0x887F /* GEOMETRY_SHADER_INVOCATIONS */,
                                 0x82F4 /* FRAGMENT_SHADER_INVOCATIONS */, 0, 0x82F3 /* GEOMETRY_SHADER_PRIMITIVES_EMITTED */, 0x82F6 /* CLIPPING_INPUT_PRIMITIVES */,
                                 0x82F7 /* CLIPPING_OUTPUT_PRIMITIVES */, 0x8C87 /* PRIMITIVES_GENERATED */, 0x8C88 /* TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN */, 0};
    return type >= 0 && type < 16 ? m[type] : 0;
}
static void counter_stop(int type) {
    uint64_t r = 0;
    if (type < 0 || type >= 17 || !g_counter[type].active) return;
    glEndQuery(counter_target(type));
    if (gl_has(glGetQueryObjectui64v, "glGetQueryObjectui64v")) glGetQueryObjectui64v(g_counter[type].q, 0x8866 /* QUERY_RESULT */, &r);
    g_counter[type].acc += r; g_counter[type].active = 0;
}
static void counter_start(int type) {
    if (!counter_target(type)) return;
    if (!g_counter[type].q) glGenQueries(1, &g_counter[type].q);
    glBeginQuery(counter_target(type), g_counter[type].q);
    g_counter[type].active = 1;
}
/* What a multisample state asks for beyond the two enables; some of it is state of the bound framebuffer. */
static void apply_multisample(void) {
    const uint8_t *b = S.ms;
    static int warned;
    unsigned fl = b[3];
    if (b[5]) { if (gl_has(glRasterSamplesEXT, "glRasterSamplesEXT")) { glEnable(0x9327 /* RASTER_MULTISAMPLE_EXT */); glRasterSamplesEXT(b[5], GL_TRUE); } } else if (S.ms_ext & 1) glDisable(0x9327);
    if (((fl >> 3) & 3) || (S.ms_ext & 2)) { static const GLenum m[4] = {GL_NONE, GL_RGB, GL_ALPHA, GL_RGBA}; if (gl_has(glCoverageModulationNV, "glCoverageModulationNV")) glCoverageModulationNV(m[(fl >> 3) & 3]); }
    if (fl & 1) { if (gl_has(glFragmentCoverageColorNV, "glFragmentCoverageColorNV")) { glEnable(0x92DD /* FRAGMENT_COVERAGE_TO_COLOR_NV */); glFragmentCoverageColorNV(fl >> 5); } } else if (S.ms_ext & 4) glDisable(0x92DD);
    if ((fl & 2) && S.have_fbo) {
        GLfloat loc[32];
        for (int i = 0; i < 16; i++) { loc[2 * i] = (float)(b[8 + i] & 15) / 16.0f; loc[2 * i + 1] = (float)(b[8 + i] >> 4) / 16.0f; }
        if (gl_has(glFramebufferSampleLocationsfvNV, "glFramebufferSampleLocationsfvNV") && gl_has(glFramebufferParameteri, "glFramebufferParameteri")) {
            glFramebufferParameteri(GL_FRAMEBUFFER_, 0x9342 /* FRAMEBUFFER_PROGRAMMABLE_SAMPLE_LOCATIONS_NV */, 1);
            glFramebufferParameteri(GL_FRAMEBUFFER_, 0x9343 /* FRAMEBUFFER_SAMPLE_LOCATION_PIXEL_GRID_NV */, (fl >> 2) & 1);
            glFramebufferSampleLocationsfvNV(GL_FRAMEBUFFER_, 0, b[4] ? b[4] : 1, loc);
        }
    } else if ((S.ms_ext & 8) && S.have_fbo && glFramebufferParameteri) glFramebufferParameteri(GL_FRAMEBUFFER_, 0x9342, 0);
    S.ms_ext = (b[5] ? 1u : 0) | (((fl >> 3) & 3) ? 2u : 0) | ((fl & 1) ? 4u : 0) | ((fl & 2) ? 8u : 0);
    (void)warned;
}

static void copy_region(const uint8_t *p, int *r) { memcpy(r, p, 24); }
static GLuint temp_fbo(GLenum target, GLuint slot_fbo, Tex *t, const View *v) {
    Fmt f;
    int kind = fmt_get(t->b.format, &f) ? f.kind : 0;
    glBindFramebuffer(target, slot_fbo);
    glFramebufferTexture(target, GL_COLOR_ATTACHMENT0_, 0, 0);
    glFramebufferTexture(target, GL_DEPTH_STENCIL_ATTACHMENT_, 0, 0);
    glFramebufferTexture(target, kind == 3 ? GL_DEPTH_STENCIL_ATTACHMENT_ : kind == 1 ? GL_DEPTH_ATTACHMENT_ : kind == 2 ? GL_STENCIL_ATTACHMENT_ : GL_COLOR_ATTACHMENT0_, tex_view_obj(t, v)->gl, 0);
    return (GLuint)(kind == 3 ? GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT : kind == 1 ? GL_DEPTH_BUFFER_BIT : kind == 2 ? GL_STENCIL_BUFFER_BIT : GL_COLOR_BUFFER_BIT);
}
static GLuint g_fbo_tmp[2];
static void blit_tex(Tex *src, const View *sv, const int *sr, Tex *dst, const View *dv, const int *dr, int linear) {
    tex_sync(src); tex_sync(dst);
    dst->gpu_written = 1;
    GLuint mask = temp_fbo(GL_READ_FRAMEBUFFER_, g_fbo_tmp[0], src, sv);
    temp_fbo(GL_DRAW_FRAMEBUFFER_, g_fbo_tmp[1], dst, dv);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_FRAMEBUFFER_SRGB_);
    glBlitFramebuffer(sr[0], sr[1], sr[0] + sr[3], sr[1] + sr[4], dr[0], dr[1], dr[0] + dr[3], dr[1] + dr[4], mask, linear && mask == GL_COLOR_BUFFER_BIT ? GL_LINEAR : GL_NEAREST);
    glEnable(GL_FRAMEBUFFER_SRGB_);
    glEnable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER_, S.have_fbo ? S.fbo : 0);
    g_st.copies++;
}

static void replay(uint64_t handle, int depth);
static void save_bmp(const char *path, Tex *t);
/* Round 17, TEST ONLY (nvn_dt.h): WT_DRAWTAG=1 with WT_SHOT_FIGHT: the submissions the game queues between the pad poll
 * that reached a wanted fight frame and the present that is saved are "tagged": g_draw_tag = that fight frame while the
 * render thread replays them (set by a job queued before the submission, cleared by the back end at the present). */
#include "nvn_dt.h"
static int g_draw_tag, g_dt_idx;                 /* render thread */
volatile LONG g_drawtag_next;                    /* game thread: the fight frame the next submission belongs to, 0 = not tagged */
static void *dt_host(uint64_t a) { return P(a); }
static int drawtag_env(void) { static int on = -1; if (on < 0) on = getenv("WT_DRAWTAG") != NULL; return on; }
static void job_drawtag(void *arg) { int n = *(int *)arg; if (g_draw_tag != n) { g_draw_tag = n; g_dt_idx = 0; printf("DT begin: the commands of fight frame %d (%s)\n", n, g_vk ? "Vulkan" : "OpenGL"); } }
int nvn_front_draw_tag(void) { return g_draw_tag; }
int nvn_front_draw_tag_next(void) { return g_dt_idx++; }
void nvn_front_draw_tag_clear(void) { if (g_draw_tag) { printf("DT end: fight frame %d, %d draw commands\n", g_draw_tag, g_dt_idx); g_draw_tag = 0; } }
/* Debug aid WT_DRAWSHOT=<frame>: the colour target after every draw of that frame, as draw_<n>.bmp. */
static void draw_shot(void) {
    static int want = -2;
    Tex fake;
    char path[64];
    if (want == -2) want = getenv("WT_DRAWSHOT") ? atoi(getenv("WT_DRAWSHOT")) : -1;
    if ((g_st.frames != want && !(g_draw_tag && getenv("WT_DRAWSHOT_BOX"))) || !S.fbo_w) return;      /* round 17: with WT_DRAWTAG the box aid follows the tagged fight frame */
    {   /* WT_DRAWSHOT_BOX=x,y,w,h (in 1920x1080 picture coordinates): no files; one line per draw that CHANGED the mean
         * colour of that box of its colour target (finds the draws that paint a given place of the screen) */
        static int box[4] = {-1, 0, 0, 0};
        static unsigned last_fbo; static double last[4];
        if (box[0] == -1) { const char *e = getenv("WT_DRAWSHOT_BOX"); box[0] = -2; if (e && sscanf(e, "%d,%d,%d,%d", &box[0], &box[1], &box[2], &box[3]) != 4) box[0] = -2; }
        if (box[0] >= 0) {
            int x = box[0] * S.fbo_w / 1920, y = box[1] * S.fbo_h / 1080, w = box[2] * S.fbo_w / 1920, h = box[3] * S.fbo_h / 1080;
            if (w < 1 || h < 1 || x + w > S.fbo_w || y + h > S.fbo_h) return;
            uint8_t *px = malloc((size_t)w * h * 4);
            double m[4] = {0, 0, 0, 0};
            glBindFramebuffer(GL_READ_FRAMEBUFFER_, S.fbo);
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(x, y, w, h, 0x1908 /* GL_RGBA */, GL_UNSIGNED_BYTE, px);
            for (int i = 0; i < w * h; i++) for (int k = 0; k < 4; k++) m[k] += px[i * 4 + k];
            for (int k = 0; k < 4; k++) m[k] /= (double)(w * h);
            free(px);
            if (last_fbo != S.fbo || m[0] != last[0] || m[1] != last[1] || m[2] != last[2] || m[3] != last[3])
                printf("  BOX: draw %d (DT %d) fbo %u (%dx%d): mean RGBA of the box %.2f %.2f %.2f %.2f%s\n", g_frame_draw_index - 1, g_dt_idx - 1, S.fbo, S.fbo_w, S.fbo_h, m[0], m[1], m[2], m[3], last_fbo != S.fbo ? "  (first draw seen on this target)" : "  CHANGED");
            last_fbo = S.fbo; memcpy(last, m, sizeof last);
            return;
        }
    }
    memset(&fake, 0, sizeof fake);
    fake.b.width = S.fbo_w; fake.b.height = S.fbo_h;
    snprintf(path, sizeof path, "draw_%02d_fbo%u.bmp", g_frame_draw_index - 1, S.fbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER_, S.fbo);
    save_bmp(path, &fake);
}
/* P3 round 2, EXPERIMENT, off by default (WT_FIRSTDRAW_WARM=1 turns it on): the first draw with a pair of GLSL
 * programs is preceded by one point drawn with the rasterizer off. Result: it does NOT remove the cost, it only moves it.
 * The driver spends 50-90 ms inside the first draw call of 48-93 of the 420-520 program pairs of a run (3.4-6.2 s per
 * run); with the point, that time is spent in the point instead (tests/logs/p3b_r2c.log: 48 points over 4 ms, 3,979 ms).
 * One run (p3b_warm.log) had only 5 slow pairs, with or without the point: the cost belongs to pairs the DRIVER has
 * never linked on this PC (its own disk cache), not to the first draw of a run. Kept as a measuring aid: the end
 * report counts the slow first draws. What the point does: the vertex stage runs once on vertex 0 of the bound
 * buffers; nothing reaches the framebuffer. It is not done while a counter other than "samples passed" is running or
 * when the vertex stage writes storage buffers. */
static LONG64 g_fdw_n, g_fdw_slow, g_fdw_skipped, g_fdw_ticks;
static void first_draw_warm(void) {
    static uint64_t seen[1 << 16];
    static int off = -1;
    if (off < 0) off = getenv("WT_FIRSTDRAW_WARM") == NULL;
    if (off || !g_gs_last_prog[0]) return;
    uint64_t pair = ((uint64_t)g_gs_last_prog[0] << 32) | g_gs_last_prog[1] | 1ull << 63;
    unsigned h = (unsigned)((pair * 0x9E3779B97F4A7C15ULL) >> 48);
    for (int probe = 0; probe < 64; probe++, h = (h + 1) & 0xffff) { if (seen[h] == pair) return; if (!seen[h]) { seen[h] = pair; break; } }
    if (!S.prog[0] || S.prog[0]->st[0].glsl != g_gs_last_prog[0] || S.prog[0]->st[0].glsl_ssbo_w) { g_fdw_skipped++; return; }      /* not the GLSL path, or a vertex stage with side effects */
    for (int t = 0; t < 17; t++) if (t != 1 && g_counter[t].active) { g_fdw_skipped++; return; }
    LONG64 t0 = pf_now(), freq;
    { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart; }
    HS_IN("first draw of a program pair: discarded point (driver)", 0);
    glEnable(GL_RASTERIZER_DISCARD_);
    glDrawArrays(GL_POINTS, 0, 1);
    glDisable(GL_RASTERIZER_DISCARD_);
    HS_OUT();
    LONG64 dt = pf_now() - t0;
    g_fdw_n++; g_fdw_ticks += dt; g_fdw_slow += dt * 250 >= freq;
}
/* WT_HITCH: a draw call that took more than 4 ms, and whether it was the first draw with this pair of programs. */
static void hitch_draw(LONG64 t0) {
    static uint64_t seen[1 << 16];
    static LONG64 freq, n_first, n_first_slow, n_old_slow;
    static double ms_first, ms_old;
    if (!freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart; }
    double ms = (double)(pf_now() - t0) * 1000.0 / (double)freq;
    uint64_t pair = ((uint64_t)g_gs_last_prog[0] << 32) | g_gs_last_prog[1] | 1ull << 63;
    unsigned h = (unsigned)((pair * 0x9E3779B97F4A7C15ULL) >> 48);
    int first = 1;
    for (int probe = 0; probe < 64; probe++, h = (h + 1) & 0xffff) { if (seen[h] == pair) { first = 0; break; } if (!seen[h]) { seen[h] = pair; break; } }
    n_first += first;
    if (ms < 4.0) return;
    if (first) { n_first_slow++; ms_first += ms; } else { n_old_slow++; ms_old += ms; }
    if (g_fdlog) {
        int any = 0;
        uint32_t mask = 0;
        ShSrc *a = g_gs_last_prog[0] < 65536 ? g_prog_src[g_gs_last_prog[0]] : NULL, *b = g_gs_last_prog[1] < 65536 ? g_prog_src[g_gs_last_prog[1]] : NULL;
        for (int i = 0; i < 16; i++) mask |= (uint32_t)(S.attr_enabled[i] != 0) << i;
        printf("fd-slow: %016llx %x %016llx %x mask %x (enabled %x) %.1f ms frame %lld %s%c", (unsigned long long)(a ? a->h : 0), a ? (unsigned)a->len : 0, (unsigned long long)(b ? b->h : 0), b ? (unsigned)b->len : 0,
               S.prog[0] ? mask & S.prog[0]->st[0].glsl_dep : 0, mask, ms, (long long)g_st.frames + 1, first ? "first" : "later", 10);
        {   int nc = 0; for (int i = 0; i < 8; i++) nc += S.color[i] != NULL;
            printf("fd-state: prim %u count %u poly %x depth clamp %u discard %u sample shading %d alpha %d func %d ms %02x %02x %02x %02x %02x %02x colour targets %d (format %x) %dx%d ds %llx dep %x key ints %x texint %x %x nattr %d%c",
                   g_fd_prim, g_fd_count, g_fd_poly, g_fd_dclamp, g_fd_rdisc, S.sample_shading, S.prog[1] ? S.prog[1]->st[1].glsl_alpha : -1, S.alpha_func, S.ms[0], S.ms[1], S.ms[2], S.ms[3], S.ms[4], S.ms[5], nc,
                   S.color0 ? S.color0->b.format : 0, S.fbo_w, S.fbo_h, (unsigned long long)S.ds, S.prog[0] ? S.prog[0]->st[0].glsl_dep : 0, S.prog[0] ? S.prog[0]->st[0].glsl_key[0] : 0, S.tex_int[0], S.tex_int[1], S.nattr, 10); }
        for (unsigned i = 0; i < 64; i++) if (g_fd_ring[i].t >= t0 && g_fd_ring[i].text[0]) { any++; printf("fdlog: frame %lld draw %.1f ms: id %u type %x severity %x: %s%c", (long long)g_st.frames + 1, ms, g_fd_ring[i].id, g_fd_ring[i].type, g_fd_ring[i].sev, g_fd_ring[i].text, 10); }
        if (!any) printf("fdlog: frame %lld draw %.1f ms: NO driver message during this draw call%c", (long long)g_st.frames + 1, ms, 10);
    }
    printf("hitch-draw: frame %lld %.1f ms, programs vs %u fs %u, %s | so far: %lld pairs, slow first draws %lld (%.0f ms), slow later draws %lld (%.0f ms)%c", (long long)g_st.frames + 1, ms, g_gs_last_prog[0],
           g_gs_last_prog[1], first ? "FIRST draw with this pair" : "pair drawn before", (long long)n_first, (long long)n_first_slow, ms_first, (long long)n_old_slow, ms_old, 10);
}
