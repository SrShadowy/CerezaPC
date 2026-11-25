/*
 * CerezaPC Host Display — Frame Telemetry, Latency Tracking & Statistics
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 350 lines.
 */

/* WT_CLOCKSTAT=1: per 600 presented frames, the real time, the vsync signals sent, the refreshes the game counted
 * (600 = one step per presented frame) and the refreshes this thread slept through. */
static LONG64 g_cs_steps, g_cs_hist[4];      /* game steps (1 + refreshes skipped) and the histogram of "refreshes counted since the last present" 0, 1, 2, 3+ */
/* nvn_gl.c, at nvnWindowAcquireTexture: the game's window object is the index pointer - 0x30; + 0x138 = refreshes its
 * VSync Count Thread has counted, + 0x140 = the count at its previous present. Right after this call the game computes
 * steps = max(count - last, 1) and then stores last = count. */
void display_clock_sample(uint64_t index_ptr) {
    if (index_ptr) g_wnd_count_addr = index_ptr - 0x30 + 0x138;      /* session 13 (track V): known at normal speed too, for the wait below */
    if (!g_clockstat || !index_ptr) return;
    uint64_t count = rd64(index_ptr - 0x30 + 0x138), last = rd64(index_ptr - 0x30 + 0x140);
    LONG64 d = (LONG64)(count - last);
    g_cs_steps += d > 1 ? d : 1;
    g_cs_hist[d <= 0 ? 0 : d >= 3 ? 3 : d]++;
}
static void clock_stat(LONG64 n, LARGE_INTEGER now) {
    static LARGE_INTEGER t_last; static LONG64 sig_last, late_last, steps_last, h_last[4];
    if (!g_clockstat || n % 600) return;
    LONG64 sig = g_vsync_signals, late = g_vsync_late;
    if (t_last.QuadPart) printf("clock: frames %lld-%lld real %.3f s, vsync signals %lld (%.2f Hz), game steps %lld = %.2f s of match time, refreshes counted between presents 0:%lld 1:%lld 2:%lld 3+:%lld, slept through by the vsync thread %lld%c", (long long)(n - 600), (long long)n,
        (double)(now.QuadPart - t_last.QuadPart) / (double)g_freq.QuadPart, (long long)(sig - sig_last), (double)(sig - sig_last) * (double)g_freq.QuadPart / (double)(now.QuadPart - t_last.QuadPart), (long long)(g_cs_steps - steps_last), (double)(g_cs_steps - steps_last) / 60.0,
        (long long)(g_cs_hist[0] - h_last[0]), (long long)(g_cs_hist[1] - h_last[1]), (long long)(g_cs_hist[2] - h_last[2]), (long long)(g_cs_hist[3] - h_last[3]), (long long)(late - late_last), 10);
    t_last = now; sig_last = sig; late_last = late; steps_last = g_cs_steps; memcpy(h_last, g_cs_hist, sizeof h_last);
}
/* New pacing, part 1 (nvnQueuePresentTexture, after the frame is in the window): decides the refresh that shows it. */
static void frame_queued(void) {
    static LARGE_INTEGER second_start;
    static LONG64 second_frames;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!second_start.QuadPart) second_start = now;
    LONG64 n = InterlockedIncrement64(&g_frames);
    second_frames++;
    {   /* session 14: the game's thread on the performance cores (set once), and where it is seen at each present */
        static DWORD tid;
        if (tid != GetCurrentThreadId()) { tid = GetCurrentThreadId(); display_perf_thread(); }
        if (g_pc_n > 0) { g_pc_frames++; if (g_cpu_class[GetCurrentProcessorNumber() & 255] < g_class_max) g_pc_frames_slow++; }
    }
    if (InterlockedExchange(&g_planned, 0)) {                      /* session 14: decided before the present (display_present_plan) */
        LONG64 held = InterlockedExchange64(&g_hold_ticks, 0);
        if (held) nvn_pf_pace(held);                               /* the hold of the finished frame is pacing time (it replaces the wait after the present) */
    } else {
    LONG64 at = g_vsync_n + 1, iv = eff_interval();
    if (!iv) at = g_vsync_n;                                       /* interval 0: shown at once, nobody waits */
    else if (at < g_latch + iv) at = g_latch + iv;
    g_latch = at;
    InterlockedExchange(&g_latch_pending, iv != 0);
    }
    clock_stat(n, now);
    {   /* TEST ONLY, WT_FRAMELOG=<k>: a line "frame-mark: <n>" every k presented frames, to place log events in game frames */
        static int every = -1;
        if (every < 0) { const char *e = getenv("WT_FRAMELOG"); every = e ? atoi(e) : 0; }
        if (every > 0 && n % every == 0) printf("frame-mark: %lld%c", (long long)n, 10);
        g_prof15_frame = n;                                                              /* prof15.c (WT_PROF15, test only): presented frames, to turn CPU time into ms per frame */
    }
    if ((now.QuadPart - second_start.QuadPart) >= g_freq.QuadPart) {
        char title[160];
        if (g_lockstep) printf("speed: frame %lld, %lld frames presented in the last %.2f s (%.1f per second)%c", (long long)n, (long long)second_frames,
                               (double)(now.QuadPart - second_start.QuadPart) / (double)g_freq.QuadPart, (double)second_frames * (double)g_freq.QuadPart / (double)(now.QuadPart - second_start.QuadPart), 10);
        if (gfx_options()->overlay && second_frames) {       /* track O: frame_time_overlay = on */
            double ms = (double)(now.QuadPart - second_start.QuadPart) * 1000.0 / (double)g_freq.QuadPart / (double)second_frames;
            printf("frame-time: %.2f ms per frame over the last second (%lld frames)\n", ms, (long long)second_frames);
            snprintf(title, sizeof title, "%s - frame %lld - %lld fps - %.2f ms per frame", g_title, (long long)n, (long long)second_frames, ms);
        } else
        snprintf(title, sizeof title, "%s - frame %lld - %lld fps", g_title, (long long)n, (long long)second_frames);
        SetWindowTextA(g_hwnd, title);
        second_frames = 0;
        second_start = now;
    }
}

