/* PC settings menu: orchestrator, option rows table, input loop and pad gate.
 * Drawing lives in pcmenu_paint.c / pcmenu_draw.c, GPU scene output in pcmenu_scene.c, and row/bind helpers in pcmenu_rows.c. */
#include "pcmenu_internal.h"

extern volatile LONG g_guest_frozen;
extern volatile LONG g_display_close;                      /* display.c: the window is being closed (the game must run to exit) */
void nnhid_menu_read(uint64_t *buttons, int *lx, int *ly, int swap_ab);
int nnhid_menu_key(int vk);
uint32_t nnhid_menu_pad(void);
void display_mouse_want(int on);
int nnpad_mouse_cfg(float *sens, int *invert);
int nnpad_menu_swapped(void);
int nnpad_button_prompts(void);
int nnpad_prompts_by_letter(void);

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
     {"0", "20", "40", "60", "80", "100"}, {"Off", "20 %", "40 %", "60 %", "80 %", "100 %"}},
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
      "FSR 4 Native AA", "FSR 4 Quality", "FSR 4 Balanced", "FSR 4 Performance", "FSR 4 Ultra Performance"}},
    {"frame_generator", "Frame generation: type", "Whose frame generation makes the pictures. FSR: AMD's amd_fidelityfx_loader_vk.dll and amd_fidelityfx_framegeneration_vk.dll. DLSS: NVIDIA's nvngx_dlss.dll and nvngx_dlssg.dll (RTX 40 or newer). Copy them beside cereza-game.", NULL, "fsr", A_LIVE, 0,
     {"fsr", "dlss"}, {"FSR", "DLSS"}},
    {"frame_generation_hud", "Frame generation: HUD", "On: the generator also gets each frame without the HUD, so health bars, the combo counter and prompts stay sharp on generated pictures. Off: the finished frame only (the HUD can smear). Try Off if the HUD flickers.", "WT_FG_HUD", "on", A_LIVE, 0,
     {"on", "off"}, {"On", "Off"}},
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
_Static_assert((int)(sizeof k_rows / sizeof k_rows[0]) == PCM_NROW, "PCM_NROW mismatch");

/* shortcut: add keys here when the engine supports the feature (kept in sync with launcher/core/options_schema.py via tools/qa/options_sync.py). */
static const char *const k_tab_name[PG_COUNT] = {"", "Display", "Graphics", "Input"};
static const char *const k_tab_help[PG_COUNT] = {
    "", "The window, vertical sync, the frame rate and the shape of the picture.",
    "How the picture is scaled and smoothed. These apply at once; the internal resolution at the next start.",
    "How the face buttons of your pad map to the game's A, B, X and Y, and which button pictures the game shows."
};
static const struct { const char *key; int page; } k_tabs[] = {
    {"window", PG_DISPLAY}, {"size", PG_DISPLAY}, {"vsync", PG_DISPLAY}, {"fps", PG_DISPLAY},
    {"aspect", PG_DISPLAY}, {"aspect_ratio", PG_DISPLAY}, {"hud_area", PG_DISPLAY},
    {"resolution_scale", PG_GRAPHICS}, {"scaling_filter", PG_GRAPHICS}, {"sharpness", PG_GRAPHICS}, {"antialiasing", PG_GRAPHICS}, {"frame_generation", PG_GRAPHICS}, {"info_overlay", PG_GRAPHICS}, {"model_lod", PG_GRAPHICS},
    {"layout", PG_INPUT}, {"button_prompts", PG_INPUT},
};

PcmState g_pcm = {
    .lock = SRWLOCK_INIT,
    .tab = PG_DISPLAY,
    .cap = -1,
    .log = -1,
    .drawn_ver = ~0u
};

__attribute__((constructor)) static void pcmenu_env(void) {
    for (int i = 0; i < PCM_NROW; i++) g_pcm.env_set[i] = k_rows[i].env && getenv(k_rows[i].env) != NULL;
}

