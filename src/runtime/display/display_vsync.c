/*
 * CerezaPC Host Display — Master VSync Clock & Refresh Pacing
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 350 lines.
 */

static int old_pacing(void) {
    if (g_old_pacing < 0) { const char *e = getenv("WT_OLD_PACING"); g_old_pacing = e && atoi(e) != 0; g_clockstat = getenv("WT_CLOCKSTAT") && atoi(getenv("WT_CLOCKSTAT")) != 0; }
    return g_old_pacing;
}
static void vsync_test_key(void);

static void pace_options(void) {
    if (g_pace_want >= 0) return;
    const char *e = getenv("WT_PACE"), *h = getenv("WT_PACE_HOLD"), *p = getenv("WT_PACE_PHASE");
    int opt = gfx_options()->present;                                  /* 0 clock, 1 on (fifo), 2 off, 3 mailbox, 4 display, 5 auto */
    g_pace_want = e ? !_stricmp(e, "display") || !_stricmp(e, "auto") : opt == 4 || opt == 5;
    g_pace_auto = e ? !_stricmp(e, "auto") : opt == 5;
    g_hold_on = h ? atoi(h) != 0 : opt != 1 && opt != 2;               /* fifo: the swapchain holds the presents itself; off: at once, by request */
    { int latency_mode(void); if (!h && latency_mode() >= 2) g_hold_on = 0; }      /* L1: latency = lowest: the frame goes to the window as soon as it is ready */
    if (p && atof(p) > 0.02 && atof(p) < 0.98) g_lock_phase = atof(p);
    int hz = gfx_pace_rate();
    __atomic_store_n(&g_pace_hz, hz, __ATOMIC_RELEASE);
    printf("display: pacing: %s %d Hz%s; a finished frame is presented %s%s%c", g_pace_want ? "locked to the display when its refresh rate is k x" : "our own clock at",
           hz, g_pace_want ? " within 1.1 % (vsync = display / auto), else our own clock" : " (vsync = clock)", g_hold_on ? "at the next tick (steady cadence)" : "as soon as it is ready",
           hz > 60 ? "; frame_rate above 60: the game is released on these ticks and its interval 0 is one tick, the guest's vsync event stays at 60 Hz" : "", 10);
}
/* vsync changed in the PC menu (pcmenu.c): the pacing is chosen again (nvn_vk makes the swapchain again for the present
 * mode). A display lock is let go when it is no longer wanted; one is taken while the game runs only if none was tried yet. */
void display_vsync_apply(void) { g_pace_want = -1; pace_options(); if (!g_pace_want) InterlockedExchange(&g_lock_k, 0); }
/* vsync thread, once the refresh is measured: lock or not */
static int pace_try_lock(void) {
    double hz = (double)g_freq.QuadPart / g_vb_period, r = (double)g_pace_hz;      /* [Recomps#1] r: 60, or frame_rate above 60 */
    int k = (int)(hz / r + 0.5);
    double per = k ? hz / k : 0, off = k ? (per - r) / r : 1;
    if (k >= 1 && k <= 8 && off > -0.011 && off < 0.011) {
        printf("display: DISPLAY LOCK: %.3f Hz = %d refresh%s per game frame: the game runs at %.3f frames per second (%+.2f %% against %d), tick %.0f %% of a refresh after every %s vblank%c", hz, k, k > 1 ? "es" : "", per, off * 100.0,
               g_pace_hz, g_lock_phase * 100.0, k == 1 ? "" : k == 2 ? "second" : "k-th", 10);
        return k;
    }
    printf("display: %.3f Hz is not k x %d Hz within 1.1 %%: our own %d.000 Hz clock paces the game (a frame is on screen %.2f refreshes on average: they cannot all be equal)%c", hz, g_pace_hz, g_pace_hz, hz / r, 10);
    return 0;
}


