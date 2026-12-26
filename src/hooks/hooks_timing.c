/* CerezaPC: Frame Timing, Decoupled Clock and Cutscene FPS Hooks (Linux First) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "hooks_common.h"
#include "hooks_resolve.h"
#include "hooks_timing.h"
#include "../../SDK/cereza_sdk_c.h"

/* The TimeManager's layout, the 30 fps mode flag, clock_override and the real-time step live in the mini-SDK
 * (SDK/core/time.hpp, src/sdk/offsets.hpp); this hook only decides when to use them. */

DLLEXPORT volatile int game_cutscene_fps = 0;
/* -1: whole-tick mode off; 0/1: this frame advanced the logic (read by src/runtime/hid/nnhid_tick.c) */
DLLEXPORT volatile int game_logic_tick = -1;

/* The step counts 60 Hz ticks: the console asks 2 per frame at 30 fps and 4 in its 15 fps mode (loading). */
#define TICKS_PER_SECOND   60.0f
#define CONSOLE_STEP_30FPS 2.0f
#define CONSOLE_STEP_15FPS 4.0f

static CerezaTimeBindings g_time_bindings;
static int g_uncap_cached = -1;
static int g_last_cut_logged = -1;
static int g_steady_cached = -1;

typedef struct {
    double win_start_ms, last_warn_ms;
    double sum_ms, sum_step, max_ms, min_step, max_step;
    long samples, clamps, warns;
    int last_override;
    const char *last_mode;
} TimingLogState;

static TimingLogState g_tlog;

static int game_fps(void);

static double timing_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static void log_timing_probe(uint64_t tm_obj, int scene_30fps, const char *mode) {
    CerezaTimeProbe p;
    if (!cereza_sdk_time_probe(tm_obj, &p)) return;
    double now = timing_now_ms();
    if (g_tlog.win_start_ms <= 0.0) {
        g_tlog.win_start_ms = now;
        g_tlog.min_step = p.frame_step;
        g_tlog.max_step = p.frame_step;
    }
    if (g_tlog.last_mode != mode) {
        g_tlog.last_mode = mode;
        printf("[INFO ] [HooksTiming] modo=%s cena=%s period=%.2f ms (game_fps=%d)\n",
               mode, scene_30fps ? "30fps" : "60fps", p.target_period_ms, game_fps());
        fflush(stdout);
    }
    int ov_on = p.clock_override > 0.0f;
    if (ov_on != g_tlog.last_override) {
        g_tlog.last_override = ov_on;
        printf("[INFO ] [HooksTiming] clock_override=%s (%.3f)\n", ov_on ? "ativo" : "inativo", p.clock_override);
        fflush(stdout);
    }
    /* a frame longer than the largest step the game gets: the rest of its time is dropped */
    int clamped = p.frame_step >= CONSOLE_STEP_30FPS && p.target_period_ms > 0.0f &&
                  p.measured_ms / p.target_period_ms > p.frame_step * 1.02f;
    if (clamped) g_tlog.clamps++;
    if ((clamped || p.measured_ms >= 35.0f) && g_tlog.warns < 40 && now - g_tlog.last_warn_ms >= 2000.0) {
        double fps = p.measured_ms > 0.01 ? 1000.0 / p.measured_ms : 0.0;
        g_tlog.last_warn_ms = now;
        g_tlog.warns++;
        printf("[WARN ] [HooksTiming] queda/slowdown: mode=%s cena=%s fps=%.1f measured=%.2f ms period=%.2f ms "
               "step=%.3f%s\n",
               mode, scene_30fps ? "30fps" : "60fps", fps, p.measured_ms, p.target_period_ms, p.frame_step,
               clamped ? " (CLAMP passo maximo)" : "");
        fflush(stdout);
    }
    g_tlog.samples++;
    g_tlog.sum_ms += p.measured_ms;
    g_tlog.sum_step += p.frame_step;
    if (p.measured_ms > g_tlog.max_ms) g_tlog.max_ms = p.measured_ms;
    if (p.frame_step < g_tlog.min_step) g_tlog.min_step = p.frame_step;
    if (p.frame_step > g_tlog.max_step) g_tlog.max_step = p.frame_step;
    if (now - g_tlog.win_start_ms >= 10000.0 && g_tlog.samples > 0) {
        double avg_ms = g_tlog.sum_ms / (double)g_tlog.samples;
        double avg_step = g_tlog.sum_step / (double)g_tlog.samples;
        double avg_fps = avg_ms > 0.01 ? 1000.0 / avg_ms : 0.0;
        printf("[INFO ] [HooksTiming] resumo 10s: mode=%s cena=%s samples=%ld fps=%.1f "
               "measured=%.2f ms (max %.2f ms) period=%.2f ms step=%.3f (%.3f..%.3f) clamps=%ld\n",
               mode, scene_30fps ? "30fps" : "60fps", g_tlog.samples, avg_fps, avg_ms, g_tlog.max_ms,
               p.target_period_ms, avg_step, g_tlog.min_step, g_tlog.max_step, g_tlog.clamps);
        fflush(stdout);
        g_tlog.win_start_ms = now;
        g_tlog.sum_ms = 0.0;
        g_tlog.sum_step = 0.0;
        g_tlog.max_ms = 0.0;
        g_tlog.min_step = p.frame_step;
        g_tlog.max_step = p.frame_step;
        g_tlog.samples = 0;
        g_tlog.clamps = 0;
    }
}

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

