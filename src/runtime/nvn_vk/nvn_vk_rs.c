/*
 * CerezaPC Vulkan Engine — Resolution Scaling & Internal Scaler (Track O)
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 350 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

/* ---------------------------------------------------------------- images */
static volatile LONG g_hdr_var;
static Tex *g_hdr_tm;
static LONG64 g_hdr_tm_frame;

/* ---- Track O: internal resolution scale (graphics.ini resolution_scale; WT_VK_SCALE wins) */
static float g_rs = -1.0f;
static uint32_t g_rs_flips;
static LONG64 g_rs_images, g_rs_stages, g_rs_fcs, g_rs_tf, g_rs_up, g_rs_down, g_rs_blits;
static LONG64 g_rs_bytes;

#define RS_MAX 3.0f

static float g_rs_r = -1.0f;
static int g_rs_mode;
static float fsr_ratio(int mode); /* nvn_vk_fsr.c */

static float rs_scale(void) {
    if (g_rs < 0) {
        const char *e = getenv("WT_VK_SCALE");
        float v = (e && atof(e) > 0) ? (float)atof(e) : gfx_options()->scale;
        if (v < 0.25f) v = 0.25f;
        if (v > RS_MAX) v = RS_MAX;
        g_rs_mode = gfx_options()->upscaler;
        float r = v / fsr_ratio(g_rs_mode);
        g_rs_r = (r >= 1.0f) ? r : (v < 1.0f ? v : 1.0f);
        MemoryBarrier();
        g_rs = v;
    }
    return g_rs;
}

static float rs_render_scale(void) {
    rs_scale();
    return g_rs_r;
}

static float rs_xstretch(void) {
    static float v = -1;
    if (v < 0) {
        const char *e = getenv("RECOMPS_ASPECT");
        float a = e ? (float)atof(e) : 0.0f;
        v = (a > 16.0f / 9.0f && a <= 8.0f) ? a * 9.0f / 16.0f : 1.0f;
    }
    return v;
}

#define RS_ON (rs_scale() != 1.0f || rs_render_scale() != 1.0f || rs_xstretch() != 1.0f)
#include "rs_pyramid.h"

static int g_rs_bw = 1280, g_rs_bh = 720;
void nvn_vk_rs_base(int w, int h) {
    if (w <= 0 || h <= 0 || (w == g_rs_bw && h == g_rs_bh)) return;
    printf("nvn_vk_scale: screen size %dx%d (the game's window texture; was %dx%d)\n", w, h, g_rs_bw, g_rs_bh);
    g_rs_bw = w;
    g_rs_bh = h;
}

static int rs_extra_class(int w, int h) {
    return (w == 520 && h == 360);
}

static float rs_extra_scale(float base) {
    static float cap = -1;
    if (cap < 0) {
        const char *e = getenv("WT_VK_CLOUD_SCALE");
        cap = e ? (float)atof(e) : 1e9f;
    }
    float v = (base >= 1.0f) ? base * (1440.0f / 520.0f) : base;
    if (v > cap) v = cap;
    return (v < 1.0f && base >= 1.0f) ? 1.0f : v;
}

static int rs_window_class(int w, int h) {
    for (int k = 0; k < 7; k++) {
        if (w == g_rs_bw >> k && h == g_rs_bh >> k) return 1;
    }
    if (w < 40 || h < 22) return 0;
    double a = (double)w / h;
    double b = (double)g_rs_bw / g_rs_bh;
    return (a > b * 0.985 && a < b * 1.015);
}

static int rs_169_class(int w, int h) {
    double a = (double)w / h;
    double b = 16.0 / 9.0;
    return (!rs_window_class(w, h) && w >= 40 && h >= 22 && a > b * 0.985 && a < b * 1.015);
}

static int rs_screen_class(int w, int h) {
    return (rs_extra_class(w, h) || rs_window_class(w, h) || rs_169_class(w, h));
}

static void rs_size(int gw, int gh, int post, int *w, int *h) {
    float base = post ? rs_scale() : rs_render_scale();
    float sc = rs_extra_class(gw, gh) ? rs_extra_scale(base) : base;
    float xs = rs_169_class(gw, gh) ? rs_xstretch() : 1.0f;
    *w = (int)((float)gw * sc * xs + 0.5f);
    *h = (int)((float)gh * sc + 0.5f);
    if (*w < 1) *w = 1;
    if (*h < 1) *h = 1;
}

static int rs_edge(int v, float s, int max) {
    double r = floor((double)v * s + 0.5);
    return r < 0 ? 0 : r > max ? max : (int)r;
}

int nvn_front_tex_is_window(const Tex *t);
static Tex *g_wintex[8];
static LONG64 g_rs_mixed, g_rs_twoscale;

static int wintex_is(const Tex *t) {
    if (nvn_front_tex_is_window(t)) return 1;
    for (int i = 0; i < 8; i++) {
        if (g_wintex[i] == t) return 1;
    }
    return 0;
}

static void wintex_note(Tex *t) {
    if (!t || wintex_is(t)) return;
    for (int i = 0; i < 8; i++) {
        if (!g_wintex[i]) {
            g_wintex[i] = t;
            return;
        }
    }
}

static Tex *g_rs_keep[256];
static int g_rs_nkeep;
static LONG64 g_rs_demoted;
static int g_rs_demoting;

static Tex *g_rs_fine_kept, *g_rs_fine_full;
static LONG64 g_rs_fine_draws;

static int rs_fine_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("WT_VK_MISTDEPTH");
        on = !e ? 1 : !strcmp(e, "alt") ? 2 : (atoi(e) != 0);
    }
    return (on == 2) ? (int)(nvn_front_frame_next() & 1) : on;
}

static Tex *g_rs_post[64];
static int g_rs_npost;

static int rs_post_has(const Tex *t) {
    for (int i = 0; i < g_rs_npost; i++) {
        if (g_rs_post[i] == t) return 1;
    }
    return 0;
}

static void rs_post_forget(const Tex *t) {
    for (int i = 0; i < g_rs_npost; i++) {
        if (g_rs_post[i] == t) {
            g_rs_post[i] = g_rs_post[--g_rs_npost];
            return;
        }
    }
}

static int rs_keep_has(const Tex *t) {
    for (int i = 0; i < g_rs_nkeep; i++) {
        if (g_rs_keep[i] == t) return 1;
    }
    return 0;
}

static void rs_keep_forget(const Tex *t) {
    for (int i = 0; i < g_rs_nkeep; i++) {
        if (g_rs_keep[i] == t) {
            g_rs_keep[i] = g_rs_keep[--g_rs_nkeep];
            return;
        }
    }
}

static int rs_ui_native(void) {
    static int on = -1;
    if (on < 0) {
        on = (getenv("WT_VK_UI_NATIVE") && atoi(getenv("WT_VK_UI_NATIVE")));
    }
    return on;
}
