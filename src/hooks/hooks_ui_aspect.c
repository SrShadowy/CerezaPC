/* CerezaPC: UI Scaling, Aspect Ratio and HUD Placement Hooks (Linux First) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "hooks_common.h"
#include "hooks_ui.h"

DLLEXPORT volatile int game_hud_centre = -1;

static float ui_x0;
static float ui_y0;
static float ui_k = 1.0f;
static float g_clip_off, g_clip_y, g_clip_w, g_clip_h;

float hooks_aspect_want(void) {
    static float v = -1.0f;
    if (v < 0.0f) {
        const char *e = getenv("RECOMPS_ASPECT");
        v = e ? (float)atof(e) : 0.0f;
        if (!(v >= 0.25f && v <= 8.0f)) v = 0.0f;
    }
    return v;
}

static void screen_size_aspect(Ctx *c) {
    float a = hooks_aspect_want();
    if (a <= 0.0f) return;
    int32_t w = (int32_t)rd32(c->x[0]);
    int32_t h = (int32_t)rd32(c->x[1]);
    w = 2 * (int32_t)((float)h * a / 2.0f + 0.5f);
    wr32(c->x[0], (uint32_t)w);
}

void h_screen_docked(Ctx *c) {
    f_710070a740(c);
    screen_size_aspect(c);
}

void h_screen_handheld(Ctx *c) {
    f_710070a760(c);
    screen_size_aspect(c);
}

void h_screen_w(Ctx *c) {
    f_7100d02d70(c);
    float a = hooks_aspect_want();
    if (a <= 0.0f) return;
    switch (c->x[30]) {
    case 0x71009207fcull:
    case 0x71009c93b8ull: case 0x71009c9520ull: case 0x71009c9640ull:
    case 0x7100269080ull: case 0x71005a1a00ull: case 0x7100864cc4ull: case 0x710086fb10ull: case 0x71008af4f8ull:
    case 0x7100787350ull: case 0x7100787360ull: case 0x71007834ecull: case 0x7100783500ull: case 0x7100783534ull:
    case 0x710052dfecull:
    case 0x71004f63d4ull: case 0x71004f65acull: case 0x71004f7390ull: case 0x71004f7438ull:
    case 0x710041af94ull: case 0x71004a9828ull:
    case 0x71004d8954ull: case 0x71004d8c7cull: case 0x7100536c84ull: case 0x710053819cull:
    case 0x7100538710ull: case 0x7100398c74ull:
        break;
    default:
        return;
    }
    uint64_t g = rd64(0x71024accc0ull);
    int32_t h = (int32_t)rd32(g + 308);
    c->x[0] = (uint32_t)(2 * (int32_t)((float)h * a / 2.0f + 0.5f));
}

void h_target_w(Ctx *c) {
    f_7100d02d90(c);
    float a = hooks_aspect_want();
    if (a > 16.0f / 9.0f && (c->x[30] == 0x7100c1e044ull || c->x[30] == 0x7100c1e110ull)) {
        double ui = (double)(2 * (int32_t)(720.0f * a / 2.0f + 0.5f));
        double w = (double)(uint32_t)c->x[0];
        g_clip_off = (float)((ui - 1280.0) / 2.0 * w / ui);
        g_clip_w = (float)w;
        c->x[0] = (uint32_t)(w * 1280.0 / ui + 0.5);
    }
}

void h_target_h(Ctx *c) {
    f_7100d02db0(c);
    float a = hooks_aspect_want();
    if (a > 0.0f && a < 16.0f / 9.0f && (c->x[30] == 0x7100c1e04cull || c->x[30] == 0x7100c1e118ull)) {
        double ui = 1280.0 / (double)a;
        double h = (double)(uint32_t)c->x[0];
        g_clip_y = (float)((ui - 720.0) / 2.0 * h / ui);
        g_clip_h = (float)h;
        c->x[0] = (uint32_t)(h * 720.0 / ui + 0.5);
    }
}

void h_clip_cmd(Ctx *c) {
    int ours = (c->x[30] == 0x7100c1e38cull && hooks_aspect_want() > 0.0f);
    f_7100d04414(c);
    if (!ours || (g_clip_off == 0.0f && g_clip_y == 0.0f)) return;
    float r[4];
    memcpy(r, (const void *)(uintptr_t)c->x[31], 16);
    float t = (g_clip_w - 2.0f * g_clip_off) * 0.99f;
    if (g_clip_off != 0.0f && r[2] - r[0] >= t && r[2] >= t) {
        r[0] = 0.0f; r[2] = g_clip_w;
    } else {
        r[0] += g_clip_off; r[2] += g_clip_off;
    }
    if (g_clip_y != 0.0f && r[3] - r[1] >= (g_clip_h - 2.0f * g_clip_y) * 0.99f) {
        r[1] = 0.0f; r[3] = g_clip_h;
    } else {
        r[1] += g_clip_y; r[3] += g_clip_y;
    }
    memcpy((void *)(uintptr_t)c->x[31], r, 16);
}

void h_ui_ortho(Ctx *c) {
    float a = hooks_aspect_want();
    if (a > 16.0f / 9.0f) {
        ui_x0 = (1280.0f - (float)(2 * (int32_t)(720.0f * a / 2.0f + 0.5f))) / 2.0f;
        c->v[0].f[0] += ui_x0;
        c->v[1].f[0] -= ui_x0;
    } else if (a > 0.0f) {
        ui_k = 1280.0f / (720.0f * a);
        ui_y0 = (720.0f - 720.0f * ui_k) / 2.0f;
        c->v[2].f[0] += ui_y0;
        c->v[3].f[0] -= ui_y0;
    }
    f_7100d07610(c);
}

uint32_t wt_ui_w_bits(void) {
    float w = 1280.0f - 2.0f * ui_x0;
    uint32_t b; memcpy(&b, &w, 4); return b;
}

uint32_t wt_ui_h_bits(void) {
    float h = 720.0f - 2.0f * ui_y0;
    uint32_t b; memcpy(&b, &h, 4); return b;
}

static void ui_capture_uv(float *t) {
    if (ui_x0 == 0.0f && ui_y0 == 0.0f) return;
    float w = 1280.0f - 2.0f * ui_x0, h = 720.0f - 2.0f * ui_y0;
    t[0] = (t[0] * 1280.0f - ui_x0) / w;
    t[2] = (t[2] * 1280.0f - ui_x0) / w;
    t[1] = (t[1] * 720.0f - ui_y0) / h;
    t[3] = (t[3] * 720.0f - ui_y0) / h;
}

void h_capture_quad(Ctx *c) {
    float t[4];
    uint64_t lr = c->x[30];
    uint32_t cap = 1;
    if (lr == 0x7100972924ull) cap = rd32(c->x[21] + 0x18);
    if ((lr == 0x71009732dcull || lr == 0x7100972dc8ull || lr == 0x7100972924ull) && cap) {
        memcpy(t, (const void *)(uintptr_t)c->x[2], 16);
        ui_capture_uv(t);
        c->x[2] = (uint64_t)(uintptr_t)t;
    }
    f_7100c025a4(c);
}

void h_gauss_quad(Ctx *c) {
    float t[4];
    memcpy(t, (const void *)(uintptr_t)c->x[2], 16);
    ui_capture_uv(t);
    c->x[2] = (uint64_t)(uintptr_t)t;
    f_7100c00b98(c);
}

static inline float ui_view_w(void) {
    float a = hooks_aspect_want();
    return (a > 0.0f) ? (float)(2 * (int32_t)(720.0f * a / 2.0f + 0.5f)) : 1280.0f;
}

void h_ui_pos(Ctx *c) {
    float p[3];
    switch (c->x[30]) {
    case 0x71009ae8c0ull: case 0x71009aedb0ull: case 0x71009b2380ull: case 0x71009b2440ull:
    case 0x71009b3ff4ull: case 0x71009b40c4ull: case 0x71009c961cull:
    case 0x71009b6fe8ull: case 0x71009b709cull:
        memcpy(p, (const void *)(uintptr_t)c->x[1], 12);
        p[0] = p[0] * ui_k + ui_x0;
        p[1] = p[1] * ui_k + ui_y0;
        c->x[1] = (uint64_t)(uintptr_t)p;
        break;
    }
    f_7100c1656c(c);
}

void h_ui_w(Ctx *c) {
    f_7100bfcf70(c);
    uint64_t lr = c->x[30];
    if (lr == 0x71009a83a8ull || lr == 0x71009b05a0ull) c->v[0].f[0] = 1280.0f - 2.0f * ui_x0;
    else if (lr == 0x71009b274cull || lr == 0x71009b28a0ull || lr == 0x71009b48a4ull) c->v[0].f[0] = ui_view_w();
}

void h_ui_h(Ctx *c) {
    f_7100bfcf80(c);
    if (c->x[30] == 0x71009a83b0ull || c->x[30] == 0x71009b05a8ull) {
        c->v[0].f[0] = 720.0f - 2.0f * ui_y0;
    }
}

void wt_ui_mark(Ctx *c, int x, int y) {
    c->v[x].f[0] += ui_x0;
    c->v[y].f[0] += ui_y0;
}

void h_aim_pos(Ctx *c) {
    c->v[0].f[0] = c->v[0].f[0] * ui_k + ui_x0;
    c->v[1].f[0] = c->v[1].f[0] * ui_k + ui_y0;
    f_7100a6f5a0(c);
}

static const char *ui_name(uint64_t lay) {
    static struct { uint64_t lay, sig; const char *name; } t[1024];
    uint32_t h = (uint32_t)((lay >> 2) * 0x9E3779B1u) >> 22;
    uint32_t q0 = rd32(lay), q1 = rd32(lay + 4), q2 = rd32(lay + 0x10);
    uint64_t sig = q0 | ((uint64_t)q1 << 16) ^ ((uint64_t)q2 << 32);
    for (uint32_t i = 0; i < 8; i++) {
        uint32_t idx = (h + i) & 1023;
        if (t[idx].lay == lay && t[idx].sig == sig) return t[idx].name;
    }
    const char *name = "";
    for (uint64_t p = lay & ~3ull; p + (16u << 20) > lay && p >= 0x1000; p -= 4) {
        if (rd32(p) != 0x00544144u) continue;
        uint32_t n = rd32(p + 4), po = rd32(p + 8), no = rd32(p + 0x10);
        if (n == 0 || n > 4096 || po > (16u << 20) || no > (16u << 20)) continue;
        uint32_t nl = rd32(p + no);
        if (nl == 0 || nl > 256) continue;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t o = rd32(p + po + 4 * i);
            if (p + o == lay) {
                name = (const char *)(uintptr_t)(p + no + 4 + (uint64_t)i * nl);
                goto found;
            }
        }
    }
found:;
    uint32_t e = h;
    for (uint32_t i = 0; i < 8; i++) {
        uint32_t idx = (h + i) & 1023;
        if (!t[idx].lay || t[idx].lay == lay) { e = idx; break; }
    }
    t[e].lay = lay; t[e].sig = sig; t[e].name = name;
    return name;
}

static float ui_rule(uint64_t lay, uint32_t el) {
    uint32_t n = rd32(lay), f = rd32(lay + 0xc);
    if (el >= n) return 0.0f;
    uint64_t e = lay + f + el * 0x1b4ull;
    float rot = *(float *)(uintptr_t)(e + 0x14);
    int32_t par = (int32_t)rd32(e + 0x44);
    uint32_t kind = rd32(e + 0x198), d = rd32(e + 0x1a4);
    if (kind != 2 || !d || par < 0 || rot != 0.0f) return 0.0f;
    uint32_t part = rd32(lay + d + 0x24), anchor = rd32(lay + d + 0x10);
    uint64_t p = lay + f + (uint32_t)par * 0x1b4ull;
    float px = *(float *)(uintptr_t)p;
    rot = *(float *)(uintptr_t)(p + 0x14);
    kind = rd32(p + 0x198); d = rd32(p + 0x1a4);
    if (part != 0x364a6e68u || anchor || px > -620.0f || rot != 0.0f) return 0.0f;
    if (kind != 6) return 1.0f;
    float w = *(float *)(uintptr_t)(lay + d + 0xc);
    return (w - ui_x0) / w;
}

void h_ui_element(Ctx *c) {
    uint64_t lay = c->x[0], out = c->x[1];
    uint32_t el = (uint32_t)c->x[2];
    f_7100c0ef04(c);
    float a = hooks_aspect_want();
    if (game_hud_centre < 0) {
        const char *e = getenv("RECOMPS_HUD_CENTRE");
        game_hud_centre = (e && atoi(e));
    }
    if (a <= 0.0f || !(uint32_t)c->x[0]) return;
    uint32_t f = rd32(lay + 0xc);
    uint64_t e = lay + f + el * 0x1b4;
    float ex[2], sc[2], rot, sz[2] = {0, 0}, v[2];
    memcpy(ex, (const void *)(uintptr_t)e, 8);
    memcpy(&rot, (const void *)(uintptr_t)(e + 0x14), 4);
    memcpy(sc, (const void *)(uintptr_t)(e + 0x18), 8);
    uint32_t kind = rd32(e + 0x198), ty = rd32(e + 0x19c), d = rd32(e + 0x1a4), mode = 0;
    if ((kind == 1 || kind == 2) && d) {
        memcpy(sz, (const void *)(uintptr_t)(lay + d), 8);
        mode = rd32(lay + d + 0x18);
    }
    memcpy(v, (const void *)(uintptr_t)(out + 0x50), 8);
    float wd = sz[0] * sc[0], ht = sz[1] * sc[1];
    if ((ty == 0 || ty == 2001 || ty == 1021 || ty == 1000) && mode != 1 && (wd >= 1270.0f || (wd >= 1260.0f && ht < 100.0f)) && sz[1] >= 1.0f && sz[0] != sz[1] && rot == 0.0f && ex[0] >= -30.0f && ex[0] <= 30.0f) {
        if (el != 4 || strncmp(ui_name(lay), "event0015", 9)) {
            int full = (ht >= 700.0f), shot = (ty == 1021 || ty == 1000);
            float k = (a > 16.0f / 9.0f) ? (a * 9.0f / 16.0f) : (16.0f / (a * 9.0f));
            if (a > 16.0f / 9.0f ? 1 : full && !shot) v[0] *= k;
            if (a > 16.0f / 9.0f ? full && !shot : full) v[1] *= k;
            memcpy((void *)(uintptr_t)(out + 0x50), v, 8);
        }
    }
    if (!(a > 16.0f / 9.0f)) return;
    float rule = (kind == 2) ? ui_rule(lay, el) : ((kind == 6) ? ui_rule(lay, el + 1) : 0.0f);
    if (kind == 2 ? rule > 0.0f : rule > 1.0f) {
        float rx; memcpy(&rx, (const void *)(uintptr_t)(out + 0x10), 4);
        if (kind == 6) { rx += ui_x0; v[0] *= rule; }
        else { if (rule == 1.0f) rx += ui_x0; v[0] -= ui_x0 / sz[0]; }
        memcpy((void *)(uintptr_t)(out + 0x10), &rx, 4);
        memcpy((void *)(uintptr_t)(out + 0x50), v, 8);
    }
    if (el != 0 || game_hud_centre) return;
    float x0 = ex[0], x;
    if (!(x0 >= 200.0f || x0 <= -200.0f) || strncmp(ui_name(lay), "hud", 3)) return;
    memcpy(&x, (const void *)(uintptr_t)(out + 0x10), 4);
    float extra = (720.0f * a - 1280.0f) * 0.5f;
    x += (x0 > 0.0f) ? extra : -extra;
    memcpy((void *)(uintptr_t)(out + 0x10), &x, 4);
}
