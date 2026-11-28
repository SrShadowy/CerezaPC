/* Button prompts, confirm swap, face layout, and character rebinding accessors for nnpad. */
#include <stdlib.h>
#include <string.h>
#include "nnpad_internal.h"

static volatile int g_prompts_kb;

const char *nnpad_prompts_setting(void) {
    nnpad_lock();
    if (!g_nnpad_cfg.path[0]) nnpad_cfg_load(1);
    const char *s = g_nnpad_prompts_name[g_nnpad_cfg.prompts];
    nnpad_unlock();
    return s;
}

int nnpad_prompts_set(const char *val) {
    nnpad_lock();
    int ok = nnpad_cfg_key_set("button_prompts", val);
    if (ok) g_nnpad_cfg.prompts = nnpad_prompts_value(val);
    nnpad_unlock();
    return ok;
}

const char *nnpad_menu_swap_setting(void) {
    nnpad_lock();
    if (!g_nnpad_cfg.path[0]) nnpad_cfg_load(1);
    const char *s = g_nnpad_cfg.menu_swap ? "on" : "off";
    nnpad_unlock();
    return s;
}

int nnpad_menu_swap_set(const char *val) {
    nnpad_lock();
    int ok = nnpad_cfg_key_set("swap_confirm", val);
    if (ok) g_nnpad_cfg.menu_swap = !_stricmp(val, "on");
    nnpad_unlock();
    return ok;
}

const char *nnpad_layout_setting(void) {
    nnpad_lock();
    if (!g_nnpad_cfg.path[0]) nnpad_cfg_load(1);
    int l = g_nnpad_cfg.def.layout;
    nnpad_unlock();
    return l == 1 ? "labels" : l == 2 ? "auto" : "positional";
}

int nnpad_layout_set(const char *val) {
    nnpad_lock();
    int ok = nnpad_cfg_key_set("layout", val);
    if (ok) g_nnpad_cfg.def.layout = !_stricmp(val, "labels") ? 1 : !_stricmp(val, "auto") ? 2 : 0;
    nnpad_unlock();
    return ok;
}

int nnpad_bind_get(int ch, unsigned char *out) {
    nnpad_lock();
    if (!g_nnpad_cfg.path[0]) nnpad_cfg_load(1);
    int on = g_nnpad_cfg.bind_on[ch];
    if (on) memcpy(out, g_nnpad_cfg.bind[ch], 16);
    nnpad_unlock();
    return on;
}

int nnpad_bind_set(int ch, const unsigned char *b) {
    char v[16 * 8] = "game";
    if (b) {
        v[0] = 0;
        for (int i = 0; i < 16; i++) {
            if (i) strcat(v, " ");
            strcat(v, g_nnpad_pro[b[i]]);
        }
    }
    nnpad_lock();
    int ok = nnpad_cfg_key_set(ch ? "bind_viola" : "bind_bayonetta", v);
    if (ok) {
        g_nnpad_cfg.bind_on[ch] = b != NULL;
        if (b) memcpy(g_nnpad_cfg.bind[ch], b, 16);
    }
    nnpad_unlock();
    return ok;
}

void nnpad_prompts_used(int keyboard) { g_prompts_kb = keyboard; }
int nnpad_bind_live(void) { return !g_prompts_kb; }

int nnpad_menu_swapped(void) {
    nnpad_lock();
    if (!g_nnpad_cfg.path[0]) nnpad_cfg_load(1);
    int on = g_nnpad_cfg.menu_swap;
    nnpad_unlock();
    return on && nnpad_button_prompts() != 4;
}

int nnpad_button_prompts(void) {
    nnpad_lock();
    if (!g_nnpad_cfg.path[0]) nnpad_cfg_load(1);
    int p = g_nnpad_cfg.prompts, kb_only = g_nnpad_cfg.input == 1;
    nnpad_unlock();
    if (p) return p;
    if (kb_only || g_prompts_kb) return 4;
    const char *seq = getenv("WT_SEQ"), *backend = getenv("WT_PAD_BACKEND");
    if ((seq && seq[0]) || (backend && !_stricmp(backend, "xinput")) || !nnpad_init()) return 1;
    nnpad_lock();
    const Dev *best = nnpad_best_gamepad_locked();
    int t = best ? best->gtype : SDL_GAMEPAD_TYPE_UNKNOWN;
    nnpad_unlock();
    switch (t) {
    case SDL_GAMEPAD_TYPE_PS3: case SDL_GAMEPAD_TYPE_PS4: case SDL_GAMEPAD_TYPE_PS5: return 2;
    case SDL_GAMEPAD_TYPE_XBOX360: case SDL_GAMEPAD_TYPE_XBOXONE: return 3;
    default: return best || nnpad_keyboard_player() < 0 ? 1 : 4;
    }
}

int nnpad_prompts_by_letter(void) {
    nnpad_lock();
    if (!g_nnpad_cfg.path[0]) nnpad_cfg_load(1);
    int def = g_nnpad_cfg.def.layout == 1;
    nnpad_unlock();
    const char *seq = getenv("WT_SEQ"), *backend = getenv("WT_PAD_BACKEND");
    if ((seq && seq[0]) || (backend && !_stricmp(backend, "xinput")) || !nnpad_init()) return def;
    nnpad_lock();
    const Dev *best = nnpad_best_gamepad_locked();
    int r = def;
    if (best) {
        const DevCfg *dc = nnpad_dev_cfg(best);
        Src s[4];
        int n = (dc && dc->nmap[0] >= 0) ? (memcpy(s, dc->map[0], sizeof s), dc->nmap[0]) : nnpad_def_map(best, nnpad_eff_layout(best), 0, s);
        int south = 0, east = 0;
        for (int k = 0; k < n; k++)
            if (s[k].kind == SK_BTN && !s[k].raw) {
                south |= s[k].idx == SDL_GAMEPAD_BUTTON_SOUTH;
                east |= s[k].idx == SDL_GAMEPAD_BUTTON_EAST;
            }
        r = south && !east;
    }
    nnpad_unlock();
    return r;
}
