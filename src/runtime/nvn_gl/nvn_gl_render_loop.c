/*
 * CerezaPC NVN OpenGL Backend — Render Loop & Thread Execution
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

static void job_present(void *arg);
static void job_fence(void *arg);
static void job_sync_wait(void *arg);
static void job_flush(void *arg);
static void job_finish(void *arg);
/* WT_JOBLOG=<frame>[,<frames>] (default 3 frames): every job of those frames, as it is posted (gl_post), posted and
 * waited for (gl_run: "wait", then "resumed" when the caller runs again), begun and ended by the render thread; kept in
 * memory and printed after the last of those frames ("joblog:" lines, time in ms since the first event, the thread, the
 * sync object of a fence / wait). WT_JOBLOG=slow,<ms>[,<count>] (finding 138): the same events kept in a ring, and the
 * last 25 ms of them printed when a game thread was blocked in a job longer than <ms> (the first <count> times, default 5). */
#define JL_MAX 8192
static struct { LONG64 t, frame; unsigned long tid; const char *ev, *name; const void *obj; void (*fn)(void *); } g_jl[JL_MAX];
static volatile LONG g_jl_n;
static volatile LONG g_jl_slow_left;
void nvn_vk_present_flush_job(void *arg);              /* nvn_vk_draw.c */
static const char *job_name(void (*fn)(void *), const void *arg) {
    if (fn == g_rb->submit || fn == g_rb->submit_async) return "SubmitCommands (replay)";
    if (fn == g_rb->present) return "PresentTexture";
    if (fn == g_rb->fence) return "FenceSync";
    if (fn == g_rb->sync_wait) return arg && ((const SyncJob *)arg)->o == g_window_sync ? "SyncWait (WINDOW texture)" : "SyncWait";
    if (fn == g_rb->server_wait) return "QueueWaitSync";
    if (fn == g_rb->flush) return "Flush";
    if (fn == g_rb->finish) return "Finish";
    if (fn == g_rb->read_texels) return "ReadTexels";
    if (fn == g_rb->write_texels) return "WriteTexels";
    if (fn == g_rb->housekeeping) return "housekeeping";
    if (fn == g_rb->sync_drop) return "Sync finalize";
    if (fn == job_nop) return "barrier";
    if (fn == nvn_vk_present_flush_job) return "kept present (posted at the tick)";
    return "other";
}
static void joblog(const char *ev, void (*fn)(void *), const void *arg, LONG64 t) {
    LONG i = InterlockedIncrement(&g_jl_n) - 1;
    if (g_jl_slow_ms) i &= JL_MAX - 1; else if (i >= JL_MAX) return;
    g_jl[i].ev = NULL;
    g_jl[i].t = t; g_jl[i].frame = g_joblog_cur; g_jl[i].tid = GetCurrentThreadId(); g_jl[i].name = job_name(fn, arg); g_jl[i].fn = fn;
    g_jl[i].obj = arg && (fn == g_rb->fence || fn == g_rb->sync_wait || fn == g_rb->server_wait) ? (const void *)((const SyncJob *)arg)->o : NULL;
    g_jl[i].ev = ev;
}
static int joblog_on(void) { return g_jl_slow_ms ? g_jl_slow_left > 0 : g_joblog_frame > 0 && g_joblog_cur >= g_joblog_frame && g_joblog_cur < g_joblog_frame + g_joblog_frames; }
static void joblog_print_from(LONG64 from, LONG64 to) {     /* the events from..to (QPC) in time order */
    static LONG64 freq;
    if (!freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart; }
    static char taken[JL_MAX];
    int n = g_jl_slow_ms || g_jl_n > JL_MAX ? JL_MAX : (int)g_jl_n, shown = 0;
    LONG64 t0 = to;
    for (int i = 0; i < n; i++) { taken[i] = !g_jl[i].ev || g_jl[i].t < from || g_jl[i].t > to; if (!taken[i] && g_jl[i].t < t0) t0 = g_jl[i].t; }
    rpt_begin();                                       /* [Recomps#1] the 8,192 events were ~30,000 writes: a 1.4 s stall at 120 fps */
    for (;;) {                                         /* a few hundred events: selection */
        int b = -1;
        for (int i = 0; i < n; i++) if (!taken[i] && (b < 0 || g_jl[i].t < g_jl[b].t)) b = i;
        if (b < 0) break;
        taken[b] = 1; shown++;
        printf("joblog: frame %lld t=%8.3f ms thread %5lu %-8s %s", (long long)g_jl[b].frame, (double)(g_jl[b].t - t0) * 1000.0 / (double)freq, g_jl[b].tid, g_jl[b].ev, g_jl[b].name);
        if (g_jl[b].obj) printf(" (sync %p)", g_jl[b].obj);
        if (!strcmp(g_jl[b].name, "other")) printf(" (job %p)", (void *)(uintptr_t)g_jl[b].fn);
        printf("\n");
    }
    printf("joblog: %d events\n", shown);
    rpt_end();
}
static void joblog_print(void) { if (!g_jl_slow_ms) joblog_print_from(0, 0x7fffffffffffffffll); }      /* render thread, at the frame mark after the window */
static void joblog_slow(LONG64 t0, LONG64 now) {      /* game thread: its wait from t0 took long */
    static LONG64 freq;
    if (!freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart; }
    if (g_joblog_cur < g_jl_slow_from || (now - t0) * 1000 < (LONG64)g_jl_slow_ms * freq || InterlockedDecrement(&g_jl_slow_left) < 0) return;
    static volatile LONG busy;
    while (InterlockedExchange(&busy, 1)) Sleep(0);
    printf("joblog: a game thread (%lu) was blocked %.2f ms in a job: the jobs of the last 25 ms\n", (unsigned long)GetCurrentThreadId(), (double)(now - t0) * 1000.0 / (double)freq);
    joblog_print_from(now - freq / 40, now);
    InterlockedExchange(&busy, 0);
}
#undef printf
static void job_present(void *arg) {
    pair_off();
    pw_gate();
    PresentJob *j = arg;
    static int shot = -2, every, shot_from;
    Tex *t = j->win && j->index >= 0 && j->index < j->win->count ? j->win->tex[j->index] : NULL;
    RECT r;
    LONG64 frame = g_st.frames + 1;
    LONG64 pf0 = pf_now();
    if (shot == -2) { shot = getenv("WT_SHOT") ? atoi(getenv("WT_SHOT")) : -1; every = getenv("WT_SHOT_EVERY") ? atoi(getenv("WT_SHOT_EVERY")) : 0; shot_from = getenv("WT_SHOT_FROM") ? atoi(getenv("WT_SHOT_FROM")) : 0; }
    GetClientRect(g_hwnd, &r);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_FRAMEBUFFER_SRGB_);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER_, 0);
    if (t && !t->dead && t->o.gl) {
        int sr[4] = {0, 0, t->b.width, t->b.height};
        if (j->win->crop[2] > 0 && j->win->crop[3] > 0) memcpy(sr, j->win->crop, sizeof sr);
        glBindFramebuffer(GL_READ_FRAMEBUFFER_, g_fbo_read);
        glFramebufferTexture(GL_READ_FRAMEBUFFER_, GL_COLOR_ATTACHMENT0_, t->o.gl, 0);
        glBlitFramebuffer(sr[0], sr[1], sr[0] + sr[2], sr[1] + sr[3], 0, r.bottom, r.right, 0, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        if (g_drawlog_frame >= 0 && frame == g_drawlog_frame + 1) save_bmp("frame_drawlog.bmp", t);      /* the frame the draw log describes */
        { int step = nvn_front_take_step_shot(); if (step) { char path[300]; const char *dir = getenv("WT_SHOT_DIR"); snprintf(path, sizeof path, "%s%sstep_%03d.bmp", dir ? dir : "", dir ? "/" : "", step - 1); save_bmp(path, t); } }
        nvn_front_draw_tag_clear();
        if (j->shot_fight) { char path[300]; const char *dir = getenv("WT_SHOT_DIR"); snprintf(path, sizeof path, "%s%sfight_%05d.bmp", dir ? dir : "", dir ? "/" : "", j->shot_fight); save_bmp(path, t); printf("shot: fight frame %d saved at presented frame %lld (OpenGL)\n", j->shot_fight, (long long)frame); }
        if (frame == shot || (every > 0 && frame >= shot_from && frame % every == 0)) {
            char path[300];
            const char *dir = getenv("WT_SHOT_DIR");                /* default: the current directory */
            snprintf(path, sizeof path, "%s%sframe_%lld.bmp", dir ? dir : "", dir ? "/" : "", (long long)frame);
            save_bmp(path, t);
        }
        if (getenv("WT_RTDUMP") && frame == atoi(getenv("WT_RTDUMP"))) {       /* debug: every colour target in use, as rt_<n>.bmp */
            for (int k = 0; k < 256; k++) {
                Tex fake;
                char path[64];
                GLint w = 0, h = 0;
                if (!g_fbos[k].used || !g_fbos[k].k.color[0]) continue;
                glBindFramebuffer(GL_READ_FRAMEBUFFER_, g_fbos[k].fbo);
                glBindTexture(GL_TEXTURE_2D, g_fbos[k].k.color[0]);
                glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
                glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
                if (w <= 0 || h <= 0) continue;
                memset(&fake, 0, sizeof fake);
                fake.b.width = w; fake.b.height = h;
                snprintf(path, sizeof path, "rt_%03d_gl%u.bmp", k, g_fbos[k].k.color[0]);
                save_bmp(path, &fake);
            }
            glBindFramebuffer(GL_READ_FRAMEBUFFER_, g_fbo_read);
        }
    } else {
        glClearColor(0, 0, 0, 1);                 /* nothing has been drawn into the presented texture yet */
        glClear(GL_COLOR_BUFFER_BIT);
    }
    { LONG64 pf1 = pf_now(); HS_IN("SwapBuffers", 0); SwapBuffers(g_dc); HS_OUT(); pf_add(PF_SWAP, pf1); }
    pf_add(PF_PRESENT, pf0);
    pf_frame_mark(frame);
    g_joblog_cur = frame;
    glEnable(GL_FRAMEBUFFER_SRGB_);
    glEnable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER_, S.have_fbo ? S.fbo : 0);
    g_st.frames = frame;
    if (frame <= 3 || frame % 600 == 0 || g_frame_draws != 0 && g_logn < 40 && (g_logn++, 1))
        printf("nvn_gl: frame %lld: %lld draws (%lld skipped), %lld clears | totals: %lld lists, %lld textures, %lld uploads (%lld MB), %lld programs ok, %lld rejected, %lld GL errors\n",
               (long long)frame, (long long)g_frame_draws, (long long)g_frame_skipped, (long long)g_frame_clears, (long long)g_st.lists, (long long)g_st.tex_created,
               (long long)g_st.tex_uploads, (long long)(g_st.tex_bytes >> 20), (long long)g_st.prog_ok, (long long)g_st.prog_fail, (long long)g_st.gl_errors);
    fflush(stdout);
    {   /* frame rate over the last 300 presented frames */
        static ULONGLONG t0;
        static LONG64 d0, c0;
        if (frame % 300 == 0) {
            ULONGLONG now = GetTickCount64();
            if (t0 && now > t0) printf("nvn_gl: frames %lld..%lld: %.1f fps, %lld draws and %lld dispatches per frame\n", (long long)frame - 300, (long long)frame, 300000.0 / (double)(now - t0),
                                       (long long)(g_st.draws - d0) / 300, (long long)(g_st.dispatches - c0) / 300);
            t0 = now; d0 = g_st.draws; c0 = g_st.dispatches;
            if (frame % 3000 == 0 || g_dummy_draws) { static long long last = -1; if (g_dummy_draws != last) { last = g_dummy_draws; printf("nvn_gl: dummy texture: %lld of %lld draws reference a unit that holds it (%lld units unbound, %lld units with a dead or unknown handle)\n", g_dummy_draws, (long long)g_st.draws, g_dummy_unbound, g_dummy_dead); } }
        }
    }
    g_prev_frame_draws = g_frame_draws;
    if (g_frame_dispatch >= (g_drawlog_mindisp_n > 0 ? g_drawlog_mindisp_n : 1)) g_disp_frames++;
    g_frame_dispatch = 0; g_ncrange = 0;
    input_frame_draws((int)g_frame_draws);        /* nnhid.c: scripted input can wait for a screen by its draw count */
    g_frame_draws = g_frame_skipped = g_frame_clears = 0;
    g_frame_draw_index = 0;
    list_collect();
}

