/*
 * CerezaPC Host Display — Main Orchestrator & Entrypoint
 * Coordinates windowing, 60 Hz master clock, frame pacing and nn::vi HLE.
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 300 lines.
 */

#include "display_internal.h"

/* Common global handles and timing state */
static HWND g_hwnd;
static volatile LONG g_ready;
static volatile LONG64 g_frames;
volatile LONG64 g_prof15_frame;                       /* presented frames, read by prof15.c (WT_PROF15, test only; included by boot.c) */
static uint64_t g_vsync_event;
static LARGE_INTEGER g_freq;
volatile LONG g_display_close;
volatile LONG g_display_holding;

/* Frame intervals and pacing rate */
extern volatile int game_cutscene_fps;
static volatile LONG g_interval = 1;
static int g_pace_hz = 60;
static inline LONG64 eff_interval(void) {
    LONG iv = g_interval;
    if (iv == 0) {
        return (g_pace_hz > 60) ? 1 : 0;
    }
    if (iv == 2) {
        int cut60 = game_cutscene_fps ? (game_cutscene_fps == 60) : (gfx_options()->cutscene_fps == 60);
        if (cut60) {
            return gfx_fg_clock() && g_pace_hz > 60 ? (LONG64)(g_pace_hz + 30) / 60 : 1;      /* frame rate 60 + framegen: 2 ticks at 120 */
        }
        if (g_pace_hz > 60) {
            return (LONG64)(2 * g_pace_hz + 30) / 60;
        }
    }
    return iv;
}

/* VSync state */
static int g_old_pacing = -1, g_clockstat;
static volatile LONG64 g_vsync_n;            /* refreshes passed (published after the event was signalled) */
static volatile LONG64 g_vsync_signals, g_vsync_late;
static SRWLOCK g_vsync_lock = SRWLOCK_INIT;
static CONDITION_VARIABLE g_vsync_cv = CONDITION_VARIABLE_INIT;
static LONG64 g_latch;                       /* refresh at which the last queued frame is shown */
static volatile LONG g_latch_pending;        /* a frame was queued and nobody has waited for its refresh yet */
static volatile LONG64 g_tick_at[16];        /* L1: QPC time at which tick n was published (index n & 15) */

/* VBlank timing state */
static SRWLOCK g_vb_lock = SRWLOCK_INIT;
static CONDITION_VARIABLE g_vb_cv = CONDITION_VARIABLE_INIT;
static volatile LONG64 g_vb_count, g_vb_qpc;
static double g_vb_period;
static volatile LONG g_vb_state;

/* Pacing options and hold state */
static int g_pace_want = -1;
static int g_hold_on = -1;
static volatile LONG g_lock_k;
static int g_pace_auto;
static double g_lock_phase = 0.5;
static volatile LONG64 g_hold_target;
static volatile LONG64 g_defer_target;
static volatile LONG g_planned;
static volatile LONG64 g_hold_ticks, g_hold_n, g_hold_late;
static volatile LONG64 g_lock_drops, g_lock_relocks, g_drift_drops, g_drift_relocks;

/* Presentation statistics */
static struct { LONG64 n, hist[PS_HIST]; double sum, sum2, mn, mx; } g_ps[2], g_ps_last[2];
static LONG64 g_ps_prev_vb, g_ps_prev_qpc;
static LONG64 g_ps_phase[10];

/* Performance core tracking */
static ULONG g_pc_ids[128];
static int g_pc_n = -1, g_pc_on = 1;
static uint8_t g_cpu_class[256], g_class_max;
static volatile LONG64 g_pc_frames, g_pc_frames_slow;

/* Speed simulation and lockstep */
static double g_speed = 1.0;
static int g_lockstep;
static volatile uint64_t g_wnd_count_addr;

