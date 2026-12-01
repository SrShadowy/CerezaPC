/* nn::os scheduling: SleepThread / YieldThread with the console's timer resolution, the mapping of nn::os priorities
 * to the host's, and the opt-in console core model (WT_OS_CONSOLE_CORES). Contract: os_threads_internal.h. */
#include "os_threads_internal.h"

DWORD os_ns_to_ms(int64_t ns) { return ns <= 0 ? 0 : (DWORD)((ns + 999999) / 1000000); }

/* nn::os::SleepThread takes nanoseconds and the console's timer is good to a few microseconds. Sleep() counts whole
 * milliseconds on a 1 ms (or 15.6 ms) grid, so the wait runs on a high-resolution waitable timer (100 ns units,
 * Windows 10 1803 and later); Sleep() is only the fallback. A zero or negative span yields, as on the console. */
static void sleep_ns(int64_t ns) {
    static _Thread_local HANDLE timer;
    static _Thread_local int no_timer;
    LARGE_INTEGER due;
    if (ns <= 0) { SwitchToThread(); return; }
    /* [Recomps#1] a short sleep yields until its deadline instead of arming the timer: a waitable timer, even a
     * high-resolution one, does not wake before ~0.5 ms, and Bayonetta 2's job system joins its workers with
     * `while (pending > 0) nn::os::SleepThread(1 ns)` [0x7100ead0fc]: on the console a reschedule of a few us, here
     * 0.5 ms or more per check of the counter (finding 78). WT_SHORT_SLEEP_US=0 restores the timer for every sleep. */
    {
        static int short_us = -1;
        if (short_us < 0) { const char *e = getenv("WT_SHORT_SLEEP_US"); short_us = e ? atoi(e) : 200; }
        if (ns <= (int64_t)short_us * 1000) {
            static LARGE_INTEGER qf;
            LARGE_INTEGER s0, now;
            if (!qf.QuadPart) QueryPerformanceFrequency(&qf);
            QueryPerformanceCounter(&s0);
            LONGLONG end = s0.QuadPart + (LONGLONG)((double)ns * (double)qf.QuadPart / 1e9) + 1;
            do { if (!SwitchToThread()) YieldProcessor(); QueryPerformanceCounter(&now); } while (now.QuadPart < end);
            return;
        }
    }
    if (!timer && !no_timer) {
        timer = CreateWaitableTimerExW(NULL, NULL, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
        if (!timer) no_timer = 1;
    }
    due.QuadPart = -((ns + 99) / 100);
    /* Session 8, WT_SLEEP_LOG=1: a line for every sleep that lasted 2 ms longer than asked (first 200). */
    static int lg = -1; static LONG nl;
    if (lg < 0) lg = getenv("WT_SLEEP_LOG") && atoi(getenv("WT_SLEEP_LOG"));
    int probe = getenv("WT_TIMING_PROBE") != NULL;
    LARGE_INTEGER q0, q1, fq;
    if (lg || probe) QueryPerformanceCounter(&q0);
    if (!timer || !SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) Sleep(os_ns_to_ms(ns));
    else WaitForSingleObject(timer, INFINITE);
    if (probe) {
        extern long long display_probe_frame(void);
        long long fr = display_probe_frame();
        if (fr >= 174 && fr <= 180) {
            QueryPerformanceCounter(&q1); QueryPerformanceFrequency(&fq);
            double ms = (double)(q1.QuadPart - q0.QuadPart) * 1000.0 / (double)fq.QuadPart;
            if (ms >= 1.5) {
                printf("[PROBE-SLEEP] fr=%lld thr=%s asked=%.2f slept=%.2f\n",
                       fr, guest_thread_name_of(GetCurrentThreadId()) ?: "?", (double)ns / 1e6, ms);
                fflush(stdout);
            }
        }
    }
    if (lg) {
        extern long long nvn_front_frame_next(void);
        QueryPerformanceCounter(&q1); QueryPerformanceFrequency(&fq);
        double ms = (double)(q1.QuadPart - q0.QuadPart) * 1000.0 / (double)fq.QuadPart, asked = (double)ns / 1e6;
        {   /* per thread and frame: how many sleeps, asked and slept in all; a line when a frame after 1900 had over 8 ms of them */
            static _Thread_local long long fr0, cnt; static _Thread_local double a_sum, s_sum, a_max; static LONG nf;
            long long fr = nvn_front_frame_next();
            if (fr != fr0) {
                if (fr0 > 1900 && s_sum > 8.0 && InterlockedIncrement(&nf) <= 300) printf("sleep_log: frame %lld, thread %lu: %lld sleeps in the frame, asked %.3f ms in all (longest asked %.3f), slept %.3f ms\n", fr0, (unsigned long)GetCurrentThreadId(), cnt, a_sum, a_max, s_sum);
                fr0 = fr; cnt = 0; a_sum = s_sum = a_max = 0;
            }
            cnt++; a_sum += asked; s_sum += ms; if (asked > a_max) a_max = asked;
        }
        if (ms > asked + 2.0 && InterlockedIncrement(&nl) <= 600) { printf("sleep_log: frame %lld, thread %lu: asked %.3f ms, slept %.3f ms (%s)\n", nvn_front_frame_next(), (unsigned long)GetCurrentThreadId(), asked, ms, timer ? "high-resolution timer" : "Sleep"); fflush(stdout); }
    }
}

/* nn::os thread priorities run from 0 (highest) to 31 (lowest), 16 is the default; the application's main thread
 * starts at the priority of its NPDM (44 - 28 = 16 in nn::os terms). Windows has seven levels per process class:
 * the order is kept, the spacing is not. */
/* Console scheduling model, OPT-IN: WT_OS_CONSOLE_CORES=1 (bounded round 2026-10-09). What the game asks of nn::os in a
 * match (os_thread_report, the list at the end of every run): every thread is created on ONE core of the console's
 * three (mask 1, 2 or 4) except four with mask 7, at the priorities 1, 8, 9, 15, 16, 23 and 31, and the console runs on
 * each core only the highest-priority ready thread of that core. With the switch on:
 *   - three host processors stand for the console's cores 0..2 and every guest thread's affinity is its nn::os core mask
 *     mapped onto them (set at StartThread and at every SetThreadCoreMask), so two threads the console keeps on one core
 *     never run at the same time here either;
 *   - six priority levels instead of five (<= 4, 5..8, 9..15, 16, 17..27, 28..31), Windows' dynamic priority boost off:
 *     the order of the seven values the game uses is kept except 9 against 15;
 *   - GetCurrentCoreNumber / GetCurrentProcessorNumber answer the core the thread is really on.
 * NOT the console's scheduler all the same: Windows time-slices equal priorities, other processes of the PC take the
 * three processors too, and host-side threads (graphics driver, audio device, movie decoding) are not part of it.
 * Off by default: three pinned processors on a busy PC cost frame rate (measured in the round: see R6_fake_audit.md). */
static int g_cc = -1;
static DWORD_PTR g_cc_core[3];
int os_console_cores(void) {
    if (g_cc < 0) {
        int n = 0, on = 0;
        if (getenv("WT_OS_CONSOLE_CORES")) {
            DWORD_PTR proc = 0, sys = 0;
            GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys);
            for (int b = (int)(sizeof(DWORD_PTR) * 8) - 1; b >= 0 && n < 3; b--)      /* from the top, every second processor: not two hardware threads of one core */
                if (proc >> b & 1) { g_cc_core[n++] = (DWORD_PTR)1 << b; b--; }
            on = n == 3;
            printf("nn::os: console core model %s (WT_OS_CONSOLE_CORES): host processor masks %llx %llx %llx for cores 0 1 2\n", on ? "ON" : "NOT possible (fewer than 3 usable processors)",
                   (unsigned long long)g_cc_core[0], (unsigned long long)g_cc_core[1], (unsigned long long)g_cc_core[2]);
        }
        g_cc = on;
    }
    return g_cc;
}
void os_apply_sched(HANDLE h, uint64_t core_mask) {
    DWORD_PTR m = 0;
    if (!os_console_cores() || !h) return;
    for (int i = 0; i < 3; i++) if (core_mask >> i & 1) m |= g_cc_core[i];
    SetThreadAffinityMask(h, m ? m : g_cc_core[0]);
    SetThreadPriorityBoost(h, TRUE);
}
int os_host_priority(int prio) {
    if (os_console_cores()) {
        if (prio <= 4) return THREAD_PRIORITY_TIME_CRITICAL;
        if (prio <= 8) return THREAD_PRIORITY_HIGHEST;
    }
    if (prio <= 4) return THREAD_PRIORITY_HIGHEST;
    if (prio <= 15) return THREAD_PRIORITY_ABOVE_NORMAL;
    if (prio == 16) return THREAD_PRIORITY_NORMAL;
    if (prio <= 27) return THREAD_PRIORITY_BELOW_NORMAL;
    return THREAD_PRIORITY_LOWEST;
}
/* GetCurrentCoreNumber under the console core model: the core the thread is on now, as the console answers */
int os_console_core_now(void) {
    if (!os_console_cores()) return -1;
    DWORD_PTR here = (DWORD_PTR)1 << GetCurrentProcessorNumber();
    for (int i = 0; i < 3; i++) if (g_cc_core[i] == here) return i;
    return -1;
}

