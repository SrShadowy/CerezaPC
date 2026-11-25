/*
 * CerezaPC cvk — engine lifecycle and the NVN entry-point table.
 * Linux First: POSIX / C11. Budget: <= 300 lines (orchestrator).
 *
 * cvk_pick(name) answers the game's nvnDeviceGetProcAddress / nvnBootstrapLoader for every name cvk implements.
 * Names it does not implement fall through (nvn_stub.c) to the shared state/builder helpers of nvn_vk and, after them,
 * to the MISSING report.
 */
#include <string.h>

#include "cvk_draw.h"
#include "cvk_post.h"
#include "cvk_fg.h"

static int g_active;

int cvk_start(void *sdl_window) {
    if (!sdl_window) {
        LOG_E("CVK", "no game window: the engine cannot start");
        return 0;
    }
    g_active = cvk_device_init((SDL_Window *)sdl_window);
    if (!g_active) LOG_E("CVK", "the Vulkan device could not be started: nothing will be drawn");
    return g_active;
}

int cvk_is_active(void) {
    return g_active;
}

/* The tables of each domain module; a name none of them has is MISSING (nvn_stub.c), unless the shared state /
 * builder helpers of nvn_vk answer it. */
ImportFn cvk_pick(const char *name) {
    if (!name) return NULL;
    ImportFn fn = cvk_pick_obj(name);
    if (!fn) fn = cvk_pick_tex(name);
    if (!fn) fn = cvk_pick_texels(name);
    if (!fn) fn = cvk_pick_cmd(name);
    if (!fn) fn = cvk_pick_rec(name);
    if (!fn) fn = cvk_pick_xfer(name);
    if (!fn) fn = cvk_pick_get(name);
    if (!fn) fn = cvk_pick_pending(name);
    return fn;
}

void cvk_report(FILE *out) {
    if (!out) return;
    fprintf(out, "cvk: %s\n", g_active ? "active" : "not active (renderer = cereza, device not started)");
    cvk_tex_report(out);
    cvk_up_report(out);
    cvk_texels_report(out);
    cvk_watch_report(out);
    cvk_smp_report(out);
    cvk_shq_report(out);
    cvk_shader_report(out);
    cvk_pipe_report(out);
    cvk_draw_report(out);
    cvk_drawtrace_report(out);
    cvk_comp_report(out);
    cvk_bind_report(out);
    cvk_xfer_report(out);
    cvk_scale_report(out);
    cvk_post_report(out);
    cvk_fg_report(out);
    cvk_stall_report(out);
    cvk_buf_report(out);
    cvk_pending_report(out);
}
