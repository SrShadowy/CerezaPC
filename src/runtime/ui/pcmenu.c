/* PC settings menu: a panel drawn by the runtime over the game, for the keys of graphics.ini.
 *
 * Open: F1 on the keyboard, or Start + Select (Plus + Minus) on player 1's controller; seen at the game's own pad reads
 * (pcmenu_gate, nnhid.c), so nothing runs while it is closed but one key and one mask test per read. While it is open:
 *   - the game is held: every guest thread stops at its next SDK call (hostrt.c g_guest_frozen, the console's suspension);
 *     its sound runs dry; the game's pad reads (none while held) get an idle pad, and after the menu
 *     closes too, until the buttons that closed it are let go;
 *   - a thread of its own reads player 1 (nnhid_menu_read: test scripts, the keyboard player's keys, the first controller),
 *     the arrow keys / Enter / Escape / F1 and the mouse, and posts a job to the render thread about 60 times a second that
 *     presents the game's last picture again with the panel over it (nvn_vk_pcmenu.c).
 * Controls: up / down choose a row, left / right (or A / Enter, B / Escape closes) change it; the mouse: point at a row,
 * click on the value (on '‹' for the one before). A change is written to graphics.ini at once (gfx_option_set: comments and
 * other keys kept) and applied while the game runs where the runtime can: cutscene_fps (the game library's switch), vsync
 * (present mode and pacing), the window (Linux), model detail, film grain, aspect,
 * resolution_scale (when the panel closes, so that going past 3.0 does not make its images; from the game's Options rows at
 * once: nvn_vk_draw.c rs_apply). The rest (frame_rate) is marked "applies at the next start". A key set by an environment
 * variable is shown and locked.
 * Rows with `optional` appear only when graphics.ini has their key (for keys of later builds; a frame-rate cap: one more row,
 * and its live field in gfx_option_set). Anisotropic filtering and the mip bias are fixed (16, -1; gfx_options.c) and have no rows since 2026-11-10.
 * The panel: drawn on the CPU (BGRA) when something changes, text with stb_truetype (third_party/, public domain / MIT) in
 * subsets of Marcellus and Source Sans 3 (SIL OFL 1.1, third_party/OFL-*.txt), embedded with #embed;
 * opaque, the whole window. The same drawing
 * makes the first-start screen (draw_prep) for nvn_vk_draw.c.
 * Some rows are not graphics.ini's: button_prompts, swap_confirm and layout, of controllers.ini, shown by the game when it runs on (prompts.c).
 * A second page, Controls, has the buttons of gameplay by character (docs/RE_NOTES.md section 9): A on a row, then the button
 * to use for it, or left / right to go through them (for a player without a pad to press). A button already in use changes
 * places with the row's: a layout stays one button per action. From the game's Options, Controller, Controls it opens by itself.
 * Test aids: WT_PCMENU_SHOT=<folder> (nvn_vk_pcmenu.c), WT_PCMENU_OPEN=<seconds> opens it that long after the first pad
 * read (for scripted runs without keys), WT_PCMENU_LOG=1 logs each input step. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <time.h>
#include "gfx_options.h"
#include "rebind.h"
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "third_party/stb_truetype.h"

static const unsigned char k_font_head[] = {               /* Marcellus (SIL OFL 1.1, third_party/OFL-Marcellus.txt): titles */
#embed "third_party/Marcellus-pcmenu.ttf"
};
static const unsigned char k_font_ui[] = {                 /* Source Sans 3 Regular and SemiBold (SIL OFL 1.1, third_party/OFL-SourceSans3.txt) */
#embed "third_party/SourceSans3-pcmenu.ttf"
};
static const unsigned char k_font_uib[] = {
#embed "third_party/SourceSans3-SemiBold-pcmenu.ttf"
};

extern volatile LONG g_guest_frozen;
extern volatile LONG g_display_close;                      /* display.c: the window is being closed (the game must run to exit) */
__declspec(dllimport) extern volatile int game_cutscene_fps, game_model_lod;
void nnhid_menu_read(uint64_t *buttons, int *lx, int *ly, int swap_ab);
__declspec(dllimport) extern volatile int game_hud_centre;        /* hooks_ui_aspect.c */
int nnhid_menu_key(int vk);
uint32_t nnhid_menu_pad(void);
int nvn_front_post_pcmenu(void);                           /* nvn_gl.c: 0 = not the Vulkan renderer */
int nvn_vk_hdr_on(void);                                   /* nvn_vk.c: the picture goes out as HDR now */
void display_vsync_apply(void);
int display_window_apply(void);
void display_mouse_want(int on);
int nnpad_mouse_cfg(float *sens, int *invert);
const char *nnpad_prompts_setting(void);
int nnpad_prompts_set(const char *val);
const char *nnpad_menu_swap_setting(void);
int nnpad_menu_swap_set(const char *val);
int nnpad_menu_swapped(void);
const char *nnpad_layout_setting(void);
int nnpad_layout_set(const char *val);
int nnpad_button_prompts(void);
int nnpad_prompts_by_letter(void);
int nnpad_bind_get(int ch, unsigned char *out);
int nnpad_bind_set(int ch, const unsigned char *b);
int options_control_type(int ch);

/* A_PROMPTS, A_MENU_SWAP, A_LAYOUT: keys of controllers.ini. A_PAGE: a row that opens the Controls page; from A_CHAR on its rows */
enum { A_LIVE, A_CUT, A_FPS, A_MODEL, A_VSYNC, A_WINDOW, A_SIZE, A_SCALE, A_RESTART, A_HUD, A_PROMPTS, A_MENU_SWAP, A_LAYOUT, A_PAGE, A_CHAR, A_PRESET, A_BIND };
#define ROW_VALUES 16
typedef struct {
    const char *key, *label, *help, *env, *dflt;           /* dflt: the reader's value when the key is not in the file */
    int apply, optional;
    const char *val[ROW_VALUES], *name[ROW_VALUES];
    int slot;                                              /* A_BIND: the Pro button that does this in Type A */
} Row;
#define BIND(key, label, slot) {key, label, "A, then the button to use (it changes places with the one that had it). Left / right go through them.", NULL, NULL, A_BIND, 0, {0}, {0}, slot}
static const Row k_rows[] = {
    {"window", "Display mode", "Windowed: a window of the size below. Borderless and fullscreen cover the monitor the window is on.", NULL, "windowed", A_WINDOW, 0,
     {"windowed", "borderless", "fullscreen"}, {"Windowed", "Borderless", "Fullscreen"}},
    {"size", "Window size", "The window's size in windowed mode. The game is drawn at the internal resolution and shown at this size.", "WT_WINDOW", NULL, A_SIZE, 0,
     {"1280x720", "1600x900", "1920x1080", "2560x1440", "3840x2160"}, {"1280 \xC3\x97 720", "1600 \xC3\x97 900", "1920 \xC3\x97 1080", "2560 \xC3\x97 1440", "3840 \xC3\x97 2160"}},
    {"vsync", "Vertical sync", "Auto: locked to a 60 / 120 / 240 Hz display, else the program's own 60 Hz clock. Off: no waiting, tearing allowed. On: the swapchain's FIFO.", "WT_VK_PRESENT", "auto", A_VSYNC, 0,
     {"auto", "display", "clock", "off", "on", "mailbox"}, {"Auto", "Display", "Clock", "Off", "On", "Mailbox"}},
    {"fps", "Frame rate", "30: the game as made, as on the console. 60: smooth, by real time. 90 and 120 are experimental (some effects and countdowns can run faster) and apply at the next start.", "WT_CUTSCENE_FPS", "30", A_FPS, 0,
     {"30", "60", "90", "120"}, {"30 fps (original)", "60 fps", "90 fps", "120 fps"}},
    {"cutscene_fps", "Cutscene frame rate", "The title, menus and cutscenes at 30 fps as on the console, or at 60 like gameplay. Movies keep their own rate.", "WT_CUTSCENE_FPS", "30", A_CUT, 0,
     {"30", "60"}, {"30 fps", "60 fps"}},
    {"frame_rate", "Frame rate (experimental)", "EXPERIMENTAL above 60: the game keeps real time, but some effects, input windows and countdowns may still run faster than at 60. Applies at the next start.", NULL, "60", A_RESTART, 0,
     {"60", "90", "120"}, {"60 fps", "90 fps", "120 fps"}},
    {"resolution_scale", "Internal resolution", "The size the game renders at (900p is its own). Applies when this panel closes. The first time away from 900p the game may stop for a while as its shaders are prepared.", "WT_VK_SCALE", "1.0", A_SCALE, 0,
     {"0.4", "0.5", "0.6", "0.75", "0.8", "1.0", "1.2", "1.6", "2.0", "2.4", "3.0"},
     {"360p", "450p", "540p", "675p", "720p", "900p", "1080p", "1440p", "1800p", "2160p", "2700p"}},
    {"scaling_filter", "Scaling filter", "How the game's picture is scaled to the window. FSR 1 upscales with AMD's EASU and sharpens with RCAS (see Sharpness). Lanczos and the cubic filters are sharper than Bilinear; Nearest keeps hard pixels.", "WT_SCALE_FILTER", "bilinear", A_LIVE, 0,
     {"bilinear", "nearest", "bicubic", "zero_tangent", "bspline", "mitchell", "gaussian", "lanczos", "area", "fsr1"},
     {"Bilinear", "Nearest", "Bicubic", "Zero tangent", "B-spline", "Mitchell", "Gaussian", "Lanczos", "Area", "FSR 1"}},
    {"sharpness", "Sharpness", "Sharpens the picture with AMD's RCAS, when the Scaling filter is FSR 1. High values can show bright outlines and more noise.", "WT_SHARPNESS", "0", A_LIVE, 0,
     {"0", "20", "40", "60", "80", "100"}, {"Off", "20 %", "40 %", "60 %", "80 %", "100 %"}},      /* (nvn_vk_fsr.c fsr_run) */
    {"antialiasing", "Anti-aliasing", "Smooths jagged edges at the game's resolution, before it is scaled. FXAA is fast and soft; SMAA 1x is sharper and costs a little more.", "WT_AA", "off", A_LIVE, 0,
     {"off", "fxaa", "smaa"}, {"Off", "FXAA", "SMAA 1x"}},
    {"frame_generation", "Frame generation", "Experimental: a generated picture between two frames, doubling the game's frame rate (30, 60, 90, 120 or custom). Adds about half a frame of delay.", NULL, "off", A_LIVE, 0,
     {"off", "on"}, {"Off", "On"}},
    {"info_overlay", "Info overlay", "A box over the game with the frame rate. Full adds the frame time, the resolution, the anti-aliasing and scaling filter in use, frame generation, sync and the GPU.", NULL, "off", A_LIVE, 0,
     {"off", "fps", "full"}, {"Off", "FPS", "Full"}},
    {"model_lod", "Model detail", "Highest: models keep their finest detail at any distance and far ones stay drawn. Weaker GPUs may lose frame rate.", "WT_MODEL_LOD", "game", A_MODEL, 0,
     {"game", "highest"}, {"Game", "Highest"}},
    {"film_grain", "Film grain", "The game's moving noise over the picture. Off: a clean picture; the vignette stays.", NULL, "on", A_LIVE, 0,
     {"on", "off"}, {"On", "Off"}},
    {"upscaler", "Upscaling", "Experimental: FSR 3.1, DLSS or FSR 4. Native AA smooths jagged edges, shimmer and fading objects over frames. Quality to Ultra Performance draw the scene smaller and upscale it (above 900p). DLAA, DLSS and FSR 4 need your own DLLs beside cereza-game (NVIDIA: nvngx_dlss.dll; AMD: amd_fidelityfx_loader_vk.dll and amd_fidelityfx_upscaler_vk.dll), else FSR 3.1 runs. Applies when this panel closes.", "WT_UPSCALER", "off", A_SCALE, 0,
     {"off", "fsr3", "fsr3_quality", "fsr3_balanced", "fsr3_performance", "fsr3_ultra_performance", "dlaa", "dlss_quality", "dlss_balanced", "dlss_performance", "dlss_ultra_performance",
      "fsr4", "fsr4_quality", "fsr4_balanced", "fsr4_performance", "fsr4_ultra_performance"},
     {"Off", "FSR 3 Native AA", "FSR 3 Quality", "FSR 3 Balanced", "FSR 3 Performance", "FSR 3 Ultra Performance", "DLAA", "DLSS Quality", "DLSS Balanced", "DLSS Performance", "DLSS Ultra Performance",
      "FSR 4 Native AA", "FSR 4 Quality", "FSR 4 Balanced", "FSR 4 Performance", "FSR 4 Ultra Performance"}},      /* the DLSS values need an NVIDIA RTX GPU and the player's nvngx_dlss.dll; else FSR runs */
    {"frame_generator", "Frame generation: type", "Whose frame generation makes the pictures. FSR: AMD's amd_fidelityfx_loader_vk.dll and amd_fidelityfx_framegeneration_vk.dll. DLSS: NVIDIA's nvngx_dlss.dll and nvngx_dlssg.dll (RTX 40 or newer). Copy them beside cereza-game.", NULL, "fsr", A_LIVE, 0,
     {"fsr", "dlss"}, {"FSR", "DLSS"}},
    {"frame_generation_hud", "Frame generation: HUD", "On: the generator also gets each frame without the HUD, so health bars, the combo counter and prompts stay sharp on generated pictures. Off: the finished frame only (the HUD can smear). Try Off if the HUD flickers.", "WT_FG_HUD", "on", A_LIVE, 0,
     {"on", "off"}, {"On", "Off"}},      /* (nvn_vk_fg.c fg_draw) */
    {"hdr", "HDR", "Auto: HDR output while the desktop's HDR is on for this monitor. The scene's lights go above white, up to HDR peak; menus and the HUD stay at white.", NULL, "auto", A_LIVE, 0,
     {"auto", "off", "on"}, {"Auto", "Off", "On"}},
    {"hdr_paper_white", "HDR white", "How bright the game's white is with HDR on. Auto: the desktop's brightness of SDR programs.", NULL, "auto", A_LIVE, 0,
     {"auto", "100", "150", "200", "250", "300", "400"}, {"Auto", "100 nits", "150 nits", "200 nits", "250 nits", "300 nits", "400 nits"}},
    {"hdr_peak", "HDR peak", "How bright the scene's brightest parts get with HDR on: your monitor's peak brightness. Auto: what the desktop says (Linux), 1000 on Windows.", NULL, "auto", A_LIVE, 0,
     {"auto", "400", "600", "800", "1000", "1500", "2000", "4000"}, {"Auto", "400 nits", "600 nits", "800 nits", "1000 nits", "1500 nits", "2000 nits", "4000 nits"}},
    {"aspect", "Picture fit", "Keep shape: the picture keeps its shape, with black bars on a window of another shape. Stretch: it fills the window.", NULL, "keep", A_LIVE, 0,
     {"keep", "stretch"}, {"Keep shape", "Stretch"}},
    {"aspect_ratio", "Aspect ratio", "Fixed: the game's 16:9. Unlocked: the window's shape at the start (borderless and fullscreen: the monitor's); wider shows more at the sides, narrower more above and below.", "RECOMPS_ASPECT", "16:9", A_RESTART, 0,
     {"16:9", "auto"}, {"Fixed", "Unlocked"}},
    {"hud_area", "HUD layout", "With an aspect ratio wider than 16:9. Full Screen: health, gauges and score at the screen's edges. Centered: in a 16:9 area in the middle.", NULL, "screen", A_HUD, 0,
     {"screen", "16:9"}, {"Full Screen", "Centered"}},
    {"button_prompts", "Button prompts", "Which buttons the game shows. Auto follows what you use, pad, keyboard or mouse. The others always show that set.", NULL, "auto", A_PROMPTS, 0,
     {"auto", "playstation", "xbox", "switch", "keyboard"}, {"Auto", "PlayStation", "Xbox", "Switch", "Keyboard"}},
    {"swap_confirm", "Swap Confirm", "Menus confirm with B and go back with A, and show it. Gameplay and the keyboard stay the same. This panel follows when it next opens.", NULL, "off", A_MENU_SWAP, 0,
     {"off", "on"}, {"Off", "On"}},
    {"layout", "Face buttons", "Position: the right button acts as A, as on a Switch. Printed letter: the button marked A, Cross as A on PlayStation pads.", NULL, "auto", A_LAYOUT, 0,
     {"auto", "positional", "labels"}, {"Auto", "Position", "Printed letter"}},
    {"controls", "Controls", "Rebind every button of gameplay, for Bayonetta and for Viola. Menus keep theirs, and the game's prompts show yours.", NULL, "open", A_PAGE, 0,
     {"open"}, {"Open"}},
    {"bind_character", "Character", "Each character keeps a layout.", NULL, "bayonetta", A_CHAR, 0, {"bayonetta", "viola"}, {"Bayonetta", "Viola"}},
    {"bind_preset", "Preset", "The game's four control types, as a start. Game's setting: no layout, what the save had.", NULL, "game", A_PRESET, 0,
     {"game", "a", "b", "c", "d"}, {"Game's setting", "Type A", "Type B", "Type C", "Type D"}},
    BIND("bind_punch", "Punch", 2), BIND("bind_kick", "Kick", 0), BIND("bind_jump", "Jump", 1), BIND("bind_shoot", "Shoot", 3),
    BIND("bind_dodge", "Dodge", RB_ZR), BIND("bind_demon", "Demon Slave", RB_ZL), BIND("bind_weapon", "Weapon Switch", RB_L),
    BIND("bind_stance", "Stance Change", RB_R), BIND("bind_lock", "Camera / Lock On", 5), BIND("bind_way", "Waypoint", 4),
    BIND("bind_d1", "Demon Select, left", 12), BIND("bind_d2", "Demon Select, up", 13), BIND("bind_d3", "Demon Select, right", 14),
    BIND("bind_taunt", "Taunt", RB_DOWN), BIND("bind_sub", "Subscreen", 11), BIND("bind_pause", "Pause", 10),
};
#define NROW ((int)(sizeof k_rows / sizeof k_rows[0]))
/* The pages, as a list at the left like the game's own Options screen. A row is on a page by its key; a row that is not
 * listed has no page and is not shown: what the engine (cvk) does not have yet (the FSR 3 / DLSS / FSR 4 upscalers, HDR,
 * film grain; frame generation is the engine's own, one Off / On row) and the two keys the Frame rate row sets together
 * (cutscene_fps and frame_rate: in this game everything runs in the 30 fps mode, which only cutscene_fps = 60 leaves) and what does nothing in this game (swap confirm and the Controls page's
 * per-character rebinding).
 * // shortcut: add the key here when the game has the feature. The launcher's graphics tab lists
 * the same keys (launcher/core/options_schema.py; tools/qa/options_sync.py checks both). */
