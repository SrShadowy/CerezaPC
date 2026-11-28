#include "pcmenu_internal.h"

__declspec(dllimport) extern volatile int game_cutscene_fps, game_model_lod;
__declspec(dllimport) extern volatile int game_hud_centre;        /* hooks_ui_aspect.c */
void display_vsync_apply(void);
int display_window_apply(void);
const char *nnpad_prompts_setting(void);
int nnpad_prompts_set(const char *val);
const char *nnpad_menu_swap_setting(void);
int nnpad_menu_swap_set(const char *val);
const char *nnpad_layout_setting(void);
int nnpad_layout_set(const char *val);
int nnpad_button_prompts(void);
int nnpad_prompts_by_letter(void);
int nnpad_bind_get(int ch, unsigned char *out);
int nnpad_bind_set(int ch, const unsigned char *b);
int options_control_type(int ch);

static int fps_from_file(void) {                           /* the Frame rate row from its two keys: cutscene_fps leaves the 30 fps mode, frame_rate goes above 60 */
    char c[16] = "30", f[16] = "60";
    gfx_ini_get("cutscene_fps", c, sizeof c);
    gfx_ini_get("frame_rate", f, sizeof f);
    if (atoi(c) != 60) return 30;                          /* frame_rate does nothing in the 30 fps mode (measured: 30 fps with frame_rate = 120) */
    int fr = atoi(f);
    return fr > 60 ? fr : 60;
}

static int find_val(int i, const char *v) {
    const Row *r = pcm_row(i);
    for (int k = 0; k < pcm_row_count(i); k++) {
        if (!_stricmp(r->val[k], v)) return k;
        char *e;
        double a = strtod(v, &e), b = atof(r->val[k]);       /* numbers: 1 = 1.0, 0.50 = 0.5 */
        if (e != v && !*e && strspn(r->val[k], "+-.0123456789") == strlen(r->val[k]) && fabs(a - b) < 1e-6) return k;
    }
    return -1;
}

void pcm_binds_show(void) {                             /* the Controls rows from the layouts */
    for (int i = 0; i < PCM_NROW; i++) {
        const Row *r = pcm_row(i);
        if (r->apply == A_CHAR) {
            g_pcm.cur[i] = g_pcm.ch;
        } else if (r->apply == A_BIND) {
            g_pcm.cur[i] = g_pcm.binds[g_pcm.ch][r->slot];
        } else if (r->apply == A_PRESET) {
            g_pcm.cur[i] = g_pcm.binds_on[g_pcm.ch] ? -1 : 0;
            for (int t = 0; t < 4 && g_pcm.cur[i] < 0; t++) {
                uint8_t p[16];
                rb_preset(g_pcm.ch, t, p);
                if (!memcmp(p, g_pcm.binds[g_pcm.ch], 16)) g_pcm.cur[i] = t + 1;
            }
            if (g_pcm.cur[i] < 0) snprintf(g_pcm.raw[i], sizeof g_pcm.raw[i], "Custom");
        } else {
            continue;
        }
        g_pcm.start[i] = g_pcm.cur[i];
    }
}

void pcm_binds_load(void) {
    for (int ch = 0; ch < 2; ch++) {
        if (!(g_pcm.binds_on[ch] = nnpad_bind_get(ch, g_pcm.binds[ch]))) {
            rb_preset(ch, options_control_type(ch), g_pcm.binds[ch]);
        }
    }
    pcm_binds_show();
}

static int bind_assign(int slot, int button) {             /* the button that had it takes the row's old one */
    uint8_t *r = g_pcm.binds[g_pcm.ch];
    for (int b = 0; b < 16; b++) if (r[b] == button) r[b] = r[slot];
    r[slot] = (uint8_t)button;
    g_pcm.binds_on[g_pcm.ch] = 1;
    return nnpad_bind_set(g_pcm.ch, r);
}

void pcm_tab_first(void) {
    g_pcm.sel = 0;
    while (g_pcm.sel < PCM_NROW - 1 && !pcm_row_on(g_pcm.sel)) g_pcm.sel++;
    g_pcm.scroll = 0;
}

void pcm_tab_step(int d) {                              /* the page before or after: stops at the ends */
    int t = g_pcm.tab + d;
    if (t >= PG_DISPLAY && t < PG_COUNT) {
        g_pcm.tab = t;
        pcm_tab_first();
        g_pcm.ver++;
    }
}