const Row *pcm_row(int i)          { return &k_rows[i]; }
const char *pcm_tab_name(int t)    { return k_tab_name[t]; }
const char *pcm_tab_help(int t)    { return k_tab_help[t]; }
int pcm_row_tab(int i)             { for (size_t k = 0; k < sizeof k_tabs / sizeof k_tabs[0]; k++) if (!strcmp(k_tabs[k].key, k_rows[i].key)) return k_tabs[k].page; return PG_NONE; }
int pcm_row_on(int i)              { return g_pcm.shown[i] && g_pcm.page == (k_rows[i].apply >= A_CHAR) && (g_pcm.page || pcm_row_tab(i) == g_pcm.tab); }
int pcm_row_count(int i)           { if (k_rows[i].apply == A_BIND) return 16; int n = 0; while (n < ROW_VALUES && k_rows[i].val[n]) n++; return n; }
int pcm_draw_ready(void)           { if (!pcm_fonts_ready() && !pcm_fonts_init()) return 0; if (!g_pcm.inited) pcm_menu_init(); return 1; }
void pcm_add_work(LONG bit)        { LONG o; do o = g_pcm.work; while (InterlockedCompareExchange(&g_pcm.work, o | bit, o) != o); }

static void mouse_at(int *x, int *y, int *down) {          /* window pixels; -1 = not over the window */
    *x = *y = -1;
    *down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
#ifdef _WIN32
    POINT p; HWND h = GetForegroundWindow(); DWORD pid = 0;
    if (h) GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId()) { *down = 0; return; }
    if (GetCursorPos(&p) && ScreenToClient(h, &p)) { *x = p.x; *y = p.y; }
#else
    extern int display_mouse_pixels(int *x, int *y);
    display_mouse_pixels(x, y);
#endif
}