enum { PG_NONE, PG_DISPLAY, PG_GRAPHICS, PG_INPUT, PG_COUNT };
static const char *const k_tab_name[PG_COUNT] = {"", "Display", "Graphics", "Input"};
static const char *const k_tab_help[PG_COUNT] = {"", "The window, vertical sync, the frame rate and the shape of the picture.",
    "How the picture is scaled and smoothed. These apply at once; the internal resolution at the next start.",
    "How the face buttons of your pad map to the game's A, B, X and Y, and which button pictures the game shows."};
static const struct { const char *key; int page; } k_tabs[] = {
    {"window", PG_DISPLAY}, {"size", PG_DISPLAY}, {"vsync", PG_DISPLAY}, {"fps", PG_DISPLAY},
    {"aspect", PG_DISPLAY}, {"aspect_ratio", PG_DISPLAY}, {"hud_area", PG_DISPLAY},
    {"resolution_scale", PG_GRAPHICS}, {"scaling_filter", PG_GRAPHICS}, {"sharpness", PG_GRAPHICS}, {"antialiasing", PG_GRAPHICS}, {"frame_generation", PG_GRAPHICS}, {"info_overlay", PG_GRAPHICS}, {"model_lod", PG_GRAPHICS},
    {"layout", PG_INPUT}, {"button_prompts", PG_INPUT},
};
static int row_tab(int i) {
    for (size_t k = 0; k < sizeof k_tabs / sizeof k_tabs[0]; k++) if (!strcmp(k_tabs[k].key, k_rows[i].key)) return k_tabs[k].page;
    return PG_NONE;
}

static SRWLOCK g_lock = SRWLOCK_INIT;
static volatile LONG g_open, g_work, g_job;
static ULONGLONG g_open_at, g_close_at;                    /* the opening's and the closing's start (the GPU path animates them: pcmenu_gpu_scene) */
#define PCM_OPEN_MS 320                                        /* the opening: a quick start, a gradual finish (ease_out) */
#define PCM_CLOSE_MS 220                                       /* the closing: the same way back, quicker */
static volatile LONG g_release;                            /* a bit per npad id: that player still holds what was pressed in the menu */
static int g_sel, g_cur[NROW], g_start[NROW], g_shown[NROW], g_lock_why[NROW], g_inited, g_said_restart[NROW], g_nowin;
static char g_raw[NROW][32];                               /* a value of the file that is none of the row's: shown as it is */
static unsigned g_ver;
static int g_env_cut, g_env_set[NROW];
static int g_swap;                                         /* swap_confirm as this opening of the panel began: a change must not turn the press that made it into "close" */
static int g_tab = PG_DISPLAY, g_zone, g_scroll, g_ret_sel;      /* the page chosen at the left; 0 focus on the pages, 1 on the rows; the first row shown (Controls); the row to go back to */
static int g_page, g_direct;                               /* 1 = Controls, the rows from A_CHAR on; g_direct: opened there, so back closes */
static int g_ch, g_cap = -1, g_fam, g_letter;              /* the character shown; the row that waits for a button; the button names */
static uint8_t g_b[2][16];                                 /* the layouts shown: as saved, else the game's type */
static int g_b_on[2];                                      /* saved */
/* the environment as the program started (gfx_options sets WT_CUTSCENE_FPS itself, later) */
__attribute__((constructor)) static void pcmenu_env(void) {
    for (int i = 0; i < NROW; i++) g_env_set[i] = k_rows[i].env && getenv(k_rows[i].env) != NULL;
}
static int row_on(int i) { return g_shown[i] && g_page == (k_rows[i].apply >= A_CHAR) && (g_page || row_tab(i) == g_tab); }
static int row_count(int i) { if (k_rows[i].apply == A_BIND) return 16; int n = 0; while (n < ROW_VALUES && k_rows[i].val[n]) n++; return n; }
static int fps_from_file(void) {                           /* the Frame rate row from its two keys: cutscene_fps leaves the 30 fps mode, frame_rate goes above 60 */
    char c[16] = "30", f[16] = "60";
    gfx_ini_get("cutscene_fps", c, sizeof c);
    gfx_ini_get("frame_rate", f, sizeof f);
    if (atoi(c) != 60) return 30;                          /* frame_rate does nothing in the 30 fps mode (measured: 30 fps with frame_rate = 120) */
    int fr = atoi(f);
    return fr > 60 ? fr : 60;
}
static int find_val(int i, const char *v) {
    for (int k = 0; k < row_count(i); k++) {
        if (!_stricmp(k_rows[i].val[k], v)) return k;
        char *e; double a = strtod(v, &e), b = atof(k_rows[i].val[k]);       /* numbers: 1 = 1.0, 0.50 = 0.5 */
        if (e != v && !*e && strspn(k_rows[i].val[k], "+-.0123456789") == strlen(k_rows[i].val[k]) && fabs(a - b) < 1e-6) return k;
    }
    return -1;
}
static void binds_show(void) {                             /* the Controls rows from the layouts */
    for (int i = 0; i < NROW; i++) {
        const Row *r = &k_rows[i];
        if (r->apply == A_CHAR) g_cur[i] = g_ch;
        else if (r->apply == A_BIND) g_cur[i] = g_b[g_ch][r->slot];
        else if (r->apply == A_PRESET) {
            g_cur[i] = g_b_on[g_ch] ? -1 : 0;
            for (int t = 0; t < 4 && g_cur[i] < 0; t++) { uint8_t p[16]; rb_preset(g_ch, t, p); if (!memcmp(p, g_b[g_ch], 16)) g_cur[i] = t + 1; }
            if (g_cur[i] < 0) snprintf(g_raw[i], sizeof g_raw[i], "Custom");
        } else continue;
        g_start[i] = g_cur[i];
    }
}
static void binds_load(void) {
    for (int ch = 0; ch < 2; ch++) if (!(g_b_on[ch] = nnpad_bind_get(ch, g_b[ch]))) rb_preset(ch, options_control_type(ch), g_b[ch]);
    binds_show();
}
static int bind_assign(int slot, int button) {             /* the button that had it takes the row's old one */
    uint8_t *r = g_b[g_ch];
    for (int b = 0; b < 16; b++) if (r[b] == button) r[b] = r[slot];
    r[slot] = (uint8_t)button;
    g_b_on[g_ch] = 1;
    return nnpad_bind_set(g_ch, r);
}
static void tab_first(void) { g_sel = 0; while (g_sel < NROW - 1 && !row_on(g_sel)) g_sel++; g_scroll = 0; }
static void tab_step(int d) {                              /* the page before or after: stops at the ends */
    int t = g_tab + d;
    if (t >= PG_DISPLAY && t < PG_COUNT) { g_tab = t; tab_first(); g_ver++; }
}
static void page_go(int page) {                            /* 1: the Controls page; 0: back to the pages (from Controls: onto its row) */
    int from_controls = g_page && !page;
    if (page && !g_page) g_ret_sel = g_sel;
    g_page = page; g_cap = -1;
    if (page) { g_zone = 1; tab_first(); }
    else if (from_controls) { g_tab = PG_INPUT; g_zone = 1; g_sel = g_ret_sel; g_scroll = 0; if (!row_on(g_sel)) tab_first(); }
    else { g_tab = PG_DISPLAY; g_zone = 0; tab_first(); }  /* the opening */
}
static void menu_init(void) {                              /* the first opening: the file's values = what runs */
    const GfxOptions *o = gfx_options();
    char v[64];
    for (int i = 0; i < NROW; i++) {
        const Row *r = &k_rows[i];
        int have = r->apply == A_SIZE || r->apply == A_FPS || r->apply == A_PROMPTS || r->apply == A_MENU_SWAP || r->apply >= A_LAYOUT || gfx_ini_get(r->key, v, sizeof v);
        if (r->apply == A_SIZE) snprintf(v, sizeof v, "%dx%d", o->width, o->height);      /* WT_WINDOW included */
        else if (r->apply == A_FPS) snprintf(v, sizeof v, "%d", fps_from_file());
        else if (r->apply == A_PROMPTS) snprintf(v, sizeof v, "%s", nnpad_prompts_setting());
        else if (r->apply == A_MENU_SWAP) snprintf(v, sizeof v, "%s", nnpad_menu_swap_setting());
        else if (r->apply == A_LAYOUT) snprintf(v, sizeof v, "%s", nnpad_layout_setting());
        else if (r->apply == A_BIND) { g_shown[i] = 1; continue; }
        else if (!have || r->apply >= A_PAGE) snprintf(v, sizeof v, "%s", r->dflt);
        g_shown[i] = !r->optional || have;
        if ((g_cur[i] = find_val(i, v)) < 0) snprintf(g_raw[i], sizeof g_raw[i], "%s", v);
        g_start[i] = g_cur[i];
        g_lock_why[i] = g_env_set[i] ? 1 : o->profile == 1 && (!strcmp(r->key, "vsync") || !strcmp(r->key, "resolution_scale")) ? 2 : 0;
    }
    if (!g_shown[g_sel]) g_sel = 0;
    g_inited = 1;
}

