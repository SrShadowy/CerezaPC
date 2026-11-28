/* nnpad_sdl.c: SDL3 gamepad/joystick lifecycle, state reading, rumble, and prompts resolution.
 * Config parsing lives in nnpad_cfg.c; CLI tools in nnpad_tool.c; selftests in tests/test_pad.c. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "nnpad_internal.h"

Cfg g_nnpad_cfg;
Dev g_nnpad_dev[MAXDEV];
int g_nnpad_sdl_ok, g_nnpad_inited, g_nnpad_only_virtual, g_nnpad_quiet;

static CRITICAL_SECTION g_cs;
static volatile LONG g_cs_ready;
static struct { char guid[40]; int slot; } g_mem[32];
static int g_mem_n;
static int g_kb_slot = -3;
static int g_kb_shared;
static LARGE_INTEGER g_qpf, g_last_poll;
static ULONGLONG g_last_cfg_check;

void nnpad_lock(void) {
    if (!g_cs_ready) {
        if (InterlockedCompareExchange(&g_cs_ready, 2, 0) == 0) {
            InitializeCriticalSection(&g_cs);
            g_cs_ready = 1;
        }
        while (g_cs_ready != 1) Sleep(0);
    }
    EnterCriticalSection(&g_cs);
}
void nnpad_unlock(void) { LeaveCriticalSection(&g_cs); }

const DevCfg *nnpad_dev_cfg(const Dev *d) {
    for (int i = 0; i < g_nnpad_cfg.ndev; i++)
        if (!_stricmp(g_nnpad_cfg.dev[i].guid, d->guid)) return &g_nnpad_cfg.dev[i];
    return NULL;
}
float nnpad_eff_f(const Dev *d, size_t off) {
    const DevCfg *c = nnpad_dev_cfg(d);
    float v = c ? *(const float *)((const char *)c + off) : -1.0f;
    return v >= 0 ? v : *(const float *)((const char *)&g_nnpad_cfg.def + off);
}
#define EFF(d, field) nnpad_eff_f(d, offsetof(DevCfg, field))

int nnpad_eff_layout(const Dev *d) {
    const DevCfg *c = nnpad_dev_cfg(d);
    int l = c && c->layout >= 0 ? c->layout : g_nnpad_cfg.def.layout;
    if (l == 2) l = d->gtype == SDL_GAMEPAD_TYPE_GAMECUBE;
    return l;
}
static int eff_rumble(const Dev *d) {
    const DevCfg *c = nnpad_dev_cfg(d);
    return c && c->rumble >= 0 ? c->rumble : g_nnpad_cfg.def.rumble;
}

static int slot_usable(int p, const char *guid) {
    if (g_nnpad_cfg.pnone[p]) return 0;
    if (g_nnpad_cfg.pguid[p][0] && _stricmp(g_nnpad_cfg.pguid[p], guid)) return 0;
    return 1;
}
static int slot_taken(int p) {
    for (int i = 0; i < MAXDEV; i++)
        if (g_nnpad_dev[i].used && !g_nnpad_dev[i].ignored && g_nnpad_dev[i].slot == p) return 1;
    return 0;
}
static int assign_slot(const Dev *d) {
    for (int p = 0; p < 8; p++)
        if (g_nnpad_cfg.pguid[p][0] && !_stricmp(g_nnpad_cfg.pguid[p], d->guid) && !slot_taken(p)) return p;
    for (int i = 0; i < g_mem_n; i++) {
        int p = g_mem[i].slot;
        if (!_stricmp(g_mem[i].guid, d->guid) && !slot_taken(p) && slot_usable(p, d->guid) && (p != g_kb_slot || g_kb_shared))
            return p;
    }
    for (int p = 0; p < 8; p++)
        if (!slot_taken(p) && slot_usable(p, d->guid) && !g_nnpad_cfg.pguid[p][0] && (p != g_kb_slot || g_kb_shared))
            return p;
    return -1;
}
static void remember(const char *guid, int slot) {
    int i;
    for (i = 0; i < g_mem_n; i++) if (!_stricmp(g_mem[i].guid, guid)) break;
    if (i == g_mem_n) {
        if (g_mem_n == 32) return;
        g_mem_n++;
        snprintf(g_mem[i].guid, sizeof g_mem[0].guid, "%s", guid);
    }
    g_mem[i].slot = slot;
}
static void apply_player_index(Dev *d) {
    static const Uint8 col[8][3] = {
        {0, 80, 255}, {255, 30, 30}, {30, 200, 30}, {255, 200, 0},
        {200, 0, 255}, {0, 220, 220}, {255, 120, 0}, {255, 255, 255}
    };
    if (!d->gp || d->slot < 0) return;
    SDL_SetGamepadPlayerIndex(d->gp, d->slot);
    SDL_SetGamepadLED(d->gp, col[d->slot][0], col[d->slot][1], col[d->slot][2]);
}
static const char *type_name(int t) {
    static const char *const n[] = {
        "unknown", "standard", "Xbox 360", "Xbox One", "PS3", "PS4", "PS5",
        "Switch Pro", "Joy-Con left", "Joy-Con right", "Joy-Con pair", "GameCube"
    };
    return t >= 0 && t < (int)(sizeof n / sizeof n[0]) ? n[t] : "other";
}

static void dev_add(SDL_JoystickID id) {
    Dev *d = NULL;
    for (int i = 0; i < MAXDEV && !d; i++) if (!g_nnpad_dev[i].used) d = &g_nnpad_dev[i];
    if (!d) return;
    memset(d, 0, sizeof *d);
    d->used = 1; d->id = id; d->slot = -1;
    d->virt = SDL_IsJoystickVirtual(id);
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), d->guid, sizeof d->guid);
    snprintf(d->name, sizeof d->name, "%s", SDL_GetJoystickNameForID(id) ? SDL_GetJoystickNameForID(id) : "?");
    if (g_nnpad_only_virtual && !d->virt) { d->ignored = 1; return; }
    if (SDL_IsGamepad(id)) { d->gp = SDL_OpenGamepad(id); if (d->gp) d->js = SDL_GetGamepadJoystick(d->gp); }
    else d->js = SDL_OpenJoystick(id);
    if (!d->js) { d->ignored = 1; return; }
    d->nbtn = SDL_GetNumJoystickButtons(d->js);
    d->naxes = SDL_GetNumJoystickAxes(d->js);
    d->nhats = SDL_GetNumJoystickHats(d->js);
    for (int i = 0; i < g_nnpad_cfg.nignore; i++) {
        if (_stricmp(g_nnpad_cfg.ignore[i], d->guid)) continue;
        d->ignored = 1;
        nnpad_say("nn::pad: ignored \"%s\" %s (ignore = in controllers.ini)\n", d->name, d->guid);
        SDL_CloseJoystick(d->js);
        if (d->gp) SDL_CloseGamepad(d->gp);
        d->js = NULL; d->gp = NULL;
        return;
    }
    if (!d->gp && (!strncmp(d->name, "0x", 2) || d->naxes < 2 || d->nbtn < 4)) {
        d->ignored = 1;
        nnpad_say("nn::pad: ignored \"%s\" %s: no mapping and only %d axes / %d buttons\n", d->name, d->guid, d->naxes, d->nbtn);
        SDL_CloseJoystick(d->js); d->js = NULL;
        return;
    }
    if (d->gp) {
        d->gtype = SDL_GetGamepadType(d->gp);
        d->has_accel = SDL_GamepadHasSensor(d->gp, SDL_SENSOR_ACCEL);
        d->has_gyro = SDL_GamepadHasSensor(d->gp, SDL_SENSOR_GYRO);
        if (d->has_accel) SDL_SetGamepadSensorEnabled(d->gp, SDL_SENSOR_ACCEL, true);
        if (d->has_gyro) SDL_SetGamepadSensorEnabled(d->gp, SDL_SENSOR_GYRO, true);
    }
    d->wireless = SDL_GetJoystickConnectionState(d->js) == SDL_JOYSTICK_CONNECTION_WIRELESS;
    d->slot = assign_slot(d);
    if (d->slot >= 0) { remember(d->guid, d->slot); apply_player_index(d); }
    nnpad_say("nn::pad: connected \"%s\" (%s, %s%s) GUID %s -> %s", d->name,
              d->gp ? "gamepad" : "joystick WITHOUT mapping (guessed layout)",
              d->gp ? type_name(d->gtype) : "raw", d->has_gyro ? ", gyro" : "",
              d->guid, d->slot >= 0 ? "player " : "no free slot\n");
    if (d->slot >= 0) nnpad_say("%d\n", d->slot + 1);
}

static void dev_remove(Dev *d) {
    if (d->used && !d->ignored) {
        if (d->gp) { SDL_RumbleGamepad(d->gp, 0, 0, 0); SDL_CloseGamepad(d->gp); }
        else if (d->js) SDL_CloseJoystick(d->js);
        nnpad_say("nn::pad: disconnected \"%s\" (player %d)\n", d->name, d->slot + 1);
    }
    memset(d, 0, sizeof *d);
}

void nnpad_reassign_all(void) {
    for (int i = 0; i < MAXDEV; i++) if (g_nnpad_dev[i].used && !g_nnpad_dev[i].ignored) g_nnpad_dev[i].slot = -1;
    for (int i = 0; i < MAXDEV; i++) {
        if (!g_nnpad_dev[i].used || g_nnpad_dev[i].ignored) continue;
        g_nnpad_dev[i].slot = assign_slot(&g_nnpad_dev[i]);
        if (g_nnpad_dev[i].slot >= 0) { remember(g_nnpad_dev[i].guid, g_nnpad_dev[i].slot); apply_player_index(&g_nnpad_dev[i]); }
        nnpad_say("nn::pad: \"%s\" -> player %d\n", g_nnpad_dev[i].name, g_nnpad_dev[i].slot + 1);
    }
}

static void poll_devices(void) {
    int n = 0;
    SDL_UpdateJoysticks();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDL_JoystickID *ids = SDL_GetJoysticks(&n);
    for (int i = 0; i < MAXDEV; i++) {
        int alive = 0;
        if (!g_nnpad_dev[i].used) continue;
        for (int k = 0; k < n && ids; k++) if (ids[k] == g_nnpad_dev[i].id) alive = 1;
        if (!alive) dev_remove(&g_nnpad_dev[i]);
    }
    for (int k = 0; k < n && ids; k++) {
        int have = 0;
        for (int i = 0; i < MAXDEV; i++) if (g_nnpad_dev[i].used && g_nnpad_dev[i].id == ids[k]) have = 1;
        if (!have) dev_add(ids[k]);
    }
    SDL_free(ids);
    for (int i = 0; i < MAXDEV; i++) {
        if (!g_nnpad_dev[i].used || g_nnpad_dev[i].ignored || g_nnpad_dev[i].slot >= 0) continue;
        g_nnpad_dev[i].slot = assign_slot(&g_nnpad_dev[i]);
        if (g_nnpad_dev[i].slot >= 0) {
            remember(g_nnpad_dev[i].guid, g_nnpad_dev[i].slot);
            apply_player_index(&g_nnpad_dev[i]);
            nnpad_say("nn::pad: \"%s\" -> player %d\n", g_nnpad_dev[i].name, g_nnpad_dev[i].slot + 1);
        }
    }
}

static void check_config(int force) {
    ULONGLONG now = GetTickCount64();
    if (!force && now - g_last_cfg_check < 1000) return;
    g_last_cfg_check = now;
    ULONGLONG mt = nnpad_file_mtime(g_nnpad_cfg.path);
    if (!mt || mt == g_nnpad_cfg.mtime) return;
    char before[8][40]; int bn[8];
    memcpy(before, g_nnpad_cfg.pguid, sizeof before); memcpy(bn, g_nnpad_cfg.pnone, sizeof bn);
    nnpad_cfg_load(0);
    nnpad_say("nn::pad: %s changed, reloaded\n", g_nnpad_cfg.path);
    if (memcmp(before, g_nnpad_cfg.pguid, sizeof before) || memcmp(bn, g_nnpad_cfg.pnone, sizeof bn)) nnpad_reassign_all();
}

int nnpad_init(void) {
    nnpad_lock();
    if (g_nnpad_inited) { nnpad_unlock(); return g_nnpad_sdl_ok; }
    g_nnpad_inited = 1;
    QueryPerformanceFrequency(&g_qpf);
    nnpad_cfg_load(1);
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    if (!SDL_Init(SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK | SDL_INIT_EVENTS)) {
        printf("nn::pad: SDL_Init failed: %s\n", SDL_GetError());
        nnpad_unlock();
        return 0;
    }
    SDL_SetJoystickEventsEnabled(false);
    SDL_SetGamepadEventsEnabled(false);
    g_nnpad_sdl_ok = 1;
    poll_devices();
    nnpad_say("nn::pad: SDL %d.%d.%d ready (no video); %s\n",
              SDL_GetVersion() / 1000000, SDL_GetVersion() / 1000 % 1000, SDL_GetVersion() % 1000, g_nnpad_cfg.path);
    nnpad_unlock();
    return 1;
}

void nnpad_poll(int force) {
    LARGE_INTEGER t;
    if (!g_nnpad_sdl_ok) return;
    QueryPerformanceCounter(&t);
    if (!force && (t.QuadPart - g_last_poll.QuadPart) * 1000 < g_qpf.QuadPart) return;
    nnpad_lock();
    g_last_poll = t;
    poll_devices();
    check_config(force);
    nnpad_unlock();
}

static int stick_src(const Dev *d, int i, Src *s) {
    const DevCfg *c = nnpad_dev_cfg(d);
    if (c && c->has_axis[i]) { *s = c->axis[i]; return 1; }
    *s = d->gp ? nnpad_src_mk(SK_AXF, i, 0) : nnpad_src_mk(SK_AXF, i, 1);
    if (!d->gp && i >= 2 && d->naxes >= 6) *s = nnpad_src_mk(SK_AXF, i == 2 ? 2 : 3, 1);
    return d->gp || d->naxes > i;
}

static void sensors(const Dev *d, NnPadState *o) {
    float a[3], g[3];
    o->accel[2] = -1.0f;
    if (!d->gp || !d->has_accel || !d->has_gyro) return;
    if (!SDL_GetGamepadSensorData(d->gp, SDL_SENSOR_ACCEL, a, 3) || !SDL_GetGamepadSensorData(d->gp, SDL_SENSOR_GYRO, g, 3)) return;
    o->has_motion = 1;
    o->accel[0] = -a[0] / SDL_STANDARD_GRAVITY; o->accel[1] = a[1] / SDL_STANDARD_GRAVITY; o->accel[2] = -a[2] / SDL_STANDARD_GRAVITY;
    o->gyro[0] = -g[0] / 6.2831853f; o->gyro[1] = g[1] / 6.2831853f; o->gyro[2] = -g[2] / 6.2831853f;
}

void nnpad_dev_state(Dev *d, NnPadState *o) {
    float dz = EFF(d, dz), outer = EFF(d, outer), trig = EFF(d, trig);
    const DevCfg *dc = nnpad_dev_cfg(d);
    int labels = nnpad_eff_layout(d);
    float v[4];
    memset(o, 0, sizeof *o);
    o->wired = !d->wireless;
    for (int b = 0; b < 16; b++) {
        Src s[4];
        int n = (dc && dc->nmap[b] >= 0) ? (memcpy(s, dc->map[b], sizeof s), dc->nmap[b]) : nnpad_def_map(d, labels, b, s);
        for (int k = 0; k < n; k++) {
            float x = nnpad_src_val(d, s[k]);
            int axis = s[k].kind == SK_AXP || s[k].kind == SK_AXN || s[k].kind == SK_AXF;
            float thr = axis && (b == 8 || b == 9 || (!s[k].raw && s[k].idx >= 4)) ? trig : 0.5f;
            if (x > 0 && x >= thr) o->buttons |= 1ull << b;
        }
    }
    for (int i = 0; i < 4; i++) {
        Src s;
        v[i] = stick_src(d, i, &s) ? nnpad_src_val(d, s) : 0;
        if (!d->gp) { if (fabsf(v[i]) < 0.25f) d->armed |= 1 << i; if (!((d->armed >> i) & 1)) v[i] = 0; }
        if (i & 1) v[i] = -v[i];
        if (dc && dc->inv[i]) v[i] = -v[i];
        if (v[i] > 1) v[i] = 1; else if (v[i] < -1) v[i] = -1;
    }
    for (int st = 0; st < 2; st++) {
        float x = v[st * 2], y = v[st * 2 + 1], m = sqrtf(x * x + y * y), k = 0;
        int *px = st ? &o->rx : &o->lx, *py = st ? &o->ry : &o->ly;
        if (m > dz && m > 0) {
            float mm = (m - dz) / (outer > dz + 0.01f ? outer - dz : 0.01f);
            k = (mm > 1 ? 1 : mm) / m;
        }
        *px = (int)(x * k * 32767.0f + (x * k >= 0 ? 0.5f : -0.5f));
        *py = (int)(y * k * 32767.0f + (y * k >= 0 ? 0.5f : -0.5f));
    }
    sensors(d, o);
}

Dev *nnpad_dev_of(int player) {
    for (int i = 0; i < MAXDEV; i++)
        if (g_nnpad_dev[i].used && !g_nnpad_dev[i].ignored && g_nnpad_dev[i].slot == player) return &g_nnpad_dev[i];
    return NULL;
}

int nnpad_present(int player) {
    if (!g_nnpad_sdl_ok || player < 0 || player > 7 || g_nnpad_cfg.input == 1) return 0;
    nnpad_poll(0);
    nnpad_lock();
    Dev *d = nnpad_dev_of(player);
    if (d && d->dropped) { NnPadState s; nnpad_dev_state(d, &s); if (s.buttons) d->dropped = 0; }
    int r = d && !d->dropped;
    nnpad_unlock();
    return r;
}

int nnpad_get(int player, NnPadState *out) {
    int r = 0;
    if (!g_nnpad_sdl_ok || player < 0 || player > 7 || g_nnpad_cfg.input == 1) return 0;
    nnpad_poll(0);
    nnpad_lock();
    Dev *d = nnpad_dev_of(player);
    if (d && !d->dropped) { nnpad_dev_state(d, out); r = 1; }
    nnpad_unlock();
    return r;
}

void nnpad_disconnect(int player) {
    nnpad_lock();
    Dev *d = nnpad_dev_of(player);
    if (d) { d->dropped = 1; if (d->gp) SDL_RumbleGamepad(d->gp, 0, 0, 0); d->rl = d->rh = 0; }
    nnpad_unlock();
}

void nnpad_rumble(int player, float low, float high) {
    if (!g_nnpad_sdl_ok || player < 0 || player > 7) return;
    nnpad_lock();
    Dev *d = nnpad_dev_of(player);
    if (d && (d->gp || d->js) && g_nnpad_cfg.input != 1) {
        float s = eff_rumble(d) ? EFF(d, rstr) : 0.0f;
        float l = low * s, h = high * s;
        Uint16 rl = (Uint16)(l >= 1 ? 65535 : l <= 0 ? 0 : (int)(l * 65535.0f));
        Uint16 rh = (Uint16)(h >= 1 ? 65535 : h <= 0 ? 0 : (int)(h * 65535.0f));
        ULONGLONG now = GetTickCount64();
        if (rl != d->rl || rh != d->rh || ((rl || rh) && now - d->rsent > 20000)) {
            d->rl = rl; d->rh = rh; d->rsent = now;
            if (d->gp) SDL_RumbleGamepad(d->gp, rl, rh, rl || rh ? 30000 : 0);
            else SDL_RumbleJoystick(d->js, rl, rh, rl || rh ? 30000 : 0);
        }
    }
    nnpad_unlock();
}

int nnpad_keyboard_player(void) {
    nnpad_lock();
    if (g_kb_slot == -3) {
        const char *k = getenv("WT_KEYBOARD_PLAYER");
        int e = (k && k[0]) ? atoi(k) : -1;
        if (!g_nnpad_cfg.path[0]) nnpad_cfg_load(1);
        if (e >= 0) g_kb_slot = e == 0 ? -1 : e <= 8 ? e - 1 : -1;
        else if (g_nnpad_cfg.input == 2) g_kb_slot = -1;
        else if (g_nnpad_cfg.kb_player == -1) g_kb_slot = -1;
        else if (g_nnpad_cfg.kb_player >= 0) { g_kb_slot = g_nnpad_cfg.kb_player; g_kb_shared = 1; }
        else { g_kb_slot = 0; g_kb_shared = 1; }
        if (g_kb_slot >= 0) nnpad_say("nn::pad: keyboard = player %d\n", g_kb_slot + 1);
        else nnpad_say("nn::pad: keyboard = nobody\n");
    }
    int r = g_kb_slot;
    nnpad_unlock();
    return r;
}

const Dev *nnpad_best_gamepad_locked(void) {
    const Dev *best = NULL;
    for (int i = 0; i < MAXDEV; i++) {
        const Dev *d = &g_nnpad_dev[i];
        if (!d->used || d->ignored || !d->gp) continue;
        if (d->slot == 0) return d;
        if (!best) best = d;
    }
    return best;
}