/* ---- Track L1 (input latency), 2026-10-14.
 * (1) WT_L1=1, TEST ONLY: per presented game frame, on the host's clock: the game's release from its wait for the window
 *     texture (display_wait_refresh), player 1's pad poll (nnhid.c), the present call (display_present_plan), the frame
 *     READY on the render thread (recorded and submitted: display_present_defer), vkQueuePresentKHR (display_present_done)
 *     and the display's vblank that follows it (the "shown" model of session 14: the first refresh that can show it).
 *     Percentiles over fight frames at exit (`l1-stage:` lines); `l1-press:` / `l1-after:` lines for every new press of
 *     player 1 in a fight (the injected press of the sequence) with the next presents.
 * (2) latency = normal | low | lowest (graphics.ini; WT_LATENCY=0|1|2 or the names wins):
 *     low: the game is released from its wait LATER than the tick, by D = tick period - (largest release-to-ready time of
 *          the last 64 frames + margin), so that it reads the pad as late as the frame can still be ready for the next
 *          tick; the present stays at the tick (display lock and cadence unchanged). The refresh count the game reads is
 *          the same (the tick was given; only the moment the game goes on moves), so its logic steps do not change.
 *          A late frame that had been delayed sets D to 0 for 60 frames (one late without a delay is not ours). WT_LATENCY_MARGIN=<ms> (default 2.0).
 *     lowest: low + the frame is presented as soon as it is ready (no hold for the tick, as vsync = off does). */