/* The look (the game's own menus): a lighter sheet of paper, its edge wobbling down a 22 degree diagonal over parchment with
 * teal foliage, settings as a staircase of rows stepping down the diagonal, the chosen row a slate brush stroke, a soft
 * message wash and the button hints at the bottom. The in-game panel is the sheet alone over the game's picture (the CPU
 * fallback, which cannot show the game there, shows the parchment on the left). Everything is laid out for 1280 x 720 and scaled by s = min(W / 1280, H / 720); the rows
 * keep to the right edge. */
static stbtt_fontinfo g_f_head, g_f_ui, g_f_uib;          /* Marcellus (titles); Source Sans 3 Regular and SemiBold */
static uint8_t *g_px;                                      /* the panel */
static int g_pw, g_ph, g_rect[4], g_for_w, g_for_h;
/* A layer: the same size as the panel, premultiplied BGRA, with the box that was drawn in. While g_to is set, put()
 * draws into it instead of the panel; layer_over() composes it onto the panel: the words are drawn once a version over
 * a cached ground. */
typedef struct { uint8_t *px; int n, x0, y0, x1, y1; } Layer;              /* n: the pixels allocated */
static Layer *g_to;
static void layer_clear(Layer *l) {
    if (!l->px || l->n != g_pw * g_ph) { free(l->px); l->px = calloc((size_t)g_pw * g_ph, 4); l->n = g_pw * g_ph; }
    else memset(l->px, 0, (size_t)g_pw * g_ph * 4);
    l->x0 = g_pw; l->y0 = g_ph; l->x1 = l->y1 = 0;
}
static void layer_over(const Layer *l) {
    if (!l->px) return;
    for (int j = l->y0; j < l->y1; j++) for (int i = l->x0; i < l->x1; i++) {
        const uint8_t *q = l->px + ((size_t)j * g_pw + i) * 4;
        if (!q[3]) continue;
        uint8_t *p = g_px + ((size_t)j * g_pw + i) * 4;
        float k = 1 - q[3] / 255.0f;
        p[0] = (uint8_t)(p[0] * k + q[0] + 0.5f); p[1] = (uint8_t)(p[1] * k + q[1] + 0.5f); p[2] = (uint8_t)(p[2] * k + q[2] + 0.5f);
    }
}
static void layer_blend(int x, int y, float b, float g, float r, float a) {   /* a premultiplied source over the layer */
    Layer *l = g_to;
    uint8_t *p = l->px + ((size_t)y * g_pw + x) * 4;
    float k = 1 - a;
    p[0] = (uint8_t)(p[0] * k + b + 0.5f); p[1] = (uint8_t)(p[1] * k + g + 0.5f); p[2] = (uint8_t)(p[2] * k + r + 0.5f); p[3] = (uint8_t)(p[3] * k + a * 255 + 0.5f);
    if (x < l->x0) l->x0 = x; if (y < l->y0) l->y0 = y; if (x + 1 > l->x1) l->x1 = x + 1; if (y + 1 > l->y1) l->y1 = y + 1;
}
static unsigned g_drawn_ver = ~0u, g_gen;
static int g_tab_y[PG_COUNT], g_tab_x0[PG_COUNT], g_tab_x1[PG_COUNT], g_tab_h;            /* the boxes of the page list (the mouse) */
static int g_row_y[NROW], g_row_h, g_row_x0[NROW], g_row_x1[NROW], g_val_x0[NROW], g_val_x1[NROW], g_close_r[4];   /* row_x: a row's own span (hover, clicks) */
typedef struct { uint8_t b, g, r; } Rgb;
static const Rgb C_WHITE = {255, 255, 255}, C_RED = {62, 80, 212};
#define TAN22 0.4040f                                      /* the diagonal: 22 degrees from the vertical */
static int fonts_init(void) {
    return stbtt_InitFont(&g_f_head, k_font_head, stbtt_GetFontOffsetForIndex(k_font_head, 0)) &&
           stbtt_InitFont(&g_f_ui, k_font_ui, stbtt_GetFontOffsetForIndex(k_font_ui, 0)) &&
           stbtt_InitFont(&g_f_uib, k_font_uib, stbtt_GetFontOffsetForIndex(k_font_uib, 0));
}
/* Under g_lock, before anything is drawn. The fonts have their own test: the Options screen's rows (pcmenu_key_get) call
 * menu_init without them, and a hint drawn after that read a font that was never set up. */
static int draw_ready(void) {
    if (!g_f_ui.data && !fonts_init()) return 0;
    if (!g_inited) menu_init();
    return 1;
}
static void put(int x, int y, Rgb c, float a) {
    if (x < 0 || y < 0 || x >= g_pw || y >= g_ph || a <= 0) return;
    if (g_to) { if (a > 1) a = 1; layer_blend(x, y, c.b * a, c.g * a, c.r * a, a); return; }
    uint8_t *p = g_px + ((size_t)y * g_pw + x) * 4;
    if (a >= 1) { p[0] = c.b; p[1] = c.g; p[2] = c.r; p[3] = 255; return; }
    p[0] = (uint8_t)(p[0] + (c.b - p[0]) * a); p[1] = (uint8_t)(p[1] + (c.g - p[1]) * a); p[2] = (uint8_t)(p[2] + (c.r - p[2]) * a);
}
static Rgb mix(Rgb a, Rgb b, float t) { Rgb c = {(uint8_t)(a.b + (b.b - a.b) * t), (uint8_t)(a.g + (b.g - a.g) * t), (uint8_t)(a.r + (b.r - a.r) * t)}; return c; }
static void rect(int x, int y, int w, int h, Rgb c, float a) { for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) put(i, j, c, a); }
static void hgrad_a(int x, int y, int w, int h, Rgb a, Rgb b, float a0, float a1) {      /* a gradient with the alpha fading too */
    for (int i = 0; i < w; i++) { float t = (float)i / (w > 1 ? w - 1 : 1); rect(x + i, y, 1, h, mix(a, b, t), a0 + (a1 - a0) * t); }
}
static void disc(float cx, float cy, float r, Rgb c, float ring) {      /* ring > 0: only the outline */
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++) for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
        float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy)), a = r - d + 0.5f;
        if (ring > 0) { float b = d - (r - ring) + 0.5f; a = a < b ? a : b; }
        put(x, y, c, a > 1 ? 1 : a);
    }
}
static void soft_disc(float cx, float cy, float r, Rgb c, float a) {     /* a glow: c fading out from the centre */
    for (int y = (int)(cy - r); y <= (int)(cy + r); y++) for (int x = (int)(cx - r); x <= (int)(cx + r); x++) {
        float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy)) / r;
        if (d < 1) put(x, y, c, a * (1 - d) * (1 - d));
    }
}

/* ---- the look, as the game's own menus: parchment, teal watercolour foliage, slate brush strokes (the panel, the first-start screen, the hint) ---- */
static const Rgb P_PAPER = {223, 228, 233}, P_PAPER_LO = {213, 217, 224}, P_INK = {80, 79, 91}, P_INK2 = {97, 96, 112}, P_MUTE = {144, 143, 154},
                 P_SLATE = {127, 104, 88}, P_BRUSH = {126, 101, 81}, P_TEAL = {174, 184, 139}, P_TEAL_D = {150, 154, 95}, P_TRACK = {198, 201, 211};
static float hash01(unsigned n) { n ^= n >> 16; n *= 0x7feb352dU; n ^= n >> 15; n *= 0x846ca68bU; n ^= n >> 16; return (n & 0xFFFFFF) / 16777216.0f; }
static float smooth_noise(float x, unsigned seed) {      /* 1D value noise, 0 .. 1 */
    int i = (int)floorf(x);
    float f = x - i;
    f = f * f * (3 - 2 * f);
    return hash01((unsigned)i * 2654435761u + seed) * (1 - f) + hash01((unsigned)(i + 1) * 2654435761u + seed) * f;
}
static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static void dot(float cx, float cy, float r, Rgb c, float a) {
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++) for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
        float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
        put(x, y, c, clamp01(r - d + 0.5f) * a);
    }
}
static void leaf(float bx, float by, float len, float deg, Rgb c, float a) {      /* a pointed leaf from its base along deg */
    float rad = deg * 3.14159265f / 180, co = cosf(rad), si = sinf(rad);
    for (int y = (int)(by - len); y <= (int)(by + len); y++) for (int x = (int)(bx - len); x <= (int)(bx + len); x++) {
        float dx = x + 0.5f - bx, dy = y + 0.5f - by, u = dx * co + dy * si, v = -dx * si + dy * co;
        if (u < 0 || u > len) continue;
        float half = 0.23f * len * sinf(3.14159265f * u / len);
        put(x, y, c, clamp01(half - fabsf(v) + 0.5f) * a);
    }
}
static void vine(float x, float y, float deg, float len, float s, unsigned seed) {      /* a curving stem with leaves on both sides */
    float ang = deg * 3.14159265f / 180, step = 14 * s;
    for (int i = 0; i * step < len; i++) {
        ang += (hash01(seed + i * 7u) * 23 - 9) * 3.14159265f / 180;
        float nx = x + cosf(ang) * step, ny = y + sinf(ang) * step;
        for (int k = 0; k < 4; k++) dot(x + (nx - x) * k / 4, y + (ny - y) * k / 4, 2.0f * s, P_TEAL_D, 0.42f);
        x = nx; y = ny;
        if (i < 2) continue;
        float side = (i & 1) ? 1.0f : -1.0f, size = (16 + hash01(seed + i * 13u) * 14) * s;
        leaf(x, y, size, ang * 180 / 3.14159265f + side * (40 + hash01(seed + i * 17u) * 40), (i & 1) ? P_TEAL : P_TEAL_D, 0.35f + hash01(seed + i * 19u) * 0.25f);
    }
}
static void paper_ground(int W, int H, float s) {      /* parchment, watercolour fog in the corners, foliage, a fine grain */
    for (int y = 0; y < H; y++) rect(0, y, W, 1, mix(P_PAPER, P_PAPER_LO, (float)y / H), 1);
    soft_disc(0, 0, 420 * s, P_TEAL, 0.50f);
    soft_disc(0, (float)H, 520 * s, P_TEAL, 0.55f);
    soft_disc((float)W, 0, 380 * s, P_TEAL, 0.40f);
    soft_disc((float)W, (float)H, 460 * s, (Rgb){156, 165, 185}, 0.40f);
    vine(-10 * s, H - 20 * s, -28, 250 * s, s, 301);
    vine(40 * s, H + 10 * s, -62, 150 * s, s, 407);
    vine(W + 10 * s, 30 * s, 160, 280 * s, s, 509);
    vine(330 * s, -10 * s, 70, 80 * s, s, 613);
}
static void paper_grain(int W, int H) {      /* a fine grain over everything drawn so far */
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) put(x, y, P_INK, (hash01((unsigned)(y * W + x)) - 0.35f) * 0.035f);
}
/* a ragged brush stroke from (x, y), w wide at most (frac of it filled), h tall: wobbling edges, a rounded, rougher tip */
static void brush_bar(float x, float y, float w, float h, float frac, Rgb c, float a, unsigned seed) {
    float wf = w * frac, r = h / 2, cy = y + r;
    for (int i = 0; i < (int)wf; i++) {
        float half = r + (smooth_noise(i / 18.0f, seed) - 0.5f) * 0.22f * h;
        if (i < r) half *= sqrtf(1 - (r - i) / r * (r - i) / r);
        if (wf > 2 * r && i > wf - r) half *= sqrtf(1 - (i - (wf - r)) / r * (i - (wf - r)) / r) * (0.85f + 0.3f * smooth_noise(i / 4.0f, seed + 5u));
        for (int j = (int)floorf(cy - half); j <= (int)ceilf(cy + half); j++) put((int)x + i, j, c, clamp01(fminf(j + 1 - (cy - half), cy + half - j)) * a);
    }
}

