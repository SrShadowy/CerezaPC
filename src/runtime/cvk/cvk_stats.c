/*
 * CerezaPC cvk — the numbers and the text of the info overlay (graphics.ini info_overlay = fps | full).
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 *
 * The present counts two things: the frames the game made (cvk_stats_game_frame) and the pictures that reached the
 * screen (cvk_stats_shown_frame). They are equal until frame generation puts generated pictures between the game's,
 * and then the second is the larger: "60 > 120 fps". The box is drawn again (overlay_draw.c) only when its text
 * changes, about twice a second.
 */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "cvk_internal.h"
#include "gfx_options.h"
#include "overlay_draw.h"

#define WINDOW_S 0.5                    /* the rates are averaged over this long */
#define MARGIN_PX 12                    /* the box's distance from the window's corner at a 720p window */

static struct {
    double start, last_game;
    long game, shown;
    double ms_sum;
    long ms_n;
    double fps_game, fps_shown, ms;     /* the last finished window */
} g;
static uint8_t *g_px;
static int g_w, g_h;
static unsigned g_gen;
static char g_key[1024];

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void roll(double t) {
    if (!g.start) g.start = t;
    if (t - g.start < WINDOW_S) return;
    g.fps_game = g.game / (t - g.start);
    g.fps_shown = g.shown / (t - g.start);
    g.ms = g.ms_n ? g.ms_sum / g.ms_n : 0;
    g.start = t;
    g.game = g.shown = g.ms_n = 0;
    g.ms_sum = 0;
}

void cvk_stats_game_frame(void) {
    double t = now_s();
    if (g.last_game) { g.ms_sum += (t - g.last_game) * 1000.0; g.ms_n++; }
    g.last_game = t;
    g.game++;
    roll(t);
}

void cvk_stats_shown_frame(void) {
    g.shown++;
}

static const char *filter_label(int f) {
    static const char *const k[GFX_FILTER_COUNT] = {"Nearest", "Bilinear", "Bicubic", "Zero tangent", "B-spline", "Mitchell",
                                                    "Gaussian", "Lanczos", "Area", "FSR 1"};
    return f >= 0 && f < GFX_FILTER_COUNT ? k[f] : "Bilinear";
}

/* "SMAA 1x + Bilinear", "FXAA + FSR 1 (sharpness 60 %)", "Bilinear" */
static void image_text(const GfxOptions *o, char *out, size_t n) {
    static const char *const aa[] = {"", "FXAA + ", "SMAA 1x + "};
    int a = o->antialiasing >= 0 && o->antialiasing <= 2 ? o->antialiasing : 0;
    if (o->scale_filter == GFX_FILTER_FSR1) snprintf(out, n, "%sFSR 1 (sharpness %.0f %%)", aa[a], o->sharpness * 100.0f);
    else snprintf(out, n, "%s%s", aa[a], filter_label(o->scale_filter));
}

/* Frame generation as it is, not only as asked: whether it makes pictures, and if not, why. */
static const char *fg_text(int generated) {
    switch (cvk_swap_fg_state()) {
    case CVK_FGS_ON: return generated ? "on, generating" : "on";
    case CVK_FGS_NO_ROOM: return "on, idle: no free refresh (frame rate 30 or 60)";
    case CVK_FGS_NEEDS_FIFO: return "on, idle: needs vsync On or Display";
    case CVK_FGS_PAUSED: return "on, paused";
    default: return "off";
    }
}

int cvk_stats_overlay(VkExtent2D tex, VkExtent2D win, CvkOverlay *out) {
    static const char *const sync[] = {"clock", "on (FIFO)", "off", "mailbox", "display", "auto"};
    const GfxOptions *o = gfx_options();
    if (!o->info_overlay || !win.width || !win.height) return 0;
    float s = win.height / 720.0f;
    s = s < 0.8f ? 0.8f : s > 3.0f ? 3.0f : s;
    int generated = o->frame_gen && g.fps_shown > g.fps_game * 1.2;
    char head[64], render[64], image[96], gpu[sizeof g_cvk.props.deviceName], ms[24];
    if (g.fps_game <= 0) snprintf(head, sizeof head, "-- fps");
    else if (generated) snprintf(head, sizeof head, "%.0f > %.0f fps", g.fps_game, g.fps_shown);
    else snprintf(head, sizeof head, "%.0f fps", g.fps_game);
    snprintf(ms, sizeof ms, "%.1f ms", g.ms);
    snprintf(render, sizeof render, "%ux%u > %ux%u", tex.width, tex.height, win.width, win.height);
    image_text(o, image, sizeof image);
    snprintf(gpu, sizeof gpu, "%s", g_cvk.props.deviceName);

    OverlayLine lines[7] = {{NULL, head}};
    int n = 1;
    if (o->info_overlay >= 2) {
        const char *present = o->present >= 0 && o->present <= 5 ? sync[o->present] : sync[0];
        lines[n++] = (OverlayLine){"Frame time", ms};
        lines[n++] = (OverlayLine){"Render", render};
        lines[n++] = (OverlayLine){"Image", image};
        lines[n++] = (OverlayLine){"Frame gen", fg_text(generated)};
        lines[n++] = (OverlayLine){"Sync", present};
        lines[n++] = (OverlayLine){"GPU", gpu};
    }
    char key[sizeof g_key];
    int len = snprintf(key, sizeof key, "%.2f|%d", s, n);
    for (int i = 0; i < n; i++) len += snprintf(key + len, sizeof key - len, "|%s", lines[i].value);
    if (strcmp(key, g_key) != 0) {                      /* the text changed: draw the box again */
        if (!overlay_draw(lines, n, s, &g_px, &g_w, &g_h)) return 0;
        memcpy(g_key, key, sizeof g_key);
        g_gen++;
    }
    out->bgra = g_px;
    out->w = g_w;
    out->h = g_h;
    out->x = out->y = (int)(MARGIN_PX * s);
    out->gen = g_gen;
    return g_px != NULL;
}