static int g_lat_mode = -1, g_l1 = -1;
static double g_lat_margin = 3.0;
static volatile LONG g_lat_backoff;
static LONG64 g_lat_r[256];                  /* release -> ready of the last 256 frames (QPC ticks) */
static LONG64 g_lat_near;                    /* round 2: frames ready less than 2 ms before their tick while delayed */
static volatile LONG g_lat_ri;
static volatile LONG64 g_lat_release, g_lat_d_sum, g_lat_d_n, g_lat_waits, g_lat_last_d, g_lat_backoffs;
int gfx_latency(void);                       /* gfx_options.c: graphics.ini latency = normal 0 | low 1 | lowest 2 */
int latency_mode(void) {
    if (g_lat_mode < 0) {
        const char *e = getenv("WT_LATENCY"), *m = getenv("WT_LATENCY_MARGIN");
        g_lat_mode = e ? (!_stricmp(e, "lowest") ? 2 : !_stricmp(e, "low") ? 1 : !_stricmp(e, "normal") ? 0 : atoi(e)) : gfx_latency();
        if (g_lat_mode < 0 || g_lat_mode > 2) g_lat_mode = 0;
        if (m && atof(m) >= 0.0) g_lat_margin = atof(m);
        g_l1 = getenv("WT_L1") && atoi(getenv("WT_L1"));
        printf("display: latency = %s%s (margin %.1f ms)%c", g_lat_mode == 2 ? "lowest" : g_lat_mode == 1 ? "low" : "normal",
               g_lat_mode ? ": the game is released late in the frame so that it reads the pad just in time for the next tick" : "", g_lat_margin, 10);
    }
    return g_lat_mode;
}
typedef struct { LONG64 release, poll, call, ready, qp, shown, n, fight_ticks; int polls, press; } L1Frame;
static L1Frame g_l1_ring[64], g_l1_cur;
static volatile LONG64 g_l1_wr, g_l1_rd;
static volatile LONG64 g_l1_poll_qpc, g_l1_polls, g_l1_ticks;
static volatile LONG g_l1_press;             /* a new press was seen at a poll since the last present call */
static LONG64 g_l1_press_qpc, g_l1_press_left, g_l1_press_n;
#define L1_BINS 1000                         /* 0.1 ms bins up to 100 ms */
#define L1_ST 7
static LONG64 g_l1_hist[L1_ST][L1_BINS + 1], g_l1_cnt[L1_ST];
static double g_l1_sum[L1_ST], g_l1_max[L1_ST];
static const char *const k_l1_name[L1_ST] = {"release -> poll", "poll -> present call", "present call -> ready (render thread)", "ready -> vkQueuePresentKHR (hold)",
                                             "vkQueuePresentKHR -> next vblank", "poll -> next vblank after the present (TOTAL of our pipeline)", "tick -> release (latency mode delay)"};
