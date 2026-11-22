/*
 * CerezaPC Host Display — Vertical Blank Timing & Monitor Refresh
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 350 lines.
 */

static DWORD WINAPI vblank_thread(LPVOID arg) {
    (void)arg;
    HMODULE gdi = LoadLibraryA("gdi32.dll");
    LONG (WINAPI *open_adapter)(KmtOpenAdapterFromHdc *) = gdi ? (void *)GetProcAddress(gdi, "D3DKMTOpenAdapterFromHdc") : NULL;
    LONG (WINAPI *wait_vblank)(const KmtWaitVblank *) = gdi ? (void *)GetProcAddress(gdi, "D3DKMTWaitForVerticalBlankEvent") : NULL;
    MONITORINFOEXA mi;
    KmtOpenAdapterFromHdc oa;
    KmtWaitVblank wv;
    HDC dc = NULL;
    memset(&mi, 0, sizeof mi); mi.cbSize = sizeof mi;
    memset(&oa, 0, sizeof oa);
    if (open_adapter && wait_vblank && GetMonitorInfoA(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY), (MONITORINFO *)&mi)) dc = CreateDCA(NULL, mi.szDevice, NULL, NULL);
    oa.hDc = dc;
    if (!dc || open_adapter(&oa) != 0) { printf("display: no vblank source (D3DKMT): the refresh clock stays our own 60 Hz clock, on-screen times are not measured%c", 10); InterlockedExchange(&g_vb_state, -1); return 0; }
    wv.hAdapter = oa.hAdapter; wv.hDevice = 0; wv.VidPnSourceId = oa.VidPnSourceId;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    InterlockedExchange(&g_vb_state, 1);
    LARGE_INTEGER now;
    LONGLONG prev = 0, first[24];
    int nfirst = 0, fails = 0;
    LONGLONG gap_at = 0;                                                   /* TEST (finding 122): WT_VBLANK_GAP=<s>,<ms> = no vblank seen for <ms> once, <s> after start */
    int gap_ms = 0;
    { const char *e = getenv("WT_VBLANK_GAP"); if (e) { double s = atof(e); const char *c = strchr(e, ','); gap_ms = c ? atoi(c + 1) : 0; QueryPerformanceCounter(&now); if (s > 0 && gap_ms > 0) gap_at = now.QuadPart + (LONGLONG)(s * (double)g_freq.QuadPart); } }
    LONGLONG drift_at = 0, drift_end = 0;                                  /* TEST (finding 125): WT_VBLANK_DRIFT=<s>,<percent>[,<s long>] = from <s> after start, */
    LONG64 drift_every = 0, drift_i = 0;                                   /* one vblank in 100/<percent> is not counted, as a variable refresh rate stretches refreshes */
    { const char *e = getenv("WT_VBLANK_DRIFT"); if (e) { double s = atof(e), pc = 0, len = 0; const char *c = strchr(e, ','); if (c) { pc = atof(c + 1); c = strchr(c + 1, ','); if (c) len = atof(c + 1); }
        QueryPerformanceCounter(&now); if (s > 0 && pc > 0) { drift_every = (LONG64)(100.0 / pc + 0.5); drift_at = now.QuadPart + (LONGLONG)(s * (double)g_freq.QuadPart); if (len > 0) drift_end = drift_at + (LONGLONG)(len * (double)g_freq.QuadPart); } } }
    for (;;) {
        LONG st = wait_vblank(&wv);
        QueryPerformanceCounter(&now);
        if (gap_at && now.QuadPart >= gap_at) { gap_at = 0; printf("display: WT_VBLANK_GAP: the vblank thread stops for %d ms (a test)%c", gap_ms, 10); Sleep((DWORD)gap_ms); QueryPerformanceCounter(&now); }
        if (st != 0) { if (++fails == 20) { printf("display: the vblank wait fails (status 0x%lx): display lock off%c", (unsigned long)st, 10); InterlockedExchange(&g_vb_state, -1); return 0; } Sleep(50); prev = 0; continue; }
        fails = 0;
        LONGLONG dt = prev ? now.QuadPart - prev : 0;
        prev = now.QuadPart;
        if (drift_every && g_vb_state == 2 && now.QuadPart >= drift_at) {
            if (drift_end && now.QuadPart >= drift_end) { drift_every = 0; printf("display: WT_VBLANK_DRIFT: every vblank counted again (a test)%c", 10); }
            else { if (!drift_i) printf("display: WT_VBLANK_DRIFT: one vblank in %lld is not counted from now (a test)%c", (long long)drift_every, 10); if (++drift_i % drift_every == 0) continue; }
        }
        LONG64 steps = 1;
        if (g_vb_state == 1) {                                         /* the first 24 intervals: their median is the refresh period */
            if (dt > 0 && dt < g_freq.QuadPart / 20) first[nfirst++] = dt;
            if (nfirst == 24) {
                for (int i = 1; i < 24; i++) { LONGLONG v = first[i]; int k = i; while (k > 0 && first[k - 1] > v) { first[k] = first[k - 1]; k--; } first[k] = v; }
                AcquireSRWLockExclusive(&g_vb_lock);
                g_vb_period = (double)(first[11] + first[12]) / 2.0;
                ReleaseSRWLockExclusive(&g_vb_lock);
                printf("display: monitor %s: refresh measured %.3f Hz (median of 24 vblank intervals: %.3f ms, shortest %.3f, longest %.3f)%c", mi.szDevice, (double)g_freq.QuadPart / g_vb_period,
                       g_vb_period * 1000.0 / (double)g_freq.QuadPart, (double)first[0] * 1000.0 / (double)g_freq.QuadPart, (double)first[23] * 1000.0 / (double)g_freq.QuadPart, 10);
                InterlockedExchange(&g_vb_state, 2);
            }
        } else if (dt > 0) {
            double r = (double)dt / g_vb_period;
            steps = (LONG64)(r + 0.5);
            if (steps < 1) steps = 1;
            if (steps <= 4 && r / (double)steps > 0.9 && r / (double)steps < 1.1) g_vb_period += ((double)dt / (double)steps - g_vb_period) * 0.01;      /* slow average: the long-run period */
        }
        AcquireSRWLockExclusive(&g_vb_lock);
        g_vb_count += steps;
        g_vb_qpc = now.QuadPart;
        ReleaseSRWLockExclusive(&g_vb_lock);
        WakeAllConditionVariable(&g_vb_cv);
    }
}

/* Render thread, after it has stored the kept present: 1 = the tick came meanwhile, present now. (The vsync thread looks
 * at g_defer_target AFTER it has published the tick, this looks at the tick AFTER the target is set: one of the two sees it.) */
double display_refresh_hz(void) { return g_vb_state == 2 && g_vb_period > 0 ? (double)g_freq.QuadPart / g_vb_period : 0.0; }      /* [witchtime] nvn_vk_fg.c: the display's measured rate, 0 = not known */