static DWORD WINAPI menu_thread(LPVOID arg) {
    (void)arg;
    int prev_dir = 0, prev_ok = 1, prev_back = 1, prev_quit = 1, prev_click = 1, rep_at = 0, mx0 = -2, my0 = -2;
    ULONGLONG t_dir = 0;
    float sens;
    int inv;
    display_mouse_want(0);
    while (g_pcm.open && !g_display_close) {
        uint64_t b;
        int lx, ly, mx, my, md;
        nnhid_menu_read(&b, &lx, &ly, g_pcm.swap);
        enum { BA = 1 << 0, BB = 1 << 1, BPLUS = 1 << 10, BMINUS = 1 << 11, BLEFT = 1 << 12, BUP = 1 << 13, BRIGHT = 1 << 14, BDOWN = 1 << 15 };
        int up = (b & BUP) || ly > 16000 || nnhid_menu_key(VK_UP), down = (b & BDOWN) || ly < -16000 || nnhid_menu_key(VK_DOWN);
        int left = (b & BLEFT) || lx < -16000 || nnhid_menu_key(VK_LEFT), right = (b & BRIGHT) || lx > 16000 || nnhid_menu_key(VK_RIGHT);
        int ok = (b & BA) || nnhid_menu_key(VK_RETURN) || nnhid_menu_key(VK_SPACE);
        int back = (b & BB) || nnhid_menu_key(VK_ESCAPE) || nnhid_menu_key(VK_BACK);
        int quit = nnhid_menu_key(VK_F1) || (b & (BPLUS | BMINUS)) == (BPLUS | BMINUS);
        int dir = up ? 1 : down ? 2 : left ? 3 : right ? 4 : 0;
        ULONGLONG now = GetTickCount64();
        if (g_pcm.cap >= 0) {
            uint32_t p = nnhid_menu_pad();
            int esc = nnhid_menu_key(VK_ESCAPE);
            g_pcm.cap_armed |= !p;
            if (esc || now - g_pcm.cap_t > 8000 || (g_pcm.cap_armed && p)) {
                AcquireSRWLockExclusive(&g_pcm.lock);
                if (!esc && p) { int k = 0; while (!(p >> k & 1)) k++; pcm_set_value(g_pcm.cap, k); }
                g_pcm.cap = -1;
                g_pcm.ver++;
                ReleaseSRWLockExclusive(&g_pcm.lock);
            }
            dir = 0; ok = back = quit = prev_ok = prev_back = prev_quit = 1;
        }
        int step = dir && (dir != prev_dir || (rep_at && now >= t_dir + (ULONGLONG)rep_at));
        if (dir != prev_dir) { t_dir = now; rep_at = 380; } else if (step) { t_dir = now; rep_at = 90; }
        prev_dir = dir;
        mouse_at(&mx, &my, &md);
        AcquireSRWLockExclusive(&g_pcm.lock);
        int was_sel = g_pcm.sel, was_cur[PCM_NROW];
        memcpy(was_cur, g_pcm.cur, sizeof g_pcm.cur);
        if (g_pcm.page || g_pcm.zone) {
            if (step && (dir == 1 || dir == 2)) { do g_pcm.sel = (g_pcm.sel + (dir == 1 ? PCM_NROW - 1 : 1)) % PCM_NROW; while (!pcm_row_on(g_pcm.sel)); }
            if (step && (dir == 3 || dir == 4)) pcm_change(g_pcm.sel, dir == 3 ? -1 : 1, 0);
            if (ok && !prev_ok) { pcm_activate(g_pcm.sel, 1); g_pcm.ver++; }
        } else {
            if (step && (dir == 1 || dir == 2)) pcm_tab_step(dir == 1 ? -1 : 1);
            if ((ok && !prev_ok) || (step && dir == 4)) { g_pcm.zone = 1; pcm_tab_first(); g_pcm.ver++; }
        }
        int px = mx - g_pcm.rect[0], py = my - g_pcm.rect[1], click = md && !prev_click, pw, ph;
        pcm_panel_buf(&pw, &ph);
        if (mx >= 0 && (mx != mx0 || my != my0 || click) && px >= 0 && px < pw && py >= 0 && py < ph) {
            for (int i = 0; i < PCM_NROW; i++) {
                if (g_pcm.row_y[i] >= 0 && py >= g_pcm.row_y[i] && py < g_pcm.row_y[i] + g_pcm.row_h &&
                    px >= g_pcm.row_x0[i] && px < g_pcm.row_x1[i] && g_pcm.cap < 0) {
                    g_pcm.sel = i; g_pcm.zone = 1;
                    if (click && px >= g_pcm.val_x0[i] - g_pcm.row_h) { pcm_activate(i, px < g_pcm.val_x0[i] + g_pcm.row_h ? -1 : 1); g_pcm.ver++; break; }
                }
            }
            for (int t = PG_DISPLAY; t < PG_COUNT && !g_pcm.page && g_pcm.cap < 0; t++) {
                if (g_pcm.tab_y[t] >= 0 && py >= g_pcm.tab_y[t] && py < g_pcm.tab_y[t] + g_pcm.tab_h && px >= g_pcm.tab_x0[t] && px < g_pcm.tab_x1[t]) {
                    if (g_pcm.tab != t) { g_pcm.tab = t; pcm_tab_first(); }
                    g_pcm.zone = click ? 1 : 0;
                    if (click) pcm_tab_first();
                }
            }
            if (click && px >= g_pcm.close_r[0] && px < g_pcm.close_r[0] + g_pcm.close_r[2] && py >= g_pcm.close_r[1] && py < g_pcm.close_r[1] + g_pcm.close_r[3]) {
                back = 1; prev_back = 0;
            }
        }
        mx0 = mx; my0 = my;
        if (g_pcm.sel != was_sel || memcmp(was_cur, g_pcm.cur, sizeof g_pcm.cur)) g_pcm.ver++;
        ReleaseSRWLockExclusive(&g_pcm.lock);
        if (g_pcm.log && (step || (ok && !prev_ok) || (back && !prev_back) || click)) {
            printf("pcmenu: input: %s%s%s%s -> row %d (%s)\n",
                   step ? (dir == 1 ? "up " : dir == 2 ? "down " : dir == 3 ? "left " : "right ") : "",
                   ok && !prev_ok ? "A " : "", back && !prev_back ? "B " : "", click ? "click " : "", g_pcm.sel, k_rows[g_pcm.sel].key);
        }
        prev_ok = ok; prev_click = md;
        if (quit && !prev_quit && !g_pcm.close_at) {
            g_pcm.close_at = now; g_pcm.ver++;
        } else if (back && !prev_back && !g_pcm.close_at) {
            AcquireSRWLockExclusive(&g_pcm.lock);
            if (g_pcm.page && !g_pcm.direct) { pcm_page_go(0); g_pcm.ver++; }
            else if (!g_pcm.page && g_pcm.zone) { g_pcm.zone = 0; g_pcm.ver++; }
            else { g_pcm.close_at = now; g_pcm.ver++; }
            ReleaseSRWLockExclusive(&g_pcm.lock);
        }
        prev_back = back; prev_quit = quit;
        if (g_pcm.close_at && (now - g_pcm.close_at >= PCM_CLOSE_MS || !g_pcm.gpu)) break;
        if (!InterlockedExchange(&g_pcm.job, 1) && !nvn_front_post_pcmenu()) InterlockedExchange(&g_pcm.job, 0);
        Sleep(16);
    }
    InterlockedExchange(&g_pcm.release, 0xff);
    AcquireSRWLockExclusive(&g_pcm.lock);
    for (int i = 0; i < PCM_NROW; i++) if (k_rows[i].apply == A_SCALE) g_pcm.start[i] = g_pcm.cur[i];
    InterlockedExchange(&g_pcm.open, 0);
    ReleaseSRWLockExclusive(&g_pcm.lock);
    if (!g_display_close) { pcm_add_work(4); nvn_front_post_pcmenu(); }
    InterlockedExchange(&g_guest_frozen, 0);
    if (nnpad_mouse_cfg(&sens, &inv)) display_mouse_want(1);
    printf("pcmenu: closed; the game goes on\n");
    fflush(stdout);
    return 0;
}