static void l1_add(int k, LONG64 a, LONG64 b) {
    if (!a || !b) return;
    double ms = (double)(b - a) * 1000.0 / (double)g_freq.QuadPart;
    if (ms < 0) return;
    int bin = (int)(ms * 10.0); if (bin > L1_BINS) bin = L1_BINS;
    g_l1_hist[k][bin]++; g_l1_cnt[k]++; g_l1_sum[k] += ms; if (ms > g_l1_max[k]) g_l1_max[k] = ms;
}
static volatile LONG g_l1_trace_left, g_l1_trace_done;
static LONG64 g_l1_trace_t0;
int display_l1_trace(void) { return g_l1_trace_left > 0; }
double display_l1_ms(void) { LARGE_INTEGER n; QueryPerformanceCounter(&n); return (double)(n.QuadPart - g_l1_trace_t0) * 1000.0 / (double)g_freq.QuadPart; }
void display_l1_poll(uint64_t buttons, long long fight_ticks, long long poll) {
    static uint64_t prev;
    LARGE_INTEGER now;
    latency_mode();
    QueryPerformanceCounter(&now);
    g_l1_poll_qpc = now.QuadPart; g_l1_polls++; g_l1_ticks = fight_ticks;
    if (g_l1_trace_left > 0) printf("l1-trace: %+8.2f %-26s POLL player 1 buttons %llx, fight ticks %lld%c", display_l1_ms(), "(poll)", (unsigned long long)buttons, fight_ticks, 10);
    if (g_l1 && fight_ticks > 0 && buttons && !(prev & buttons)) {
        unsigned long nvn_front_present_tid(void);
        printf("l1-press: window refresh count %llu; player 1 poll %lld (fight-frame ticks %lld, presented frames %lld, poll thread %lu, presenting thread %lu): buttons %llx, %.2f ms after the game's release%c", (unsigned long long)(g_wnd_count_addr ? rd64(g_wnd_count_addr) : 0), poll, fight_ticks, (long long)g_frames, GetCurrentThreadId(), nvn_front_present_tid(),
               (unsigned long long)buttons, g_lat_release ? (double)(now.QuadPart - g_lat_release) * 1000.0 / (double)g_freq.QuadPart : -1.0, 10);
        g_l1_press_qpc = now.QuadPart; g_l1_press_left = 6; g_l1_press_n = 0;
        if (!g_l1_trace_done && getenv("WT_L1_TRACE")) { g_l1_trace_done = 1; g_l1_trace_t0 = now.QuadPart; InterlockedExchange(&g_l1_trace_left, 7); }
        InterlockedExchange(&g_l1_press, 1);
    }
    prev = buttons;
}
/* L1 early present (nvn_gl.c l1_early_present): called at the start of the game's wait for the window texture. Also counts
 * the game's submissions between that wait and its present (must be 0 for the early present to show the whole picture). */