/* The GPU path's list (pcmenu_gpu_scene): the panel's pieces as sprites for a renderer to draw every frame. */
#define NOCLIP (-1e9f)                                         /* clip_top: no slanted edge */
typedef struct {
    int art;                                               /* -2 the words layer, -3 the ground, -4 a flat pearl */
    float x, y, w, h, deg, alpha, ann0, ann1;
    float clip_top; int clip_right;                        /* the slanted edge (NOCLIP: none) */
    float clip2_top; int clip2_right;                      /* a second slanted edge, both kept */
    float y0, y1;                                          /* set (y1 > y0): only this band of rows */
} PcmSprite;
static PcmSprite *g_emit; static int g_emit_n, g_emit_max, g_gpu;

static int utf8(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    int c = *p++;
    if (c >= 0xF0) { c = (c & 7) << 18 | (p[0] & 63) << 12 | (p[1] & 63) << 6 | (p[2] & 63); p += 3; }
    else if (c >= 0xE0) { c = (c & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63); p += 2; }
    else if (c >= 0xC0) { c = (c & 31) << 6 | (p[0] & 63); p += 1; }
    *s = (const char *)p;
    return c;
}
static float text_w(const stbtt_fontinfo *f, const char *s, float px, float track) {
    float sc = stbtt_ScaleForPixelHeight(f, px), w = 0;
    int prev = 0, adv, lsb;
    while (*s) { int c = utf8(&s); if (prev) w += sc * stbtt_GetCodepointKernAdvance(f, prev, c); stbtt_GetCodepointHMetrics(f, c, &adv, &lsb); w += adv * sc + track; prev = c; }
    return w - (prev ? track : 0);
}
static float text_a(const stbtt_fontinfo *f, float x, int base, const char *s, float px, Rgb col, float track, float alpha) {      /* returns the pen's end */
    static uint8_t buf[256 * 256];
    float sc = stbtt_ScaleForPixelHeight(f, px);
    int prev = 0, adv, lsb;
    while (*s) {
        int c = utf8(&s), x0, y0, x1, y1;
        if (prev) x += sc * stbtt_GetCodepointKernAdvance(f, prev, c);
        float fx = x - floorf(x);
        stbtt_GetCodepointBitmapBoxSubpixel(f, c, sc, sc, fx, 0, &x0, &y0, &x1, &y1);
        int w = x1 - x0, h = y1 - y0;
        if (w > 0 && h > 0 && w <= 256 && h <= 256) {
            stbtt_MakeCodepointBitmapSubpixel(f, buf, w, h, w, sc, sc, fx, 0, c);
            for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) if (buf[j * w + i]) put((int)floorf(x) + x0 + i, base + y0 + j, col, buf[j * w + i] / 255.0f * alpha);
        }
        stbtt_GetCodepointHMetrics(f, c, &adv, &lsb);
        x += adv * sc + track;
        prev = c;
    }
    return x;
}
static float text(const stbtt_fontinfo *f, float x, int base, const char *s, float px, Rgb col, float track) { return text_a(f, x, base, s, px, col, track, 1); }
static int wrap(const stbtt_fontinfo *f, char lines[][160], int maxl, const char *s, float px, float track, float width) {      /* word wrap; track: the letter spacing it is drawn with */
    int n = 0;
    while (*s && n < maxl) {
        char line[160] = "";
        const char *best = s;
        for (const char *p = s; ; p++) {
            if (*p == ' ' || !*p) {
                char t[160]; size_t len = (size_t)(p - s) < sizeof t - 1 ? (size_t)(p - s) : sizeof t - 1;
                memcpy(t, s, len); t[len] = 0;
                if (text_w(f, t, px, track) > width && best != s) break;
                memcpy(line, t, len + 1); best = p;
                if (!*p) break;
            }
        }
        snprintf(lines[n++], 160, "%s", line);
        s = *best ? best + 1 : best;
    }
    return n;
}
static const char *pad_name(int b) {                       /* the button on a pad of the family in use: by position, its Pro name's place */
    static const char *const sw[16] = {"A", "B", "X", "Y", "Left stick press", "Right stick press", "L", "R", "ZL", "ZR", "Plus", "Minus", "D-pad left", "D-pad up", "D-pad right", "D-pad down"};
    static const char *const face[2][2][4] = {{{"Circle", "Cross", "Triangle", "Square"}, {"Cross", "Circle", "Square", "Triangle"}}, {{"B", "A", "Y", "X"}, {"A", "B", "X", "Y"}}};
    static const char *const ps[6] = {"L1", "R1", "L2", "R2", "Options", "Create"}, *const xb[6] = {"LB", "RB", "LT", "RT", "Menu", "View"};
    if (g_fam != 2 && g_fam != 3) return sw[b];
    if (b < 4) return face[g_fam == 3][g_letter][b];
    if (b >= 6 && b <= 11) return (g_fam == 3 ? xb : ps)[b - 6];
    return sw[b];
}
static const char *row_label(int i) {                      /* the words of the game's own picture of the pad for Viola, who has no weapons or demons */
    int s = k_rows[i].slot;
    if (k_rows[i].apply != A_BIND || !g_ch) return k_rows[i].label;
    return s == RB_R ? "Block" : s == RB_ZL ? "Summon Cheshire" : s == RB_L || (s >= 12 && s <= 14) ? "Not used" : k_rows[i].label;
}
static const char *val_name(int i) {
    if (i == g_cap) return "Press a button\xE2\x80\xA6";
    if (k_rows[i].apply == A_BIND) return pad_name(g_cur[i]);
    if (k_rows[i].apply == A_FPS && g_cur[i] < 0) {
        static char custom[48];
        snprintf(custom, sizeof custom, "%s fps (custom)", g_raw[i]);
        return custom;
    }
    return g_cur[i] >= 0 ? k_rows[i].name[g_cur[i]] : g_raw[i];
}
static int row_restart(int i) {                            /* a value that is not the running one yet */
    if (g_cur[i] == g_start[i]) return 0;
    if (k_rows[i].apply == A_FPS) return g_cur[i] >= 2 && g_start[i] >= 0 && g_start[i] < 2;
    return k_rows[i].apply == A_RESTART || (k_rows[i].apply == A_SCALE && g_open) || ((k_rows[i].apply == A_WINDOW || k_rows[i].apply == A_SIZE) && g_nowin);
}
/* a button hint on the pale band: the button that acts as Pro button b (0 = A, 1 = B) on player 1's pad, drawn as the
 * prompts show it (g_fam: 1 Switch, 2 PlayStation, 3 Xbox, 4 the keyboard; g_letter: PlayStation and Xbox pads by printed
 * letter or by position, the Face buttons row): a letter cut pale in a dark disc, a PlayStation shape, or a key cap;
 * then the word. Returns the width used; draw = 0 measures only. */
static float hint_btn(float x, int base, float px, int b, const char *what, Rgb disc_c, Rgb mark_c, Rgb text_c, int draw) {
    float r = px * 0.6f, cx = x + r, cy = base - px * 0.33f, gw;
    if (g_fam == 4) {                                      /* the keyboard: Enter confirms, Esc leaves (menu_read) */
        const char *key = b ? "ESC" : "ENT";
        float kpx = px * 0.5f, kw = text_w(&g_f_uib, key, kpx, 1 * px / 20) + px * 0.6f, kh = 2 * r * 0.85f, rr = px * 0.15f;
        gw = kw;
        if (draw) {
            float x0 = x, y0 = cy - kh / 2;
            for (int j = (int)y0 - 1; j <= (int)(y0 + kh) + 1; j++) for (int i = (int)x0 - 1; i <= (int)(x0 + kw) + 1; i++) {      /* a rounded box */
                float dx = fabsf(i + 0.5f - (x0 + kw / 2)) - (kw / 2 - rr), dy = fabsf(j + 0.5f - (y0 + kh / 2)) - (kh / 2 - rr);
                float ox = dx > 0 ? dx : 0, oy = dy > 0 ? dy : 0, in = dx > dy ? dx : dy, d = sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - rr;
                float a = 0.5f - d;
                if (a > 0) put(i, j, disc_c, a > 1 ? 1 : a);
            }
            float lw = text_w(&g_f_uib, key, kpx, 1 * px / 20);
            text(&g_f_uib, x0 + (kw - lw) / 2, (int)(cy + kpx * 0.36f), key, kpx, mark_c, 1 * px / 20);
        }
    } else {
        gw = 2 * r;
        if (draw) {
            disc(cx, cy, r, disc_c, 0);
            if (g_fam == 2) {                              /* PlayStation: by position Circle acts as A, by letter Cross does */
                int cross = (b == 0) == (g_letter != 0);
                if (cross) {
                    float L = r * 0.4f, w = px * 0.07f;
                    for (int j = (int)(cy - L - 1); j <= (int)(cy + L + 1); j++) for (int i = (int)(cx - L - 1); i <= (int)(cx + L + 1); i++) {
                        float dx = i + 0.5f - cx, dy = j + 0.5f - cy, u = fabsf(dx + dy) * 0.70710678f, v = fabsf(dx - dy) * 0.70710678f;
                        float d1 = u > w ? u - w : 0, e1 = v > L ? v - L : 0, d2 = v > w ? v - w : 0, e2 = u > L ? u - L : 0;
                        float d = sqrtf(d1 * d1 + e1 * e1); float f = sqrtf(d2 * d2 + e2 * e2); if (f < d) d = f;
                        float a = 1 - d; if (a > 0) put(i, j, mark_c, a > 1 ? 1 : a);
                    }
                } else disc(cx, cy, r * 0.46f, mark_c, px * 0.085f);
            } else {
                const char *letter = pad_name(b);
                float lw = text_w(&g_f_uib, letter, px * 0.72f, 0);
                text(&g_f_uib, cx - lw / 2, (int)(cy + px * 0.26f), letter, px * 0.72f, mark_c, 0);
            }
        }
    }
    if (draw) text(&g_f_head, x + gw + px * 0.4f, base, what, px, text_c, 0);
    return gw + px * 0.4f + text_w(&g_f_head, what, px, 0);
}
static void alloc_panel(int pw, int ph) {
    if (pw * ph != g_pw * g_ph) { free(g_px); g_px = malloc((size_t)pw * ph * 4); }
    g_pw = pw; g_ph = ph;
}
/* the panel's stage: the parchment with its foliage; then the sheet right of the slanted edge (x_top at the top of the
 * window): lighter paper, a wobbling edge, a soft shadow on the parchment; a fine grain over both */
static void stage_edge(int W, int H, float s, float x_top) {
    const Rgb sheet = {234, 239, 243};
    for (int j = 0; j < H; j++) {
        float e = x_top + j * TAN22 + (smooth_noise(j / (46.0f * s), 77) - 0.5f) * 6 * s;
        int i0 = (int)ceilf(e);
        rect(i0, j, W - i0, 1, sheet, 1);                  /* opaque: the game's picture must not show through the rows */
        put(i0 - 1, j, sheet, i0 - e);
        for (int k = 1; k < (int)(18 * s); k++) { float f = 1 - k / (18 * s); put(i0 - k, j, P_INK, f * f * 0.16f); }
    }
    paper_grain(W, H);
}
static void bands(int W, int H, float s) {      /* the message wash and the rule over the hint buttons */
    rect(0, (int)(H - 126 * s), W, (int)(52 * s), P_BRUSH, 0.10f);
    rect(0, (int)(H - 74 * s), W, 1, P_INK, 0.18f);
}
static void draw_panel_words(int W, int H, float s);
static uint8_t *g_pbg; static int g_pbg_w, g_pbg_h; static unsigned g_pbg_ver = ~0u;     /* the panel's ground, once a size */
static Layer g_words;                                                                  /* over the ground: the words, once a version */
static float scale_of(int W, int H) { float s = (float)W / 1280.0f < (float)H / 720.0f ? (float)W / 1280.0f : (float)H / 720.0f; return s < 0.45f ? 0.45f : s; }
static float panel_edge(float s) { return 300 * s; }      /* the slanted edge's x at the top of the window */
/* The game's last picture (BGRA), taken by the engine when the menu opens (pcmenu_wants_backdrop / pcmenu_set_backdrop): left of
 * the sheet it shows through a parchment veil that thickens toward the sheet. 0 = none yet or it could not be read. */