static void menu_open(const char *why, int controls, int ch) {
    if (InterlockedExchange(&g_pcm.open, 1)) return;
    g_pcm.hint_until = 0;
    if (g_pcm.log < 0) g_pcm.log = getenv("WT_PCMENU_LOG") && atoi(getenv("WT_PCMENU_LOG"));
    AcquireSRWLockExclusive(&g_pcm.lock);
    if (!pcm_draw_ready()) {
        ReleaseSRWLockExclusive(&g_pcm.lock);
        InterlockedExchange(&g_pcm.open, 0);
        printf("pcmenu: the font cannot be read\n");
        return;
    }
    g_pcm.swap = nnpad_menu_swapped();
    g_pcm.fam = nnpad_button_prompts();
    g_pcm.letter = nnpad_prompts_by_letter();
    g_pcm.open_at = GetTickCount64(); g_pcm.close_at = 0;
    g_pcm.ch = ch; g_pcm.direct = controls;
    pcm_binds_load();
    free(g_pcm.back); g_pcm.back = NULL; g_pcm.back_tried = 0;
    g_pcm.page = 0;
    pcm_page_go(controls);
    g_pcm.ver++;
    ReleaseSRWLockExclusive(&g_pcm.lock);
    InterlockedExchange(&g_guest_frozen, 1);
    printf("pcmenu: opened (%s); the game is held\n", why);
    fflush(stdout);
    HANDLE th = CreateThread(NULL, 0, menu_thread, NULL, 0, NULL);
    if (th) CloseHandle(th);
    else { InterlockedExchange(&g_guest_frozen, 0); InterlockedExchange(&g_pcm.open, 0); }
}

void pcmenu_open_game(void)           { menu_open("the game's Options: PC Settings", 0, 0); }
void pcmenu_open_controls(int ch)     { menu_open("the game's Options: Controls", 1, ch); }

int pcmenu_gate(uint32_t id, uint64_t buttons) {
    static int prev = 1, test = -1;
    static ULONGLONG t0;
    LONG bit = id < 8 ? 1L << id : 0, o;
    if (g_pcm.open) return 1;
    if (id == 0) {
        int f1 = nnhid_menu_key(VK_F1), combo = (buttons & 0xc00) == 0xc00;
        if (test < 0) { const char *e = getenv("WT_PCMENU_OPEN"); test = e ? atoi(e) : 0; t0 = GetTickCount64(); }
        if (test > 0 && GetTickCount64() - t0 >= (ULONGLONG)test * 1000) { test = 0; menu_open("WT_PCMENU_OPEN", 0, 0); return 1; }
        if ((f1 || combo) && !prev && !(g_pcm.release & 1)) { prev = 1; menu_open(f1 ? "F1" : "Start + Select", 0, 0); return 1; }
        prev = f1 || combo;
        if (prev && (g_pcm.release & 1)) return 1;
    }
    if (!(g_pcm.release & bit)) return 0;
    if (buttons) return 1;
    do o = g_pcm.release; while (InterlockedCompareExchange(&g_pcm.release, o & ~bit, o) != o);
    if (g_pcm.log > 0) printf("pcmenu: player %u's input reaches the game again\n", id + 1);
    return 0;
}
