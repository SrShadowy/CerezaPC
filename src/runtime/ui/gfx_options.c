/* Track O (options), first set: config\graphics.ini.
 *
 * Path: WT_GRAPHICS_CONFIG=<file> when set; else graphics.ini beside the file WT_CONFIG names (WT_CONFIG is the
 * path of controllers.ini, nnpad_sdl.c); else <exe folder>\..\config\graphics.ini. Written with the defaults and their
 * documentation when it does not exist, brought up to a new version's by gfx_ini_refresh when it does.
 * Read ONCE at start (the window, the device and the swapchain are made from it).
 * Environment switches of the test scripts (WT_VK_DEVICE, WT_VK_PRESENT, WT_VK_SCALE) win over the file.
 * The controllers.ini reader of nnpad_sdl.c is built around its device sections and is not reusable here: this file has
 * its own 30-line reader (key = value, ';' or '#' comments, section headers ignored).
 *
 * This file reads the options and applies them; the default file's text is in gfx_options_default.c and the editing
 * of the file (gfx_ini_get, gfx_ini_refresh, writing one key) in gfx_options_ini.c. */
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gfx_options_internal.h"
#ifndef L1_LATENCY_DEFAULT
#define L1_LATENCY_DEFAULT 0      /* track L1: normal (coordinator 2026-10-14); low is an option */
#endif
static int g_gfx_latency = L1_LATENCY_DEFAULT;      /* track L1: latency = normal 0 | low 1 | lowest 2 (display.c); read with gfx_latency() */
int gfx_latency(void) { gfx_options(); return g_gfx_latency; }


#define GFX_LOW_SCALE 0.5f
#define GFX_LOW_SCALE_TEXT "0.50"
static GfxOptions g_opt;
static int g_fg_clock;                      /* frame rate 60 + frame generation: paced at 120 (gfx_fg_clock) */
static INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;

static void trim(char *s) {
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    char *b = s;
    while (*b == ' ' || *b == '\t') b++;
    if (b != s) memmove(s, b, strlen(b) + 1);
}
static void opt_path(char *out) {
    const char *e = getenv("WT_GRAPHICS_CONFIG"), *c = getenv("WT_CONFIG");
    char tmp[MAX_PATH], exe[MAX_PATH];
    if (e && e[0]) { snprintf(out, MAX_PATH, "%s", e); return; }
    if (c && c[0]) {
        snprintf(tmp, sizeof tmp, "%s", c);
        char *s = strrchr(tmp, '\\'), *s2 = strrchr(tmp, '/');
        if (s2 > s) s = s2;
        if (s) { *s = 0; snprintf(out, MAX_PATH, "%s\\graphics.ini", tmp); } else snprintf(out, MAX_PATH, "graphics.ini");
        return;
    }
    GetModuleFileNameA(NULL, exe, MAX_PATH);
    char *s = strrchr(exe, '\\'), *s2 = strrchr(exe, '/');      /* '/' on Linux: the executable's folder is found by either separator */
    if (s2 > s) s = s2;
    if (s) *s = 0;
    snprintf(tmp, sizeof tmp, "%s\\..\\config\\graphics.ini", exe);
    if (!_fullpath(out, tmp, MAX_PATH)) snprintf(out, MAX_PATH, "%s", tmp);
}
static const char *const k_filters[GFX_FILTER_COUNT] = {"nearest", "bilinear", "bicubic", "zero_tangent", "bspline",
                                                         "mitchell", "gaussian", "lanczos", "area", "fsr1"};