static void job_write_texels(void *arg) {
    WriteJob *j = arg;
    Tex *t = j->tex;
    Fmt f;
    static int nlog;
    if (!t->o.gl) tex_realize(t);
    if (!fmt_get(t->b.format, &f)) return;
    int level = j->has_view && (j->view.set & 0x81) == 0x81 ? j->view.lvl0 : 0, layer = j->has_view && (j->view.set & 0x82) == 0x82 ? j->view.lay0 : 0;
    const int *r = j->region;
    while (glGetError()) {}
    if (j->row_stride && f.kind != 4) glPixelStorei(GL_UNPACK_ROW_LENGTH_, (GLint)(j->row_stride / f.bpb));
    if (t->b.target == 4 || t->b.target == 9 || t->b.target == 8) layer += r[2];
    tex_put(t, &f, level, layer, r[0], r[1], r[2], r[3], r[4], r[5] > 0 ? r[5] : 1, j->data);
    glPixelStorei(GL_UNPACK_ROW_LENGTH_, 0);
    GLenum e = glGetError();
    if (e) logf_limited(&nlog, 10, "nvn_gl: WriteTexels on texture %dx%dx%d format 0x%x region %d,%d,%d %dx%dx%d failed: GL error 0x%x\n", t->b.width, t->b.height, t->b.depth, t->b.format,
                        r[0], r[1], r[2], r[3], r[4], r[5], e);
    t->gpu_written = 1; t->uploaded = 1;
    g_st.copies++;
}

