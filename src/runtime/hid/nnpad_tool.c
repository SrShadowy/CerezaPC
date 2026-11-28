/* CLI diagnostic and interactive mapping tools: --pad-test and --pad-map. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nnpad_internal.h"

int nnpad_active_sources(const Dev *d, char out[][24], int max) {
    int n = 0;
    Src s;
    if (d->gp) {
        for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT && i < 26 && n < max; i++)
            if (SDL_GetGamepadButton(d->gp, (SDL_GamepadButton)i)) {
                s = nnpad_src_mk(SK_BTN, i, 0);
                nnpad_src_name(s, out[n++], 24);
            }
        for (int i = 0; i < 6 && n < max; i++)
            for (int sg = 0; sg < 2; sg++) {
                s = nnpad_src_mk(i >= 4 ? SK_AXP : sg ? SK_AXN : SK_AXP, i, 0);
                if (i >= 4 && sg) continue;
                if (nnpad_src_val(d, s) >= 0.5f && n < max) nnpad_src_name(s, out[n++], 24);
            }
    } else {
        for (int i = 0; i < d->nbtn && n < max; i++)
            if (SDL_GetJoystickButton(d->js, i)) {
                s = nnpad_src_mk(SK_BTN, i, 1);
                nnpad_src_name(s, out[n++], 24);
            }
        for (int h = 0; h < d->nhats; h++)
            for (int k = 0; k < 4 && n < max; k++) {
                s = nnpad_src_mk(SK_HAT, (h << 4) | (1 << k), 1);
                if (nnpad_src_val(d, s) > 0 && n < max) nnpad_src_name(s, out[n++], 24);
            }
        for (int i = 0; i < d->naxes; i++)
            for (int sg = 0; sg < 2 && n < max; sg++) {
                s = nnpad_src_mk(sg ? SK_AXN : SK_AXP, i, 1);
                if (nnpad_src_val(d, s) >= 0.6f && n < max) nnpad_src_name(s, out[n++], 24);
            }
    }
    return n;
}

static const char *tool_type_name(int t) {
    static const char *const n[] = {
        "unknown", "standard", "Xbox 360", "Xbox One", "PS3", "PS4", "PS5",
        "Switch Pro", "Joy-Con left", "Joy-Con right", "Joy-Con pair", "GameCube"
    };
    return t >= 0 && t < (int)(sizeof n / sizeof n[0]) ? n[t] : "other";
}

static void print_devices(void) {
    for (int i = 0; i < MAXDEV; i++) {
        const Dev *d = &g_nnpad_dev[i];
        if (!d->used) continue;
        if (d->ignored) { printf("  (ignored) \"%s\" GUID %s\n", d->name, d->guid); continue; }
        int cap_rumble = d->gp && SDL_GetBooleanProperty(SDL_GetGamepadProperties(d->gp), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
        printf("  player %d: \"%s\"\n    GUID %s   type %s   SDL mapping: %s   buttons %d axes %d hats %d   %s%s%s\n",
               d->slot + 1, d->name, d->guid,
               d->gp ? tool_type_name(d->gtype) : "raw joystick",
               d->gp ? "yes" : "NO (guessed layout; use --pad-map)",
               d->nbtn, d->naxes, d->nhats,
               d->wireless ? "wireless" : "wired/unknown",
               d->has_gyro ? "   gyro+accel" : "",
               cap_rumble ? "   rumble" : "");
    }
}

static int tool_init(void) {
    if (!nnpad_init()) return 0;
    Sleep(800);
    nnpad_poll(1);
    return 1;
}

static int pad_test(int seconds) {
    char prev[MAXDEV][8][24] = {{{0}}};
    int pn[MAXDEV] = {0}, lastq[MAXDEV][4] = {{0}}, known = 0;
    if (!tool_init()) return 1;
    printf("pad-test: devices SDL sees (config %s):\n", g_nnpad_cfg.path);
    print_devices();
    printf("pad-test: press buttons / move sticks; plug and unplug pads. %s\n", seconds ? "Stops by itself." : "Ctrl+C to stop.");
    ULONGLONG t0 = GetTickCount64();
    while (!seconds || GetTickCount64() - t0 < (ULONGLONG)seconds * 1000) {
        nnpad_poll(1);
        nnpad_lock();
        int cnt = 0;
        for (int i = 0; i < MAXDEV; i++) cnt += g_nnpad_dev[i].used;
        if (cnt != known) { known = cnt; printf("pad-test: %d device(s)\n", cnt); print_devices(); }
        for (int i = 0; i < MAXDEV; i++) {
            Dev *d = &g_nnpad_dev[i];
            char cur[8][24];
            int n, q[4];
            NnPadState s;
            if (!d->used || d->ignored) continue;
            n = nnpad_active_sources(d, cur, 8);
            nnpad_dev_state(d, &s);
            q[0] = s.lx / 4096; q[1] = s.ly / 4096; q[2] = s.rx / 4096; q[3] = s.ry / 4096;
            if (n != pn[i] || memcmp(cur, prev[i], (size_t)n * 24) || memcmp(q, lastq[i], sizeof q)) {
                printf("  player %d  sources:", d->slot + 1);
                for (int k = 0; k < n; k++) printf(" %s", cur[k]);
                printf("   ->  Pro buttons:");
                for (int b = 0; b < 16; b++) if ((s.buttons >> b) & 1) printf(" %s", g_nnpad_pro[b]);
                printf("   L(%d,%d) R(%d,%d)\n", s.lx, s.ly, s.rx, s.ry);
                pn[i] = n;
                memcpy(prev[i], cur, sizeof cur);
                memcpy(lastq[i], q, sizeof q);
            }
        }
        nnpad_unlock();
        Sleep(8);
    }
    return 0;
}

static int wait_press(Dev *d, int seconds, Src *out) {
    char cur[8][24];
    ULONGLONG t0 = GetTickCount64();
    while (GetTickCount64() - t0 < (ULONGLONG)seconds * 1000) {
        nnpad_poll(1);
        nnpad_lock();
        int n = nnpad_active_sources(d, cur, 8);
        nnpad_unlock();
        if (!n) break;
        Sleep(20);
    }
    while (GetTickCount64() - t0 < (ULONGLONG)seconds * 1000) {
        nnpad_poll(1);
        nnpad_lock();
        int n = nnpad_active_sources(d, cur, 8);
        nnpad_unlock();
        if (n) {
            Src s;
            if (nnpad_src_parse(cur[0], &s)) { *out = s; return 1; }
        }
        Sleep(10);
    }
    return 0;
}

static int pad_map(int player) {
    static const int order[16] = {0, 1, 2, 3, 6, 7, 8, 9, 10, 11, 4, 5, 13, 15, 12, 14};
    static const char *const sname[4] = {
        "LEFT stick pushed RIGHT", "LEFT stick pushed DOWN",
        "RIGHT stick pushed RIGHT", "RIGHT stick pushed DOWN"
    };
    DevCfg c;
    Dev *d = NULL;
    nnpad_cfg_init_dev(&c);
    if (!tool_init()) return 1;
    if (player < 1 || player > 8) { printf("pad-map: player must be 1..8\n"); return 2; }
    for (int w = 0; w < 100 && !d; w++) {
        nnpad_poll(1);
        nnpad_lock();
        d = nnpad_dev_of(player - 1);
        nnpad_unlock();
        if (!d) {
            if (w == 0) printf("pad-map: waiting for a pad on player %d (10 s)...\n", player);
            Sleep(100);
        }
    }
    if (!d) { printf("pad-map: no device on player %d. Devices:\n", player); print_devices(); return 1; }
    printf("pad-map: \"%s\" GUID %s (%s). Press the button named; it is skipped (default kept) after 8 s.\n",
           d->name, d->guid, d->gp ? "SDL gamepad: names like south/east" : "raw joystick");
    for (int k = 0; k < 16; k++) {
        int b = order[k];
        Src s;
        printf("  press %-8s ... ", g_nnpad_pro[b]);
        fflush(stdout);
        if (wait_press(d, 8, &s)) {
            char nm[32];
            nnpad_src_name(s, nm, sizeof nm);
            c.map[b][0] = s;
            c.nmap[b] = 1;
            printf("%s\n", nm);
        } else printf("skipped\n");
    }
    for (int i = 0; i < 4; i++) {
        Src s;
        printf("  move the %s ... ", sname[i]);
        fflush(stdout);
        if (wait_press(d, 8, &s) && (s.kind == SK_AXP || s.kind == SK_AXN)) {
            char nm[32];
            c.axis[i] = nnpad_src_mk(SK_AXF, s.idx, s.raw);
            c.has_axis[i] = 1;
            c.inv[i] = (s.kind == SK_AXN);
            nnpad_src_name(c.axis[i], nm, sizeof nm);
            printf("%s%s\n", nm, c.inv[i] ? " (inverted)" : "");
        } else printf("skipped\n");
    }
    nnpad_write_device(d, &c);
    printf("pad-map: written to %s ([device %s]); a running game picks it up within a second.\n", g_nnpad_cfg.path, d->guid);
    return 0;
}

int nnpad_tool(int argc, char **argv) {
    int secs = 0;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--seconds") && i + 1 < argc) secs = atoi(argv[i + 1]);
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--pad-map")) return pad_map(i + 1 < argc ? atoi(argv[i + 1]) : 1);
    if ((argc > 1 && !strcmp(argv[1], "--pad-test")) || getenv("WT_PAD_TEST")) return pad_test(secs);
    return -1;
}
