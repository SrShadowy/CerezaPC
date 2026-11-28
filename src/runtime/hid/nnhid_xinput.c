/* CerezaPC nn::hid XInput compatibility & synthetic pad subsystem
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 350 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "nnhid_internal.h"

#ifndef WINAPI
#if defined(_WIN32)
#define WINAPI __stdcall
#else
#define WINAPI
#endif
#endif

typedef struct {
    uint16_t buttons;
    uint8_t  lt, rt;
    int16_t  lx, ly, rx, ry;
} XGamepad;

typedef struct {
    uint32_t packet;
    XGamepad pad;
} XState;

typedef struct {
    uint16_t left, right;
} XVibration;

typedef struct {
    uint8_t    type, subtype;
    uint16_t   flags;
    XGamepad   pad;
    XVibration vib;
} XCaps;

static uint32_t (WINAPI *x_get_state)(uint32_t, XState *);
static uint32_t (WINAPI *x_set_state)(uint32_t, XVibration *);
static uint32_t (WINAPI *x_get_caps)(uint32_t, uint32_t, XCaps *);

static struct {
    int present;
    int wireless;
    int dropped;
    uint64_t checked;
    uint64_t read;
    XState st;
    XVibration sent;
} g_x[4];

static int g_x_synth; /* 1 = WT_XINPUT_SYNTH run, 2 = self-test */

int nnhid_x_synth_mode(void) {
    return g_x_synth;
}

void nnhid_x_set_synth_mode(int mode) {
    g_x_synth = mode;
}

static inline uint64_t x_time_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
}

static struct {
    XState st;
    int connected, wireless;
    long long gets, sets;
    XVibration last, max;
} g_xs[4];

static uint32_t WINAPI synth_get_state(uint32_t slot, XState *out) {
    if (slot > 3) return 1167; /* ERROR_DEVICE_NOT_CONNECTED */
    g_xs[slot].gets++;
    if (g_x_synth == 1 && slot == 0) {
        static const struct { int vk; uint16_t x; } m[] = {
            {'Z', 0x2000}, {'X', 0x1000}, {'C', 0x8000}, {'V', 0x4000},
            {'Q', 0x0100}, {'E', 0x0200}, {VK_RETURN, 0x0010}, {VK_BACK, 0x0020},
            {'I', 0x0001}, {'K', 0x0002}, {'J', 0x0004}, {'L', 0x0008},
        };
        XGamepad g;
        memset(&g, 0, sizeof(g));
        for (size_t i = 0; i < sizeof(m) / sizeof(m[0]); i++) {
            if (nnhid_seq_key(m[i].vk)) g.buttons |= m[i].x;
        }
        g.lt = nnhid_seq_key('A') ? 255 : 0;
        g.rt = nnhid_seq_key('S') ? 255 : 0;
        g.lx = (int16_t)((nnhid_seq_key(VK_RIGHT) - nnhid_seq_key(VK_LEFT)) * 32767);
        g.ly = (int16_t)((nnhid_seq_key(VK_UP) - nnhid_seq_key(VK_DOWN)) * 32767);
        if (memcmp(&g, &g_xs[0].st.pad, sizeof(g)) != 0) {
            g_xs[0].st.pad = g;
            g_xs[0].st.packet++;
        }
        g_xs[0].connected = 1;
    }
    if (!g_xs[slot].connected) return 1167;
    *out = g_xs[slot].st;
    return 0;
}

static uint32_t WINAPI synth_set_state(uint32_t slot, XVibration *v) {
    if (slot > 3 || !g_xs[slot].connected) return 1167;
    g_xs[slot].sets++;
    g_xs[slot].last = *v;
    if (v->left > g_xs[slot].max.left) g_xs[slot].max.left = v->left;
    if (v->right > g_xs[slot].max.right) g_xs[slot].max.right = v->right;
    return 0;
}

static uint32_t WINAPI synth_get_caps(uint32_t slot, uint32_t flags, XCaps *out) {
    (void)flags;
    if (slot > 3 || !g_xs[slot].connected) return 1167;
    memset(out, 0, sizeof(*out));
    out->type = 1;
    out->subtype = 1;
    out->flags = (uint16_t)(g_xs[slot].wireless ? 0x0002 : 0);
    return 0;
}

void hid_report(FILE *out) {
    if (g_x_synth != 1) return;
    fprintf(out, "nn::hid: synthetic XInput pad on slot 0 (WT_XINPUT_SYNTH): %lld XInputGetState calls, "
                 "%lld state changes, %lld XInputSetState calls (vibration), largest motor values "
                 "left %u right %u of 65535, last left %u right %u\n",
            g_xs[0].gets, (long long)g_xs[0].st.packet, g_xs[0].sets,
            g_xs[0].max.left, g_xs[0].max.right, g_xs[0].last.left, g_xs[0].last.right);
}