static uint8_t *g_back; static int g_back_w, g_back_h, g_back_tried;
int pcmenu_wants_backdrop(void) { return g_open && !g_back_tried; }
void pcmenu_set_backdrop(const uint8_t *bgra, int w, int h) {
    AcquireSRWLockExclusive(&g_lock);
    free(g_back); g_back = NULL; g_back_tried = 1;
    if (bgra && w > 0 && h > 0 && (g_back = malloc((size_t)w * h * 4))) { memcpy(g_back, bgra, (size_t)w * h * 4); g_back_w = w; g_back_h = h; }
    free(g_pbg); g_pbg = NULL; g_ver++;                    /* the ground is drawn again with it */
    ReleaseSRWLockExclusive(&g_lock);
}
static void stage_ground(int W, int H, float s) {
    if (!g_back) { paper_ground(W, H, s); return; }
    for (int y = 0; y < H; y++) {
        const uint8_t *src = g_back + (size_t)(y * g_back_h / H) * g_back_w * 4;
        float ex = panel_edge(s) + y * TAN22;
        for (int x = 0; x < W; x++) {
            const uint8_t *q = src + (size_t)(x * g_back_w / W) * 4;
            uint8_t *p = g_px + ((size_t)y * g_pw + x) * 4;
            p[0] = q[0]; p[1] = q[1]; p[2] = q[2]; p[3] = 255;
            float t = x / ex; t = t > 1 ? 1 : t;
            put(x, y, P_PAPER, 0.30f + 0.38f * t * t);
        }
    }
    soft_disc(0, (float)H, 480 * s, P_TEAL, 0.30f);
    soft_disc(0, 0, 360 * s, P_TEAL, 0.25f);
}
static void draw_panel(int W, int H) {
    float s = scale_of(W, H);
    alloc_panel(W, H);
    if (!g_px) return;
    g_rect[0] = 0; g_rect[1] = 0; g_rect[2] = W; g_rect[3] = H;
    if (g_pbg && (g_pbg_w != W || g_pbg_h != H)) { free(g_pbg); g_pbg = NULL; }
    if (g_pbg && g_pbg_ver == g_ver) {
        memcpy(g_px, g_pbg, (size_t)W * H * 4);
    } else {
        if (!g_pbg) {
            /* the stage: the ground, the edge */
            stage_ground(W, H, s);
            stage_edge(W, H, s, panel_edge(s));
            g_pbg = malloc((size_t)W * H * 4); g_pbg_w = W; g_pbg_h = H;
            if (g_pbg) memcpy(g_pbg, g_px, (size_t)W * H * 4);
        } else memcpy(g_px, g_pbg, (size_t)W * H * 4);
        layer_clear(&g_words);
        g_to = &g_words;
        draw_panel_words(W, H, s);
        g_to = NULL;
        g_pbg_ver = g_ver;
    }
    if (g_gpu) return;                             /* the renderer draws the layers over this ground */
    layer_over(&g_words);
}
static void tri(float cx, float cy, float r, int down, Rgb c) {      /* a small solid triangle: the list goes on above or below */
    for (int j = 0; j < (int)(r * 2); j++) {
        float w = down ? r - j / 2.0f : j / 2.0f;
        for (int i = (int)(cx - w); i <= (int)(cx + w); i++) put(i, (int)(cy - r) + j, c, 0.7f);
    }
}
/* the list's round marker: the focused one is a white disc with the confirm button's letter, as in the game's Options screen */
static void marker(float bx, float cy, float s, int focus) {
    if (focus) {
        const char *a = g_swap ? "B" : "A";
        float w = text_w(&g_f_head, a, 13 * s, 0);
        disc(bx, cy, 10 * s, C_WHITE, 0);
        text(&g_f_head, bx - w / 2, (int)(cy + 4.6f * s), a, 13 * s, P_BRUSH, 0);
    } else {
        disc(bx, cy, 8 * s, P_TRACK, 0);
        disc(bx, cy, 9 * s, P_MUTE, 1.6f * s);
    }
}
static void draw_pages(float x, float top, float w, float s) {      /* the list of pages (or, on Controls, a line of help) */
    for (int t = 0; t < PG_COUNT; t++) g_tab_y[t] = -1;
    if (g_page) {
        char ln[6][160];
        int n = wrap(&g_f_head, ln, 6, "Pick a character and a preset, then a button for each action.", 16 * s, 0.5f * s, w);
        for (int l = 0; l < n; l++) text(&g_f_head, x, (int)(top + 20 * s + l * 24 * s), ln[l], 16 * s, P_SLATE, 0.5f * s);
        return;
    }
    float th = 44 * s, step = 52 * s;
    g_tab_h = (int)th;
    for (int t = PG_DISPLAY; t < PG_COUNT; t++) {
        float y = top + (t - PG_DISPLAY) * step, cy = y + th / 2;
        int sel = t == g_tab, focus = sel && !g_zone;
        g_tab_y[t] = (int)y; g_tab_x0[t] = (int)x; g_tab_x1[t] = (int)(x + w);
        if (sel) brush_bar(x, y, w, th, 1.0f, P_BRUSH, g_zone ? 0.26f : 1.0f, 7u * (unsigned)t);
        marker(x + 24 * s, cy, s, focus);
        text(&g_f_head, x + 46 * s, (int)(y + th * 0.66f), k_tab_name[t], th * 0.42f, focus ? C_WHITE : P_INK, 1.2f * s);
    }
}
static void draw_panel_words(int W, int H, float s) {
    float edge = panel_edge(s), band_y = H - 126 * s, top = 190 * s;
    float tab_x = 500 * s, tab_w = 200 * s, rows_x = 740 * s, rows_w = (W - 56 * s) - rows_x;
    int focus_rows = g_page || g_zone;                     /* the rows are pale while the focus is on the list of pages */
    float ra = focus_rows ? 1.0f : 0.40f;
    /* the title and its line, at the head of the list as in the game's Options screen */
    float ttl = 34 * s;
    int ty = (int)(46 * s);
    if (g_page) text(&g_f_head, tab_x, ty - (int)(14 * s), "PC Settings  \xE2\x80\xBA  Controls", 14 * s, P_SLATE, 2 * s);
    text(&g_f_head, tab_x, ty + (int)(ttl * 0.78f), g_page ? "Controls" : "PC Settings", ttl, P_INK, 1.5f * s);
    text(&g_f_head, tab_x, ty + (int)(ttl * 1.05f + 22 * s), g_page ? "Each character keeps a layout." : "The game waits while this is open.", 15 * s, P_SLATE, 1 * s);
    draw_pages(tab_x, top, tab_w, s);
    /* the rows of the page, aligned in a column; a long list (Controls) scrolls to keep the chosen row in view */
    int shown[NROW], nshow = 0;
    for (int i = 0; i < NROW; i++) { g_row_y[i] = -1; if (row_on(i)) shown[nshow++] = i; }
    float rowh = 44 * s;
    int vis = (int)((band_y - 36 * s - top) / rowh), pos = 0;
    if (vis < 3) vis = 3;
    for (int k = 0; k < nshow; k++) if (shown[k] == g_sel) pos = k;
    if (pos < g_scroll) g_scroll = pos;
    if (pos >= g_scroll + vis) g_scroll = pos - vis + 1;
    if (g_scroll > nshow - vis) g_scroll = nshow - vis;
    if (g_scroll < 0) g_scroll = 0;
    int last = g_scroll + vis < nshow ? g_scroll + vis : nshow;
    float rpx = rowh * 0.40f, vpx = rowh * 0.38f;
    g_row_h = (int)rowh;
    int y = (int)top;
    for (int k = g_scroll; k < last; k++) {
        int i = shown[k], sel = i == g_sel && focus_rows;
        g_row_y[i] = y;
        float left = rows_x, width = rows_w;
        float vx1 = left + width - 20 * s, vx0 = vx1 - 170 * s;
        g_val_x0[i] = (int)vx0; g_val_x1[i] = (int)vx1; g_row_x0[i] = (int)left; g_row_x1[i] = (int)(left + width);
        int base = y + (int)(rowh * 0.66f);
        float cy = y + rowh / 2;
        if (sel) brush_bar(left, y + rowh * 0.06f, width, rowh * 0.88f, 1.0f, P_BRUSH, 1, 31u + (unsigned)i);
        else hgrad_a((int)left, y + (int)rowh - 1, (int)width, 1, P_INK, P_INK, 0.16f * ra, 0);
        marker(left + 24 * s, cy, s, sel);
        Rgb tc = g_lock_why[i] ? P_MUTE : sel ? C_WHITE : P_INK;
        text_a(&g_f_head, left + 46 * s, base, row_label(i), rpx, tc, 0.5f * s, ra);
        const char *v = val_name(i);
        float vw = text_w(&g_f_head, v, vpx, 0);
        Rgb vc = g_lock_why[i] ? P_MUTE : sel ? C_WHITE : P_SLATE;
        text_a(&g_f_head, (vx0 + vx1) / 2 - vw / 2, base, v, vpx, vc, 0, ra);
        if (!g_lock_why[i]) {
            text_a(&g_f_head, vx0, base, "\xE2\x80\xB9", vpx * 1.25f, vc, 0, (sel ? 1 : 0.6f) * ra);
            text_a(&g_f_head, vx1 - text_w(&g_f_head, "\xE2\x80\xBA", vpx * 1.25f, 0), base, "\xE2\x80\xBA", vpx * 1.25f, vc, 0, (sel ? 1 : 0.6f) * ra);
        }
        if (row_restart(i)) disc(vx0 - 14 * s, base - rpx * 0.3f, 5 * s, C_RED, 0);
        y += (int)rowh;
    }
    if (g_scroll > 0) tri(rows_x + rows_w / 2, top - 12 * s, 6 * s, 0, P_MUTE);
    if (last < nshow) tri(rows_x + rows_w / 2, y + 10 * s, 6 * s, 1, P_MUTE);
    /* the state of the chosen row, under the rows at the right */
    char st_txt[160] = "";
    Rgb sc = P_INK; int dot = 0;
    if (!focus_rows) {}
    else if (g_lock_why[g_sel] == 1) { snprintf(st_txt, sizeof st_txt, "Set by the environment variable %s", k_rows[g_sel].env); sc = P_MUTE; }
    else if (g_lock_why[g_sel] == 2) { snprintf(st_txt, sizeof st_txt, "Set by profile = low in graphics.ini"); sc = P_MUTE; }
    else if (row_restart(g_sel)) { snprintf(st_txt, sizeof st_txt, "Saved; applies %s", k_rows[g_sel].apply == A_SCALE ? "when this panel closes" : "at the next start"); dot = 1; }
    else if (g_cur[g_sel] != g_start[g_sel]) snprintf(st_txt, sizeof st_txt, "Applied and saved");
    if (st_txt[0]) {
        float px = 16 * s, w = text_w(&g_f_head, st_txt, px, 0.5f * s), xr = rows_x + rows_w - 22 * s;
        int sb = y + (int)(34 * s);
        if (dot) disc(xr - w - 14 * s, sb - px * 0.3f, 5 * s, C_RED, 0);
        text(&g_f_head, xr - w, sb, st_txt, px, sc, 0.5f * s);
    }
    /* the message band: the chosen row's help (the page's, while the focus is on the list), one line when it fits right of the edge, else two; the hint band: the buttons */
    bands(W, H, s);
    const char *help = g_cap >= 0 ? "Press the button for this, on the pad. Esc leaves it as it is." : focus_rows ? k_rows[g_sel].help : k_tab_help[g_tab];
    float hpx = 20 * s, hw = text_w(&g_f_head, help, hpx, 1.5f * s), bx = edge + (band_y + 26 * s) * TAN22 + 60 * s, bw = W - 40 * s - bx;
    if (hw <= bw) text(&g_f_head, bx + (bw - hw) / 2, (int)(band_y + 26 * s + hpx * 0.35f), help, hpx, P_INK, 1.5f * s);
    else {
        char ln[3][160];
        int n;                                             /* two lines, in smaller type until all of it fits; a narrow window (4:3): three */
        for (hpx = 17 * s; (n = wrap(&g_f_head, ln, 3, help, hpx, 1 * s, bw * 0.92f)) > 2 && hpx > 14 * s; hpx -= 0.5f * s) {}
        for (int l = 0; l < n; l++) { float w = text_w(&g_f_head, ln[l], hpx, 1 * s); text(&g_f_head, bx + (bw - w) / 2, (int)(band_y + (n == 1 ? 26 * s : n == 2 ? 17 * s + l * 21 * s : 11 * s + l * 15 * s) + hpx * 0.35f), ln[l], hpx, P_INK, 1 * s); }
    }
    int fb = (int)(H - 37 * s + 7 * s);
    float fpx = 20 * s;
    text(&g_f_head, edge + fb * TAN22 + 70 * s, fb, "F1  \xC2\xB7  Start + Select", 15 * s, P_MUTE, 1 * s);
    const char *ok_txt = focus_rows ? "Change" : "Open";
    const char *close = (g_page && !g_direct) || (!g_page && g_zone) ? "Back" : "Close";
    float wc = hint_btn(0, fb, fpx, g_swap ? 1 : 0, ok_txt, P_BRUSH, C_WHITE, P_INK, 0), wb = hint_btn(0, fb, fpx, g_swap ? 0 : 1, close, P_BRUSH, C_WHITE, P_INK, 0), x = W - 60 * s - wc - 30 * s - wb;
    hint_btn(x, fb, fpx, g_swap ? 1 : 0, ok_txt, P_BRUSH, C_WHITE, P_INK, 1);
    x += wc + 30 * s;
    g_close_r[0] = (int)(x - 10 * s); g_close_r[1] = fb - (int)(30 * s); g_close_r[2] = (int)(wb + 20 * s); g_close_r[3] = (int)(44 * s);
    hint_btn(x, fb, fpx, g_swap ? 0 : 1, close, P_BRUSH, C_WHITE, P_INK, 1);
}

