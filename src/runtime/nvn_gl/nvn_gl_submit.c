/*
 * CerezaPC NVN OpenGL Backend — Batch Submission & Frame Capture
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---------------------------------------------------------------- render-thread jobs */
static void job_submit(void *arg) {
    SubmitJob *j = arg;
    static int nlog;
    g_serial++;
    g_arena_gen++;                               /* guest memory may have changed since the last batch */
    LONG64 pf0 = pf_now();
    for (int i = 0; i < j->count; i++) replay(j->handles[i], 0);
    compute_flush();                             /* the guest may read what compute wrote as soon as the batch has been submitted */
    pf_add(PF_SUBMIT, pf0);
    g_cur_op = "";
    GLenum e = glGetError();
    if (e) { g_st.gl_errors++; logf_limited(&nlog, 30, "nvn_gl: GL error 0x%x in submitted batch %lld\n", e, (long long)g_st.submits); while (glGetError()) {} }
    g_st.submits++;
}

static void job_submit_async(void *arg) { SubmitJob *j = arg; j->handles = (const uint64_t *)(j + 1); job_submit(j); }

static void save_bmp(const char *path, Tex *t) {
    int w = t->b.width, h = t->b.height;
    uint8_t *px = malloc((size_t)w * h * 3), head[54] = {'B', 'M'};
    uint32_t row = ((uint32_t)w * 3 + 3) & ~3u, size = 54 + row * (uint32_t)h, v;
    static const uint8_t pad[4];
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_BGR_, GL_UNSIGNED_BYTE, px);
    FILE *f = fopen(path, "wb");
    if (!f) { free(px); return; }
    memcpy(head + 2, &size, 4);
    v = 54; memcpy(head + 10, &v, 4);
    v = 40; memcpy(head + 14, &v, 4);
    memcpy(head + 18, &w, 4); memcpy(head + 22, &h, 4);
    head[26] = 1; head[28] = 24;
    fwrite(head, 1, 54, f);
    for (int y = h - 1; y >= 0; y--) { fwrite(px + (size_t)y * w * 3, 1, (size_t)w * 3, f); fwrite(pad, 1, row - (uint32_t)w * 3, f); }   /* GL row 0 is the top row */
    fclose(f);
    free(px);
    printf("nvn_gl: saved %s (%dx%d)\n", path, w, h);
    fflush(stdout);
}