void nnhid_x_init(void) {
    if (getenv("WT_XINPUT_SYNTH")) {
        g_x_synth = 1;
        x_get_state = synth_get_state;
        x_set_state = synth_set_state;
        x_get_caps = synth_get_caps;
        printf("nn::hid: SYNTHETIC XInput pad on slot 0, driven by the input sequence\n");
    }
}

int nnhid_x_present(int slot) {
    if (slot < 0 || slot > 3 || !x_get_state) return 0;
    uint64_t now = x_time_ms();
    if (g_x[slot].present) {
        if (now != g_x[slot].read) {
            g_x[slot].read = now;
            if (x_get_state((uint32_t)slot, &g_x[slot].st) != 0) {
                g_x[slot].present = 0;
                g_x[slot].checked = now;
                printf("nn::hid: pad %d disconnected\n", slot + 1);
            }
        }
    } else if (!g_x[slot].checked || now - g_x[slot].checked >= 1000) {
        g_x[slot].checked = now;
        if (x_get_state((uint32_t)slot, &g_x[slot].st) == 0) {
            XCaps caps;
            memset(&caps, 0, sizeof(caps));
            g_x[slot].present = 1;
            g_x[slot].read = now;
            g_x[slot].dropped = 0;
            g_x[slot].wireless = (x_get_caps && x_get_caps((uint32_t)slot, 0, &caps) == 0 && (caps.flags & 0x0002));
            memset(&g_x[slot].sent, 0, sizeof(g_x[slot].sent));
            printf("nn::hid: pad %d connected (%s)\n", slot + 1, g_x[slot].wireless ? "wireless" : "wired");
        }
    }
    if (g_x[slot].present && g_x[slot].dropped) {
        if (g_x[slot].st.pad.buttons) {
            g_x[slot].dropped = 0;
        } else {
            return 0;
        }
    }
    return g_x[slot].present;
}

int nnhid_x_read(int slot, uint64_t *buttons, int *lx, int *ly, int *rx, int *ry, int *wired, int label_layout) {
    if (!nnhid_x_present(slot) || !nnhid_devices_live()) return 0;
    const XGamepad *g = &g_x[slot].st.pad;
    static const struct { uint16_t x; int pos, label; } xmap[] = {
        {0x1000, BTN_B, BTN_A}, {0x2000, BTN_A, BTN_B}, {0x4000, BTN_Y, BTN_X}, {0x8000, BTN_X, BTN_Y},
        {0x0100, BTN_L, BTN_L}, {0x0200, BTN_R, BTN_R}, {0x0010, BTN_PLUS, BTN_PLUS}, {0x0020, BTN_MINUS, BTN_MINUS},
        {0x0040, BTN_STICK_L, BTN_STICK_L}, {0x0080, BTN_STICK_R, BTN_STICK_R},
        {0x0001, BTN_UP, BTN_UP}, {0x0002, BTN_DOWN, BTN_DOWN}, {0x0004, BTN_LEFT, BTN_LEFT}, {0x0008, BTN_RIGHT, BTN_RIGHT},
    };
    for (size_t i = 0; i < sizeof(xmap) / sizeof(xmap[0]); i++) {
        if (g->buttons & xmap[i].x) {
            *buttons |= 1ull << (label_layout ? xmap[i].label : xmap[i].pos);
        }
    }
    if (g->lt >= 85) *buttons |= 1ull << BTN_ZL;
    if (g->rt >= 85) *buttons |= 1ull << BTN_ZR;

    if (g->lx || g->ly) {
        *lx = (g->lx < -STICK_MAX) ? -STICK_MAX : g->lx;
        *ly = (g->ly < -STICK_MAX) ? -STICK_MAX : g->ly;
    }
    *rx = (g->rx < -STICK_MAX) ? -STICK_MAX : g->rx;
    *ry = (g->ry < -STICK_MAX) ? -STICK_MAX : g->ry;
    *wired = !g_x[slot].wireless;
    return 1;
}

void nnhid_x_disconnect(int slot) {
    if (slot >= 0 && slot < 4 && g_x[slot].present) {
        XVibration off = {0, 0};
        if (x_set_state) x_set_state((uint32_t)slot, &off);
        g_x[slot].sent = off;
        g_x[slot].dropped = 1;
    }
}

void nnhid_x_set_vib(int slot, uint16_t left, uint16_t right) {
    if (!x_set_state || !nnhid_x_present(slot)) return;
    XVibration v;
    v.left = left;
    v.right = right;
    if (v.left == g_x[slot].sent.left && v.right == g_x[slot].sent.right) return;
    g_x[slot].sent = v;
    x_set_state((uint32_t)slot, &v);
}
