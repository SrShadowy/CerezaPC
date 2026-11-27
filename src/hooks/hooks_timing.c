/* CerezaPC: Frame Timing, Decoupled Clock and Cutscene FPS Hooks (Linux First) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hooks_common.h"
#include "hooks_resolve.h"
#include "hooks_timing.h"
#include "../../SDK/cereza_sdk_c.h"

/* The TimeManager's layout, the 30 fps mode flag, clock_override and the real-time step live in the mini-SDK
 * (SDK/core/time.hpp, src/sdk/offsets.hpp); this hook only decides when to use them. */

DLLEXPORT volatile int game_cutscene_fps = 0;

static CerezaTimeBindings g_time_bindings;
static int g_uncap_cached = -1;
static int g_last_cut_logged = -1;
static int g_steady_cached = -1;

/* A recorded or replayed route (tools/qa/route.sh: WT_REC, WT_PLAY) counts its input in polls, one per frame: the step
 * of each frame must then not follow the wall clock, or a hitch moves a press to another moment of the game. */
static int is_steady_step_run(void) {
    if (g_steady_cached < 0) {
        g_steady_cached = getenv("WT_PLAY") != NULL || getenv("WT_REC") != NULL;
        if (g_steady_cached) {
            printf("[INFO ] [HooksTiming] rota gravada/repetida (WT_REC / WT_PLAY): passo estável por quadro, "
                   "não pelo relógio (picos de tempo não movem a entrada)\n");
            fflush(stdout);
        }
    }
    return g_steady_cached;
}

static int is_uncap_enabled(void) {
    if (g_uncap_cached < 0) {
        const char *env = getenv("RECOMPS_UNCAP");
        g_uncap_cached = (env != NULL && atoi(env) != 0);
    }
    return g_uncap_cached;
}

static int effective_cutscene_fps(void) {
    if (game_cutscene_fps == 0) {
        const char *env = getenv("WT_CUTSCENE_FPS");
        game_cutscene_fps = (env != NULL && atoi(env) == 60) ? 60 : 30;
        printf("[INFO ] [HooksTiming] cutscene_fps inicializado: %d fps\n", game_cutscene_fps);
        fflush(stdout);
    }
    return game_cutscene_fps;
}

void h_frame_clock(Ctx *c) {
    uint64_t tm_obj = c->x[0];
    uint32_t fixed_arg = (uint32_t)c->x[1];
    float req_step = c->v[0].f[0];

    if (!g_time_bindings.resolved) {
        hooks_resolve_time_bindings(c->x[30], tm_obj, &g_time_bindings);
    }

    int cut_fps = effective_cutscene_fps();
    int uncap = is_uncap_enabled();
    int scene_30fps = cereza_sdk_time_in_30fps_mode(fixed_arg, req_step);

    if (scene_30fps != g_last_cut_logged) {
        printf("[INFO ] [HooksTiming] cena=%s (cutscene_fps=%d, uncap=%d)\n",
               scene_30fps ? "30fps" : "60fps", cut_fps, uncap);
        fflush(stdout);
        g_last_cut_logged = scene_30fps;
    }

    if (g_time_bindings.orig_frame_clock == NULL) {
        return;
    }

    g_time_bindings.orig_frame_clock(c);

    float clk_override = 0.0f;
    if (cereza_sdk_time_clock_override(&clk_override) && clk_override > 0.0f) {
        return;                                    /* the game overrides the step itself */
    }

    int force_smooth_cutscene = (scene_30fps && cut_fps == 60);
    int scale_gameplay_uncap = (!scene_30fps && uncap);
    if (is_steady_step_run()) {
        /* one game frame per poll in every scene (gameplay too: the game's own clock catches up after a hitch);
         * a 30 fps scene shown at 60 advances half a frame per poll */
        (void)cereza_sdk_time_apply_fixed_step(tm_obj, force_smooth_cutscene ? 0.5f : 1.0f);
        return;
    }
    if (!force_smooth_cutscene && !scale_gameplay_uncap) {
        return;
    }
    /* the step from the measured time; in the 60 fps mode of a 30 fps scene, step 1 until the clock has a measure
     * (the first frame would jump by 2) */
    (void)cereza_sdk_time_apply_real_step(tm_obj, force_smooth_cutscene);
}