/* Frame times (present to present) of the last 300 frames and CPU time per thread, printed with the frame-rate line. */
#include <tlhelp32.h>
#ifndef _WIN32
#include <dirent.h>
#include <unistd.h>
#endif
static double g_pf_ft[300];
static struct { DWORD tid; ULONGLONG cpu; } g_pf_thr[512];
static int g_pf_nthr;
static DWORD g_pf_main_tid;
const char *guest_thread_name_of(DWORD tid);                             /* os_threads.c */
static int pf_cmp_d(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
#define printf rpt_printf                  /* [Recomps#1] to the #undef below: the reports go out in one write each (hostrt.c rpt_begin) */
static void pf_threads(double frames) {
#ifndef _WIN32
    {   /* [witchtime] Linux: the threads' CPU time from /proc/self/task/<tid>/stat (user + system, clock ticks) in 100 ns units as on Windows */
        struct { DWORD tid; double ms; } top[512];
        int n = 0;
        double total = 0, tick = 1e7 / (double)sysconf(_SC_CLK_TCK);
        DIR *d = opendir("/proc/self/task");
        struct dirent *de;
        while (d && (de = readdir(d))) {
            DWORD tid = (DWORD)atol(de->d_name);
            char path[64], buf[512];
            if (!tid) continue;
            snprintf(path, sizeof path, "/proc/self/task/%lu/stat", (unsigned long)tid);
            FILE *f = fopen(path, "r");
            if (!f) continue;
            size_t got = fread(buf, 1, sizeof buf - 1, f); fclose(f); buf[got] = 0;
            char *r = strrchr(buf, ')');
            unsigned long long ut = 0, st = 0;
            if (!r || sscanf(r + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &ut, &st) != 2) continue;
            ULONGLONG cpu = (ULONGLONG)((double)(ut + st) * tick), prev = 0;
            int i;
            for (i = 0; i < g_pf_nthr && g_pf_thr[i].tid != tid; i++) {}
            if (i < g_pf_nthr) prev = g_pf_thr[i].cpu; else if (g_pf_nthr < 512) { g_pf_thr[g_pf_nthr].tid = tid; i = g_pf_nthr++; }
            if (i < 512) g_pf_thr[i].cpu = cpu;
            if (n < 512 && prev) { top[n].tid = tid; top[n].ms = (double)(cpu - prev) / 10000.0 / frames; total += top[n].ms; n++; }
        }
        if (d) closedir(d);
        rpt_begin();
        printf("nvn_perf: cpu ms/frame by thread (all %.1f):", total);
        for (int k = 0; k < 12; k++) {
            int best = -1;
            for (int i = 0; i < n; i++) if (top[i].ms > 0.05 && (best < 0 || top[i].ms > top[best].ms)) best = i;
            if (best < 0) break;
            const char *name = top[best].tid == g_render_tid ? "render(host)" : top[best].tid == g_pf_main_tid ? "main" : guest_thread_name_of(top[best].tid);
            printf(" %s[%lu] %.1f", name && *name ? name : "host", (unsigned long)top[best].tid, top[best].ms);
            top[best].ms = 0;
        }
        printf("\n");
        rpt_end();
        return;
    }
#endif
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te;
    DWORD pid = GetCurrentProcessId();
    struct { DWORD tid; double ms; } top[512];
    int n = 0;
    double total = 0;
    if (snap == INVALID_HANDLE_VALUE) return;
    te.dwSize = sizeof te;
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid) continue;
        HANDLE h = OpenThread(0x0800 /* THREAD_QUERY_LIMITED_INFORMATION */, FALSE, te.th32ThreadID);
        FILETIME c, e, k, u;
        if (!h) continue;
        if (GetThreadTimes(h, &c, &e, &k, &u)) {
            ULONGLONG cpu = (((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime), prev = 0;
            int i;
            for (i = 0; i < g_pf_nthr && g_pf_thr[i].tid != te.th32ThreadID; i++) {}
            if (i < g_pf_nthr) prev = g_pf_thr[i].cpu; else if (g_pf_nthr < 512) { g_pf_thr[g_pf_nthr].tid = te.th32ThreadID; i = g_pf_nthr++; }
            if (i < 512) g_pf_thr[i].cpu = cpu;
            if (n < 512) { top[n].tid = te.th32ThreadID; top[n].ms = (double)(cpu - prev) / 10000.0 / frames; total += top[n].ms; n++; }
        }
        CloseHandle(h);
    }
    CloseHandle(snap);
    rpt_begin();
    printf("nvn_perf: cpu ms/frame by thread (all %.1f):", total);
    for (int k = 0; k < 10; k++) {
        int best = -1;
        for (int i = 0; i < n; i++) if (top[i].ms > 0.05 && (best < 0 || top[i].ms > top[best].ms)) best = i;
        if (best < 0) break;
        const char *name = top[best].tid == g_render_tid ? "render(host)" : top[best].tid == g_pf_main_tid ? "main" : guest_thread_name_of(top[best].tid);
        printf(" %s[%lu] %.1f", name ? name : "host", (unsigned long)top[best].tid, top[best].ms);
        top[best].ms = 0;
    }
    printf("\n");
    rpt_end();
}
static DWORD WINAPI pf_threads_thread(LPVOID arg) { for (;;) { WaitForSingleObject((HANDLE)arg, INFINITE); pf_threads(300.0); } }
static void pf_frame_mark(LONG64 frame) {
    static LONG64 last, freq, snap[PF_N], snapn[PF_N], b0[3];
    LONG64 now = pf_now();
    if (!freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart; }
    if (last) g_pf_ft[frame % 300] = (double)(now - last) * 1000.0 / (double)freq;
    if (last && g_hitch_ms) hitch_frame((long long)frame, (double)(now - last) * 1000.0 / (double)freq, g_frame_dispatch > 0);
    {   /* [witchtime] TEST ONLY: WT_FRAMETIMES=<file>: a line per frame "<frame> <ms since the previous one> <present interval the game asked for> <wall clock s>" */
        static FILE *ftf; static int fto;
        if (!fto) { const char *e = getenv("WT_FRAMETIMES"); fto = 1; if (e) ftf = fopen(e, "w"); }
        int display_interval(void);
        if (ftf && last) { struct timespec ts; timespec_get(&ts, TIME_UTC); fprintf(ftf, "%lld %.3f %d %.3f\n", (long long)frame, (double)(now - last) * 1000.0 / (double)freq, display_interval(), (double)ts.tv_sec + ts.tv_nsec / 1e9); }
        if (ftf && frame % 300 == 0) fflush(ftf);
    }
    last = now;
    if (g_joblog_frame > 0 && frame == g_joblog_frame + g_joblog_frames) joblog_print();      /* WT_JOBLOG */
    if (frame % 300) return;
    rpt_begin();
    double ft[300], sum = 0;
    memcpy(ft, g_pf_ft, sizeof ft);
    qsort(ft, 300, sizeof ft[0], pf_cmp_d);
    for (int i = 0; i < 300; i++) sum += ft[i];
    printf("nvn_perf: frames %lld..%lld frame time ms: avg %.2f min %.2f median %.2f p99 %.2f max %.2f | fps avg %.1f, 1%% low %.1f\n", (long long)frame - 300, (long long)frame,
           sum / 300, ft[0], ft[150], ft[296], ft[299], sum > 0 ? 300000.0 / sum : 0.0, ft[296] > 0 ? 1000.0 / ft[296] : 0.0);
    printf("nvn_perf: ms/frame (calls/frame):");
    for (int k = 0; k < PF_N; k++) {
        LONG64 t = g_pf[k], c = g_pfn[k];
        printf(" %s %.2f (%.1f)", k_pf_name[k], (double)(t - snap[k]) * 1000.0 / (double)freq / 300.0, (double)(c - snapn[k]) / 300.0);
        snap[k] = t; snapn[k] = c;
    }
    printf(" | MB/frame: streamed %.2f, read back %.2f, hashed %.2f\n", (double)(g_pf_arena_bytes - b0[0]) / 300.0 / 1048576.0, (double)(g_pf_cflush_bytes - b0[1]) / 300.0 / 1048576.0,
           (double)(g_pf_hash_bytes - b0[2]) / 300.0 / 1048576.0);
    b0[0] = g_pf_arena_bytes; b0[1] = g_pf_cflush_bytes; b0[2] = g_pf_hash_bytes;
    {   /* finding 138: the waits of wait-submit / wait-present / wait-other by kind */
        static LONG64 l[JW_N][7];
        static const char *const sw[5] = {"SyncWait on the window texture's sync", "SyncWait signalled when the job ran", "SyncWait that waited for the GPU", "SyncWait timed out", "SyncWait never fenced"};
        double ms = 1000.0 / (double)freq / 300.0;
        printf("nvn_jobwait: frames %lld..%lld per frame, the game's threads blocked in render-thread jobs (ms = queued behind the jobs posted before + ran + woke):", (long long)frame - 300, (long long)frame);
        for (int k = 0; k < JW_N; k++) {
            LONG64 d[7];
            for (int i = 0; i < 7; i++) { d[i] = g_jw[k][i] - l[k][i]; l[k][i] += d[i]; }
            if (!d[0]) continue;
            void (*fn)(void *) = g_jw_fn[k];
            const char *name = k < 5 ? sw[k] : fn == g_rb->finish ? "Finish" : fn == g_rb->read_texels ? "ReadTexels" : fn == g_rb->write_texels ? "WriteTexels" : fn == job_nop ? "barrier (queue empty)" :
                               fn == g_rb->housekeeping ? "housekeeping (ApplyDeferredFinalizes)" : fn == g_rb->sync_drop ? "Sync finalize" : fn == g_rb->reset_status ? "QueueGetError" : fn == g_rb->server_wait ? "QueueWaitSync" :
                               fn == g_rb->submit ? "SubmitCommands (waited)" : fn == g_rb->present ? "PresentTexture (waited)" : fn == g_rb->sample_grid ? "sample locations grid" : "other";
            printf(" | %s%s %.2f calls %.2f ms = %.2f + %.2f + %.2f; posted during a replay %.2f, submissions queued ahead %.2f, presents ahead %.2f", name, k == JW_N - 1 ? " (and more)" : "", (double)d[0] / 300.0,
                   (double)(d[1] + d[2] + d[3]) * ms, (double)d[1] * ms, (double)d[2] * ms, (double)d[3] * ms, (double)d[4] / 300.0, (double)d[5] / 300.0, (double)d[6] / 300.0);
            if (!strcmp(name, "other")) printf(" (job %p)", (void *)(uintptr_t)fn);
        }
        static LONG64 lf[11];
        LONG64 f[11];
        for (int i = 0; i < 11; i++) { f[i] = g_fs[i] - lf[i]; lf[i] += f[i]; }
        printf(" || answered on the game's thread (WT_FASTSYNC=%d): SyncWait window %.2f, SyncWait finished %.2f, QueueWaitSync never fenced %.2f, finished %.2f; SyncWait on a fence run but not finished, waited for there %.2f (%.2f ms) | jobs all the same: SyncWait on a fence not run yet %.2f, run but not finished %.2f (by then the jobs posted before it had run, or the render thread was idle), with a timeout under 1 s %.2f, other %.2f, QueueWaitSync %.2f\n",
               g_fastsync > 0, (double)f[0] / 300.0, (double)f[1] / 300.0, (double)f[2] / 300.0, (double)f[3] / 300.0, (double)f[8] / 300.0, (double)f[9] * ms, (double)f[4] / 300.0, (double)f[5] / 300.0, (double)f[10] / 300.0, (double)f[6] / 300.0, (double)f[7] / 300.0);
    }
    {
        static int on = -1;
        static LONG64 z[16];
        if (on < 0) on = getenv("WT_GLSTATS") != NULL;
        if (on) {
            LONG64 v[16] = {g_gs_draws, g_gs_prog_same, g_gs_attr_set, g_gs_attr_same, g_gs_vbuf_bind, g_gs_buf_bind, g_st.tex_created, g_st.tex_uploads, g_st.fbo_made, g_st.views,
                            g_st.handles, g_shc_compiled, g_shd_loaded, g_shc_hit, g_pfn[PF_CFLUSH], g_pfn[PF_WAIT_SUBMIT] + g_pfn[PF_WAIT_PRESENT] + g_pfn[PF_WAIT_OTHER]};
            double d[16];
            for (int k = 0; k < 16; k++) { d[k] = (double)(v[k] - z[k]) / 300.0; z[k] = v[k]; }
            printf("nvn_glstats: per frame: guest waits for the render thread %.1f | compute read-backs (glGetNamedBufferSubData) %.1f | created: textures %.3f, uploads %.3f, framebuffers %.3f, views %.3f, bindless handles %.3f | "
                   "shader stages: built %.3f (from disk %.3f), reused %.3f | draws %.1f: same two programs as the previous draw %.1f; vertex attribute formats set %.1f, unchanged since last set %.1f; vertex buffer binds %.1f; uniform/constant buffer binds %.1f\n",
                   d[15], d[14], d[6], d[7], d[8], d[9], d[10], d[11], d[12], d[13], d[0], d[1], d[2], d[3], d[4], d[5]);
        }
    }
    rpt_end();                                   /* before the helper thread prints its line (below), as before */
    {   /* P3 round 2: the snapshot of all threads (CreateToolhelp32Snapshot) took 30-70 ms on the render thread: one long
         * frame in every 300 (hitch log, "present" scope). It is taken by a helper thread now. */
        static HANDLE ev;
        if (!ev) { ev = CreateEventA(NULL, FALSE, FALSE, NULL); CloseHandle(CreateThread(NULL, 0, pf_threads_thread, ev, 0, NULL)); }
        SetEvent(ev);
    }
}