/* The hint: a small slanted bar at the bottom right for a few seconds when the game's pause menu opens (nnfs.c sees it
 * load), the way into the game's own Options. The Options screen itself is not recognised (its UI is loaded once at the start). */
static volatile ULONGLONG g_hint_until;
static void draw_hint(int W, int H) {
    float s = (float)W / 1920.0f < (float)H / 1080.0f ? (float)W / 1920.0f : (float)H / 1080.0f;
    if (s < 0.45f) s = 0.45f;
    const char *t1 = "PC Settings", *t2 = "F1  \xC2\xB7  Start + Select";
    float p1 = 24 * s, p2 = 16 * s, w1 = text_w(&g_f_head, t1, p1, 1 * s), w2 = text_w(&g_f_head, t2, p2, 1 * s);
    int ph = (int)(84 * s), pw = (int)((w1 > w2 ? w1 : w2) + 90 * s);
    alloc_panel(pw, ph);
    if (!g_px) return;
    g_rect[0] = W - pw - (int)(40 * s); g_rect[1] = H - ph - (int)(96 * s); g_rect[2] = pw; g_rect[3] = ph;
    rect(0, 0, pw, ph, P_PAPER, 1);      /* copied over the game opaque: a pale ground, the brush stroke on it */
    brush_bar(8 * s, 8 * s, pw - 16 * s, ph - 16 * s, 1.0f, P_BRUSH, 1, 5);
    text(&g_f_head, 38 * s, (int)(40 * s), t1, p1, C_WHITE, 1 * s);
    text(&g_f_head, 38 * s, (int)(65 * s), t2, p2, P_PAPER, 1 * s);
}

/* The first-start screen (nvn_vk_draw.c prep_first_hold): the game is held at its first frame while every shader is
 * prepared; the render thread sets the numbers here about ten times a second and copies the panel over the frame. The
 * ground and the words are drawn once a size (g_bg) and the numbers over a copy of it. */
static struct { int on, pct, eta, reading; long long done, total; char info[96]; } g_prep;
static uint8_t *g_bg; static int g_bg_w, g_bg_h;

/* the shaders picture (shaders.bmp) fitted to the box, its edge a soft, wobbling, ink-darkened blot; 0 if the file is missing */
static int load_thumb_blot(int dx, int dy, int dw, int dh, float s) {
    const char *paths[] = {"src/resources/shaders.bmp", "resources/shaders.bmp", "../src/resources/shaders.bmp"};
    FILE *f = NULL;
    for (size_t i = 0; i < sizeof paths / sizeof paths[0] && !f; i++) f = fopen(paths[i], "rb");
    if (!f) return 0;
    uint8_t hdr[54];
    if (fread(hdr, 1, 54, f) != 54 || hdr[0] != 'B' || hdr[1] != 'M') { fclose(f); return 0; }
    uint32_t off; int32_t bw, bh; uint16_t bpp;
    memcpy(&off, hdr + 10, 4); memcpy(&bw, hdr + 18, 4); memcpy(&bh, hdr + 22, 4); memcpy(&bpp, hdr + 28, 2);
    if (bw <= 0 || bh <= 0 || bpp != 24) { fclose(f); return 0; }
    uint32_t stride = ((uint32_t)bw * 3 + 3) & ~3u;
    uint8_t *raw = malloc((size_t)stride * bh);
    if (!raw) { fclose(f); return 0; }
    fseek(f, off, SEEK_SET);
    int ok = fread(raw, 1, (size_t)stride * bh, f) == (size_t)stride * bh;
    fclose(f);
    if (!ok) { free(raw); return 0; }
    float scale = fmaxf((float)dw / bw, (float)dh / bh), rad = 46 * s, cx = dx + dw / 2.0f, cy = dy + dh / 2.0f;
    for (int y = dy; y < dy + dh; y++) for (int x = dx; x < dx + dw; x++) {
        float qx = fabsf(x + 0.5f - cx) - (dw / 2.0f - rad), qy = fabsf(y + 0.5f - cy) - (dh / 2.0f - rad);
        float d = hypotf(fmaxf(qx, 0), fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) - rad;
        float wobble = 7 * s * (smooth_noise(x / (22 * s), 11) + smooth_noise(y / (22 * s), 23) - 1);
        float inside = -d - 6 * s - wobble, alpha = clamp01(inside / (10 * s));
        if (alpha <= 0) continue;
        int sx = (int)((x - dx) / scale + (bw - dw / scale) / 2), sy = (int)((y - dy) / scale + (bh - dh / scale) / 2);
        if (sx < 0) sx = 0; if (sx >= bw) sx = bw - 1; if (sy < 0) sy = 0; if (sy >= bh) sy = bh - 1;
        const uint8_t *sp = raw + (size_t)(bh - 1 - sy) * stride + sx * 3;
        Rgb px = {sp[0], sp[1], sp[2]};
        put(x, y, mix(P_INK, px, 0.45f + 0.55f * clamp01(inside / (24 * s))), alpha);
    }
    free(raw);
    return 1;
}

static void draw_prep(int W, int H) {
    float s = scale_of(W, H);
    alloc_panel(W, H);
    if (!g_px) return;
    g_rect[0] = 0; g_rect[1] = 0; g_rect[2] = W; g_rect[3] = H;
    if (g_bg && (g_bg_w != W || g_bg_h != H)) { free(g_bg); g_bg = NULL; }
    if (!g_bg) {
        paper_ground(W, H, s);
        paper_grain(W, H);
        load_thumb_blot((int)(W * 0.52f), (int)(H * 0.13f), (int)(W * 0.40f), (int)(H * 0.58f), s);
        text(&g_f_head, 72 * s, (int)(78 * s), "BAYONETTA ORIGINS", 14 * s, P_SLATE, 3 * s);
        text(&g_f_head, 72 * s, (int)(190 * s), "Preparing shaders", 58 * s, P_INK, 1 * s);
        text(&g_f_head, 72 * s, (int)(232 * s), "First start only \xC2\xB7 shaders are cached for the next launch.", 18 * s, P_SLATE, 0.8f * s);
        text(&g_f_head, 72 * s, (int)(588 * s), "Closing the window keeps what is done.", 15 * s, P_MUTE, 0.8f * s);
        rect((int)(72 * s), (int)(H - 72 * s), (int)(W - 144 * s), 1, P_TRACK, 1);
        text(&g_f_head, W - 72 * s - text_w(&g_f_head, g_prep.info, 15 * s, 1 * s), (int)(H - 30 * s), g_prep.info, 15 * s, P_INK2, 1 * s);
        g_bg = malloc((size_t)W * H * 4); g_bg_w = W; g_bg_h = H;
        if (g_bg) memcpy(g_bg, g_px, (size_t)W * H * 4);
    } else memcpy(g_px, g_bg, (size_t)W * H * 4);
    char t[64];
    float big = 96 * s, x = 72 * s;
    int pb = (int)(480 * s);
    snprintf(t, sizeof t, "%d", g_prep.pct);
    x = text(&g_f_head, x, pb, t, big, P_INK, 0);
    x = text(&g_f_head, x + 2 * s, pb, "%", 38 * s, P_SLATE, 0) + 20 * s;
    if (g_prep.reading) snprintf(t, sizeof t, "reading shader archives...");
    else snprintf(t, sizeof t, "%lld of %lld stages", g_prep.done, g_prep.total);
    text(&g_f_head, x, pb - (int)(30 * s), t, 18 * s, P_INK2, 1 * s);
    if (g_prep.eta >= 0) snprintf(t, sizeof t, "about %d:%02d left", g_prep.eta / 60, g_prep.eta % 60); else snprintf(t, sizeof t, "estimating time left...");
    text(&g_f_head, x, pb, t, 18 * s, P_INK2, 1 * s);
    brush_bar(72 * s, 520 * s, 560 * s, 16 * s, 1.0f, P_TRACK, 0.8f, 41);
    float f = g_prep.pct / 100.0f;
    if (f > 0.005f) brush_bar(72 * s, 520 * s, 560 * s, 16 * s, f < 0.06f ? 0.06f : f, P_BRUSH, 1, 41);
}
/* the render thread (nvn_vk_draw.c): the first-start screen's numbers; reading: the game data is still being read */
void pcmenu_prep_show(int pct, long long done, long long total, int eta, int reading, const char *info) {
    AcquireSRWLockExclusive(&g_lock);
    draw_ready();
    if (!g_prep.on || g_prep.pct != pct || g_prep.done != done || g_prep.total != total || g_prep.eta != eta || g_prep.reading != reading) g_ver++;
    g_prep.on = 1; g_prep.pct = pct; g_prep.done = done; g_prep.total = total; g_prep.eta = eta; g_prep.reading = reading;
    snprintf(g_prep.info, sizeof g_prep.info, "%s", info ? info : "");
    ReleaseSRWLockExclusive(&g_lock);
}
void pcmenu_prep_hide(void) {
    AcquireSRWLockExclusive(&g_lock);
    g_prep.on = 0; g_ver++;
    free(g_bg); g_bg = NULL;
    ReleaseSRWLockExclusive(&g_lock);
}
static int hint_on(void) {
    ULONGLONG u = g_hint_until;
    if (!u) return 0;
    if (GetTickCount64() < u) return 1;
    g_hint_until = 0;
    return 0;
}
static DWORD WINAPI hint_late_job(LPVOID arg) { (void)arg; Sleep(500); nvn_front_post_pcmenu(); return 0; }
void pcmenu_hint(void) {                                   /* nnfs.c, a guest thread: the pause menu is opening */
    static int ms = -1, shown;
    static char when[16] = "first";                        /* graphics.ini pause_hint: first (the first pause of each start), always, off */
    if (ms < 0) {
        const char *e = getenv("WT_PCMENU_HINT");        /* seconds; 0 = never */
        ms = e ? atoi(e) * 1000 : 8000;
        gfx_ini_get("pause_hint", when, sizeof when);
        if (!_stricmp(when, "off")) ms = 0;
    }
    if (g_open || !ms || (shown && _stricmp(when, "always"))) return;
    shown = 1;
    AcquireSRWLockExclusive(&g_lock); int ok = draw_ready(); ReleaseSRWLockExclusive(&g_lock);
    if (!ok) return;
    g_hint_until = GetTickCount64() + (ULONGLONG)ms;
    printf("pcmenu: the game's pause menu opened: the hint is shown for %d s\n", ms / 1000);
    nvn_front_post_pcmenu();                               /* its pixels into the staging buffer; the game's presents copy them */
    if (getenv("WT_PCMENU_SHOT")) { HANDLE th = CreateThread(NULL, 0, hint_late_job, NULL, 0, NULL); if (th) CloseHandle(th); }      /* (writes the picture) */
}