/* The render thread's job loop (both back ends). */
void nvn_front_done_moved(void);
static void render_loop(void) {
    for (;;) {
        WaitForSingleObject(g_job_event, INFINITE);
        for (;;) {
            EnterCriticalSection(&g_job_lock);
            Job *j = g_job_head;
            if (j) { g_job_head = j->next; if (!g_job_head) g_job_tail = NULL; g_rt_cur = j->fn; }      /* g_rt_cur after the head (finding 138: sync_wait_here reads the head, then this) */
            LeaveCriticalSection(&g_job_lock);
            if (!j) { nvn_front_done_moved(); break; }      /* finding 138: a game thread waiting for a fence takes the job now */
            HANDLE done = j->done;
            if (g_rb->idle) g_rb->idle();
            g_hitch_rt = j->fn == g_rb->submit || j->fn == g_rb->submit_async ? "submitted commands (outside the named scopes)" : j->fn == g_rb->present ? "present (blit)" : j->fn == g_rb->sync_wait ? "SyncWait job" : "other job (texel read/write, finish, barrier, ...)";
            j->t0 = pf_now();                    /* finding 138 */
            int jl = joblog_on();
            if (jl) joblog("begin", j->fn, j->arg, j->t0);
            j->fn(j->arg);                       /* a member of g_rb (seam step S2), or a job of the front end / of the back end itself */
            j->t1 = pf_now(); g_rt_cur = NULL; g_job_ran_n++;
            nvn_front_done_moved();              /* finding 138: a game thread waiting for a fence looks again */
            if (jl) joblog("end", j->fn, j->arg, j->t1);
            g_hitch_rt = "idle";
            if (done) SetEvent(done); else { free(j); InterlockedDecrement(&g_async_pending); }      /* gl_post: nobody waits */
        }
    }
}