/* Signals the guest's vsync event 60 times per second. */
static DWORD WINAPI vsync_thread(LPVOID arg) {
    (void)arg;
    LARGE_INTEGER next;
    QueryPerformanceCounter(&next);
    if (!old_pacing()) {
        LARGE_INTEGER t0 = next, now;
        LONG64 n = 0;
        HANDLE timer = CreateWaitableTimerExW(NULL, NULL, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        int lock_tried = 0;
        LONG64 vb_last = 0;
        LONG relock_k = 0;                                                     /* finding 122: the lock a vblank gap took away, to be taken again */
        LONG64 relock_vb = 0;
        LARGE_INTEGER relock_t = {0};
        /* Finding 125. An RX 9070 player's 240 Hz panel measured 240.32 Hz at start and 236.01 at exit (variable refresh
         * suspected): under the lock the game ran ~1.7 % slow while the sound plays in real time, and the cinematics' lip
         * sync drifted. The lock's speed (ticks per second of real time) is checked over every 5 s; with vsync = auto,
         * outside 60 +-1.1 % our own clock takes over, and the lock is taken again once the vblanks come at the rate it was
         * taken at (+-0.3 %), at most 3 drops per run. vsync = display keeps the lock and says so once. */
        LONG64 dr_n = 0, dr_vb = 0;
        LARGE_INTEGER dr_t = {0}, dr_vt = {0};
        double lock_hz = 0;
        LONG drift_k = 0;                                                      /* the lock drift took away, to be taken again */
        int drift_said = 0;
        LONG64 sig60 = -1;
        int last_hz = 0;
        pace_options();
        display_perf_thread();
        for (;;) {
            int cur_hz = __atomic_load_n(&g_pace_hz, __ATOMIC_ACQUIRE);
            if (cur_hz != last_hz) {
                last_hz = cur_hz;
                t0.QuadPart = 0;
                lock_tried = 0;
                InterlockedExchange(&g_lock_k, 0);
                sig60 = cur_hz > 60 ? n * 60 / cur_hz : n;
            }
            if (g_pace_want && !lock_tried && g_vb_state == 2) {                  /* the refresh is measured: lock to it or not */
                lock_tried = 1;
                int k = pace_try_lock();
                if (k) { vb_last = g_vb_count; lock_hz = (double)g_freq.QuadPart / g_vb_period; InterlockedExchange(&g_lock_k, k); }
            }
            if (g_pace_want && !lock_tried && g_vb_state == -1) { lock_tried = 1; printf("display: no vblank source: our own %d Hz clock%c", g_pace_hz, 10); }
            if (g_lock_k) {
                LONG64 k = g_lock_k, vb_target = vb_last + k, vc, vq;
                int timeouts = 0;
                double period;
                AcquireSRWLockExclusive(&g_vb_lock);
                while (g_vb_count < vb_target && timeouts < 5) if (!SleepConditionVariableSRW(&g_vb_cv, &g_vb_lock, 20, 0)) timeouts++;
                vc = g_vb_count; vq = g_vb_qpc; period = g_vb_period;
                ReleaseSRWLockExclusive(&g_vb_lock);
                if (vc < vb_target) {                                              /* no vblank for 100 ms (display off, mode change, a stall): our clock goes on */
                    InterlockedExchange(&g_lock_k, 0);
                    QueryPerformanceCounter(&now);
                    t0.QuadPart = now.QuadPart - n * g_freq.QuadPart / g_pace_hz;
                    /* finding 122: not for the rest of the run (a player's RX 560 lost it once, 1,200 frames in, and ran 59.79 Hz
                     * against our 60.000 Hz clock from there): it is taken again after a second of regular vblanks */
                    relock_k = (LONG)k; relock_vb = vc; relock_t = now;
                    dr_t.QuadPart = 0;                                             /* finding 125: a new 5 s window once locked again */
                    if (InterlockedIncrement64(&g_lock_drops) <= 20)
                        printf("display: no vblank for 100 ms: display lock off, our own %d Hz clock goes on until the vblanks are regular again%c", g_pace_hz, 10);
                    continue;
                }
                LONG64 extra = (vc - vb_target) / k;                               /* whole game frames this thread slept through */
                vb_last = vb_target + extra * k;
                precise_wait_until(vq - (LONGLONG)((double)(vc - vb_last) * period) + (LONGLONG)(period * g_lock_phase), timer);
                if (extra) InterlockedExchangeAdd64(&g_vsync_late, extra);
                n += 1 + extra;
                t0.QuadPart = 0;
                QueryPerformanceCounter(&now);                                     /* finding 125: the lock's speed against real time */
                if (!dr_t.QuadPart) { dr_t = now; dr_n = n; }
                else if (now.QuadPart - dr_t.QuadPart >= 5 * g_freq.QuadPart) {
                    double fps = (double)(n - dr_n) * (double)g_freq.QuadPart / (double)(now.QuadPart - dr_t.QuadPart), off = fps / (double)g_pace_hz - 1.0;
                    dr_t = now; dr_n = n;
                    int out = off < -0.011 || off > 0.011;
                    if (out && !g_pace_auto) {
                        if (!drift_said) printf("display: vsync = display: the game ran at %.3f frames per second under the display lock over the last 5 s (%+.2f %% against %d; refresh %.3f Hz at the lock, %.3f now): the lock stays; vsync = auto would change to our own %d.000 Hz clock%c",
                                                fps, off * 100.0, g_pace_hz, lock_hz, (double)g_freq.QuadPart / g_vb_period, g_pace_hz, 10);
                        drift_said = 1;
                    } else if (out) {
                        LONG64 d = InterlockedIncrement64(&g_drift_drops);
                        InterlockedExchange(&g_lock_k, 0);
                        drift_k = d < 3 ? (LONG)k : 0;
                        dr_vb = g_vb_count; dr_vt = now; dr_t.QuadPart = 0;
                        printf("display: the game ran at %.3f frames per second under the display lock over the last 5 s (%+.2f %% against %d; refresh %.3f Hz at the lock, %.3f now): not within 1.1 %% (a variable refresh rate?): our own %d.000 Hz clock paces the game %s%c",
                               fps, off * 100.0, g_pace_hz, lock_hz, (double)g_freq.QuadPart / g_vb_period, g_pace_hz, drift_k ? "until the vblanks come at the lock's rate again" : "for the rest of the run (3 drops)", 10);
                    }
                }
            } else {
            if (!t0.QuadPart) { QueryPerformanceCounter(&now); t0.QuadPart = now.QuadPart - n * g_freq.QuadPart / cur_hz; }
            LONGLONG target = t0.QuadPart + (n + 1) * g_freq.QuadPart / cur_hz;       /* no accumulated rounding */
            precise_wait_until(target, timer);
            QueryPerformanceCounter(&now);
            LONG64 passed = (now.QuadPart - t0.QuadPart) * cur_hz / g_freq.QuadPart;   /* >= n + 1; more when this thread was kept off the CPU */
            if (passed < n + 1) passed = n + 1;
            if (passed > n + 1) InterlockedExchangeAdd64(&g_vsync_late, passed - (n + 1));
            n = passed;
            if (relock_k && now.QuadPart - relock_t.QuadPart >= g_freq.QuadPart) {      /* finding 122: a second since the gap or the last look */
                LONG64 vcount;
                double per;
                AcquireSRWLockExclusive(&g_vb_lock);
                vcount = g_vb_count; per = g_vb_period;
                ReleaseSRWLockExclusive(&g_vb_lock);
                double expect = per > 0 ? (double)(now.QuadPart - relock_t.QuadPart) / per : 0;
                if (expect > 0 && (double)(vcount - relock_vb) >= expect * 0.9) {      /* the vblanks came at the rate measured at start: lock again */
                    vb_last = vcount;
                    InterlockedExchange(&g_lock_k, relock_k);
                    if (InterlockedIncrement64(&g_lock_relocks) <= 20)
                        printf("display: the vblanks are regular again: display lock on (%ld refreshes per game frame)%c", (long)relock_k, 10);
                    relock_k = 0;
                } else { relock_vb = vcount; relock_t = now; }
            }
            if (drift_k && now.QuadPart - dr_vt.QuadPart >= 5 * g_freq.QuadPart) {      /* finding 125: 5 s since the drop or the last look */
                LONG64 vcount;
                AcquireSRWLockExclusive(&g_vb_lock);
                vcount = g_vb_count;
                ReleaseSRWLockExclusive(&g_vb_lock);
                double hz = (double)(vcount - dr_vb) * (double)g_freq.QuadPart / (double)(now.QuadPart - dr_vt.QuadPart), off = hz / drift_k / (double)g_pace_hz - 1.0;
                if (hz > lock_hz * 0.997 && hz < lock_hz * 1.003 && off > -0.011 && off < 0.011) {      /* the vblanks come at the lock's rate again */
                    vb_last = vcount;
                    InterlockedExchange(&g_lock_k, drift_k);
                    InterlockedIncrement64(&g_drift_relocks);
                    printf("display: the vblanks came at %.3f Hz over the last 5 s (%.3f at the lock): display lock on again (%ld refreshes per game frame)%c", hz, lock_hz, (long)drift_k, 10);
                    drift_k = 0;
                } else { dr_vb = vcount; dr_vt = now; }
            }
            }
            {   /* [Recomps#1] the guest's vsync event at 60 per second whatever the tick rate (its VSync Count Thread counts them) */
                LONG64 c60 = cur_hz > 60 ? n * 60 / cur_hz : n;
                if (g_vsync_event && c60 != sig60) { os_signal_event(g_vsync_event); InterlockedIncrement64(&g_vsync_signals); }
                sig60 = c60;
            }
            AcquireSRWLockExclusive(&g_vsync_lock);
            { LARGE_INTEGER tq; QueryPerformanceCounter(&tq); g_tick_at[n & 15] = tq.QuadPart; }      /* L1: when this tick was given */
            InterlockedExchange64(&g_vsync_n, n);
            ReleaseSRWLockExclusive(&g_vsync_lock);
            { LONG64 dt = g_defer_target; if (dt && n >= dt) nvn_front_post_present_flush(); }      /* the frame kept for this tick goes to the window now */
            WakeAllConditionVariable(&g_vsync_cv);
            vsync_test_key();
        }
    }
    for (;;) {
        next.QuadPart += g_freq.QuadPart / 60;
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        LONGLONG ms = (next.QuadPart - now.QuadPart) * 1000 / g_freq.QuadPart;
        if (ms > 0) Sleep((DWORD)ms); else next = now;
        if (g_vsync_event) { os_signal_event(g_vsync_event); InterlockedIncrement64(&g_vsync_signals); }
        vsync_test_key();
    }
}

static void vsync_test_key(void) {
    {
        /* Test aid: WT_AUTOKEY=<letter>,<first second>,<every n seconds> presses a key now and then, so a run without a person can get
         * past "press any button". Only while this window is the foreground window, so the key never reaches another program. */
        static int key = -1, first, every, tick, down;
        if (key == -1) {
            const char *e = getenv("WT_AUTOKEY");
            key = 0;
            if (e && e[0]) { key = e[0]; first = 30; every = 5; sscanf(e + 1, ",%d,%d", &first, &every); if (every < 1) every = 1; }
        }
        tick++;
        if (key && down && tick - down >= 8) { keybd_event((BYTE)key, 0, KEYEVENTF_KEYUP, 0); down = 0; }
        else if (key && !down && tick >= first * 60 && (tick - first * 60) % (every * 60) == 0 && ((tick % 600 == 0 ? (void)printf("display: test key wanted, window foreground: %d%c", GetForegroundWindow() == g_hwnd, 10) : (void)0), 1) && (GetForegroundWindow() == g_hwnd || (SetForegroundWindow(g_hwnd), GetForegroundWindow() == g_hwnd))) { keybd_event((BYTE)key, 0, 0, 0); down = tick; printf("display: test key %c pressed at frame tick %d%c", key, tick, 10); }
    }
}