/* render thread (nvn_vk_pcmenu.c): the panel (or the hint) for this window size, drawn again when something changed */
int pcmenu_is_open(void) { return g_open != 0; }
int pcmenu_kind(void) { return g_open ? 1 : g_prep.on ? 3 : hint_on() ? 2 : 0; }      /* what is shown: the menu, the first-start screen, the hint */
int pcmenu_settled(void) { return pcmenu_kind() != 1 || (!g_close_at && GetTickCount64() - g_open_at >= 1000); }    /* the menu done opening (its slide, its rows): WT_PCMENU_SHOT waits for it */
int pcmenu_visible(void) { return pcmenu_kind() != 0; }
int pcmenu_panel_size(int W, int H, int r[4], unsigned *gen) {
    static int drawn_kind = -1;
    int kind = pcmenu_kind();
    if (!kind) return 0;
    AcquireSRWLockExclusive(&g_lock);
    if (g_drawn_ver != g_ver || g_for_w != W || g_for_h != H || drawn_kind != kind) {
        if (kind == 1) draw_panel(W, H); else if (kind == 3) draw_prep(W, H); else draw_hint(W, H);
        g_drawn_ver = g_ver; g_for_w = W; g_for_h = H; drawn_kind = kind; g_gen++;
    }
    memcpy(r, g_rect, sizeof g_rect); *gen = g_gen;
    ReleaseSRWLockExclusive(&g_lock);
    return g_px != NULL;
}
void pcmenu_panel_read(void *dst, int w, int h) {
    AcquireSRWLockExclusive(&g_lock);
    if (g_px && w == g_pw && h == g_ph) memcpy(dst, g_px, (size_t)w * h * 4);
    ReleaseSRWLockExclusive(&g_lock);
}
int pcmenu_take_work(void) { InterlockedExchange(&g_job, 0); return (int)InterlockedExchange(&g_work, 0); }
/* The GPU path: on, the panel stops composing its layers here; a renderer draws them from pcmenu_gpu_scene over the
 * ground it copies, with the words layer (pcmenu_layer_read 2; premultiplied BGRA of the panel's size, drawn once a
 * version). Changing the mode draws the panel again. */
void pcmenu_gpu(int on) {
    AcquireSRWLockExclusive(&g_lock);
    if (g_gpu != (on != 0)) { g_gpu = on != 0; g_drawn_ver = ~0u; free(g_pbg); g_pbg = NULL; }
    ReleaseSRWLockExclusive(&g_lock);
}
static float ease_out(float t) { if (t <= 0) return 0; if (t >= 1) return 1; float u = 1 - t; return 1 - u * u * u; }      /* a quick start, a gradual finish */
static void emit(int art, float x, float y, float w, float h, float alpha, float clip_top, int clip_right, float clip2_top, int clip2_right, float y0, float y1) {
    if (g_emit_n >= g_emit_max || alpha <= 0) return;
    PcmSprite e = {art, x, y, w, h, 0, alpha, 0, 0, clip_top, clip_right, clip2_top, clip2_right, y0, y1};
    g_emit[g_emit_n++] = e;
}
/* The sprites to draw for the window (W, H) now, in order. The first-start screen, and the panel when the renderer cannot
 * start from the game's picture (over_game in): over the ground it copied, the words (*over_game = 0). The panel otherwise (*over_game = 1): the segment as sprites over the game's picture,
 * clipped at its slanted edge, so the game shows left of it; while it opens (PCM_OPEN_MS) it slides in from the right,
 * and the rows step in from the right one after another; closing (PCM_CLOSE_MS) slides it out, together. */