static DWORD WINAPI render_thread(LPVOID arg) {
    (void)arg;
    pf_job_submit = g_rb->submit; pf_job_present = g_rb->present;
    g_joblog_frame = getenv("WT_JOBLOG") ? atoi(getenv("WT_JOBLOG")) : 0;
    if (g_joblog_frame && strchr(getenv("WT_JOBLOG"), ',')) g_joblog_frames = atoi(strchr(getenv("WT_JOBLOG"), ',') + 1);
    if (getenv("WT_JOBLOG") && !strncmp(getenv("WT_JOBLOG"), "slow,", 5)) {      /* finding 138: slow,<ms>[,<count>] */
        const char *e = getenv("WT_JOBLOG") + 5;
        g_jl_slow_ms = atoi(e); g_jl_slow_left = strchr(e, ',') ? atoi(strchr(e, ',') + 1) : 5;
        if (strchr(e, ',') && strchr(strchr(e, ',') + 1, ',')) g_jl_slow_from = atoi(strchr(strchr(e, ',') + 1, ',') + 1);
        if (g_jl_slow_ms <= 0) g_jl_slow_ms = 1;
    }
    PIXELFORMATDESCRIPTOR pfd;
    g_render_tid = GetCurrentThreadId();
    {   /* Round 17, MEASUREMENT: WT_RENDER_PRIO=1 above normal, 2 highest (default: normal, as before). The game's own
         * threads run above normal when the game asked for a priority under 16 (os_threads.c host_priority). */
        const char *e = getenv("WT_RENDER_PRIO");
        int p = e ? atoi(e) : 0;
        if (p > 0) { SetThreadPriority(GetCurrentThread(), p >= 2 ? THREAD_PRIORITY_HIGHEST : THREAD_PRIORITY_ABOVE_NORMAL); printf("nvn: render thread priority %s (WT_RENDER_PRIO)\n", p >= 2 ? "highest" : "above normal"); }
    }
    if (g_vk) {                                 /* V1 step S0: no OpenGL context, no shader workers; the jobs go to nvn_vk.c (vk_route) */
        nvn_vk_init(g_hwnd);
        hitch_set_render();
        SetEvent(g_ready_event);
        render_loop();
        return 0;
    }
    g_dc = GetDC(g_hwnd);
    memset(&pfd, 0, sizeof pfd);
    pfd.nSize = sizeof pfd; pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits = 32;
    SetPixelFormat(g_dc, ChoosePixelFormat(g_dc, &pfd), &pfd);
    HGLRC rc = wglCreateContext(g_dc);
    if (!rc || !wglMakeCurrent(g_dc, rc)) { printf("nvn_gl: cannot create an OpenGL context (error %lu)\n", GetLastError()); fflush(stdout); ExitProcess(5); }
    int missing = 0;
#define X(ret, name, args) gl##name = (void *)wglGetProcAddress("gl" #name); if (!gl##name) { printf("nvn_gl: the driver lacks gl" #name "\n"); missing++; }
    GLF(X)
#undef X
#define X(ret, name, args) gl##name = (void *)wglGetProcAddress("gl" #name);
    GLO(X)
#undef X
    printf("nvn_gl: %s | %s | OpenGL %s\n", (const char *)glGetString(GL_VENDOR), (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
    if (missing) { printf("nvn_gl: %d required OpenGL functions are missing; this backend needs an NVIDIA driver\n", missing); fflush(stdout); ExitProcess(5); }
    BOOL (WINAPI *swap_interval)(int) = (void *)wglGetProcAddress("wglSwapIntervalEXT");
    if (swap_interval) swap_interval(0);
    g_debug = getenv("WT_GLDEBUG") != NULL;
    g_dbg_noscissor = getenv("WT_NOSCISSOR") != NULL;
    g_dbg_flipface = getenv("WT_FLIPFACE") != NULL;
    g_dbg_nocompute = getenv("WT_NOCOMPUTE") != NULL;
    g_drawlog_mindisp_n = getenv("WT_DRAWLOG_MINDISP") ? atoi(getenv("WT_DRAWLOG_MINDISP")) : 0;
    if (getenv("WT_SKIPDRAW")) g_dbg_skipdraw = atoi(getenv("WT_SKIPDRAW"));
    glEnable(GL_DEBUG_OUTPUT_);
    /* P3 (hitch log, tests/logs/p3b_hitch0.log against p3b_hitch_dbg.log): without synchronous debug output this driver
     * hands the GL calls of the render thread to a thread of its own, and every call that returns something (texture
     * handles, program status, glGetError, buffer read-back) then waits for everything queued before it: 0.1-2 s frames
     * whenever a new shader or texture arrives (65 s of frames over 25 ms in a 170 s run; 13 s with it on). Synchronous
     * debug output is a debugging state of the context: it changes when the callback is called, not what is drawn; the
     * callback prints errors only unless WT_GLDEBUG is set, as before. WT_GL_DRIVER_THREAD=1 = the old behaviour. */
    if (g_debug || !getenv("WT_GL_DRIVER_THREAD")) glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS_);
    g_fdlog = getenv("WT_FDLOG") != NULL;
    if (g_fdlog && glDebugMessageControl) glDebugMessageControl(0x1100 /* DONT_CARE */, 0x1100, 0x1100, 0, NULL, 1);     /* every severity, low ones too */
    glDebugMessageCallback((void *)debug_cb, NULL);
    glGetIntegerv(GL_MAX_PROGRAM_PARAMETER_BUFFER_BINDINGS_NV_, &g_max_pbuf);
    printf("nvn_gl: parameter buffer bindings per program: %d; window origin mode %d, depth mode %d\n", g_max_pbuf, g_origin_mode, g_depth_mode);
    glClipControl(g_origin_mode ? GL_UPPER_LEFT_ : GL_LOWER_LEFT_, g_depth_mode ? GL_ZERO_TO_ONE_ : GL_NEGATIVE_ONE_TO_ONE_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glEnable(GL_FRAMEBUFFER_SRGB_);
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS_);
    glEnable(GL_SCISSOR_TEST);
    for (GLuint i = 0; i < 16; i++) glScissorIndexed(i, 0, 0, 16384, 16384);
    glGenBuffers(1, &g_arena);
    glBindBuffer(GL_ARRAY_BUFFER_, g_arena);
    glBufferData(GL_ARRAY_BUFFER_, (ptrdiff_t)ARENA_SIZE, NULL, GL_STREAM_DRAW_);
    glGenFramebuffers(1, &g_fbo_read);
    glGenFramebuffers(2, g_fbo_tmp);
    glGenProgramPipelines(1, &g_pipeline);
    static const uint8_t black[4] = {0, 0, 0, 255};
    glGenTextures(1, &g_dummy_tex);
    glBindTexture(GL_TEXTURE_2D, g_dummy_tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, 0x8058, 1, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, black);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    g_dummy_handle = glGetTextureHandleARB(g_dummy_tex);
    glMakeTextureHandleResidentARB(g_dummy_handle);
    for (int s = 0; s < 6; s++) { for (int i = 4; i < 36; i++) S.gl_tex[s][i] = g_dummy_handle; for (int i = 0; i < 32; i++) { uint32_t d[4] = {1, 1, 1, 1}; memcpy(&S.gl_tex[s][48 + 2 * i], d, 16); } S.tex_dirty[s] = 1; }
    S.chanmask = 0xffffffffu; S.svmask[0] = S.svmask[1] = 0xff; S.swmask[0] = S.swmask[1] = 0xff;
    S.sc0[2] = S.sc0[3] = 16384;
    S.ds = 0x1111118822ULL;                     /* depth func LESS, stencil funcs ALWAYS, ops KEEP */
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    SwapBuffers(g_dc);
    fflush(stdout);
    shd_init();
    hitch_set_render();
    nvn_c4_gl_selftest_hook();                  /* WT_NVN_GLTEST: OpenGL self-test of nvn_c4.c, then exit */
    SetEvent(g_ready_event);
    render_loop();
    return 0;
}

/* Called by display.c once the window exists. */
void nvn_gl_start(void *hwnd) {
    g_hwnd = hwnd;
    {   /* V1: which back end. WT_RENDERER=gl (default) | vk */
        const char *e = getenv("WT_RENDERER");
        if (e && e[0] && strcmp(e, "gl") && strcmp(e, "vk")) { printf("nvn: WT_RENDERER=%s is not a renderer (gl, vk)\n", e); fflush(stdout); ExitProcess(5); }
        /* Track V session 4: VULKAN IS THE DEFAULT. WT_RENDERER=gl|vk wins; else renderer = vulkan | opengl of config\graphics.ini. */
        g_vk = e && e[0] ? !strcmp(e, "vk") : !gfx_options()->renderer;
        g_rb = g_vk ? &rb_vk : &rb_gl;
        printf("nvn: renderer: %s (%s)\n", g_vk ? "Vulkan (nvn_vk.c)" : "OpenGL (nvn_gl.c)", e && e[0] ? "WT_RENDERER" : "graphics.ini; the default is Vulkan");
    }
    InitializeCriticalSection(&g_job_lock);
    InitializeCriticalSection(&g_dead_lock);
    g_job_event = CreateEventA(NULL, FALSE, FALSE, NULL);
    g_ready_event = CreateEventA(NULL, TRUE, FALSE, NULL);
    { const char *e = getenv("WT_STACKS_AT"); void nvn_vk_stacks_at(int seconds); if (e && atoi(e) > 0) nvn_vk_stacks_at(atoi(e)); }      /* session 13, TEST: every thread's call stack once, that many seconds from here, with either renderer (nvn_vk_wd.c) */
    CreateThread(NULL, 16 << 20, render_thread, NULL, 0, NULL);
#ifdef __APPLE__
    /* [witchtime] macOS: the render thread has the window's surface made on this thread, the program's first (nvn_vk.c) */
    { void SDL_PumpEvents(void); while (WaitForSingleObject(g_ready_event, 2) != WAIT_OBJECT_0) SDL_PumpEvents(); }
#else
    WaitForSingleObject(g_ready_event, INFINITE);
#endif
}

void nvn_gl_report(FILE *out) {
    fprintf(out, "\nnvn_gl: %lld frames, %lld batches, %lld command lists (%lld unknown handles), %lld draws (+%lld skipped), %lld clears, %lld copies\n", (long long)g_st.frames,
            (long long)g_st.submits, (long long)g_st.lists, (long long)g_st.stale, (long long)g_st.draws, (long long)g_st.draws_skipped, (long long)g_st.clears, (long long)g_st.copies);
    fprintf(out, "nvn_gl: textures %lld (uploads %lld, %lld MB, views %lld, bindless handles %lld, unmapped formats %lld), framebuffers %lld (%lld incomplete)\n", (long long)g_st.tex_created,
            (long long)g_st.tex_uploads, (long long)(g_st.tex_bytes >> 20), (long long)g_st.views, (long long)g_st.handles, (long long)g_st.unknown_fmt, (long long)g_st.fbo_made, (long long)g_st.fbo_bad);
    fprintf(out, "nvn_gl: nvnProgramSetShaders calls %ld, stages compiled %lld, rejected %lld, GL errors %lld, streamed %lld MB\n", (long)g_setshaders_calls, (long long)g_st.prog_ok,
            (long long)g_st.prog_fail, (long long)g_st.gl_errors, (long long)(g_st.arena_bytes >> 20));
    fprintf(out, "nvn_gl: shader cache: %lld stages compiled by the driver, %lld taken from the cache by machine code, %lld by identical GLSL text; texture memory checks: %lld unwritten (write watch), %lld written and hashed, %lld not watched (hashed)\n",
            (long long)g_shc_compiled, (long long)g_shc_hit, (long long)g_shc_src_hit, (long long)g_ww_clean, (long long)g_ww_dirty, (long long)g_ww_unwatched);
    fprintf(out, "nvn_gl: shader binaries on disk: %lld loaded, %lld compiled and saved by the render thread, %lld refused by the driver (compiled again)\n", (long long)g_shd_loaded, (long long)g_shd_saved, (long long)g_shd_refused);
    for (int i = 0; g_fdlog && i < 64 && g_fd_ids[i].n; i++) fprintf(out, "fdlog-id: %u type %x severity %x: %lld messages, first: %s\n", g_fd_ids[i].id, g_fd_ids[i].type, g_fd_ids[i].sev, (long long)g_fd_ids[i].n, g_fd_ids[i].text);
    { LARGE_INTEGER f; QueryPerformanceFrequency(&f);
      fprintf(out, "nvn_gl: shader pairs made ready by the workers (WT_PAIR_WARM=%d): %lld from pairs.txt + %lld programs handed over; %lld warm draws, %lld of them over 8 ms (not in the driver's cache), %.1f s in all; %lld known already, %lld without binaries or not translated, %lld stages compiled for it\n",
              pw_mode(), (long long)g_pw_named, (long long)g_pw_progs, (long long)g_pw_warmed, (long long)g_pw_cold_n, (double)g_pw_ticks / (double)f.QuadPart, (long long)g_pw_dup, (long long)g_pw_missing, (long long)g_pw_compiled);
      fprintf(out, "nvn_gl: presents held for shader preparation: %lld times, %.2f s in all\n", (long long)g_pw_gates, (double)g_pw_gate_ticks / (double)f.QuadPart); }
    fprintf(out, "nvn_gl: shader pairs drawn (pairs.txt): %lld known at start, %lld added in this run\n", (long long)g_prec_loaded, (long long)g_prec_added);
    if (pair_mode()) fprintf(out, "nvn_gl: linked pair programs (WT_PAIR=%d): %lld loaded from disk, %lld linked here, %lld not linkable, %lld binaries refused, %lld draws used one\n", pair_mode(), (long long)g_pair_loaded, (long long)g_pair_linked, (long long)g_pair_failed, (long long)g_pair_refused, (long long)g_pair_draws);
    { LARGE_INTEGER f; QueryPerformanceFrequency(&f); fprintf(out, "nvn_gl: first draws of a program pair preceded by a discarded point: %lld (%lld over 4 ms, %.0f ms in all), not done %lld (counter running or vertex stage with side effects)\n", (long long)g_fdw_n, (long long)g_fdw_slow, (double)g_fdw_ticks * 1000.0 / (double)f.QuadPart, (long long)g_fdw_skipped); }
    { LARGE_INTEGER f; QueryPerformanceFrequency(&f); fprintf(out, "nvn_gl: nvnProgramSetShaders held its caller %lld times, %.1f s in all, while all workers were compiling\n", (long long)g_shw_held, (double)g_shw_held_ticks / (double)f.QuadPart); }
    fprintf(out, "nvn_gl: shader variants (variants.txt): %lld known at start, %lld of them queued for the workers, %lld added in this run\n", (long long)g_shv_loaded, (long long)g_shv_queued, (long long)g_shv_added);
    fprintf(out, "nvn_gl: shader workers (%d): %lld stages queued, %lld done (%lld compiled and saved, %lld already on disk, %lld not translated or not saved)\n", g_shw_n, (long long)g_shw_queued, (long long)g_shw_done,
            (long long)g_shw_compiled, (long long)g_shw_present, (long long)g_shw_failed);
    fprintf(out, "nvn_gl: shaders given with NV assembly text: %ld; with Maxwell machine code only: %ld (translated to GLSL: %lld stages, not translatable yet: %lld; draws through GLSL: %lld)\n", (long)g_with_text,
            (long)g_without_text, (long long)g_st.glsl_ok, (long long)g_st.glsl_fail, (long long)g_st.glsl_draws);
    fprintf(out, "nvn_gl: compute dispatches %lld (run %lld, skipped %lld), %lld MB copied back to guest memory, draws using a vertex buffer written by compute in the same frame: %lld\n",
            (long long)g_st.dispatches, (long long)g_st.dispatch_run, (long long)g_st.dispatch_skipped, (long long)(g_st.compute_bytes >> 20), (long long)g_st.draws_from_compute);
    for (int h = 0; h < 64 && g_chist[h].serial; h++)
        fprintf(out, "nvn_gl:   compute program #%d: %lld dispatches (%lld run), %lld groups\n", g_chist[h].serial, (long long)g_chist[h].calls, (long long)g_chist[h].run, (long long)g_chist[h].groups);
    for (int s = 0; s < 6; s++) {
        int any = 0;
        for (int i = 0; i < 32; i++) any |= g_bufhist[s][i] != 0;
        if (!any) continue;
        fprintf(out, "nvn_gl: program.buffer[n] uses in %s programs (n:count):", k_stage_name[s]);
        for (int i = 0; i < 32; i++) if (g_bufhist[s][i]) fprintf(out, " %d:%ld", i, (long)g_bufhist[s][i]);
        fprintf(out, "\n");
    }
    fprintf(out, "nvn_gl: program.storage[n] uses (n:count):");
    for (int i = 0; i < 32; i++) if (g_storhist[i]) fprintf(out, " %d:%ld", i, (long)g_storhist[i]);
    fprintf(out, "\n");
    hitch_report(out);
    if (g_vk) { nvn_vk_report(out); vk_shutdown_at_exit(); }
}