/* QA APENAS: forca o desvio real_step mesmo sob WT_REC / WT_PLAY, para que uma
 * rota gravada possa validar o teto do passo de apply_real_time_frame_step().
 * Sob esta flag o replay NAO e deterministico (o passo segue o relogio), entao
 * route.sh / state_confirm.py nunca a ligam. getenv lido uma unica vez (Regra 5.4). */
static int qa_real_step_run(void) {
    static int cached = -1;
    if (cached < 0) {
        const char *e = getenv("WT_QA_REAL_STEP");
        cached = e != NULL && atoi(e) != 0;
        if (cached) {
            printf("[WARN ] [HooksTiming] WT_QA_REAL_STEP=1: real_step forcado sob WT_REC/WT_PLAY; "
                   "este replay NAO e deterministico (validacao do hook apenas)\n");
            fflush(stdout);
        }
    }
    return cached;
}

static int game_fps(void) {                     /* frames the game presents a second: 60, or frame_rate above it */
    static int fps;
    if (!fps) {
        const char *env = getenv("WT_GAME_FPS");
        fps = env && atoi(env) > 60 ? atoi(env) : 60;
    }
    return fps;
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

/* The measured frame time jitters (a 144 fps log shows step 0.24..0.8 around 0.417), and every skeleton advances by that
 * step: animations (Jeanne's tick, Cereza on stairs) pop. A low-pass keeps the average (no drift) and drops the jitter;
 * a real hitch (more than 50% off the average) is passed through unchanged and restarts the average.
 * shortcut: EMA 0.1 on one global clock, replace with a per-skeleton tick once the animation tick is mapped. */
#define REAL_STEP_EMA   0.1f
#define REAL_STEP_HITCH 0.5f

/* Acima de 60 fps o jogo recebe so passos inteiros (0.0 nos quadros intermediarios): a logica roda a 60 Hz e so a
 * apresentacao segue o frame_rate. Com passo fracionario a Jeanne do prologo se atrasa e cai do muro (docs/re_notes.md).
 * WT_INT_STEP=0 (launcher: Lancamento > Sistema) volta ao passo fracionario. getenv lido uma unica vez (Regra 5.4). */
static int int_step_run(void) {
    static int cached = -1;
    if (cached < 0) {
        const char *e = getenv("WT_INT_STEP");
        cached = game_fps() > 60 && (e == NULL || atoi(e) != 0);
        if (cached) {
            printf("[INFO ] [HooksTiming] passo inteiro: logica a 60 Hz, apresentacao a %d fps (WT_INT_STEP=0 desliga)\n", game_fps());
            fflush(stdout);
        }
    }
    return cached;
}

/* QA: WT_QA_STEP_SPIKE=<n> turns every n-th route frame into a hitch: the step jumps to 2.0 (TIME_STEP_MAX, what
 * a long frame is clamped to in real play), so a replay can test a sudden big step after many small ones. */
static float qa_step_spike(float step) {
    static int period = -1;
    static long frame = 0;
    if (period < 0) {
        const char *e = getenv("WT_QA_STEP_SPIKE");
        period = e != NULL ? atoi(e) : 0;
    }
    if (period <= 0) {
        return step;
    }
    frame++;
    return frame % period == 0 ? CONSOLE_STEP_30FPS : step;
}

/* QA: WT_QA_STEP_JITTER=<amp> scales the fixed route step by a repeatable factor in [1-amp, 1+amp] (mean 1), so a
 * replay reproduces the frame-to-frame step jitter of real play while staying deterministic (screenshots do not move it). */
static float qa_step_jitter(void) {
    static float amp = -1.0f;
    static uint32_t seed = 12345u;
    if (amp < 0.0f) {
        const char *e = getenv("WT_QA_STEP_JITTER");
        amp = e != NULL ? (float)atof(e) : 0.0f;
    }
    if (amp <= 0.0f) {
        return 1.0f;
    }
    seed = seed * 1664525u + 1013904223u;
    float u = (float)(seed >> 8) / 16777216.0f;     /* [0, 1) */
    return 1.0f + amp * (2.0f * u - 1.0f);
}

/* QA: WT_QA_TICKLOG=1 logs whether each frame advanced the logic (pairs with WT_FRAMELOG=1 frame marks). */
static int qa_tick_log(void) {
    static int cached = -1;
    if (cached < 0) {
        const char *e = getenv("WT_QA_TICKLOG");
        cached = e != NULL && atoi(e) != 0;
    }
    return cached;
}

/* Whole-tick delivery (WT_INT_STEP): accumulate the step, hand the game the whole ticks due (0.0 when none) and tell the
 * pad latch which one. A tick comes up to a quarter early, so the jitter of the measured time does not move it by a
 * frame; what was given early is owed, the average speed stays. */
#define TICK_EARLY 0.25f
static void apply_whole_tick(uint64_t tm_obj, float step) {
    static float acc = 0.0f;
    acc += step;
    step = (float)(int)(acc + TICK_EARLY);
    game_logic_tick = step > 0.0f;
    acc -= step;
    if (qa_tick_log()) {
        printf("[DEBUG] [HooksTiming] tick=%d\n", game_logic_tick);
    }
    (void)cereza_sdk_time_apply_fixed_step(tm_obj, step);
}

static void smooth_real_step(uint64_t tm_obj) {
    static float avg = 0.0f;
    CerezaTimeProbe p;
    if (!cereza_sdk_time_probe(tm_obj, &p)) return;
    float step = p.frame_step;
    if (int_step_run()) {
        apply_whole_tick(tm_obj, step);
        return;
    }
    float dev = step > avg ? step - avg : avg - step;
    if (avg <= 0.0f || dev > avg * REAL_STEP_HITCH) {
        avg = step;
        return;
    }
    avg += (step - avg) * REAL_STEP_EMA;
    (void)cereza_sdk_time_apply_fixed_step(tm_obj, avg);
}

/* The step of one frame of a route: the ticks of the time it stays on screen at the paced rate.
 * shortcut: the 15 fps mode with frame generation (WT_GAME_FPS=60, paced at 120) gets twice its time, use the paced
 * interval if a route ever needs it. */
static float route_step(int native_30fps, float req_step) {
    if (req_step >= CONSOLE_STEP_15FPS) {
        return CONSOLE_STEP_15FPS * TICKS_PER_SECOND / (float)game_fps();
    }
    return native_30fps ? CONSOLE_STEP_30FPS : TICKS_PER_SECOND / (float)game_fps();
}

void h_frame_clock(Ctx *c) {
    game_logic_tick = -1;
    cereza_sdk_infos_tick();       /* [extra] telemetria da pagina Infos: I/O a cada N quadros */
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
        log_timing_probe(tm_obj, scene_30fps, "override");
        return;                                    /* the game overrides the step itself */
    }

    int force_smooth_cutscene = (scene_30fps && cut_fps == 60);
    int scale_gameplay_uncap = (!scene_30fps && uncap);
    /* qa_real_step_run() vem primeiro: quando a flag esta ligada, is_steady_step_run()
     * nem e chamado (curto-circuito), entao a mensagem "passo estavel por quadro"
     * nao aparece num replay que, na verdade, esta em real_step. */
    if (!qa_real_step_run() && is_steady_step_run()) {
        /* the game's own clock catches up after a hitch: here a slow frame stays a slow frame */
        float step = route_step(scene_30fps && !force_smooth_cutscene, req_step);
        step *= qa_step_jitter();
        step = qa_step_spike(step);
        if (int_step_run()) {
            apply_whole_tick(tm_obj, step);     /* a route (WT_REC / WT_PLAY) stays deterministic: the fixed step is accumulated */
        } else {
            (void)cereza_sdk_time_apply_fixed_step(tm_obj, step);
        }
        log_timing_probe(tm_obj, scene_30fps, "fixed_step");
        return;
    }
    if (!force_smooth_cutscene && !scale_gameplay_uncap) {
        log_timing_probe(tm_obj, scene_30fps, "native");
        return;
    }
    /* the step from the measured time; in the 60 fps mode of a 30 fps scene, step 1 until the clock has a measure
     * (the first frame would jump by 2) */
    (void)cereza_sdk_time_apply_real_step(tm_obj, force_smooth_cutscene, req_step);
    smooth_real_step(tm_obj);
    log_timing_probe(tm_obj, scene_30fps, "real_step");
}
