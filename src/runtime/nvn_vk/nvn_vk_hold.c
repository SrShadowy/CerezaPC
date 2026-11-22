/*
 * CerezaPC Vulkan Engine — Presentation Hold, Flash Detector & PC Menu Binding
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 450 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "plat.h"

static PresentJob g_pcm_last; static void pcm_vk_draw(VkImage tgt); static void pcm_vk_free(void); static void pcm_upload(int wait);      /* [witchtime] the PC menu (nvn_vk_pcmenu.c) */
void pcmenu_prep_show(int pct, long long done, long long total, int eta, int reading, const char *info);      /* pcmenu.c: the first-start screen */
void pcmenu_prep_hide(void);
/* Session 14: THE KEPT PRESENT. vk_present2 has blitted and submitted the frame; when display.c says the frame is to be shown
 * at the next tick, vkQueuePresentKHR is not called there: what it needs is kept here and the vsync thread posts
 * nvn_vk_present_flush_job at the tick (render thread, between two other jobs). An out-of-date swapchain found here is
 * made again at the next present (not in the middle of a frame's commands). */
int display_present_defer(void); int display_present_due(void); void display_present_flushed(void); void display_present_done(int fight);      /* display.c */
/* [witchtime] issue 119, frame generation (nvn_vk_fg.c): two kept presents. [0] is the one kept for the tick (with frame
 * generation: the generated picture, gen = 1); [1] is the real frame of that game frame, which goes to the window half a
 * frame after [0] did (fg_arm starts the timer; its thread posts nvn_vk_fg_flush_job). Always [0] before [1]. */
static struct { int on, suboptimal, fight, gen; VkSwapchainKHR sc; uint32_t index; VkSemaphore rend; } g_pend[2];
static int g_pend_recreate;
static volatile LONG64 g_gap_prev, g_gap_max, g_wd_beat;
static void fg_arm(void); static VTex *fg_make(Tex *t, VTex *vt, LONG64 now);      /* nvn_vk_fg.c */
static void present_flush_one(int k) {
    if (!g_pend[k].on) return;
    g_pend[k].on = 0;
    if (!k) display_present_flushed();
    if (g_pend[k].sc != V.swapchain || !V.swapchain) return;      /* the swapchain was made again meanwhile: the image went with it */
    VkPresentInfoKHR pr = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pr.waitSemaphoreCount = 1; pr.pWaitSemaphores = &g_pend[k].rend; pr.swapchainCount = 1; pr.pSwapchains = &g_pend[k].sc; pr.pImageIndices = &g_pend[k].index;
    VkResult r = vkQueuePresentKHR(V.queue, &pr);
    if (!k) display_present_done(g_pend[k].fight);
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR || g_pend[k].suboptimal) g_pend_recreate = 1;
    else vk_ok("vkQueuePresentKHR", r);
    if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) { LONG64 nowt = tk(); if (g_gap_prev && nowt - g_gap_prev > g_gap_max) g_gap_max = nowt - g_gap_prev; g_gap_prev = nowt; g_wd_beat = nowt; }
    if (g_pend[k].gen) fg_arm();
}
static void present_flush(void) { present_flush_one(0); present_flush_one(1); }      /* everything kept, in order */
void nvn_vk_present_flush_job(void *arg) { (void)arg; if (V.alive) present_flush_one(0); }      /* the tick */
void nvn_vk_fg_flush_job(void *arg) { (void)arg; if (V.alive && !g_pend[0].on) present_flush_one(1); }      /* half a frame after the generated picture (one still kept for its tick: the frame waits for it, the tick starts the timer again) */
#include "nvn_vk_flash.c"                         /* session 13: the white-flash detector (fl_pass, fl_capture, fl_shutdown) */
/* nvn_vk_m4.c m4_barrier, render thread, g_sh_lock NOT held: the held loading screen once more, with the bar at `frac` */
static void present_progress(float frac) { if (!g_ovl.bar_arg) return; g_ovl.frac = frac; g_ovl.thick = 8; vk_present2(g_ovl.bar_arg, 1); g_ovl.thick = 0; }
/* Session 14, THE FIRST-RUN PREPARATION (the owner's order: "all at the first launch, then never again, with a percentage").
 * graphics.ini shader_prepare = first_run (default) | background | off; WT_VK_PREPARE=<the same words> wins.
 * At the game's FIRST present of a start without the preparation's marker (first start on this GPU + driver + version of
 * ours, or new game data: prep_main removed the marker), the render thread keeps that present and shows a screen of its
 * own ten times a second (dark picture, "PREPARING SHADERS NN %", stages done / known so far, time left, the bar) while
 * the preparation runs with EVERY worker at normal priority (g_prep_urgent): the container store, every stage of every
 * container, every stage library into the driver's pipeline cache. The game's main thread stands in its present. At the
 * end the pipeline cache and the marker are written here (a thread of its own writes the file), then the game goes on.
 * The window closed meanwhile: the hold ends at once, the exit path saves the pipeline cache (what was added), no marker:
 * the next start shows the screen again and finds the stage records and the cache of the part already done.
 * NOT covered (said in the log line at the end): pipelines of pairs never drawn on this PC are still linked at their first
 * loading screen or draw (a link is 0.011 ms on NVIDIA, up to 3.9 ms on Intel). */
