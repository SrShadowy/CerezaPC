/* Configuration parser, writer, and settings API for controllers.ini. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nnpad_internal.h"
#include "rebind.h"

const char *const g_nnpad_pro[16] = {
    "A", "B", "X", "Y", "STICK_L", "STICK_R", "L", "R",
    "ZL", "ZR", "PLUS", "MINUS", "LEFT", "UP", "RIGHT", "DOWN"
};
const char *const g_nnpad_stk[4] = {"LX", "LY", "RX", "RY"};
const char *const g_nnpad_kbn[KB_N] = {
    "A", "B", "X", "Y", "STICK_L", "STICK_R", "L", "R",
    "ZL", "ZR", "PLUS", "MINUS", "LEFT", "UP", "RIGHT", "DOWN",
    "LSTICK_LEFT", "LSTICK_UP", "LSTICK_RIGHT", "LSTICK_DOWN",
    "RSTICK_LEFT", "RSTICK_UP", "RSTICK_RIGHT", "RSTICK_DOWN", "WALK"
};
const char *const g_nnpad_prompts_name[5] = {"auto", "switch", "playstation", "xbox", "keyboard"};

#define KB2(a, b) ((a) | ((b) << 8))
static const int g_kb_default[KB_N] = {
    KB2(VK_RBUTTON, VK_RETURN), KB2(VK_SPACE, VK_BACK), VK_LBUTTON, 'E',
    'C', KB2(VK_MBUTTON, 'V'), 'R', 'F',
    KB2('Q', VK_XBUTTON1), VK_LSHIFT, VK_ESCAPE, VK_TAB,
    KB2(VK_LEFT, '1'), KB2(VK_UP, '2'), KB2(VK_RIGHT, '3'), KB2(VK_DOWN, 'T'),
    'A', 'W', 'D', 'S', 'J', 'I', 'L', 'K', VK_LCONTROL
};

int nnpad_prompts_value(const char *val) {
    for (int i = 1; i < 5; i++) if (!_stricmp(val, g_nnpad_prompts_name[i])) return i;
    return 0;
}

void nnpad_cfg_init_dev(DevCfg *d) {
    memset(d, 0, sizeof *d);
    d->layout = -1;
    d->dz = d->outer = d->trig = d->rstr = -1.0f;
    d->rumble = -1;
    for (int i = 0; i < 16; i++) d->nmap[i] = -1;
}

static void cfg_defaults(Cfg *c) {
    memset(c, 0, sizeof *c);
    nnpad_cfg_init_dev(&c->def);
    c->def.layout = 2; c->def.dz = 0.10f; c->def.outer = 0.98f;
    c->def.trig = 0.33f; c->def.rstr = 1.0f; c->def.rumble = 1;
    c->kb_player = -2;
    memcpy(c->kb_vk, g_kb_default, sizeof c->kb_vk);
    c->mouse_cam = 1;
    c->mouse_sens = 1.0f;
}

static int parse_vk1(const char *t) {
    char b[24];
    snprintf(b, sizeof b, "%s", t);
    while (b[0] == ' ' || b[0] == '\t') memmove(b, b + 1, strlen(b));
    for (char *p = b + strlen(b); p > b && (p[-1] == ' ' || p[-1] == '\t' || p[-1] == '\r' || p[-1] == '\n'); ) *--p = 0;
    if (!b[0] || !_stricmp(b, "none")) return 0;
    if (b[1] == 0) { char ch = b[0]; if (ch >= 'a' && ch <= 'z') ch -= 32; return ch; }
    if (!_stricmp(b, "LEFT")) return VK_LEFT;
    if (!_stricmp(b, "UP")) return VK_UP;
    if (!_stricmp(b, "RIGHT")) return VK_RIGHT;
    if (!_stricmp(b, "DOWN")) return VK_DOWN;
    if (!_stricmp(b, "ENTER") || !_stricmp(b, "RETURN")) return VK_RETURN;
    if (!_stricmp(b, "BACKSPACE")) return VK_BACK;
    if (!_stricmp(b, "SPACE")) return VK_SPACE;
    if (!_stricmp(b, "TAB")) return VK_TAB;
    if (!_stricmp(b, "ESC") || !_stricmp(b, "ESCAPE")) return VK_ESCAPE;
    if (!_stricmp(b, "SHIFT")) return VK_SHIFT;
    if (!_stricmp(b, "CTRL")) return VK_CONTROL;
    if (!_stricmp(b, "ALT")) return VK_MENU;
    if (!_strnicmp(b, "MOUSE", 5) && b[5] >= '1' && b[5] <= '5' && !b[6]) {
        static const int mb[5] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
        return mb[b[5] - '1'];
    }
    if (!_stricmp(b, "LSHIFT")) return VK_LSHIFT;
    if (!_stricmp(b, "RSHIFT")) return VK_RSHIFT;
    if (!_stricmp(b, "LCTRL")) return VK_LCONTROL;
    if (!_stricmp(b, "RCTRL")) return VK_RCONTROL;
    if (!_stricmp(b, "LALT")) return VK_LMENU;
    if (!_stricmp(b, "RALT")) return VK_RMENU;
    if ((b[0] == 'F' || b[0] == 'f') && atoi(b + 1) >= 1 && atoi(b + 1) <= 12) return VK_F1 + atoi(b + 1) - 1;
    if (!_strnicmp(b, "NUM", 3) && b[3] >= '0' && b[3] <= '9') return VK_NUMPAD0 + b[3] - '0';
    if (b[0] == '0' && (b[1] == 'x' || b[1] == 'X')) return (int)strtol(b, NULL, 16);
    return 0;
}

static int parse_vk(const char *t) {
    char b[48];
    snprintf(b, sizeof b, "%s", t);
    char *c = strchr(b, ',');
    if (!c) return parse_vk1(b);
    *c = 0;
    return parse_vk1(b) | (parse_vk1(c + 1) << 8);
}

static int parse_bool(const char *v) {
    return !(_stricmp(v, "off") && _stricmp(v, "0") && _stricmp(v, "no") && _stricmp(v, "false")) ? 0 : 1;
}

static DevCfg *cfg_find(Cfg *c, const char *guid, int create) {
    for (int i = 0; i < c->ndev; i++) if (!_stricmp(c->dev[i].guid, guid)) return &c->dev[i];
    if (!create || c->ndev >= MAXCFG) return NULL;
    nnpad_cfg_init_dev(&c->dev[c->ndev]);
    snprintf(c->dev[c->ndev].guid, sizeof c->dev[0].guid, "%s", guid);
    return &c->dev[c->ndev++];
}

static void cfg_set(DevCfg *d, int in_dev, const char *key, char *val) {
    if (!_stricmp(key, "layout")) d->layout = !_stricmp(val, "labels") || !_stricmp(val, "label") ? 1 : !_stricmp(val, "auto") ? 2 : 0;
    else if (!_stricmp(key, "deadzone")) d->dz = (float)atof(val);
    else if (!_stricmp(key, "outer_zone")) d->outer = (float)atof(val);
    else if (!_stricmp(key, "trigger_threshold")) d->trig = (float)atof(val);
    else if (!_stricmp(key, "rumble")) d->rumble = parse_bool(val);
    else if (!_stricmp(key, "rumble_strength")) d->rstr = (float)atof(val);
    else if (in_dev && !_stricmp(key, "name")) snprintf(d->name, sizeof d->name, "%s", val);
    else if (in_dev && !_strnicmp(key, "invert.", 7)) {
        for (int i = 0; i < 4; i++) if (!_stricmp(key + 7, g_nnpad_stk[i])) d->inv[i] = parse_bool(val);
    } else if (in_dev && !_strnicmp(key, "axis.", 5)) {
        for (int i = 0; i < 4; i++)
            if (!_stricmp(key + 5, g_nnpad_stk[i]) && nnpad_src_parse(val, &d->axis[i])) d->has_axis[i] = d->axis[i].kind != SK_NONE;
    } else if (in_dev && !_strnicmp(key, "map.", 4)) {
        for (int b = 0; b < 16; b++) {
            if (_stricmp(key + 4, g_nnpad_pro[b])) continue;
            d->nmap[b] = 0;
            for (char *tok = val; tok && d->nmap[b] < 4; ) {
                char *comma = strchr(tok, ',');
                Src s;
                if (comma) *comma = 0;
                if (nnpad_src_parse(tok, &s) && s.kind) d->map[b][d->nmap[b]++] = s;
                tok = comma ? comma + 1 : NULL;
            }
        }
    }
}

static int bind_parse(const char *val, unsigned char *o) {
    unsigned char r[16];
    int n = 0;
    while (*val && n <= 16) {
        const char *e = val;
        while (*e && *e != ' ' && *e != '\t' && *e != ',') e++;
        if (e > val) {
            int b = 0;
            while (b < 16 && (strlen(g_nnpad_pro[b]) != (size_t)(e - val) || _strnicmp(val, g_nnpad_pro[b], (size_t)(e - val)))) b++;
            if (b == 16 || n == 16) return 0;
            r[n++] = (unsigned char)b;
        }
        val = *e ? e + 1 : e;
    }
    if (n != 16 || !rb_valid(r)) return 0;
    memcpy(o, r, 16);
    return 1;
}

static void cfg_parse(Cfg *c, char *text) {
    DevCfg *cur = NULL;
    int sect = 0;
    for (char *line = strtok(text, "\n"); line; line = strtok(NULL, "\n")) {
        while (*line == ' ' || *line == '\t') line++;
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\r' || line[n - 1] == ' ' || line[n - 1] == '\t')) line[--n] = 0;
        if (!n || *line == ';' || *line == '#') continue;
        if (*line == '[') {
            char *e = strchr(line, ']');
            if (e) *e = 0;
            if (!_stricmp(line + 1, "general")) sect = 1;
            else if (!_stricmp(line + 1, "players")) sect = 2;
            else if (!_stricmp(line + 1, "keyboard")) sect = 3;
            else if (!_strnicmp(line + 1, "device ", 7)) {
                char *g = line + 8;
                while (*g == ' ') g++;
                cur = cfg_find(c, g, 1);
                sect = cur ? 4 : 0;
            } else sect = 0;
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *key = line, *val = eq + 1;
        for (char *p = key + strlen(key); p > key && (p[-1] == ' ' || p[-1] == '\t'); ) *--p = 0;
        while (*val == ' ' || *val == '\t') val++;
        if (_stricmp(key, "name"))
            for (char *p = val; *p; p++)
                if ((*p == ';' || *p == '#') && p > val && (p[-1] == ' ' || p[-1] == '\t')) { *p = 0; break; }
        for (char *p = val + strlen(val); p > val && (p[-1] == ' ' || p[-1] == '\t'); ) *--p = 0;
        if (sect == 1 && !_stricmp(key, "input"))
            c->input = !_stricmp(val, "keyboard") ? 1 : !_stricmp(val, "controller") ? 2 : 0;
        else if (sect == 1 && !_stricmp(key, "button_prompts")) c->prompts = nnpad_prompts_value(val);
        else if (sect == 1 && !_stricmp(key, "swap_confirm")) c->menu_swap = !_stricmp(val, "on");
        else if (sect == 1 && (!_stricmp(key, "bind_bayonetta") || !_stricmp(key, "bind_viola"))) {
            int ch = !_stricmp(key, "bind_viola");
            c->bind_on[ch] = bind_parse(val, c->bind[ch]);
            if (!c->bind_on[ch] && _stricmp(val, "game")) printf("nn::pad: %s is not 16 Pro buttons, each once: the game's control type\n", key);
        } else if (sect == 1 && !_stricmp(key, "ignore")) {
            if (c->nignore < 16) snprintf(c->ignore[c->nignore++], sizeof c->ignore[0], "%s", val);
        } else if (sect == 1) cfg_set(&c->def, 0, key, val);
        else if (sect == 4 && cur) cfg_set(cur, 1, key, val);
        else if (sect == 2 && !_strnicmp(key, "player", 6) && key[6] >= '1' && key[6] <= '8' && !key[7]) {
            int p = key[6] - '1';
            c->pguid[p][0] = 0; c->pnone[p] = 0;
            if (!_stricmp(val, "none")) c->pnone[p] = 1;
            else if (_stricmp(val, "auto")) snprintf(c->pguid[p], sizeof c->pguid[0], "%s", val);
        } else if (sect == 3) {
            if (!_stricmp(key, "player"))
                c->kb_player = !_stricmp(val, "auto") ? -2 : !_stricmp(val, "none") ? -1 : atoi(val) >= 1 && atoi(val) <= 8 ? atoi(val) - 1 : -2;
            else if (!_stricmp(key, "mouse_camera")) c->mouse_cam = parse_bool(val);
            else if (!_stricmp(key, "mouse_sensitivity")) { float v = (float)atof(val); if (v > 0.01f && v <= 20.0f) c->mouse_sens = v; }
            else if (!_stricmp(key, "mouse_invert_y")) c->mouse_inv = parse_bool(val);
            else for (int i = 0; i < KB_N; i++) if (!_stricmp(key, g_nnpad_kbn[i])) c->kb_vk[i] = parse_vk(val);
        }
    }
}

char *nnpad_read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 2);
    size_t got = b ? fread(b, 1, (size_t)n, f) : 0;
    fclose(f);
    if (!b) return NULL;
    b[got] = 0;
    if (len) *len = got;
    return b;
}

ULONGLONG nnpad_file_mtime(const char *path) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &a)) return 0;
    return ((ULONGLONG)a.ftLastWriteTime.dwHighDateTime << 32) | a.ftLastWriteTime.dwLowDateTime;
}

static void cfg_path(char *out) {
    const char *e = getenv("WT_CONFIG");
    if (e && e[0]) { snprintf(out, MAX_PATH, "%s", e); return; }
    char exe[MAX_PATH], tmp[MAX_PATH];
    GetModuleFileNameA(NULL, exe, MAX_PATH);
    char *s = strrchr(exe, '\\'), *s2 = strrchr(exe, '/');
    if (s2 > s) s = s2;
    if (s) *s = 0;
    snprintf(tmp, sizeof tmp, "%s\\..\\config\\controllers.ini", exe);
    if (!_fullpath(out, tmp, MAX_PATH)) snprintf(out, MAX_PATH, "%s", tmp);
}

void nnpad_make_dirs(const char *file) {
    char b[MAX_PATH];
    snprintf(b, sizeof b, "%s", file);
    for (char *p = b + 1; *p; p++)
        if (*p == '\\' || *p == '/') {
            char sep = *p;
            *p = 0;
            CreateDirectoryA(b, NULL);
            *p = sep;
        }
}

void nnpad_cfg_load(int first) {
    static Cfg n;
    char *text;
    if (first || !g_nnpad_cfg.path[0]) cfg_path(g_nnpad_cfg.path);
    if (first && !nnpad_file_mtime(g_nnpad_cfg.path)) {
        nnpad_make_dirs(g_nnpad_cfg.path);
        FILE *f = fopen(g_nnpad_cfg.path, "wb");
        if (f) {
            const char *ini = nnpad_default_ini_text();
            fwrite(ini, 1, strlen(ini), f);
            fclose(f);
            nnpad_say("nn::pad: wrote the default %s\n", g_nnpad_cfg.path);
        }
    }
    cfg_defaults(&n);
    text = nnpad_read_file(g_nnpad_cfg.path, NULL);
    ULONGLONG mt = nnpad_file_mtime(g_nnpad_cfg.path);
    if (text) { cfg_parse(&n, text); free(text); }
    strcpy(n.path, g_nnpad_cfg.path);
    n.mtime = mt;
    for (int i = 0; i < KB_N; i++)
        for (int j = i + 1; j < KB_N; j++)
            for (int k = 0; k < 4; k++) {
                int x = (n.kb_vk[i] >> ((k & 1) * 8)) & 0xff;
                if (x && x == ((n.kb_vk[j] >> ((k >> 1) * 8)) & 0xff))
                    nnpad_say("nn::pad: [keyboard] key 0x%02x is bound to both %s and %s\n", x, g_nnpad_kbn[i], g_nnpad_kbn[j]);
            }
    const char *l = getenv("WT_PAD_LAYOUT");
    if (l && l[0]) n.def.layout = !_stricmp(l, "label") || !_stricmp(l, "labels") ? 1 : 0;
    g_nnpad_cfg = n;
}

int nnpad_cfg_key_set(const char *key, const char *val) {
    if (!g_nnpad_cfg.path[0]) nnpad_cfg_load(1);
    size_t len = 0, done = 0, kn = strlen(key);
    char *b = nnpad_read_file(g_nnpad_cfg.path, &len), tmp[MAX_PATH + 8];
    snprintf(tmp, sizeof tmp, "%s.tmp", g_nnpad_cfg.path);
    FILE *f = fopen(tmp, "wb");
    int ok = f != NULL;
    for (size_t s = 0; f && b && s < len; ) {
        size_t e = s, k = s;
        while (e < len && b[e] != '\n') e++;
        if (e < len) e++;
        while (k < e && (b[k] == ' ' || b[k] == '\t')) k++;
        if (!done && e - k > kn && !_strnicmp(b + k, key, kn) && (b[k + kn] == ' ' || b[k + kn] == '\t' || b[k + kn] == '=')) {
            fprintf(f, "%s = %s%s", key, val, b[e - 1] != '\n' ? "" : e - s > 1 && b[e - 2] == '\r' ? "\r\n" : "\n");
            done = 1;
        } else fwrite(b + s, 1, e - s, f);
        s = e;
    }
    free(b);
    if (f) { if (!done) fprintf(f, "\r\n[general]\r\n%s = %s\r\n", key, val); ok = !fclose(f); }
    if (ok) ok = MoveFileExA(tmp, g_nnpad_cfg.path, MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileA(tmp);
    return ok;
}

static void ini_replace_section(const char *path, const char *header, const char *body) {
    size_t len = 0, o = 0;
    char *old = nnpad_read_file(path, &len), *out = malloc(len + strlen(body) + strlen(header) + 64);
    int skipping = 0;
    if (!out) { free(old); return; }
    if (old) for (char *p = old; *p; ) {
        char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p) + 1 : strlen(p);
        if (*p == '[') skipping = !_strnicmp(p, header, strlen(header));
        if (!skipping) { memcpy(out + o, p, l); o += l; }
        p += l;
    }
    if (o && out[o - 1] != '\n') { out[o++] = '\r'; out[o++] = '\n'; }
    o += (size_t)sprintf(out + o, "%s\r\n%s", header, body);
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(out, 1, o, f); fclose(f); }
    free(old); free(out);
}

void nnpad_write_device(const Dev *d, const DevCfg *c) {
    char head[80], body[4096], tmp[64];
    size_t o = 0;
    snprintf(head, sizeof head, "[device %s]", d->guid);
    o += (size_t)snprintf(body + o, sizeof body - o, "name = %s\r\n", d->name);
    for (int b = 0; b < 16; b++) if (c->nmap[b] >= 0) {
        o += (size_t)snprintf(body + o, sizeof body - o, "map.%s = ", g_nnpad_pro[b]);
        if (!c->nmap[b]) o += (size_t)snprintf(body + o, sizeof body - o, "none");
        for (int k = 0; k < c->nmap[b]; k++) {
            nnpad_src_name(c->map[b][k], tmp, sizeof tmp);
            o += (size_t)snprintf(body + o, sizeof body - o, "%s%s", k ? ", " : "", tmp);
        }
        o += (size_t)snprintf(body + o, sizeof body - o, "\r\n");
    }
    for (int i = 0; i < 4; i++) {
        if (c->has_axis[i]) {
            nnpad_src_name(c->axis[i], tmp, sizeof tmp);
            o += (size_t)snprintf(body + o, sizeof body - o, "axis.%s = %s\r\n", g_nnpad_stk[i], tmp);
        }
        if (c->inv[i]) o += (size_t)snprintf(body + o, sizeof body - o, "invert.%s = on\r\n", g_nnpad_stk[i]);
    }
    ini_replace_section(g_nnpad_cfg.path, head, body);
}

int nnpad_mouse_cfg(float *sens, int *invert) {
    if (!g_nnpad_inited) { nnpad_lock(); if (!g_nnpad_cfg.path[0]) nnpad_cfg_load(1); nnpad_unlock(); }
    if (sens) *sens = g_nnpad_cfg.mouse_sens > 0 ? g_nnpad_cfg.mouse_sens : 1.0f;
    if (invert) *invert = g_nnpad_cfg.mouse_inv;
    return g_nnpad_cfg.mouse_cam;
}
int nnpad_kb_vk(int idx) {
    if (!g_nnpad_inited) { nnpad_lock(); if (!g_nnpad_cfg.path[0]) nnpad_cfg_load(1); nnpad_unlock(); }
    return idx >= 0 && idx < KB_N ? g_nnpad_cfg.kb_vk[idx] : 0;
}
int nnpad_key_vk(const char *name) { return parse_vk1(name); }
