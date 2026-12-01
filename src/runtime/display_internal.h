/*
 * CerezaPC Host Display — Internal Subsystem Contract
 * Budget: <= 120 lines. Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 */

#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "plat.h"
#ifndef _WIN32
/* win32_absent.h so existe no alvo Linux (posix/): no PE o <windows.h> real
 * ja traz WNDCLASS, MSG e as declaracoes usadas por display*.c. */
#include "win32_absent.h"
#endif
#include "runtime.h"
#include "hostrt.h"
#include "gfx_options.h"

#ifndef _WIN32
#include <SDL3/SDL.h>
#endif

#define A0 (c->x[0])
#define A1 (c->x[1])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define WIDTH 1280
#define HEIGHT 720
#define FRAME_NS 16666667LL
#define PS_HIST 6

typedef struct {
    HDC hDc;
    UINT hAdapter;
    LUID AdapterLuid;
    UINT VidPnSourceId;
} KmtOpenAdapterFromHdc;

typedef struct {
    UINT hAdapter;
    UINT hDevice;
    UINT VidPnSourceId;
} KmtWaitVblank;

/* os_threads & nvn hooks */
void os_init_event(uint64_t key, int autoclear);
void os_signal_event(uint64_t key);
void nvn_vk_start(void *hwnd);
void nvn_vk_report(FILE *out);
void nvn_front_post_present_flush(void);
void nvn_pf_pace(LONG64 ticks);
void hitch_init(void);
void hitch_pacing(int on);
int oe_exit_request(void);
int gfx_latency(void);

/* Public display API */
void display_init(void);
DWORD display_main_wait(HANDLE t, DWORD ms);
void display_set_interval(int n);
int display_interval(void);
void display_clock_sample(uint64_t index_ptr);

/* Window & Mouse API */
void display_mouse_want(int on);
void display_mouse_take(int *dx, int *dy);
int display_mouse_hold(void);
int display_window_apply(void);
int display_mouse_pixels(int *x, int *y);

/* Refresh, VSync & Pacing API */
double display_refresh_hz(void);
void display_vsync_apply(void);
void display_perf_thread(void);
void display_present_plan(int vulkan);
int display_present_defer(void);
int display_present_due(void);
void display_present_flushed(void);
void display_present_done(int fight);
int display_wait_refresh(void);
void display_before_present(void);
void display_pace(void);
void display_report(FILE *out);

/* Latency & Telemetry (Track L1) */
int latency_mode(void);
void display_l1_poll(uint64_t buttons, long long fight_ticks, long long poll);
int display_l1_early(void);
int display_l1_pipe_default(void);
void display_l1_submit(void);
void display_l1_early_skip(void);
int display_l1_trace(void);
double display_l1_ms(void);

/* Service registration */
void register_display_imports(void);