void pcm_page_go(int page) {                            /* 1: the Controls page; 0: back to the pages (from Controls: onto its row) */
    int from_controls = g_pcm.page && !page;
    if (page && !g_pcm.page) g_pcm.ret_sel = g_pcm.sel;
    g_pcm.page = page;
    g_pcm.cap = -1;
    if (page) {
        g_pcm.zone = 1;
        pcm_tab_first();
    } else if (from_controls) {
        g_pcm.tab = PG_INPUT;
        g_pcm.zone = 1;
        g_pcm.sel = g_pcm.ret_sel;
        g_pcm.scroll = 0;
        if (!pcm_row_on(g_pcm.sel)) pcm_tab_first();
    } else {
        g_pcm.tab = PG_DISPLAY;
        g_pcm.zone = 0;
        pcm_tab_first();
    }
}

void pcm_menu_init(void) {                              /* the first opening: the file's values = what runs */
    const GfxOptions *o = gfx_options();
    char v[64];
    for (int i = 0; i < PCM_NROW; i++) {
        const Row *r = pcm_row(i);
        int have = r->apply == A_SIZE || r->apply == A_FPS || r->apply == A_PROMPTS ||
                   r->apply == A_MENU_SWAP || r->apply >= A_LAYOUT || gfx_ini_get(r->key, v, sizeof v);
        if (r->apply == A_SIZE) snprintf(v, sizeof v, "%dx%d", o->width, o->height);      /* WT_WINDOW included */
        else if (r->apply == A_FPS) snprintf(v, sizeof v, "%d", fps_from_file());
        else if (r->apply == A_PROMPTS) snprintf(v, sizeof v, "%s", nnpad_prompts_setting());
        else if (r->apply == A_MENU_SWAP) snprintf(v, sizeof v, "%s", nnpad_menu_swap_setting());
        else if (r->apply == A_LAYOUT) snprintf(v, sizeof v, "%s", nnpad_layout_setting());
        else if (r->apply == A_BIND) { g_pcm.shown[i] = 1; continue; }
        else if (!have || r->apply >= A_PAGE) snprintf(v, sizeof v, "%s", r->dflt);
        g_pcm.shown[i] = !r->optional || have;
        if ((g_pcm.cur[i] = find_val(i, v)) < 0) snprintf(g_pcm.raw[i], sizeof g_pcm.raw[i], "%s", v);
        g_pcm.start[i] = g_pcm.cur[i];
        g_pcm.lock_why[i] = g_pcm.env_set[i] ? 1
                          : o->profile == 1 && (!strcmp(r->key, "vsync") || !strcmp(r->key, "resolution_scale")) ? 2 : 0;
    }
    if (!g_pcm.shown[g_pcm.sel]) g_pcm.sel = 0;
    g_pcm.inited = 1;
}

const char *pcm_pad_name(int b) {                       /* the button on a pad of the family in use: by position, its Pro name's place */
    static const char *const sw[16] = {
        "A", "B", "X", "Y", "Left stick press", "Right stick press", "L", "R",
        "ZL", "ZR", "Plus", "Minus", "D-pad left", "D-pad up", "D-pad right", "D-pad down"
    };
    static const char *const face[2][2][4] = {
        {{"Circle", "Cross", "Triangle", "Square"}, {"Cross", "Circle", "Square", "Triangle"}},
        {{"B", "A", "Y", "X"}, {"A", "B", "X", "Y"}}
    };
    static const char *const ps[6] = {"L1", "R1", "L2", "R2", "Options", "Create"};
    static const char *const xb[6] = {"LB", "RB", "LT", "RT", "Menu", "View"};
    if (g_pcm.fam != 2 && g_pcm.fam != 3) return sw[b];
    if (b < 4) return face[g_pcm.fam == 3][g_pcm.letter][b];
    if (b >= 6 && b <= 11) return (g_pcm.fam == 3 ? xb : ps)[b - 6];
    return sw[b];
}

const char *pcm_row_label(int i) {                      /* the words of the game's own picture of the pad for Viola, who has no weapons or demons */
    const Row *r = pcm_row(i);
    int s = r->slot;
    if (r->apply != A_BIND || !g_pcm.ch) return r->label;
    return s == RB_R ? "Block" : s == RB_ZL ? "Summon Cheshire" : s == RB_L || (s >= 12 && s <= 14) ? "Not used" : r->label;
}