static volatile LONG g_l1_waited, g_l1_subs_now;
static LONG64 g_l1_chk_frames, g_l1_chk_bad, g_l1_chk_subs, g_l1_early_skips;
static int g_l1_early = -1;
int display_l1_early(void) {
    if (g_l1_early < 0) { const char *e = getenv("WT_L1_EARLY"); latency_mode(); g_l1_early = e && atoi(e) != 0;      /* TEST ONLY: 1 game submission comes after the wait in every frame (l1-submit), so the picture is NOT complete there */ printf("display: early present %s%c", g_l1_early ? "ON: the picture the game finished before its wait goes to the window at the tick it waits for" : "off", 10); }
    g_l1_subs_now = 0;
    InterlockedExchange(&g_l1_waited, 1);
    return g_l1_early;
}
int display_l1_pipe_default(void) { return 1; }      /* L1 round 4: pipe ON by default (coordinator 2026-10-14); WT_L1_PIPE=0 = the old path */
void display_l1_submit(void) { if (g_l1_waited) InterlockedIncrement(&g_l1_subs_now); }
void display_l1_early_skip(void) { g_l1_early_skips++; }
/* game thread, display_present_plan */
static void l1_plan(int late) {
    if (g_l1_trace_left > 0) { printf("l1-trace: %+8.2f present call planned (frames left %ld)%c", display_l1_ms(), (long)g_l1_trace_left, 10); InterlockedDecrement(&g_l1_trace_left); }
    if (InterlockedExchange(&g_l1_waited, 0)) { g_l1_chk_frames++; if (g_l1_subs_now) { g_l1_chk_bad++; g_l1_chk_subs += g_l1_subs_now; } }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (late && g_lat_mode > 0) { InterlockedExchange(&g_lat_backoff, 300); g_lat_backoffs++; }      /* round 2: ANY late frame: no delay for 300 frames (a spike tends to come with others) */
    L1Frame f;
    memset(&f, 0, sizeof f);
    f.release = g_lat_release; f.poll = g_l1_poll_qpc; f.call = now.QuadPart; f.n = g_frames + 1; f.polls = (int)InterlockedExchange64(&g_l1_polls, 0); f.fight_ticks = g_l1_ticks;
    f.press = InterlockedExchange(&g_l1_press, 0);
    if (f.poll && f.poll < f.release) f.poll = 0;                  /* no poll since the release: the frame did not read the pad after it */
    g_l1_ring[g_l1_wr & 63] = f;
    InterlockedIncrement64(&g_l1_wr);
}
/* render thread, display_present_defer: the frame is recorded and submitted */
static void l1_ready(LONG64 tgt) {
    int late = 0;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (g_l1_wr - g_l1_rd > 4) g_l1_rd = g_l1_wr - 1;               /* lost step (first-run screen, a movie): resynchronise */
    if (g_l1_rd >= g_l1_wr) { memset(&g_l1_cur, 0, sizeof g_l1_cur); return; }
    g_l1_cur = g_l1_ring[g_l1_rd & 63];
    InterlockedIncrement64(&g_l1_rd);
    g_l1_cur.ready = now.QuadPart;
    (void)late;
    if (g_lat_mode > 0 && tgt && g_lat_last_d > 0) {      /* round 2: a NEAR miss of a delayed frame (ready < 2 ms before its tick): no delay for 120 frames */
        LONG64 n = g_vsync_n, t = g_tick_at[n & 15];
        double per = g_lock_k ? (double)g_lock_k * g_vb_period : (double)g_freq.QuadPart / (double)g_pace_hz;
        if (t && (double)t + (double)(tgt - n) * per - (double)now.QuadPart < 2.0 * (double)g_freq.QuadPart / 1000.0) { if (g_lat_backoff < 120) InterlockedExchange(&g_lat_backoff, 120); g_lat_near++; }
    }
    if (g_l1_cur.release && now.QuadPart > g_l1_cur.release && now.QuadPart - g_l1_cur.release < g_freq.QuadPart / 10) {
        LONG i = InterlockedIncrement(&g_lat_ri);
        g_lat_r[i & 255] = now.QuadPart - g_l1_cur.release;
    }
}
/* render thread, display_present_done: vkQueuePresentKHR returned; shown = QPC of the vblank after it */
static void l1_done(int fight, LONG64 shown) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    L1Frame *f = &g_l1_cur;
    if (!f->call) return;
    f->qp = now.QuadPart; f->shown = shown;
    if (fight && g_l1) {
        l1_add(0, f->release, f->poll); l1_add(1, f->poll, f->call); l1_add(2, f->call, f->ready); l1_add(3, f->ready, f->qp); l1_add(4, f->qp, f->shown); l1_add(5, f->poll, f->shown);
    }
    if (g_l1 && g_l1_press_left > 0) {
        double fq = (double)g_freq.QuadPart / 1000.0, p = (double)g_l1_press_qpc;
        printf("l1-after: present %lld after the press poll (game frame %lld, fight ticks %lld, polls %d%s): release %+.2f, poll %+.2f, present call %+.2f, ready %+.2f, vkQueuePresentKHR %+.2f, next vblank %+.2f ms%c",
               (long long)g_l1_press_n, (long long)f->n, (long long)f->fight_ticks, f->polls, f->press ? ", THE PRESS POLL" : "", ((double)f->release - p) / fq, f->poll ? ((double)f->poll - p) / fq : -999.0,
               ((double)f->call - p) / fq, ((double)f->ready - p) / fq, ((double)f->qp - p) / fq, ((double)f->shown - p) / fq, 10);
        if (f->press || g_l1_press_n) { g_l1_press_n++; g_l1_press_left--; }
    }
    f->call = 0;
}
/* game thread, end of display_wait_refresh (normal speed): latency = low / lowest delays the release */
static void lat_release(void) {
    static HANDLE timer;
    LARGE_INTEGER now;
    latency_mode();
    if (g_lat_mode > 0 && !g_lockstep) {
        LONG64 n = g_vsync_n, t = g_tick_at[n & 15];
        double per = g_lock_k ? (double)g_lock_k * g_vb_period : (double)g_freq.QuadPart / (double)g_pace_hz;
        g_lat_last_d = 0;
        if (g_lat_backoff > 0) InterlockedDecrement(&g_lat_backoff);
        else if (t && n == g_latch && g_lat_ri >= 256) {
            LONG64 mx = 0;
            for (int i = 0; i < 256; i++) if (g_lat_r[i] > mx) mx = g_lat_r[i];
            double d = per - (double)mx - g_lat_margin * (double)g_freq.QuadPart / 1000.0, dmax = per - 4.0 * (double)g_freq.QuadPart / 1000.0;
            if (d > dmax) d = dmax;
            if (d > (double)g_freq.QuadPart / 2000.0) {
                if (!timer) timer = CreateWaitableTimerExW(NULL, NULL, 0x00000002, TIMER_ALL_ACCESS);
                precise_wait_until(t + (LONG64)d, timer);
                g_lat_d_sum += (LONG64)d; g_lat_d_n++; g_lat_last_d = (LONG64)d;
            }
        }
        g_lat_waits++;
    }
    QueryPerformanceCounter(&now);
    g_lat_release = now.QuadPart;
    if (g_l1 && g_tick_at[g_vsync_n & 15]) l1_add(6, g_tick_at[g_vsync_n & 15], now.QuadPart);
}
static void l1_report(FILE *out) {
    latency_mode();
    fprintf(out, "l1-submit: frames whose present followed a wait for the window texture: %lld; of them with submissions of the game BETWEEN the wait and the present: %lld (%lld submissions)%s; early presents used by the game's present: %lld\n", (long long)g_l1_chk_frames, (long long)g_l1_chk_bad, (long long)g_l1_chk_subs,
            g_l1_chk_bad ? " (an early present would miss them)" : " (the picture is complete when the wait begins)", (long long)g_l1_early_skips);
    { void nvn_l1_report(FILE *out); nvn_l1_report(out); }
    if (g_lat_mode) fprintf(out, "l1: latency = %s: release delayed in %lld of %lld waits, mean delay %.2f ms, late frames (then 300 frames without) %lld, near misses (then 120 without) %lld\n", g_lat_mode == 2 ? "lowest" : "low", (long long)g_lat_d_n, (long long)g_lat_waits,
                            g_lat_d_n ? (double)g_lat_d_sum / (double)g_lat_d_n * 1000.0 / (double)g_freq.QuadPart : 0.0, (long long)g_lat_backoffs, (long long)g_lat_near);
    if (!g_l1) return;
    for (int k = 0; k < L1_ST; k++) {
        if (!g_l1_cnt[k]) continue;
        double q[4] = {0.5, 0.95, 0.99, 0}; double v[3] = {0, 0, 0};
        for (int j = 0; j < 3; j++) { LONG64 want = (LONG64)(q[j] * (double)g_l1_cnt[k]), acc = 0; for (int b = 0; b <= L1_BINS; b++) { acc += g_l1_hist[k][b]; if (acc > want) { v[j] = (b + 0.5) / 10.0; break; } } }
        fprintf(out, "l1-stage: %-62s fight frames %6lld: mean %6.2f ms, median %6.2f, 95 %% %6.2f, 99 %% %6.2f, max %6.2f\n", k_l1_name[k], (long long)g_l1_cnt[k], g_l1_sum[k] / (double)g_l1_cnt[k], v[0], v[1], v[2], g_l1_max[k]);
    }
}