static void os_YieldThread(Ctx *c) {
    static LONG yc;
    (void)c;
    if (getenv("WT_TIMING_PROBE")) {
        extern long long display_probe_frame(void);
        if (display_probe_frame() == 179 && InterlockedIncrement(&yc) <= 10) {
            printf("[PROBE-YIELD] thr=%s lr=%09llx\n", guest_thread_name_of(GetCurrentThreadId()) ?: "?", (unsigned long long)c->x[30]);
        }
    }
    SwitchToThread();
}
static void os_SleepThread(Ctx *c) {
    static LONG sc;
    if (getenv("WT_TIMING_PROBE")) {
        extern long long display_probe_frame(void);
        if (display_probe_frame() == 179 && InterlockedIncrement(&sc) <= 15) {
            printf("[PROBE-SL] thr=%s lr=%09llx ns=%lld\n", guest_thread_name_of(GetCurrentThreadId()) ?: "?", (unsigned long long)c->x[30], (long long)A0);
        }
    }
    sleep_ns((int64_t)A0);
}

#define OS(n) "_ZN2nn2os" n
static const ImportDef sched_imports[] = {
    {OS("11YieldThreadEv"), os_YieldThread}, {OS("11SleepThreadENS_8TimeSpanE"), os_SleepThread},
};

void os_register_sched_imports(void) {
    register_imports(sched_imports, (int)(sizeof sched_imports / sizeof sched_imports[0]));
}