const char *pcm_val_name(int i) {
    const Row *r = pcm_row(i);
    if (i == g_pcm.cap) return "Press a button\xE2\x80\xA6";
    if (r->apply == A_BIND) return pcm_pad_name(g_pcm.cur[i]);
    if (r->apply == A_FPS && g_pcm.cur[i] < 0) {
        static char custom[48];
        snprintf(custom, sizeof custom, "%s fps (custom)", g_pcm.raw[i]);
        return custom;
    }
    return g_pcm.cur[i] >= 0 ? r->name[g_pcm.cur[i]] : g_pcm.raw[i];
}

int pcm_row_restart(int i) {                            /* a value that is not the running one yet */
    const Row *r = pcm_row(i);
    if (g_pcm.cur[i] == g_pcm.start[i]) return 0;
    if (r->apply == A_FPS) return g_pcm.cur[i] >= 2 && g_pcm.start[i] >= 0 && g_pcm.start[i] < 2;
    return r->apply == A_RESTART ||
           (r->apply == A_SCALE && g_pcm.open) ||
           ((r->apply == A_WINDOW || r->apply == A_SIZE) && g_pcm.nowin);
}

void pcm_set_value(int i, int k) {                    /* value k of row i: written, and applied where it can be */
    const Row *r = pcm_row(i);
    if (g_pcm.lock_why[i] || k < 0 || k >= pcm_row_count(i) || k == g_pcm.cur[i]) return;
    int ok;
    if (r->apply == A_SIZE) {
        char w[16], h[16];
        sscanf(r->val[k], "%15[0-9]x%15[0-9]", w, h);
        ok = gfx_option_set("width", w) && gfx_option_set("height", h);
    } else if (r->apply == A_FPS) {
        ok = gfx_option_set("cutscene_fps", k ? "60" : "30") && gfx_option_set("frame_rate", k >= 2 ? r->val[k] : "60");
    } else if (r->apply == A_PROMPTS) {
        ok = nnpad_prompts_set(r->val[k]);
        g_pcm.fam = nnpad_button_prompts();
        g_pcm.letter = nnpad_prompts_by_letter();      /* the hints and the bind names follow */
    } else if (r->apply == A_MENU_SWAP) {
        ok = nnpad_menu_swap_set(r->val[k]);
    } else if (r->apply == A_LAYOUT) {
        ok = nnpad_layout_set(r->val[k]);
        g_pcm.letter = nnpad_prompts_by_letter();
    } else if (r->apply == A_CHAR) {
        g_pcm.ch = k;
        pcm_binds_show();
        return;
    } else if (r->apply == A_BIND) {
        if (bind_assign(r->slot, k)) printf("pcmenu: %s = %s (%s)\n", r->key, pcm_pad_name(k), g_pcm.ch ? "Viola" : "Bayonetta");
        pcm_binds_show();
        return;
    } else if (r->apply == A_PRESET) {
        g_pcm.binds_on[g_pcm.ch] = k != 0;
        rb_preset(g_pcm.ch, k ? k - 1 : options_control_type(g_pcm.ch), g_pcm.binds[g_pcm.ch]);
        nnpad_bind_set(g_pcm.ch, k ? g_pcm.binds[g_pcm.ch] : NULL);
        printf("pcmenu: %s = %s (%s)\n", r->key, r->val[k], g_pcm.ch ? "Viola" : "Bayonetta");
        pcm_binds_show();
        return;
    } else if (r->apply == A_PAGE) {
        return;
    } else {
        ok = gfx_option_set(r->key, r->val[k]);
    }
    if (!ok) return;
    g_pcm.cur[i] = k;
    switch (r->apply) {
    case A_CUT: game_cutscene_fps = atoi(r->val[k]) == 60 ? 60 : 30; break;
    case A_FPS: game_cutscene_fps = k ? 60 : 30; display_vsync_apply(); break;
    case A_MODEL: game_model_lod = k + 1; break;
    case A_HUD: game_hud_centre = !strcmp(r->val[k], "16:9"); break;
    case A_VSYNC: display_vsync_apply(); pcm_add_work(2); break;
    case A_LIVE: if (!strcmp(r->key, "frame_generation")) display_vsync_apply(); break;
    case A_WINDOW:
    case A_SIZE: if (!display_window_apply()) g_pcm.nowin = 1; break;
    case A_SCALE: if (!g_pcm.open) pcm_add_work(4); break;         /* (the panel: when it closes) */
    default: break;
    }
    printf("pcmenu: %s = %s (%s)\n", r->key, r->val[k],
           !pcm_row_restart(i) ? "applied" : r->apply == A_SCALE ? "applies when the panel closes" : "applies at the next start");
}