/* Render thread, right after vkQueuePresentKHR returned: what the screen gets (see the comment at the top). */
static void pace_stat_line(FILE *out, const char *what, int i, int since) {
    LONG64 n = g_ps[i].n - (since ? g_ps_last[i].n : 0), h[PS_HIST];
    double sum = g_ps[i].sum - (since ? g_ps_last[i].sum : 0), sum2 = g_ps[i].sum2 - (since ? g_ps_last[i].sum2 : 0);
    if (n < 2) return;
    for (int k = 0; k < PS_HIST; k++) h[k] = g_ps[i].hist[k] - (since ? g_ps_last[i].hist[k] : 0);
    double mean = sum / (double)n, var = sum2 / (double)n - mean * mean, per = g_vb_period * 1000.0 / (double)g_freq.QuadPart;
    LONG64 mode = 0;
    for (int k = 1; k < PS_HIST; k++) if (h[k] > h[mode]) mode = k;
    fprintf(out, "display-timing: %s: %lld frames; on screen for 0 / 1 / 2 / 3 / 4 / 5+ refreshes (%.2f ms each): %lld / %lld / %lld / %lld / %lld / %lld = %.2f %% of the frames NOT on screen for the usual %lld; time between presents: mean %.3f ms, standard deviation %.3f ms%s",
            what, (long long)n, per, (long long)h[0], (long long)h[1], (long long)h[2], (long long)h[3], (long long)h[4], (long long)h[5], 100.0 * (double)(n - h[mode]) / (double)n, (long long)mode, mean, var > 0 ? sqrt(var) : 0.0, since ? "" : "");
    if (!since) fprintf(out, ", shortest %.2f, longest %.2f ms", g_ps[i].mn, g_ps[i].mx);
    fputc(10, out);
}