int pcmenu_gpu_scene(int W, int H, PcmSprite *out, int max, int *over_game) {
    int kind = pcmenu_kind(), can = *over_game;
    *over_game = 0;
    if (kind != 1 && kind != 3) return 0;
    AcquireSRWLockExclusive(&g_lock);
    float s = scale_of(W, H);
    ULONGLONG now = GetTickCount64();
    g_emit = out; g_emit_n = 0; g_emit_max = max;
    PcmSprite words = {-2, 0, 0, (float)W, (float)H, 0, 1, 0, 0, NOCLIP, 0, NOCLIP, 0, 0, 0};
    if (kind == 1) {
        float edge = panel_edge(s);
        if (!can) {
            if (g_emit_n < max) out[g_emit_n++] = words;
        } else {
            *over_game = 1;
            float open = g_close_at ? 1 - ease_out((float)(now - g_close_at) / PCM_CLOSE_MS) : ease_out((float)(now - g_open_at) / PCM_OPEN_MS);      /* 0 away .. 1 in place */
            float dx = (1 - open) * (W - edge), ex = edge + dx, fw = (float)W, fh = (float)H;
            emit(-3, dx, 0, fw, fh, 1, ex, 1, NOCLIP, 0, 0, 0);
            if (open >= 1 && !g_close_at) emit(-2, 0, 0, fw, fh, 1, edge, 1, NOCLIP, 0, 0, 0);
            else {                                 /* the rows one after another from the right, within the segment; the rest with it */
                float rows_top = fh, rows_bot = 0;
                int k = 0, nshow = 0;
                for (int i = 0; i < NROW; i++) nshow += g_row_y[i] >= 0;
                float stag = nshow > 1 ? (0.2f / (nshow - 1) < 0.04f ? 0.2f / (nshow - 1) : 0.04f) : 0;
                for (int i = 0; i < NROW; i++) {
                    if (g_row_y[i] < 0) continue;
                    float y0 = (float)g_row_y[i], y1 = y0 + g_row_h;
                    if (y0 < rows_top) rows_top = y0; if (y1 > rows_bot) rows_bot = y1;
                    float p = g_close_at ? open : ease_out(((float)(now - g_open_at) / 1000 - 0.06f - k * stag) / 0.24f), sh = (1 - p) * 70 * s;
                    emit(-2, dx + sh, 0, fw, fh, p, ex, 1, NOCLIP, 0, y0, y1);
                    k++;
                }
                if (rows_top > rows_bot) emit(-2, dx, 0, fw, fh, 1, ex, 1, NOCLIP, 0, 0, 0);
                else { emit(-2, dx, 0, fw, fh, 1, ex, 1, NOCLIP, 0, 0, rows_top); emit(-2, dx, 0, fw, fh, 1, ex, 1, NOCLIP, 0, rows_bot, fh); }
            }
        }
    }
    int n = g_emit_n;
    g_emit = NULL; g_emit_n = g_emit_max = 0;
    ReleaseSRWLockExclusive(&g_lock);
    return n;
}
int pcmenu_layer_read(int which, void *dst, int w, int h) {          /* the layer's pixels (w x h, the panel's size): 0 when there are none */
    const Layer *l = which == 2 ? &g_words : NULL;
    int ok = 0;
    AcquireSRWLockExclusive(&g_lock);
    if (l && l->px && w == g_pw && h == g_ph && l->n == w * h && l->x1 > l->x0) { memcpy(dst, l->px, (size_t)w * h * 4); ok = 1; }
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

static void add_work(LONG bit) { LONG o; do o = g_work; while (InterlockedCompareExchange(&g_work, o | bit, o) != o); }
static void set_value(int i, int k) {                    /* value k of row i: written, and applied where it can be */
    const Row *r = &k_rows[i];
    if (g_lock_why[i] || k < 0 || k >= row_count(i) || k == g_cur[i]) return;
    int ok;
    if (r->apply == A_SIZE) { char w[16], h[16]; sscanf(r->val[k], "%15[0-9]x%15[0-9]", w, h); ok = gfx_option_set("width", w) && gfx_option_set("height", h); }
    else if (r->apply == A_FPS) ok = gfx_option_set("cutscene_fps", k ? "60" : "30") && gfx_option_set("frame_rate", k >= 2 ? r->val[k] : "60");
    else if (r->apply == A_PROMPTS) { ok = nnpad_prompts_set(r->val[k]); g_fam = nnpad_button_prompts(); g_letter = nnpad_prompts_by_letter(); }      /* the hints and the bind names follow */
    else if (r->apply == A_MENU_SWAP) ok = nnpad_menu_swap_set(r->val[k]);
    else if (r->apply == A_LAYOUT) { ok = nnpad_layout_set(r->val[k]); g_letter = nnpad_prompts_by_letter(); }
    else if (r->apply == A_CHAR) { g_ch = k; binds_show(); return; }
    else if (r->apply == A_BIND) { if (bind_assign(r->slot, k)) printf("pcmenu: %s = %s (%s)\n", r->key, pad_name(k), g_ch ? "Viola" : "Bayonetta"); binds_show(); return; }
    else if (r->apply == A_PRESET) {
        g_b_on[g_ch] = k != 0;
        rb_preset(g_ch, k ? k - 1 : options_control_type(g_ch), g_b[g_ch]);
        nnpad_bind_set(g_ch, k ? g_b[g_ch] : NULL);
        printf("pcmenu: %s = %s (%s)\n", r->key, r->val[k], g_ch ? "Viola" : "Bayonetta");
        binds_show();
        return;
    }
    else if (r->apply == A_PAGE) return;
    else ok = gfx_option_set(r->key, r->val[k]);
    if (!ok) return;
    g_cur[i] = k;
    switch (r->apply) {
    case A_CUT: game_cutscene_fps = atoi(r->val[k]) == 60 ? 60 : 30; break;
    case A_FPS: game_cutscene_fps = k ? 60 : 30; display_vsync_apply(); break;
    case A_MODEL: game_model_lod = k + 1; break;
    case A_HUD: game_hud_centre = !strcmp(r->val[k], "16:9"); break;
    case A_VSYNC: display_vsync_apply(); add_work(2); break;
    case A_LIVE: if (!strcmp(r->key, "frame_generation")) display_vsync_apply(); break;
    case A_WINDOW: case A_SIZE: if (!display_window_apply()) g_nowin = 1; break;
    case A_SCALE: if (!g_open) add_work(4); break;         /* (the panel: when it closes) */
    default: break;
    }
    printf("pcmenu: %s = %s (%s)\n", r->key, r->val[k], !row_restart(i) ? "applied" : r->apply == A_SCALE ? "applies when the panel closes" : "applies at the next start");
}
/* a value's first two numbers (1.4; 1366x768; 16:10); 0 when it starts with none (auto, game) */
static int numbers2(const char *s, double *a, double *b) {
    char *e; *a = strtod(s, &e); *b = e != s && *e ? strtod(e + 1, NULL) : 0;
    return e != s;
}
static int before2(double a0, double a1, double b0, double b1) { return a0 < b0 || (a0 == b0 && a1 < b1); }
/* from a value not in the list (another version's, or the file edited by hand): the nearest one that way by its numbers
 * (1.4 -> 1.2 or 1.6, 16:10 -> 16:9 on the left); none that way: the ends when round (wrap), else -1 (stays) */
static int nearest(int i, int dir, int wrap) {
    double v0, v1, o0, o1, b0 = 0, b1 = 0;
    int n = row_count(i), best = -1, num = numbers2(g_raw[i], &v0, &v1), any = 0;      /* any: a row of numbers */
    for (int k = 0; k < n && num && k_rows[i].apply != A_BIND; k++) {
        if (!numbers2(k_rows[i].val[k], &o0, &o1)) continue;
        any = 1;
        if ((dir > 0 ? before2(v0, v1, o0, o1) : before2(o0, o1, v0, v1)) &&
            (best < 0 || (dir > 0 ? before2(o0, o1, b0, b1) : before2(b0, b1, o0, o1)))) { best = k; b0 = o0; b1 = o1; }
    }
    return best >= 0 ? best : wrap || !any ? (dir > 0 ? 0 : n - 1) : -1;
}
static void change(int i, int dir, int wrap) {             /* wrap 0 (left / right): stops at the ends; 1 (A, a click): round */
    int n = row_count(i);
    if (k_rows[i].apply == A_BIND) wrap = 1;
    set_value(i, g_cur[i] < 0 ? nearest(i, dir, wrap) : wrap ? (g_cur[i] + dir + n) % n : g_cur[i] + dir);
}
static ULONGLONG g_cap_t;
static int g_cap_armed;
static int activate(int i, int dir) {                      /* A or a click on a row; 1 = it took the press and the row's value is not what changes */
    if (k_rows[i].apply == A_PAGE) { page_go(1); return 1; }
    if (k_rows[i].apply == A_BIND) { g_cap = i; g_cap_t = GetTickCount64(); g_cap_armed = 0; return 1; }
    change(i, dir, 1);
    return 0;
}
/* options_row.c, the game's main thread: the rows by key for the game's own Options screen. The value as the panel has it
 * (one of the row's spellings, else the file's text as it is) and whether it waits for the next start; a set goes through
 * set_value, so the file and what applies at once are the panel's. */
static int row_of(const char *key) { for (int i = 0; i < NROW; i++) if (!strcmp(k_rows[i].key, key)) return i; return -1; }
const char *pcmenu_key_get(const char *key, int *pending) {
    int i = row_of(key);
    if (i < 0) return "";
    AcquireSRWLockExclusive(&g_lock);
    if (!g_inited) menu_init();
    const char *v = g_cur[i] >= 0 ? k_rows[i].val[g_cur[i]] : g_raw[i];
    if (pending) *pending = row_restart(i);
    ReleaseSRWLockExclusive(&g_lock);
    return v;
}
void pcmenu_key_set(const char *key, const char *val) {
    int i = row_of(key);
    if (i < 0) return;
    AcquireSRWLockExclusive(&g_lock);
    if (!g_inited) menu_init();
    int was = g_cur[i];
    set_value(i, find_val(i, val));
    if (g_cur[i] != was) g_ver++;
    else if (g_lock_why[i]) printf("pcmenu: %s is set by %s: not changed\n", key, g_lock_why[i] == 1 ? k_rows[i].env : "profile = low");
    ReleaseSRWLockExclusive(&g_lock);
    if (g_work && !g_open) nvn_front_post_pcmenu();        /* (outside the lock: the job takes it, and this may wait for room in the queue) */
}

/* ---------------------------------------------------------------- the menu's thread */
static int g_log = -1;
static void mouse_at(int *x, int *y, int *down) {          /* window pixels; -1 = not over the window */
    *x = *y = -1;
    *down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
#ifdef _WIN32
    POINT p; HWND h = GetForegroundWindow(); DWORD pid = 0;
    if (h) GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId()) { *down = 0; return; }       /* another program in front: its pointer and clicks are not ours (as nnhid.c's keyboard_ours) */
    if (GetCursorPos(&p) && ScreenToClient(h, &p)) { *x = p.x; *y = p.y; }
#else
    { extern int display_mouse_pixels(int *x, int *y); display_mouse_pixels(x, y); }
#endif
}
static DWORD WINAPI menu_thread(LPVOID arg) {
    (void)arg;
    int prev_dir = 0, prev_ok = 1, prev_back = 1, prev_quit = 1, prev_click = 1, rep_at = 0, mx0 = -2, my0 = -2;
    ULONGLONG t_dir = 0;
    float sens; int inv;
    display_mouse_want(0);                                 /* the cursor back for the menu (the mouse camera lets it go) */
    while (g_open && !g_display_close) {
        uint64_t b; int lx, ly, mx, my, md;
        nnhid_menu_read(&b, &lx, &ly, g_swap);
        enum { BA = 1 << 0, BB = 1 << 1, BPLUS = 1 << 10, BMINUS = 1 << 11, BLEFT = 1 << 12, BUP = 1 << 13, BRIGHT = 1 << 14, BDOWN = 1 << 15 };
        int up = (b & BUP) || ly > 16000 || nnhid_menu_key(VK_UP), down = (b & BDOWN) || ly < -16000 || nnhid_menu_key(VK_DOWN);
        int left = (b & BLEFT) || lx < -16000 || nnhid_menu_key(VK_LEFT), right = (b & BRIGHT) || lx > 16000 || nnhid_menu_key(VK_RIGHT);
        int ok = (b & BA) || nnhid_menu_key(VK_RETURN) || nnhid_menu_key(VK_SPACE);
        int back = (b & BB) || nnhid_menu_key(VK_ESCAPE) || nnhid_menu_key(VK_BACK);       /* one step back */
        int quit = nnhid_menu_key(VK_F1) || (b & (BPLUS | BMINUS)) == (BPLUS | BMINUS);      /* the menu closes from anywhere */
        int dir = up ? 1 : down ? 2 : left ? 3 : right ? 4 : 0;
        ULONGLONG now = GetTickCount64();
        if (g_cap >= 0) {                                  /* a row waits: only the pad counts, and what is down now has to go up first */
            uint32_t p = nnhid_menu_pad();
            int esc = nnhid_menu_key(VK_ESCAPE);
            g_cap_armed |= !p;
            if (esc || now - g_cap_t > 8000 || (g_cap_armed && p)) {
                AcquireSRWLockExclusive(&g_lock);
                if (!esc && p) { int k = 0; while (!(p >> k & 1)) k++; set_value(g_cap, k); }
                g_cap = -1; g_ver++;
                ReleaseSRWLockExclusive(&g_lock);
            }
            dir = 0; ok = back = quit = prev_ok = prev_back = prev_quit = 1;  /* (the press that ends it does nothing else) */
        }
        int step = dir && (dir != prev_dir || (rep_at && now >= t_dir + (ULONGLONG)rep_at));
        if (dir != prev_dir) { t_dir = now; rep_at = 380; } else if (step) { t_dir = now; rep_at = 90; }
        prev_dir = dir;
        mouse_at(&mx, &my, &md);
        AcquireSRWLockExclusive(&g_lock);
        int was_sel = g_sel, was_cur[NROW];
        memcpy(was_cur, g_cur, sizeof g_cur);
        if (g_page || g_zone) {                            /* the rows: up / down choose, left / right change, A acts */
            if (step && (dir == 1 || dir == 2)) { do g_sel = (g_sel + (dir == 1 ? NROW - 1 : 1)) % NROW; while (!row_on(g_sel)); }
            if (step && (dir == 3 || dir == 4)) change(g_sel, dir == 3 ? -1 : 1, 0);
            if (ok && !prev_ok) { activate(g_sel, 1); g_ver++; }
        } else {                                           /* the list of pages: up / down choose a page, A or right go into its rows */
            if (step && (dir == 1 || dir == 2)) tab_step(dir == 1 ? -1 : 1);
            if ((ok && !prev_ok) || (step && dir == 4)) { g_zone = 1; tab_first(); g_ver++; }
        }
        int px = mx - g_rect[0], py = my - g_rect[1], click = md && !prev_click;
        if (mx >= 0 && (mx != mx0 || my != my0 || click) && px >= 0 && px < g_pw && py >= 0 && py < g_ph) {      /* the mouse: hover chooses, a click changes */
            for (int i = 0; i < NROW; i++)                 /* a row's own span: the panel covers the window, its rows step down the diagonal */
                if (g_row_y[i] >= 0 && py >= g_row_y[i] && py < g_row_y[i] + g_row_h && px >= g_row_x0[i] && px < g_row_x1[i] && g_cap < 0) {
                    g_sel = i; g_zone = 1;
                    if (click && px >= g_val_x0[i] - g_row_h) { activate(i, px < g_val_x0[i] + g_row_h ? -1 : 1); g_ver++; break; }
                }
            for (int t = PG_DISPLAY; t < PG_COUNT && !g_page && g_cap < 0; t++)        /* a page of the list: hover chooses it, a click goes into its rows */
                if (g_tab_y[t] >= 0 && py >= g_tab_y[t] && py < g_tab_y[t] + g_tab_h && px >= g_tab_x0[t] && px < g_tab_x1[t]) {
                    if (g_tab != t) { g_tab = t; tab_first(); }
                    g_zone = click ? 1 : 0;
                    if (click) tab_first();
                }
            if (click && px >= g_close_r[0] && px < g_close_r[0] + g_close_r[2] && py >= g_close_r[1] && py < g_close_r[1] + g_close_r[3]) back = 1, prev_back = 0;
        }
        mx0 = mx; my0 = my;
        if (g_sel != was_sel || memcmp(was_cur, g_cur, sizeof g_cur)) g_ver++;
        ReleaseSRWLockExclusive(&g_lock);
        if (g_log && (step || (ok && !prev_ok) || (back && !prev_back) || click)) printf("pcmenu: input: %s%s%s%s -> row %d (%s)\n", step ? (dir == 1 ? "up " : dir == 2 ? "down " : dir == 3 ? "left " : "right ") : "", ok && !prev_ok ? "A " : "", back && !prev_back ? "B " : "", click ? "click " : "", g_sel, k_rows[g_sel].key);
        prev_ok = ok; prev_click = md;
        if (quit && !prev_quit && !g_close_at) { g_close_at = now; g_ver++; }                 /* the closing plays (PCM_CLOSE_MS); the game goes on after it */
        else if (back && !prev_back && !g_close_at) {
            AcquireSRWLockExclusive(&g_lock);
            if (g_page && !g_direct) { page_go(0); g_ver++; }                                    /* Controls: back to the pages */
            else if (!g_page && g_zone) { g_zone = 0; g_ver++; }                                  /* the rows: back to the list of pages */
            else { g_close_at = now; g_ver++; }                                                   /* the list of pages (or Controls opened from the game): close */
            ReleaseSRWLockExclusive(&g_lock);
        }
        prev_back = back; prev_quit = quit;
        if (g_close_at && (now - g_close_at >= PCM_CLOSE_MS || !g_gpu)) break;
        if (!InterlockedExchange(&g_job, 1) && !nvn_front_post_pcmenu()) InterlockedExchange(&g_job, 0);
        Sleep(16);
    }
    InterlockedExchange(&g_release, 0xff);                 /* each player reads an idle pad until it has let go of everything */
    AcquireSRWLockExclusive(&g_lock);
    for (int i = 0; i < NROW; i++) if (k_rows[i].apply == A_SCALE) g_start[i] = g_cur[i];
    InterlockedExchange(&g_open, 0);
    ReleaseSRWLockExclusive(&g_lock);
    if (!g_display_close) { add_work(4); nvn_front_post_pcmenu(); }      /* before the game goes on: its next commands come after the job */
    InterlockedExchange(&g_guest_frozen, 0);
    if (nnpad_mouse_cfg(&sens, &inv)) display_mouse_want(1);
    printf("pcmenu: closed; the game goes on\n");
    fflush(stdout);
    return 0;
}
static void menu_open(const char *why, int controls, int ch) {
    if (InterlockedExchange(&g_open, 1)) return;
    g_hint_until = 0;
    if (g_log < 0) g_log = getenv("WT_PCMENU_LOG") && atoi(getenv("WT_PCMENU_LOG"));
    AcquireSRWLockExclusive(&g_lock);
    if (!g_f_ui.data && !fonts_init()) { ReleaseSRWLockExclusive(&g_lock); InterlockedExchange(&g_open, 0); printf("pcmenu: the font cannot be read\n"); return; }
    if (!g_inited) menu_init();
    g_swap = nnpad_menu_swapped();
    g_fam = nnpad_button_prompts();
    g_letter = nnpad_prompts_by_letter();
    g_open_at = GetTickCount64(); g_close_at = 0;
    g_ch = ch; g_direct = controls;
    binds_load();
    free(g_back); g_back = NULL; g_back_tried = 0;
    g_page = 0;
    page_go(controls);
    g_ver++;
    ReleaseSRWLockExclusive(&g_lock);
    InterlockedExchange(&g_guest_frozen, 1);               /* the game stops at its next SDK call (hostrt.c) */
    printf("pcmenu: opened (%s); the game is held\n", why);
    fflush(stdout);
    HANDLE th = CreateThread(NULL, 0, menu_thread, NULL, 0, NULL);
    if (th) CloseHandle(th); else { InterlockedExchange(&g_guest_frozen, 0); InterlockedExchange(&g_open, 0); }
}
void pcmenu_open_game(void) { menu_open("the game's Options: PC Settings", 0, 0); }     /* options_row.c, the game's main thread */
void pcmenu_open_controls(int ch) { menu_open("the game's Options: Controls", 1, ch); }
/* nnhid.c, at every pad state the game reads: opens the menu, and says when the game gets an idle pad */
int pcmenu_gate(uint32_t id, uint64_t buttons) {
    static int prev = 1, test = -1;
    static ULONGLONG t0;
    LONG bit = id < 8 ? 1L << id : 0, o;
    if (g_open) return 1;
    if (id == 0) {
        int f1 = nnhid_menu_key(VK_F1), combo = (buttons & 0xc00) == 0xc00;      /* Start + Select (the game uses L3 and R3) */
        if (test < 0) { const char *e = getenv("WT_PCMENU_OPEN"); test = e ? atoi(e) : 0; t0 = GetTickCount64(); }
        if (test > 0 && GetTickCount64() - t0 >= (ULONGLONG)test * 1000) { test = 0; menu_open("WT_PCMENU_OPEN", 0, 0); return 1; }
        if ((f1 || combo) && !prev && !(g_release & 1)) { prev = 1; menu_open(f1 ? "F1" : "Start + Select", 0, 0); return 1; }
        prev = f1 || combo;
        if (prev && (g_release & 1)) return 1;             /* the F1 that closed it is still down */
    }
    if (!(g_release & bit)) return 0;
    if (buttons) return 1;
    do o = g_release; while (InterlockedCompareExchange(&g_release, o & ~bit, o) != o);
    if (g_log > 0) printf("pcmenu: player %u's input reaches the game again\n", id + 1);
    return 0;
}