/* a value's first two numbers (1.4; 1366x768; 16:10); 0 when it starts with none (auto, game) */
static int numbers2(const char *s, double *a, double *b) {
    char *e;
    *a = strtod(s, &e);
    *b = e != s && *e ? strtod(e + 1, NULL) : 0;
    return e != s;
}

static int before2(double a0, double a1, double b0, double b1) {
    return a0 < b0 || (a0 == b0 && a1 < b1);
}

/* from a value not in the list (another version's, or the file edited by hand): the nearest one that way by its numbers */
static int nearest(int i, int dir, int wrap) {
    double v0, v1, o0, o1, b0 = 0, b1 = 0;
    int n = pcm_row_count(i), best = -1, num = numbers2(g_pcm.raw[i], &v0, &v1), any = 0;
    const Row *r = pcm_row(i);
    for (int k = 0; k < n && num && r->apply != A_BIND; k++) {
        if (!numbers2(r->val[k], &o0, &o1)) continue;
        any = 1;
        if ((dir > 0 ? before2(v0, v1, o0, o1) : before2(o0, o1, v0, v1)) &&
            (best < 0 || (dir > 0 ? before2(o0, o1, b0, b1) : before2(b0, b1, o0, o1)))) {
            best = k; b0 = o0; b1 = o1;
        }
    }
    return best >= 0 ? best : wrap || !any ? (dir > 0 ? 0 : n - 1) : -1;
}

void pcm_change(int i, int dir, int wrap) {             /* wrap 0 (left / right): stops at the ends; 1 (A, a click): round */
    int n = pcm_row_count(i);
    if (pcm_row(i)->apply == A_BIND) wrap = 1;
    pcm_set_value(i, g_pcm.cur[i] < 0 ? nearest(i, dir, wrap) : wrap ? (g_pcm.cur[i] + dir + n) % n : g_pcm.cur[i] + dir);
}

int pcm_activate(int i, int dir) {                      /* A or a click on a row; 1 = it took the press and the row's value is not what changes */
    const Row *r = pcm_row(i);
    if (r->apply == A_PAGE) { pcm_page_go(1); return 1; }
    if (r->apply == A_BIND) { g_pcm.cap = i; g_pcm.cap_t = GetTickCount64(); g_pcm.cap_armed = 0; return 1; }
    pcm_change(i, dir, 1);
    return 0;
}

static int row_of(const char *key) {
    for (int i = 0; i < PCM_NROW; i++) if (!strcmp(pcm_row(i)->key, key)) return i;
    return -1;
}

const char *pcmenu_key_get(const char *key, int *pending) {
    int i = row_of(key);
    if (i < 0) return "";
    AcquireSRWLockExclusive(&g_pcm.lock);
    if (!g_pcm.inited) pcm_menu_init();
    const Row *r = pcm_row(i);
    const char *v = g_pcm.cur[i] >= 0 ? r->val[g_pcm.cur[i]] : g_pcm.raw[i];
    if (pending) *pending = pcm_row_restart(i);
    ReleaseSRWLockExclusive(&g_pcm.lock);
    return v;
}

void pcmenu_key_set(const char *key, const char *val) {
    int i = row_of(key);
    if (i < 0) return;
    AcquireSRWLockExclusive(&g_pcm.lock);
    if (!g_pcm.inited) pcm_menu_init();
    int was = g_pcm.cur[i];
    pcm_set_value(i, find_val(i, val));
    if (g_pcm.cur[i] != was) g_pcm.ver++;
    else if (g_pcm.lock_why[i]) printf("pcmenu: %s is set by %s: not changed\n", key, g_pcm.lock_why[i] == 1 ? pcm_row(i)->env : "profile = low");
    ReleaseSRWLockExclusive(&g_pcm.lock);
    if (g_pcm.work && !g_pcm.open) nvn_front_post_pcmenu();        /* (outside the lock: the job takes it, and this may wait for room in the queue) */
}