void display_report(FILE *out) {
    fprintf(out, "\ndisplay: %lld frames presented\n", (long long)g_frames);
    fprintf(out, "display: %s; %lld vsync signals, %lld refreshes slept through by the vsync thread\n", old_pacing() ? "old pacing (WT_OLD_PACING=1: two clocks)" : "one refresh clock", (long long)g_vsync_signals, (long long)g_vsync_late);
    if (g_pc_n > 0) fprintf(out, "display: the game's thread was on an EFFICIENCY core at %lld of %lld presents (%s)\n", (long long)g_pc_frames_slow, (long long)g_pc_frames, g_pc_on ? "performance cores asked for" : "WT_PCORES=0: left to the system");
    if (g_vb_state == 2) {
        fprintf(out, "display: refresh %.3f Hz measured; %s (ticks for %d fps); presents held for their tick %lld, late frames presented at once %lld; display lock lost after a vblank gap %lld times, taken again %lld times; dropped because the refresh drifted %lld times, taken again %lld times\n", (double)g_freq.QuadPart / g_vb_period,
                g_lock_k ? "DISPLAY LOCK (the tick is the display's vblank)" : "our own clock", g_pace_hz, (long long)g_hold_n, (long long)g_hold_late, (long long)g_lock_drops, (long long)g_lock_relocks,
                (long long)g_drift_drops, (long long)g_drift_relocks);
        pace_stat_line(out, "all frames", 0, 0);
        pace_stat_line(out, "fight frames", 1, 0);
        fprintf(out, "display-timing: presents by tenth of a refresh after the vblank before them: %lld %lld %lld %lld %lld %lld %lld %lld %lld %lld\n", (long long)g_ps_phase[0], (long long)g_ps_phase[1], (long long)g_ps_phase[2], (long long)g_ps_phase[3],
                (long long)g_ps_phase[4], (long long)g_ps_phase[5], (long long)g_ps_phase[6], (long long)g_ps_phase[7], (long long)g_ps_phase[8], (long long)g_ps_phase[9]);
    } else {                                               /* no vblank measured (macOS, a hidden window): the ticks are the program's clock */
        fprintf(out, "display: our own clock (ticks for %d fps); presents held for their tick %lld, late frames presented at once %lld\n", g_pace_hz, (long long)g_hold_n, (long long)g_hold_late);
        pace_stat_line(out, "all frames", 0, 0);
        pace_stat_line(out, "fight frames", 1, 0);
    }
    l1_report(out);
    nvn_vk_report(out);
}