/* Forward declarations of internal static helpers */
static int old_pacing(void);
static void pace_options(void);
static int pace_try_lock(void);
static void vsync_test_key(void);
static DWORD WINAPI vblank_thread(LPVOID arg);
static DWORD WINAPI vsync_thread(LPVOID arg);
#ifdef _WIN32
static void dpi_aware_init(void);
static DWORD WINAPI window_thread(LPVOID arg);
#else
static SDL_Window *window_open(void);
#ifndef __APPLE__
static DWORD WINAPI window_thread(LPVOID arg);
#endif
#endif
static void speed_init(void);
static void pcore_init(void);
static void precise_wait_until(LONGLONG target, HANDLE timer);
static void clock_stat(LONG64 n, LARGE_INTEGER now);
static void frame_queued(void);
static void l1_plan(int late);
static void l1_ready(LONG64 tgt);
static void l1_done(int fight, LONG64 shown);
static void lat_release(void);
static void l1_report(FILE *out);
static void pace_stat_line(FILE *out, const char *what, int i, int since);


/* Mouse capture and input state */
static volatile LONG g_mdx, g_mdy, g_mouse_want, g_mouse_hold;
static int g_mouse_clipped, g_mouse_grab;
#ifndef _WIN32
static int has_focus(SDL_Window *w);
static void sdl_mouse_update(SDL_Window *w);
#endif
#ifdef _WIN32
static void mouse_update(HWND h);
static void mouse_release(void);
static int fills_monitor(HWND h);
static UINT dpi_of(HMONITOR m, int test);
static void adjust_rect(RECT *r, DWORD style, UINT dpi);
#endif

/* Submodules */
#include "display/display_window.c"         /* common: mouse camera API, window title */
#ifdef _WIN32
#include "display/display_win32.c"          /* Win32 window, DPI, wndproc, ClipCursor capture */
#else
#include "display/display_sdl_input.c"      /* SDL3: Win32 window calls, key state, relative mouse, WT_KBM_SCRIPT */
#include "display/display_sdl_window.c"     /* SDL3: the window and its event loop */
#endif
#include "display/display_vblank.c"
#include "display/display_vsync.c"
#include "display/display_telemetry.c"
#include "display/display_pacing.c"
#include "display/display_vi.c"


void display_init(void) {
#ifdef _WIN32
    dpi_aware_init();
#endif
    QueryPerformanceFrequency(&g_freq);
    {
        const char *e = getenv("WT_TIMER_PERIOD");
        int ms = e ? atoi(e) : 1;
        if (ms > 0) {
            MMRESULT r = timeBeginPeriod((UINT)ms);
            printf("display: system timer period %d ms requested (%s)%c", ms, r == TIMERR_NOERROR ? "ok" : "refused", 10);
        }
    }
    hitch_init();
#ifdef __APPLE__
    window_open();
#else
    CreateThread(NULL, 0, window_thread, NULL, 0, NULL);
#endif
    while (!g_ready) Sleep(1);
    nvn_vk_start(g_hwnd);
    speed_init();
    if (!g_lockstep && !old_pacing()) {
        CreateThread(NULL, 0, vblank_thread, NULL, 0, NULL);
    }
    if (!g_lockstep) {
        CreateThread(NULL, 0, vsync_thread, NULL, 0, NULL);
    }
    {
        void nvn_vk_selftest_hook(void);
        nvn_vk_selftest_hook();
    }
}

void display_set_interval(int n) {
    int clamped = n < 0 ? 0 : (n > 5 ? 5 : n);
    LONG prev = InterlockedExchange(&g_interval, clamped);
    if (prev != clamped) {
        printf("[INFO ] [Display] present_interval=%d -> eff=%lld (cutscene_fps=%d, pace_hz=%d)\n",
               clamped, (long long)eff_interval(), game_cutscene_fps, g_pace_hz);
        fflush(stdout);
    }
}

long long display_probe_frame(void) { return (long long)g_frames; }   /* os_threads.c WT_TIMING_PROBE: presented frames */

int display_interval_effective(void) { return (int)eff_interval(); }     /* refreshes per game frame, as paced */

int display_interval(void) {
    return (int)g_interval;
}