const char *gfx_filter_name(int filter) { return filter >= 0 && filter < GFX_FILTER_COUNT ? k_filters[filter] : "bilinear"; }
static int filter_of(const char *v) {      /* an unknown value is bilinear */
    for (int i = 0; i < GFX_FILTER_COUNT; i++) if (!_stricmp(v, k_filters[i])) return i;
    return GFX_FILTER_BILINEAR;
}
static int aa_of(const char *v) { return !_stricmp(v, "fxaa") ? 1 : !_stricmp(v, "smaa") ? 2 : 0; }
static int upscaler_of(const char *v) {      /* GfxOptions.upscaler; an unknown value is off */
    static const char *const k[] = {"off", "fsr3", "fsr3_quality", "fsr3_balanced", "fsr3_performance", "fsr3_ultra_performance",
                                    "dlaa", "dlss_quality", "dlss_balanced", "dlss_performance", "dlss_ultra_performance",      /* 6 .. 10 (nvn_vk_dlss.c) */
                                    "fsr4", "fsr4_quality", "fsr4_balanced", "fsr4_performance", "fsr4_ultra_performance"};      /* 11 .. 15 (nvn_vk_fsr4.c) */
    for (int i = 1; i < 16; i++) if (!_stricmp(v, k[i])) return i;
    return 0;
}
static int framegen_of(const char *v) { return !_stricmp(v, "fsr") ? 1 : !_stricmp(v, "dlss") ? 2 : !_stricmp(v, "test") ? 3 : 0; }      /* (on: by frame_generator, below) */      /* GfxOptions.frame_gen (test: WT_FRAMEGEN only, the real frame twice) */
static BOOL CALLBACK opt_load(PINIT_ONCE once, PVOID arg, PVOID *ctx) {
    (void)once; (void)ctx;
    GfxOptions *o = arg ? (GfxOptions *)arg : &g_opt;      /* arg: gfx_option_set reads the file again into a copy */
    int written = 0, unknown = 0;
    memset(o, 0, sizeof *o);
    o->bc7_textures = 1;                       /* #54: a graphics.ini from before the key */
    o->aniso = 16; o->texture_lod_bias = -1.0f;      /* fixed at the sharpest since 2026-11-10: no keys, no menu rows (profile = low and WT_TEXTURE_LOD_BIAS still change them) */
    o->width = 1280; o->height = 720; o->scale = 1.0f; o->present = 5;      /* vsync = auto when the key is missing */
    o->scale_filter = GFX_FILTER_BILINEAR;      /* scaling_filter when the key is missing */
    opt_path(o->path);
    if (!arg && !getenv("WT_GRAPHICS_CONFIG") && !getenv("WT_CONFIG")) gfx_ini_refresh(o->path);      /* a test's file stays as it is */
    FILE *f = fopen(o->path, "rb");
    if (!f) {
        char b[MAX_PATH];
        snprintf(b, sizeof b, "%s", o->path);
        for (char *p = b + 3; *p; p++) if (*p == '\\' || *p == '/') { *p = 0; CreateDirectoryA(b, NULL); *p = '\\'; }
        if ((f = fopen(o->path, "wb")) != NULL) { fwrite(gfx_default_ini, 1, strlen(gfx_default_ini), f); fclose(f); written = 1; }
        f = fopen(o->path, "rb");
    }
    char line[512];
    while (f && fgets(line, sizeof line, f)) {
        char *eq, *key = line, *val;
        trim(line);
        if (!line[0] || line[0] == ';' || line[0] == '#' || line[0] == '[' || !(eq = strchr(line, '='))) continue;
        *eq = 0; val = eq + 1;
        trim(key); trim(val);
        if (!_stricmp(key, "renderer")) o->renderer = 0;        /* one engine (cvk): every value of older files means it */
        else if (!_stricmp(key, "window")) o->window_mode = !_stricmp(val, "borderless") ? 1 : !_stricmp(val, "fullscreen") ? 2 : 0;
        else if (!_stricmp(key, "width")) { int v = atoi(val); if (v >= 320 && v <= 16384) o->width = v; }
        else if (!_stricmp(key, "height")) { int v = atoi(val); if (v >= 180 && v <= 16384) o->height = v; }
        else if (!_stricmp(key, "vsync")) o->present = !_stricmp(val, "on") ? 1 : !_stricmp(val, "off") ? 2 : !_stricmp(val, "mailbox") ? 3 : !_stricmp(val, "display") ? 4 : !_stricmp(val, "auto") ? 5 : 0;
        else if (!_stricmp(key, "gpu")) { if (_stricmp(val, "auto")) snprintf(o->gpu, sizeof o->gpu, "%s", val); }
        else if (!_stricmp(key, "console_mode")) o->handheld = !_stricmp(val, "handheld");
        else if (!_stricmp(key, "resolution_scale")) { float v = (float)atof(val); if (v > 0) o->scale = v; }
        else if (!_stricmp(key, "anisotropic_filtering") || !_stricmp(key, "texture_lod_bias")) { }      /* keys of older files: not used any more */
        else if (!_stricmp(key, "frame_time_overlay")) o->overlay = !_stricmp(val, "on") || !strcmp(val, "1");
        else if (!_stricmp(key, "profile")) o->profile = !_stricmp(val, "low");
        else if (!_stricmp(key, "shader_wait")) o->shader_skip = !_stricmp(val, "skip");
        else if (!_stricmp(key, "latency")) g_gfx_latency = !_stricmp(val, "lowest") ? 2 : !_stricmp(val, "low") ? 1 : 0;      /* track L1 (display.c latency_mode) */
        else if (!_stricmp(key, "model_lod")) o->model_lod_high = !_stricmp(val, "highest");
        else if (!_stricmp(key, "film_grain")) o->no_film_grain = !_stricmp(val, "off");
        else if (!_stricmp(key, "upscaler")) o->upscaler = upscaler_of(val);
        else if (!_stricmp(key, "scaling_filter")) o->scale_filter = filter_of(val);
        else if (!_stricmp(key, "antialiasing")) o->antialiasing = aa_of(val);
        else if (!_stricmp(key, "info_overlay")) o->info_overlay = !_stricmp(val, "full") ? 2 : !_stricmp(val, "fps") ? 1 : 0;
        else if (!_stricmp(key, "sharpness")) { float v = (float)atof(val) / 100.0f; o->sharpness = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
        else if (!_stricmp(key, "frame_generation_hud")) o->frame_gen_no_hud = !_stricmp(val, "off");
        else if (!_stricmp(key, "frame_generation")) { int k = framegen_of(val); o->frame_gen_on = !_stricmp(val, "on") || k == 1 || k == 2; if (k == 1 || k == 2) o->frame_gen_kind = k; }      /* off | on (fsr, dlss: on with that generator, as a test build wrote it) */
        else if (!_stricmp(key, "frame_generator")) { int k = framegen_of(val); if (k == 1 || k == 2) o->frame_gen_kind = k; }
        else if (!_stricmp(key, "aspect")) o->aspect_stretch = !_stricmp(val, "stretch");      /* [Recomps#1] */
        else if (!_stricmp(key, "shader_prepare")) o->shader_prepare = !_stricmp(val, "background") ? 1 : !_stricmp(val, "off") ? 2 : 0;
        else if (!_stricmp(key, "frame_rate")) { int v = atoi(val); o->frame_rate = v < 60 ? 60 : v > 240 ? 240 : v; }      /* [Recomps#1] */
        else if (!_stricmp(key, "hdr")) o->hdr = !_stricmp(val, "off") ? 1 : !_stricmp(val, "on") ? 2 : 0;      /* [Recomps#1] finding 147 */
        else if (!_stricmp(key, "hdr_format")) o->hdr_scrgb = !_stricmp(val, "scrgb");
        else if (!_stricmp(key, "hdr_paper_white")) { float v = (float)atof(val); o->hdr_paper_white = v >= 80.0f && v <= 1000.0f ? v : 0.0f; }      /* auto, or a value out of range */
        else if (!_stricmp(key, "hdr_gamma")) o->hdr_srgb = !_stricmp(val, "srgb");
        else if (!_stricmp(key, "hdr_peak")) { float v = (float)atof(val); o->hdr_peak = v >= 80.0f && v <= 10000.0f ? v : 0.0f; }      /* auto, or a value out of range */
        else if (!_stricmp(key, "cutscene_fps")) o->cutscene_fps = atoi(val) == 60 ? 60 : 30;
        else if (!_stricmp(key, "bc7_textures")) o->bc7_textures = !_stricmp(val, "on");      /* #54 */
        else if (!_stricmp(key, "astc_recompression")) {
            if (!_stricmp(val, "bc3")) o->astc_recompression = 2;
            else if (!_stricmp(val, "bc7")) o->astc_recompression = 3;
            else if (!_stricmp(val, "bc1")) { o->astc_recompression = 2; o->astc_recompression_note = 1; }      /* no BC1 encoder: see the key's note */
            else o->astc_recompression = 0;
        }
        else if (!_stricmp(key, "pause_hint")) {}      /* read by pcmenu.c (pcmenu_hint) */
        else if (!_stricmp(key, "discord_presence")) {}      /* read by presence.c */
        else if (!_stricmp(key, "hud_area")) o->hud_centre = !strcmp(val, "16:9");
        else if (!_stricmp(key, "aspect_ratio")) { float a, b; int n = sscanf(val, "%f:%f", &a, &b); o->aspect_ratio = !_stricmp(val, "auto") ? -1.0f : n == 2 && b > 0 ? a / b : n == 1 ? a : 0.0f; }
        else unknown++;
    }
    if (f) fclose(f);
    if (!o->frame_rate) o->frame_rate = 60;
    if (getenv("WT_UPSCALER")) o->upscaler = upscaler_of(getenv("WT_UPSCALER"));
    if (getenv("WT_SCALE_FILTER")) o->scale_filter = filter_of(getenv("WT_SCALE_FILTER"));
    if (getenv("WT_AA")) o->antialiasing = aa_of(getenv("WT_AA"));
    if (getenv("WT_SHARPNESS")) { float v = (float)atof(getenv("WT_SHARPNESS")) / 100.0f; o->sharpness = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
    {   const char *e = getenv("WT_FRAMEGEN");
        int kind = o->frame_gen_kind ? o->frame_gen_kind : 1;
        o->frame_gen = e ? (!_stricmp(e, "on") ? kind : framegen_of(e)) : o->frame_gen_on ? kind : 0;
    }
    {   /* the mip bias: -1, or WT_TEXTURE_LOD_BIAS (-3 .. 3) */
        const char *e = getenv("WT_TEXTURE_LOD_BIAS");
        if (e) o->texture_lod_bias = (float)atof(e);
        if (o->texture_lod_bias < -3.0f) o->texture_lod_bias = -3.0f;
        if (o->texture_lod_bias > 3.0f) o->texture_lod_bias = 3.0f;
        if (o->texture_lod_bias != 0.0f) printf("graphics options: texture_lod_bias=%.2f (%s): added to the mip level of every texture sampler that uses mip maps\n", o->texture_lod_bias, e ? "WT_TEXTURE_LOD_BIAS" : "graphics.ini");
    }
    {   /* WT_WINDOW=<w>x<h> wins over width / height (window size in the desktop's units, as the keys) */
        const char *e = getenv("WT_WINDOW"); int w, h;
        if (e && sscanf(e, "%dx%d", &w, &h) == 2 && w >= 320 && h >= 180 && w <= 16384 && h <= 16384) { o->width = w; o->height = h; }
    }
    if (!getenv("WT_MODEL_LOD")) _putenv_s("WT_MODEL_LOD", o->model_lod_high ? "highest" : "game");      /* read by the game library */
    else o->model_lod_high = !_stricmp(getenv("WT_MODEL_LOD"), "highest");
    {   /* cutscene_fps: the game library (hooks_timing.c) reads WT_CUTSCENE_FPS; a set variable (test runs) wins */
        const char *e = getenv("WT_CUTSCENE_FPS");
        if (e) o->cutscene_fps = atoi(e) == 60 ? 60 : 30;
        else { if (!o->cutscene_fps) o->cutscene_fps = 30; _putenv_s("WT_CUTSCENE_FPS", o->cutscene_fps == 60 ? "60" : "30"); }
        printf("graphics options: cutscene_fps=%d (%s)%s\n", o->cutscene_fps, e ? "WT_CUTSCENE_FPS" : "graphics.ini",
               o->cutscene_fps == 60 ? ": the title, menus and cutscenes run at 60 (the game's 60 fps mode; movies keep their own rate)" : ": the title, menus and cutscenes at 30, as on the console");
    }
    /* aspect_ratio: the game library and the renderer read RECOMPS_ASPECT; a set variable (test runs) wins */
    if (o->aspect_ratio != -1.0f && (!(o->aspect_ratio >= 0.25f && o->aspect_ratio <= 8.0f) || fabsf(o->aspect_ratio - 16.0f / 9.0f) < 0.001f)) o->aspect_ratio = 0.0f;
    if (o->aspect_ratio > 0.0f && !getenv("RECOMPS_ASPECT")) { char n[32]; snprintf(n, sizeof n, "%.6f", o->aspect_ratio); _putenv_s("RECOMPS_ASPECT", n); }
    if (o->hud_centre && !getenv("RECOMPS_HUD_CENTRE")) _putenv_s("RECOMPS_HUD_CENTRE", "1");
    if (getenv("WT_VK_ASTC_BC")) { int v = atoi(getenv("WT_VK_ASTC_BC")); o->astc_recompression = v ? 2 : 0; }
    if (o->astc_recompression_note) printf("graphics options: WARNING: astc_recompression = bc1 has no encoder here, using bc3 (same 8:1 saving, better quality)\n");
    if (o->astc_recompression && getenv("WT_VK_ASTC_BC") == NULL)
        printf("graphics options: astc_recompression = %s: ASTC textures are stored as %s blocks (less VRAM, some recompression loss); uncompressed keeps them pristine\n",
               o->astc_recompression == 3 ? "bc7" : "bc3", o->astc_recompression == 3 ? "BC7" : "BC3");
    if (getenv("RECOMPS_ASPECT")) printf("graphics options: aspect_ratio %s (the game's screen width / height; experimental, docs/STATUS.md \"Aspect ratios\")\n", getenv("RECOMPS_ASPECT"));
    /* [Recomps#1] frame_rate above 60: switch on the game library's uncapped clock (hooks_timing.c h_frame_clock), which reads
     * RECOMPS_UNCAP with getenv the first time the game's clock runs (after this, at the first frame).
     * The UCRT environment is one per process, so game.dll sees what is set here. Set variables (test runs) win. */
    {   const char *e = getenv("WT_FG_CLOCK");
        g_fg_clock = o->frame_gen && o->cutscene_fps == 60 && o->frame_rate <= 60 && !(e && !atoi(e));
        if (g_fg_clock && o == &g_opt) {
            printf("graphics options: frame rate 60 + frame generation: a 120 Hz clock, the game at 60 and a generated picture between (WT_FG_CLOCK=0: off)\n");
        }
    }
    {   int eff_rate = g_fg_clock ? 120 : o->frame_rate;
        if (o == &g_opt && eff_rate > 60 && !getenv("RECOMPS_UNCAP")) {
            char n[16]; snprintf(n, sizeof n, "%d", eff_rate);
            const char *pe = getenv("WT_PACE_120");      /* [Recomps#1] long frames at 120: the runtime paces (gfx_pace_rate below), not the lifted limiter */
            int paced = !(pe && !atoi(pe));
            _putenv_s("RECOMPS_UNCAP", "1");
            if (!getenv("RECOMPS_UNCAP_FPS")) _putenv_s("RECOMPS_UNCAP_FPS", paced ? "0" : n);
            if (paced && !getenv("WT_GAME_FPS")) _putenv_s("WT_GAME_FPS", g_fg_clock ? "60" : n);      /* the game's frames a second: the step of a route (hooks_timing.c) */
            printf("graphics options: frame_rate=%d: the game's clock measures real time, %s %d fps (experimental; docs/STATUS.md, \"Frame rates above 60\")\n", eff_rate,
                   paced ? "the game released and its pictures presented on a steady tick of" : "NOT capped (WT_PACE_120=0), not paced at", eff_rate);
        }
    }
    if (o->profile == 1) {       /* the low-end profile wins over the three keys it sets, wherever they stand in the file (values: O1_options.md, ) */
        o->scale = GFX_LOW_SCALE; o->aniso = 0; o->texture_lod_bias = 0.0f; o->present = 0;
    }
    printf("graphics profile: %s\n", o->profile == 1 ? "low (weak or integrated GPU): resolution_scale=" GFX_LOW_SCALE_TEXT ", the game's own texture filtering, vsync=clock; these keys of the file are not used"
                                                     : "custom (every key of graphics.ini as written; 'profile = low' is the set for a weak or integrated GPU)");
    static const char *const k_win[3] = {"windowed", "borderless", "fullscreen"}, *const k_vs[6] = {"clock", "on", "off", "mailbox", "display", "auto"};
    printf("graphics options: %s (%s): renderer=%s window=%s %dx%d vsync=%s gpu=%s console_mode=%s resolution_scale=%.2f anisotropic_filtering=%d frame_time_overlay=%s aspect=%s%s\n", o->path,
           written ? "written with the defaults" : f ? "read" : "NOT readable, defaults used", "vulkan", k_win[o->window_mode], o->width, o->height, k_vs[o->present],
           o->gpu[0] ? o->gpu : "auto", o->handheld ? "handheld" : "docked", o->scale, o->aniso, o->overlay ? "on" : "off", o->aspect_stretch ? "stretch" : "keep", unknown ? " (lines with an unknown key were ignored)" : "");
    {   char pw[16]; static const char *const k_hdr[3] = {"auto", "off", "on"};      /* [Recomps#1] finding 147 */
        if (o->hdr_paper_white > 0) snprintf(pw, sizeof pw, "%.0f", o->hdr_paper_white); else snprintf(pw, sizeof pw, "auto");
        printf("graphics options: hdr=%s hdr_format=%s hdr_paper_white=%s hdr_gamma=%s hdr_peak=%.0f (0 = auto)\n", k_hdr[o->hdr], o->hdr_scrgb ? "scrgb" : "hdr10", pw, o->hdr_srgb ? "srgb" : "2.2", o->hdr_peak); }
    if (o->scale != 1.0f && (o->scale < 0.25f || o->scale > 3.0f)) printf("graphics options: resolution_scale=%.2f is outside 0.25 .. 3.0: the nearest of the two is used\n", o->scale);      /* PR #8 (stephenjayakar): above 1.0 allowed (nvn_vk_draw.c RS_MAX = 2.0) */
    fflush(stdout);
    return TRUE;
}
const GfxOptions *gfx_options(void) {
    InitOnceExecuteOnce(&g_once, opt_load, NULL, NULL);
    return &g_opt;
}
/* [Recomps#1] long frames at 120 fps (2026-10-21): the rate display.c paces the game at. Above 60 fps the lifted limiter
 * started every frame on its own 120.000 Hz clock and each picture was presented the moment it was ready, so every
 * millisecond of jitter in the game's logic and our replay reached the screen (on a 238 Hz panel 10-20 % of the frames
 * were not shown for two refreshes, against 1 % at 60). Now display.c paces at frame_rate as it does at 60: the game is
 * released on a tick (the display's vblank when the refresh is k x frame_rate, else our own clock) and its picture is
 * held for the next tick. WT_PACE_120=0: the lifted limiter and pictures as soon as ready, as before. */
int gfx_fg_clock(void) {
    gfx_options();
    return g_fg_clock;
}
int gfx_pace_rate(void) {
    const GfxOptions *o = gfx_options();
    const char *e = getenv("WT_PACE_120"), *u = getenv("RECOMPS_UNCAP_FPS");
    if ((e && !atoi(e)) || (u && atoi(u))) return 60;      /* a test's own limiter rate (RECOMPS_UNCAP_FPS) keeps the old way */
    int rate = g_fg_clock ? 120 : o->frame_rate;
    return rate > 60 ? rate : 60;
}

/* aspect_ratio = auto: the game's screen takes the window's shape (its client size in pixels; borderless and
 * fullscreen: the monitor's), told before the game starts (display.c, before g_ready). 16:9 within 1 % stays the game's own. */
void gfx_aspect_window(int w, int h) {
    if (gfx_options()->aspect_ratio != -1.0f || getenv("RECOMPS_ASPECT") || w <= 0 || h <= 0) return;
    float a = (float)w / (float)h;
    if (a < 0.25f || a > 8.0f || fabsf(a / (16.0f / 9.0f) - 1.0f) < 0.01f) { printf("graphics options: aspect_ratio auto: the window is %dx%d, the game's 16:9\n", w, h); return; }
    char n[32]; snprintf(n, sizeof n, "%.6f", a); _putenv_s("RECOMPS_ASPECT", n);
    printf("graphics options: aspect_ratio auto: the window is %dx%d, the game's screen %s (width / height)\n", w, h, n);
}
/* The PC settings menu (pcmenu.c) changes graphics.ini while the game runs: the key is written (gfx_options_ini.c), then
 * the file is read again into a copy and the keys that apply live are taken over. */
int gfx_option_set(const char *key, const char *val) {
    const char *path = gfx_options()->path;
    if (!gfx_ini_write_key(path, key, val)) return 0;
    if (!_stricmp(key, "model_lod")) _putenv_s("WT_MODEL_LOD", val);
    if (!_stricmp(key, "cutscene_fps")) _putenv_s("WT_CUTSCENE_FPS", val);      /* the reader takes the variable it set itself at start */
    GfxOptions t;
    opt_load(NULL, &t, NULL);
    /* the keys that apply while the game runs (each is acted on by pcmenu.c); a key added later that applies live: one line here */
    g_opt.window_mode = t.window_mode; g_opt.width = t.width; g_opt.height = t.height;
    g_opt.present = t.present; g_opt.aniso = t.aniso; g_opt.aspect_stretch = t.aspect_stretch; g_opt.cutscene_fps = t.cutscene_fps; g_opt.frame_rate = t.frame_rate;
    g_opt.texture_lod_bias = t.texture_lod_bias; g_opt.scale = t.scale; g_opt.hud_centre = t.hud_centre;
    g_opt.model_lod_high = t.model_lod_high; g_opt.no_film_grain = t.no_film_grain; g_opt.upscaler = t.upscaler; g_opt.sharpness = t.sharpness; g_opt.frame_gen = t.frame_gen; g_opt.frame_gen_on = t.frame_gen_on; g_opt.frame_gen_kind = t.frame_gen_kind; g_opt.frame_gen_no_hud = t.frame_gen_no_hud;
    g_opt.hdr = t.hdr; g_opt.hdr_paper_white = t.hdr_paper_white; g_opt.hdr_peak = t.hdr_peak;      /* nvn_vk_draw.c reads them at every present */
    g_opt.scale_filter = t.scale_filter; g_opt.antialiasing = t.antialiasing; g_opt.info_overlay = t.info_overlay;      /* cvk_post.c and cvk_stats.c read them at every present */
    printf("graphics options: %s = %s written to %s\n", key, val, path);
    fflush(stdout);
    return 1;
}
