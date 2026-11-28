/* Isolated QA test suite for SDL3 virtual gamepads, controllers.ini hot-reload, and mouse/keyboard merging.
 * Moved out of src/runtime/nnpad_sdl.c per AGENTS.md §5.5. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "nnpad_internal.h"

static struct { Uint16 lo, hi; int calls, led_r, led_g, led_b, pidx; } g_vj[16];
static int g_t_pass, g_t_fail;

static bool SDLCALL vj_rumble(void *u, Uint16 lo, Uint16 hi) {
    int i = (int)(intptr_t)u;
    g_vj[i].lo = lo; g_vj[i].hi = hi; g_vj[i].calls++;
    return true;
}
static bool SDLCALL vj_led(void *u, Uint8 r, Uint8 g, Uint8 b) {
    int i = (int)(intptr_t)u;
    g_vj[i].led_r = r; g_vj[i].led_g = g; g_vj[i].led_b = b;
    return true;
}
static void SDLCALL vj_pidx(void *u, int p) { g_vj[(int)(intptr_t)u].pidx = p; }
static void check(int ok, const char *what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); if (ok) g_t_pass++; else g_t_fail++; }

static SDL_JoystickID vj_make(int idx, int pid, int gamepad, int sensors_on) {
    static const SDL_VirtualJoystickSensorDesc sd[2] = {{SDL_SENSOR_ACCEL, 100.0f}, {SDL_SENSOR_GYRO, 100.0f}};
    static char names[16][40];
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    snprintf(names[idx], sizeof names[0], "Selftest %s %d", gamepad ? "pad" : "raw stick", idx);
    d.type = gamepad ? SDL_JOYSTICK_TYPE_GAMEPAD : SDL_JOYSTICK_TYPE_UNKNOWN;
    d.vendor_id = 0x1209; d.product_id = (Uint16)pid;
    d.naxes = gamepad ? SDL_GAMEPAD_AXIS_COUNT : 6;
    d.nbuttons = gamepad ? SDL_GAMEPAD_BUTTON_COUNT : 12;
    d.nhats = gamepad ? 0 : 1;
    d.name = names[idx]; d.userdata = (void *)(intptr_t)idx;
    d.Rumble = vj_rumble; d.SetLED = vj_led; d.SetPlayerIndex = vj_pidx;
    if (sensors_on) { d.nsensors = 2; d.sensors = sd; }
    return SDL_AttachVirtualJoystick(&d);
}

static void settle(void) { Sleep(3); nnpad_poll(1); }
static void vj_clear(SDL_Joystick *j, int n_btn, int n_ax) {
    for (int i = 0; i < n_btn; i++) SDL_SetJoystickVirtualButton(j, i, false);
    for (int i = 0; i < n_ax; i++) SDL_SetJoystickVirtualAxis(j, i, n_ax == 6 && (i == 4 || i == 5) ? -32768 : 0);
}
static void write_text(const char *path, const char *text) { FILE *f = fopen(path, "wb"); if (f) { fputs(text, f); fclose(f); } }
static int near_(int a, int b, int tol) { return abs(a - b) <= tol; }

int nnpad_selftest(const NnHidHooks *h) {
    char path[MAX_PATH], guid0[40];
    SDL_JoystickID id[10];
    SDL_Joystick *js[10];
    uint64_t btn; int32_t st[4]; uint32_t attr;
    GetTempPathA(MAX_PATH, path);
#ifdef _WIN32
    strcat(path, "wt_pad_selftest\\controllers.ini");
#else
    strcat(path, "wt_pad_selftest/controllers.ini");
#endif
    nnpad_make_dirs(path);
    DeleteFileA(path);
    _putenv_s("WT_CONFIG", path);
    _putenv_s("WT_KEYBOARD_PLAYER", "0");
    _putenv_s("WT_PAD_LAYOUT", "");
    g_nnpad_only_virtual = 1;
    h->test_mode(1);
    printf("pad self-test (SDL virtual joysticks, no physical pad):\n");
    check(nnpad_init() != 0, "SDL started with gamepad/joystick/events only (no video)");
    check(!SDL_WasInit(SDL_INIT_VIDEO), "SDL video subsystem NOT initialised: no window, no window messages");
    check(nnpad_file_mtime(path) != 0, "controllers.ini written with defaults on first run");
    {
        size_t n = 0;
        char *t = nnpad_read_file(path, &n);
        check(t && strstr(t, "[keyboard]") && strstr(t, "layout = auto") && strstr(t, "--pad-map"),
              "default file is documented (sections, layout, tool hints)");
        free(t);
    }
    check(h->style(0) == 0, "no device: style set 0");

    id[0] = vj_make(0, 0x100, 1, 1);
    check(id[0] != 0, "virtual gamepad attached");
    settle();
    js[0] = SDL_OpenJoystick(id[0]);
    check(SDL_IsGamepad(id[0]), "SDL has a mapping for the virtual gamepad (opened as GAMEPAD)");
    check(h->style(0) == 1 && nnpad_present(0), "pad appears as player 1 (style FullKey) after attach");
    h->state(0, &btn, st, &attr);
    check(attr == 3 && btn == 0 && st[0] == 0 && st[1] == 0, "connected state: attribute 3 (connected, wired), all zero");
    check(g_vj[0].pidx == 0 && g_vj[0].led_b == 255, "player index and LED colour set on the pad (player 1)");
    check(h->led(0) == 1, "player LED pattern for player 1 reported");
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(id[0]), guid0, sizeof guid0);

    SDL_CloseJoystick(js[0]);
    SDL_DetachVirtualJoystick(id[0]);
    settle();
    h->state(0, &btn, st, &attr);
    check(h->style(0) == 0 && attr == 0 && !nnpad_present(0), "unplug: style 0, state all zero, player 1 gone");
    id[0] = vj_make(0, 0x100, 1, 1);
    settle();
    js[0] = SDL_OpenJoystick(id[0]);
    check(h->style(0) == 1, "replug: back in its old slot (player 1)");

    {
        static const struct { int sdl, pro; const char *n; } m[] = {
            {SDL_GAMEPAD_BUTTON_EAST, 0, "east -> A"}, {SDL_GAMEPAD_BUTTON_SOUTH, 1, "south -> B"},
            {SDL_GAMEPAD_BUTTON_NORTH, 2, "north -> X"}, {SDL_GAMEPAD_BUTTON_WEST, 3, "west -> Y"},
            {SDL_GAMEPAD_BUTTON_LEFT_STICK, 4, "left stick click"}, {SDL_GAMEPAD_BUTTON_RIGHT_STICK, 5, "right stick click"},
            {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 6, "L"}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 7, "R"},
            {SDL_GAMEPAD_BUTTON_START, 10, "start -> Plus"}, {SDL_GAMEPAD_BUTTON_BACK, 11, "back -> Minus"},
            {SDL_GAMEPAD_BUTTON_DPAD_LEFT, 12, "d-pad left"}, {SDL_GAMEPAD_BUTTON_DPAD_UP, 13, "d-pad up"},
            {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 14, "d-pad right"}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, 15, "d-pad down"},
        };
        int ok = 1;
        for (size_t i = 0; i < sizeof m / sizeof m[0]; i++) {
            vj_clear(js[0], SDL_GAMEPAD_BUTTON_COUNT, 6);
            SDL_SetJoystickVirtualButton(js[0], m[i].sdl, true);
            settle();
            h->state(0, &btn, st, &attr);
            if (btn != 1ull << m[i].pro) { ok = 0; printf("    %s: got %llx expected bit %d\n", m[i].n, (unsigned long long)btn, m[i].pro); }
        }
        check(ok, "14 buttons one by one, positional layout: each reaches exactly its Pro Controller bit");
        vj_clear(js[0], SDL_GAMEPAD_BUTTON_COUNT, 6);
        SDL_SetJoystickVirtualButton(js[0], SDL_GAMEPAD_BUTTON_GUIDE, true); settle(); h->state(0, &btn, st, &attr);
        check(btn == 0, "guide/home is not mapped (no Pro bit)");
        vj_clear(js[0], SDL_GAMEPAD_BUTTON_COUNT, 6);
    }

    {
        int ok;
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFTX, 32767); settle(); h->state(0, &btn, st, &attr);
        check(st[0] == 32767 && st[1] == 0, "left stick full right: lx = +32767");
        check(((btn >> 18) & 1) == 1 && ((btn >> 16) & 1) == 0, "stick-as-button bit for left-stick right (bit 18) set");
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFTX, 0);
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFTY, -32768); settle(); h->state(0, &btn, st, &attr);
        check(st[1] == 32767 && st[0] == 0, "left stick full UP (SDL y = -32768): ly = +32767 (up positive)");
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFTY, 32767); settle(); h->state(0, &btn, st, &attr);
        check(st[1] == -32767, "left stick full down: ly = -32767");
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFTY, 0);
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_RIGHTX, -32768); SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_RIGHTY, -32768); settle(); h->state(0, &btn, st, &attr);
        ok = st[2] < 0 && st[3] > 0 && st[2] >= -32767 && st[3] <= 32767 && (int)sqrt((double)st[2] * st[2] + (double)st[3] * st[3]) <= 32768;
        check(ok, "right stick into the square corner: x<0, y>0 and the length is limited to the unit circle (circular gate)");
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_RIGHTX, 0); SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_RIGHTY, 0);
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFTX, 2500); settle(); h->state(0, &btn, st, &attr);
        check(st[0] == 0, "stick inside the dead zone (0.076 of travel) reads 0");
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFTX, 16384); settle(); h->state(0, &btn, st, &attr);
        check(st[0] > 12000 && st[0] < 20000, "half deflection rescaled past the dead zone: 0.5 -> ~0.45..0.6 of range");
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFTX, 0);
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 10000 * 2 - 32768); settle(); h->state(0, &btn, st, &attr);
        check(((btn >> 8) & 1) == 0, "left trigger at 0.305 (below the 0.33 threshold): no ZL");
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 11000 * 2 - 32768); settle(); h->state(0, &btn, st, &attr);
        check(((btn >> 8) & 1) == 1 && ((btn >> 9) & 1) == 0, "left trigger at 0.336: ZL (analog trigger -> digital)");
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767); settle(); h->state(0, &btn, st, &attr);
        check(btn == 1ull << 9, "right trigger full: exactly ZR");
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768); settle();
    }

    {
        h->vibrate(0, 0.5f, 0.25f);
        check(g_vj[0].calls > 0 && near_(g_vj[0].lo, 32767, 2) && near_(g_vj[0].hi, 16383, 2),
              "rumble: the game's low band 0.5 / high band 0.25 reach the pad as 32767 / 16383");
        h->vibrate(0, 0, 0);
        check(g_vj[0].lo == 0 && g_vj[0].hi == 0, "rumble stop reaches the pad");
        float a[3] = {9, 9, 9}, g[3] = {9, 9, 9}; int rest = 0;
        float acc[3] = {0, 0, SDL_STANDARD_GRAVITY}, gy[3] = {0, 0, 0};
        SDL_SendJoystickVirtualSensorData(js[0], SDL_SENSOR_ACCEL, SDL_GetTicksNS(), acc, 3);
        SDL_SendJoystickVirtualSensorData(js[0], SDL_SENSOR_GYRO, SDL_GetTicksNS(), gy, 3);
        settle(); h->six(0, a, g, &rest);
        check(fabsf(a[0]) < 0.01f && fabsf(a[1]) < 0.01f && fabsf(a[2] + 1.0f) < 0.01f && fabsf(g[0]) + fabsf(g[1]) + fabsf(g[2]) < 0.01f && rest,
              "six-axis from a pad with sensors, lying still: accel (0,0,-1) G, gyro 0, at rest");
        gy[2] = 6.2831853f;
        SDL_SendJoystickVirtualSensorData(js[0], SDL_SENSOR_GYRO, SDL_GetTicksNS(), gy, 3);
        settle(); h->six(0, a, g, &rest);
        check(fabsf(fabsf(g[2]) - 1.0f) < 0.01f && !rest, "six-axis: a turn of 2*pi rad/s arrives as 1 revolution/s, not at rest");
    }
    h->vibrate(0, 0, 0);

    {
        int ok = 1;
        vj_clear(js[0], SDL_GAMEPAD_BUTTON_COUNT, 6); settle();
        h->kb(1);
        for (int b = 0; b < 16; b++)
            for (int k = 0; k < 2; k++) {
                int vk = (nnpad_kb_vk(b) >> (8 * k)) & 0xff;
                if (!vk) continue;
                h->key(vk, 1); h->state(0, &btn, st, &attr); h->key(vk, 0);
                if ((btn & 0xffff) != 1ull << b) { ok = 0; printf("    %s key %d: got %llx\n", g_nnpad_kbn[b], k + 1, (unsigned long long)btn); }
            }
        check(ok && nnpad_kb_vk(2) == VK_LBUTTON && (nnpad_kb_vk(0) & 0xff) == VK_RBUTTON,
              "default keys (controllers.ini as written): each bound key / mouse button gives exactly its Pro bit; punch X = left mouse, kick A = right mouse");
        h->key('W', 1); h->state(0, &btn, st, &attr);
        check(st[0] == 0 && st[1] == 32767 && ((btn >> 17) & 1), "W: left stick full up (and its stick-as-button bit)");
        h->key('D', 1); h->state(0, &btn, st, &attr);
        check(st[0] == 23170 && st[1] == 23170, "W + D: a diagonal of the length of a straight push (0.707, 0.707)");
        h->key('D', 0); h->key(VK_LCONTROL, 1); h->state(0, &btn, st, &attr);
        check(st[0] == 0 && st[1] == 13106 && !((btn >> 17) & 1), "W + walk (left Ctrl): 0.4 of the travel, no stick-as-button bit");
        h->key(VK_LCONTROL, 0); h->key('W', 0);
        h->state(0, &btn, st, &attr); Sleep(20); h->mouse(6, 0); h->state(0, &btn, st, &attr);
        int rx1 = st[2];
        check(st[2] > 3000 && st[2] < 9000 && st[3] == 0, "mouse 6 counts right in ~20 ms: right stick about 0.25 right (1200 counts/s = full)");
        Sleep(20); h->mouse(0, 6); h->state(0, &btn, st, &attr);
        check(st[3] < -3000 && st[3] > -9000 && st[2] == 0, "mouse down: right stick down");
        Sleep(20); h->state(0, &btn, st, &attr);
        check(st[2] == 0 && st[3] == 0, "mouse still: right stick back in the middle");
        SDL_SetJoystickVirtualButton(js[0], SDL_GAMEPAD_BUTTON_EAST, true); h->key('W', 1); h->key(VK_SPACE, 1); settle(); h->state(0, &btn, st, &attr);
        ok = (btn & 0xffff) == 3 && st[1] == 32767;
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFTX, 32767); settle(); h->state(0, &btn, st, &attr);
        ok = ok && st[0] == 32767 && st[1] == 0;
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFTX, 0); settle(); h->state(0, &btn, st, &attr);
        ok = ok && st[0] == 0 && st[1] == 32767;
        check(ok, "pad + keyboard on player 1 together: pad A + Space = A + B; the pad's stick wins while pushed, W again once it is centred");
        SDL_SetJoystickVirtualButton(js[0], SDL_GAMEPAD_BUTTON_EAST, false); h->key('W', 0); h->key(VK_SPACE, 0); settle();
        h->state(0, &btn, st, &attr); Sleep(20); h->mouse(0, -3); h->state(0, &btn, st, &attr);
        ok = st[2] == 0 && st[3] == 0;
        Sleep(20); h->mouse(0, -30); h->state(0, &btn, st, &attr);
        ok = ok && st[3] > 8191;
        Sleep(20); h->mouse(0, -3); h->state(0, &btn, st, &attr);
        check(ok && st[3] > 0, "pad used last: a slow mouse (150 counts/s) leaves the right stick centred; a brisk move steers, and then slow moves do too");
        Sleep(1100);
        write_text(path, "[keyboard]\r\nplayer = none\r\nX = U\r\nZR = MOUSE5, O\r\nWALK = none\r\nmouse_invert_y = on\r\nmouse_sensitivity = 2.0\r\n");
        Sleep(1100); nnpad_poll(1);
        ok = 1;
        h->key('U', 1); h->state(0, &btn, st, &attr); ok = ok && (btn & 0xffff) == 1ull << 2; h->key('U', 0);
        h->key(VK_LBUTTON, 1); h->state(0, &btn, st, &attr); ok = ok && (btn & 0xffff) == 0; h->key(VK_LBUTTON, 0);
        h->key(VK_XBUTTON2, 1); h->state(0, &btn, st, &attr); ok = ok && (btn & 0xffff) == 1ull << 9; h->key(VK_XBUTTON2, 0);
        h->key('O', 1); h->state(0, &btn, st, &attr); ok = ok && (btn & 0xffff) == 1ull << 9; h->key('O', 0);
        h->key('W', 1); h->key(VK_LCONTROL, 1); h->state(0, &btn, st, &attr); ok = ok && st[1] == 32767; h->key('W', 0); h->key(VK_LCONTROL, 0);
        check(ok, "rebound in the file while running: X = U (left mouse no longer punches), ZR = MOUSE5 or O, WALK = none");
        h->state(0, &btn, st, &attr); Sleep(20); h->mouse(6, 6); h->state(0, &btn, st, &attr);
        check(st[3] > 0 && st[2] > rx1 * 3 / 2, "mouse_invert_y = on: mouse down = stick up; mouse_sensitivity = 2: about twice the deflection");
        h->kb(0); h->state(0, &btn, st, &attr);
        check(btn == 0 && st[0] == 0 && st[1] == 0, "keyboard off again: player 1 is the pad alone");
    }

    {
        int ok = 1;
        for (int i = 1; i < 8; i++) { id[i] = vj_make(i, 0x100 + i, 1, 0); settle(); js[i] = SDL_OpenJoystick(id[i]); }
        for (int i = 0; i < 8; i++) if (h->style(i) != 1) ok = 0;
        check(ok, "8 pads attached one after another: players 1..8 all present");
        ok = 1;
        for (int i = 0; i < 8; i++) {
            vj_clear(js[i], SDL_GAMEPAD_BUTTON_COUNT, 6);
            SDL_SetJoystickVirtualButton(js[i], SDL_GAMEPAD_BUTTON_EAST, true);
            settle();
            for (int p = 0; p < 8; p++) { h->state(p, &btn, st, &attr); if ((btn & 1) != (p == i ? 1u : 0u)) ok = 0; }
            SDL_SetJoystickVirtualButton(js[i], SDL_GAMEPAD_BUTTON_EAST, false);
        }
        check(ok, "pad k (attach order) drives exactly player k, no crosstalk between the 8");
        check(g_vj[7].pidx == 7, "player index 7 set on the 8th pad (LED/lightbar slot)");
        SDL_CloseJoystick(js[2]); SDL_DetachVirtualJoystick(id[2]); js[2] = NULL; id[2] = 0; settle();
        check(h->style(2) == 0 && h->style(1) == 1 && h->style(3) == 1, "pad 3 unplugged: only player 3 disappears, the others keep their slots");
        SDL_CloseJoystick(js[5]); SDL_DetachVirtualJoystick(id[5]); settle();
        id[8] = vj_make(8, 0x200, 1, 0); settle(); js[8] = SDL_OpenJoystick(id[8]);
        check(h->style(2) == 1 && h->style(5) == 0, "a NEW pad takes the first free slot (player 3) while player 6 is empty");
        SDL_CloseJoystick(js[8]); SDL_DetachVirtualJoystick(id[8]); settle();
        id[5] = vj_make(5, 0x105, 1, 0); settle(); js[5] = SDL_OpenJoystick(id[5]);
        vj_clear(js[5], SDL_GAMEPAD_BUTTON_COUNT, 6); SDL_SetJoystickVirtualButton(js[5], SDL_GAMEPAD_BUTTON_EAST, true); settle();
        h->state(5, &btn, st, &attr); ok = btn & 1; h->state(2, &btn, st, &attr); ok = ok && !(btn & 1) && h->style(2) == 0;
        SDL_SetJoystickVirtualButton(js[5], SDL_GAMEPAD_BUTTON_EAST, false);
        check(ok, "pad 6 replugged while player 3 is also free: it returns to ITS slot (player 6), not the first free one");
    }

    {
        char text[4096], g5[40];
        SDL_GUIDToString(SDL_GetJoystickGUIDForID(id[0]), g5, sizeof g5);
        vj_clear(js[0], SDL_GAMEPAD_BUTTON_COUNT, 6);
        SDL_SetJoystickVirtualButton(js[0], SDL_GAMEPAD_BUTTON_SOUTH, true); settle(); h->state(0, &btn, st, &attr);
        int before = btn == 1ull << 1;
        snprintf(text, sizeof text,
                 "[general]\r\nlayout = positional\r\ndeadzone = 0.10\r\nswap_confirm = on\r\n[keyboard]\r\nplayer = none\r\n"
                 "[device %s]\r\nlayout = labels\r\nmap.PLUS = north, button14\r\nmap.MINUS = none\r\nmap.Y = none\r\naxis.RX = leftx\r\ninvert.LY = on\r\nrumble = off\r\n", g5);
        Sleep(1100); write_text(path, text); Sleep(1100); nnpad_poll(1);
        h->state(0, &btn, st, &attr);
        check(before && btn == 1ull << 0, "ini edited while running: reloaded within ~1 s; layout=labels turns south (printed A on this pad) into Pro A");
        vj_clear(js[0], SDL_GAMEPAD_BUTTON_COUNT, 6);
        SDL_SetJoystickVirtualButton(js[0], SDL_GAMEPAD_BUTTON_NORTH, true); settle(); h->state(0, &btn, st, &attr);
        check(btn == 1ull << 10, "remap: north -> Plus (map.PLUS); X no longer gets north");
        vj_clear(js[0], SDL_GAMEPAD_BUTTON_COUNT, 6);
        SDL_SetJoystickVirtualButton(js[0], SDL_GAMEPAD_BUTTON_BACK, true); settle(); h->state(0, &btn, st, &attr);
        check(btn == 0, "remap: map.MINUS = none removes the button");
        vj_clear(js[0], SDL_GAMEPAD_BUTTON_COUNT, 6);
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFTX, 32767); settle(); h->state(0, &btn, st, &attr);
        check(st[2] == 32767, "remap: axis.RX = leftx (left stick x drives the Pro right-stick x)");
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFTX, 0);
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFTY, -32768); settle(); h->state(0, &btn, st, &attr);
        check(st[1] == -32767, "remap: invert.LY = on flips the up/down axis");
        int ok = !strcmp(nnpad_menu_swap_setting(), "on") && nnpad_menu_swap_set("off") && !strcmp(nnpad_menu_swap_setting(), "off");
        {
            size_t n = 0; char *t = nnpad_read_file(g_nnpad_cfg.path, &n);
            ok = ok && t && strstr(t, "swap_confirm = off\r\n[keyboard]") && strstr(t, "deadzone = 0.10\r\n");
            free(t);
        }
        check(ok, "swap_confirm read from the ini; set keeps the file's other lines");
        SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_LEFTY, 0);
        h->vibrate(0, 1.0f, 1.0f);
        check(g_vj[0].lo == 0 && g_vj[0].hi == 0, "rumble = off for this device: nothing reaches the pad");
        {
            Dev dd; DevCfg c;
            memset(&dd, 0, sizeof dd); snprintf(dd.guid, sizeof dd.guid, "%s", g5); snprintf(dd.name, sizeof dd.name, "Selftest pad 0");
            nnpad_cfg_init_dev(&c);
            c.map[3][0] = nnpad_src_mk(SK_BTN, SDL_GAMEPAD_BUTTON_EAST, 0); c.map[3][1] = nnpad_src_mk(SK_AXP, 3, 1); c.nmap[3] = 2; c.nmap[0] = 0;
            c.axis[0] = nnpad_src_mk(SK_AXF, SDL_GAMEPAD_AXIS_RIGHTX, 0); c.has_axis[0] = 1; c.inv[0] = 1;
            Sleep(1100); nnpad_write_device(&dd, &c); Sleep(1100); nnpad_poll(1);
            vj_clear(js[0], SDL_GAMEPAD_BUTTON_COUNT, 6);
            SDL_SetJoystickVirtualButton(js[0], SDL_GAMEPAD_BUTTON_EAST, true);
            SDL_SetJoystickVirtualAxis(js[0], SDL_GAMEPAD_AXIS_RIGHTX, 32767); settle(); h->state(0, &btn, st, &attr);
            check((btn & 0xffff) == (1ull << 3) && st[0] == -32767, "--pad-map writer round trip: [device] section written, reloaded; map.Y = east, axis.LX = rightx inverted");
        }
        {
            char names[8][24]; int n;
            vj_clear(js[0], SDL_GAMEPAD_BUTTON_COUNT, 6);
            SDL_SetJoystickVirtualButton(js[0], SDL_GAMEPAD_BUTTON_WEST, true); settle();
            nnpad_lock(); n = nnpad_active_sources(nnpad_dev_of(0), names, 8); nnpad_unlock();
            check(n == 1 && !strcmp(names[0], "west"), "--pad-map / --pad-test source detection names the pressed button (west)");
            vj_clear(js[0], SDL_GAMEPAD_BUTTON_COUNT, 6);
        }
        {
            char g3[40];
            SDL_GUIDToString(SDL_GetJoystickGUIDForID(id[3]), g3, sizeof g3);
            snprintf(text, sizeof text, "[keyboard]\r\nplayer = none\r\n[players]\r\nplayer1 = %s\r\nplayer2 = none\r\n", g3);
            Sleep(1100); write_text(path, text); Sleep(1100); nnpad_poll(1);
            vj_clear(js[3], SDL_GAMEPAD_BUTTON_COUNT, 6);
            SDL_SetJoystickVirtualButton(js[3], SDL_GAMEPAD_BUTTON_EAST, true); settle(); h->state(0, &btn, st, &attr);
            check((btn & 1) == 1 && h->style(1) == 0, "[players]: player1 = <GUID of pad 4> puts that pad on player 1; player2 = none leaves slot 2 empty");
            SDL_SetJoystickVirtualButton(js[3], SDL_GAMEPAD_BUTTON_EAST, false);
        }
    }

    {
        SDL_JoystickID fill = vj_make(12, 0x600, 1, 0), rid;
        SDL_Joystick *rj, *fj;
        int p = -1, raw_has = 0;
        Sleep(1100); write_text(path, "[keyboard]\r\nplayer = none\r\n"); Sleep(1100); nnpad_poll(1);
        settle();
        fj = SDL_OpenJoystick(fill); (void)fj;
        rid = vj_make(10, 0x400, 0, 0);
        rj = SDL_OpenJoystick(rid);
        for (int a = 0; a < 6; a++) SDL_SetJoystickVirtualAxis(rj, a, -32768);
        settle();
        check(rid != 0 && !SDL_IsGamepad(rid), "a virtual joystick of unknown type has NO gamepad mapping");
        for (int i = 0; i < 8; i++) { nnpad_lock(); Dev *d = nnpad_dev_of(i); if (d && !d->gp) raw_has = 1; nnpad_unlock(); }
        check(raw_has == 0, "8 slots full: a 9th device gets no slot and does not disturb the others");
        SDL_CloseJoystick(js[7]); SDL_DetachVirtualJoystick(id[7]); js[7] = NULL; id[7] = 0; settle();
        for (int i = 0; i < 8; i++) { nnpad_lock(); Dev *d = nnpad_dev_of(i); int raw = d && !d->gp; nnpad_unlock(); if (raw) p = i; }
        check(p >= 0, "the unmapped joystick is opened as a plain joystick and gets the free slot");
        if (p >= 0) {
            h->state((uint32_t)p, &btn, st, &attr);
            check(st[0] == 0 && st[1] == 0 && st[2] == 0 && st[3] == 0, "unmapped joystick with every axis resting at -32768 (a mouse receiver): both sticks read centred");
            for (int a = 0; a < 6; a++) SDL_SetJoystickVirtualAxis(rj, a, 0);
            settle(); h->state((uint32_t)p, &btn, st, &attr);
            SDL_SetJoystickVirtualButton(rj, 1, true); settle(); h->state((uint32_t)p, &btn, st, &attr);
            int a = btn == 1ull << 0;
            SDL_SetJoystickVirtualButton(rj, 1, false); SDL_SetJoystickVirtualButton(rj, 0, true); settle(); h->state((uint32_t)p, &btn, st, &attr);
            int b = btn == 1ull << 1;
            SDL_SetJoystickVirtualButton(rj, 0, false); SDL_SetJoystickVirtualHat(rj, 0, SDL_HAT_UP); settle(); h->state((uint32_t)p, &btn, st, &attr);
            int u = btn == 1ull << 13;
            SDL_SetJoystickVirtualHat(rj, 0, SDL_HAT_CENTERED); SDL_SetJoystickVirtualAxis(rj, 0, 32767); settle(); h->state((uint32_t)p, &btn, st, &attr);
            int sx = st[0]; SDL_SetJoystickVirtualAxis(rj, 0, 0); SDL_SetJoystickVirtualAxis(rj, 1, -32768); settle(); h->state((uint32_t)p, &btn, st, &attr);
            int s = sx == 32767 && st[0] == 0 && st[1] == 32767;
            check(a && b && u && s, "fallback default for an unmapped joystick: button1 = A, button0 = B, hat up = d-pad up, axes 0/1 = left stick (y inverted)");
            SDL_SetJoystickVirtualAxis(rj, 0, 0); SDL_SetJoystickVirtualAxis(rj, 1, 0);
        }
        SDL_CloseJoystick(rj); SDL_DetachVirtualJoystick(rid);
    }

    for (int i = 0; i < 8; i++) if (id[i] && js[i]) { SDL_CloseJoystick(js[i]); SDL_DetachVirtualJoystick(id[i]); }
    settle();
    check(h->style(0) == 0 && h->style(7) == 0, "all pads detached: no player present");
    h->test_mode(0);
    printf("pad self-test: %d passed, %d failed\n", g_t_pass, g_t_fail);
    printf("PAD SELFTEST %s (%d/%d)\n", g_t_fail ? "FAILED" : "PASSED", g_t_pass, g_t_pass + g_t_fail);
    return g_t_fail;
}
