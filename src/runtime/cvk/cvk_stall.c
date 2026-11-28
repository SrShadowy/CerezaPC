/*
 * CerezaPC cvk — stall accounting: the time the submitting thread spends making what a draw needs the first time
 * (waiting for a program's shader workers, a shader variant, a pipeline, a texture upload with its deswizzle and
 * ASTC decode). Only the slow paths are timed, so a frame without new work costs nothing here. A frame that spent more
 * than CVK_STALL_LOG_MS on them is logged with the split. Each frame's draw count also goes to the input recorder
 * (nnhid_replay.c), whose anchors are the changes between loading screens, menus and the game.
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 */
#include <pthread.h>
#include <time.h>

#include "cvk_internal.h"

#define CVK_STALL_LOG_MS 20.0
#define CVK_FRAME_LOG_MS 100.0              /* a frame this long is logged even when the draw state took nothing */

long cvk_draw_total(void);                       /* cvk_draw.c */
void input_frame_draws(int draws);               /* nnhid_script.c */

static const char *const k_kind[CVK_STALL_COUNT] = {
    "program waits", "shader variants", "pipelines", "compute pipelines", "texture uploads",
    "submits recording", "submits waiting for the GPU", "submits copying back",
    "swap flush", "present / FG", "display pace", "sync drain"};
static pthread_mutex_t g_stall_lock = PTHREAD_MUTEX_INITIALIZER;
static double g_frame_ms[CVK_STALL_COUNT], g_total_ms[CVK_STALL_COUNT];
static long g_frame_n[CVK_STALL_COUNT], g_total_n[CVK_STALL_COUNT], g_frames, g_logged;

double cvk_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

void cvk_stall_add(int kind, double ms) {
    pthread_mutex_lock(&g_stall_lock);
    g_frame_ms[kind] += ms;
    g_frame_n[kind]++;
    pthread_mutex_unlock(&g_stall_lock);
}

/* called once per presented frame */
void cvk_stall_frame(void) {
    pthread_mutex_lock(&g_stall_lock);
    double sum = 0.0;                            /* the draw state only: the submits' parts include it */
    for (int k = 0; k < CVK_STALL_RECORD; k++) sum += g_frame_ms[k];
    g_frames++;
    static double last_present;
    double now = cvk_now_ms(), interval = last_present > 0.0 ? now - last_present : 0.0;
    last_present = now;
    static long last_draws;
    long draws = cvk_draw_total();
    input_frame_draws((int)(draws - last_draws));
    last_draws = draws;
    if ((sum >= CVK_STALL_LOG_MS || interval >= CVK_FRAME_LOG_MS) && g_logged++ < 200) {
        LOG_W("CVK", "frame %ld: %.0f ms since the last one; %ld submits: %.0f ms recording, %.0f ms waiting for the GPU, "
                     "%.0f ms copying back; flush %.0f ms, present/FG %.0f ms, pace %.0f ms, drain %.0f ms; "
                     "%.0f ms draw state: program waits %ld (%.0f ms), variants %ld (%.0f ms), pipelines %ld (%.0f ms), "
                     "compute pipelines %ld (%.0f ms), texture uploads %ld (%.0f ms)",
              g_frames, interval, g_frame_n[CVK_STALL_RECORD], g_frame_ms[CVK_STALL_RECORD], g_frame_ms[CVK_STALL_GPU],
              g_frame_ms[CVK_STALL_AFTER], g_frame_ms[CVK_STALL_FLUSH], g_frame_ms[CVK_STALL_PRESENT],
              g_frame_ms[CVK_STALL_PACE], g_frame_ms[CVK_STALL_DRAIN], sum, g_frame_n[0], g_frame_ms[0], g_frame_n[1],
              g_frame_ms[1], g_frame_n[2], g_frame_ms[2], g_frame_n[3], g_frame_ms[3], g_frame_n[4], g_frame_ms[4]);
    }
    for (int k = 0; k < CVK_STALL_COUNT; k++) {
        g_total_ms[k] += g_frame_ms[k];
        g_total_n[k] += g_frame_n[k];
        g_frame_ms[k] = 0.0;
        g_frame_n[k] = 0;
    }
    pthread_mutex_unlock(&g_stall_lock);
}

void cvk_stall_report(FILE *out) {
    pthread_mutex_lock(&g_stall_lock);
    fprintf(out, "cvk: time on the submitting thread making draw state (%ld frames over %.0f ms logged):", g_logged,
            CVK_STALL_LOG_MS);
    for (int k = 0; k < CVK_STALL_COUNT; k++) fprintf(out, " %s %ld (%.0f ms)%s", k_kind[k], g_total_n[k], g_total_ms[k], k + 1 < CVK_STALL_COUNT ? "," : "\n");
    pthread_mutex_unlock(&g_stall_lock);
}