extern volatile LONG g_display_close;              /* display.c */
static void prep_first_hold(LONG64 frame) {
    static int done, mode = -1;
    if (done) return;
    if (mode < 0) { const char *e = getenv("WT_VK_PREPARE"); mode = e ? (!_stricmp(e, "background") ? 1 : !_stricmp(e, "off") ? 2 : 0) : gfx_options()->shader_prepare; }
    if (mode || !g_prep_thread || g_prep_marked || g_prep_limited || !g_ovl.bar_arg) { done = 1; if (frame < 3) printf("nvn_vk_prep: first-run screen not shown: %s\n", mode == 1 ? "shader_prepare = background" : mode == 2 ? "shader_prepare = off" : !g_prep_thread ? "the preparation is off" : g_prep_marked ? "the marker of an earlier run is there: everything was prepared for this GPU, driver and version; straight to the game" : "test limit"); return; }
    if (g_prep_state == 2 || g_prep_state == 3) { done = 1; return; }
    LARGE_INTEGER fq; QueryPerformanceFrequency(&fq);
    LONG64 t0 = tk(), tlog = t0;
    int stopped = 0;
    done = 1;
    printf("nvn_vk_prep: FIRST-RUN PREPARATION: no marker %s for this GPU, driver and version (first start here, a new driver, or new game data): the game is held at its first frame (%lld) until every shader is prepared; %d workers at normal priority\n", g_prep_marker, (long long)frame, g_pw_nthread);
    fflush(stdout);
    g_ovl.screen = 1;
    char info[96];
    snprintf(info, sizeof info, "Vulkan  \xC2\xB7  %s  \xC2\xB7  %s", V.props.deviceName, D.drv.driverName);
    for (;;) {
        int st = g_prep_state;
        if (st == 2 || st == 3) break;
        if (g_display_close || g_m4_quit) { stopped = 1; break; }
        g_prep_urgent = 1;
        WakeAllConditionVariable(&g_jq_cv);
        LONG64 dn = g_pq_done, qd = g_pq_queued, left_files = g_prep_nfiles - g_prep_read;
        double el = (double)(tk() - t0) / (double)fq.QuadPart, f;
        /* the store (reading data.arc) is the first tenth; then jobs done of jobs known + about 90 a file not read yet */
        if (st == 5 || !g_prep_nfiles) f = 0.10 * (double)g_store_pct / 100.0;
        else f = 0.10 + 0.90 * (qd > 0 ? (double)dn / (double)(qd + left_files * 90) : 0.0);
        if (f > 0.999) f = 0.999;
        int pct = (int)(f * 100.0), eta = f > 0.03 && el > 3 ? (int)(el * (1.0 - f) / f) : -1;
        pcmenu_prep_show(pct, (long long)dn, (long long)(qd + left_files * 90), eta, st == 5 || !g_prep_nfiles, info);
        pcm_upload(1);                                 /* its pixels into the staging buffer (render thread, as here) */
        present_progress((float)f);
        if (tk() - tlog > 10 * fq.QuadPart) { tlog = tk(); printf("nvn_vk_prep: first-run screen: %d %%, %lld of about %lld stages, %.0f s so far, about %d s left\n", pct, (long long)dn, (long long)(qd + left_files * 90), el, eta); fflush(stdout); }
        Sleep(100);
    }
    g_prep_urgent = 0;
    g_ovl.screen = 0;
    pcmenu_prep_hide();
    double el = (double)(tk() - t0) / (double)fq.QuadPart;
    if (stopped) printf("nvn_vk_prep: FIRST-RUN PREPARATION STOPPED after %.1f s (the window was closed): the pipeline cache is saved on the exit path, no marker: the next start goes on from the stage records and the cache\n", el);
    else {
        printf("nvn_vk_prep: FIRST-RUN PREPARATION FINISHED in %.1f s on %d workers (state %d): %lld stage jobs; the pipeline cache and the marker are written now; pipelines of pairs never drawn on this PC are NOT made here (linked at their first loading screen)\n", el, g_pw_nthread, g_prep_state, (long long)g_pq_done);
        if (InterlockedExchange(&g_pcsave_want, 0)) pcache_save_at(1, 1);
    }
    fflush(stdout);
}
