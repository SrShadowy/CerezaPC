/* CerezaPC nn::hid HLE service orchestrator & Npad coordinator
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 300 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nnhid_internal.h"
#include "hostrt.h"
#include "plat.h"                   /* GetForegroundWindow/GetAsyncKeyState: <windows.h> real no PE, stub no Linux (5.5) */
#include "os_proc.h"               /* os_setenv: _putenv_s no PE, setenv no Linux */
#include "os_sync.h"               /* os_get_pid: GetCurrentProcessId no PE, getpid no Linux */

static volatile int64_t g_sampling;
int64_t nnhid_sampling_inc(void) { return __sync_add_and_fetch(&g_sampling, 1); }
int64_t nnhid_sampling_get(void) { return g_sampling; }

static int g_source[8] = {0, 1, 2, 3, -1, -1, -1, -1};
static int g_keyboard_player = -1, g_hid_ready, g_touch_ready, g_label_layout;
static int g_sdl_pad, g_pad_test, g_used = -1, g_supported_id_count = -1;
static uint32_t g_supported_styles = 0xffffffffu, g_supported_ids[16];
static unsigned char g_kb_test[256];
static int g_kb_test_on;

int nnhid_sdl_on(void) { return g_sdl_pad && !nnhid_x_synth_mode(); }

static void hid_setup(void) {
    if (g_hid_ready) return;
    g_hid_ready = 1;
    nnhid_x_init();
    const char *kb = getenv("WT_KEYBOARD_PLAYER");
    const char *layout = getenv("WT_PAD_LAYOUT");
    const char *backend = getenv("WT_PAD_BACKEND");
    int k = (kb && kb[0]) ? atoi(kb) : 1;
    g_keyboard_player = (k >= 1 && k <= 8) ? k - 1 : -1;
    g_label_layout = layout && !strcmp(layout, "label");
    if (!nnhid_x_synth_mode() && !(backend && strcasecmp(backend, "xinput") == 0)) {
        g_sdl_pad = nnpad_init();
        if (g_sdl_pad) {
            g_keyboard_player = nnpad_keyboard_player();
            printf("nn::hid: pads through SDL3; keyboard = player %d\n", g_keyboard_player + 1);
            return;
        }
        printf("nn::hid: SDL could not start, falling back to XInput\n");
    }
    printf("nn::hid: keyboard = player %d; buttons by %s\n",
           g_keyboard_player + 1, g_label_layout ? "label" : "position");
}

int nnhid_keyboard_ours(void) {
    static int mode = -1;
    static int64_t checked_at = -1;
    static int ours;
    if (g_kb_test_on) return 1;
    if (mode < 0) mode = (getenv("WT_SEQ") || getenv("WT_PLAY")) && !getenv("WT_SEQ_KEYBOARD") ? 0 : 1;
    if (!mode) return 0;
    int64_t samp = nnhid_sampling_get();
    if (checked_at != samp) {
        checked_at = samp;
        void *fg = GetForegroundWindow();
        DWORD pid = 0;
        ours = fg && GetWindowThreadProcessId(fg, &pid) && (pid == os_get_pid());
    }
    return ours;
}

int nnhid_devices_live(void) {
    return nnhid_x_synth_mode() || g_pad_test || nnhid_keyboard_ours();
}

static int scripted_run(void) {
    static int m = -1;
    if (m < 0) m = (getenv("WT_SEQ") || getenv("WT_PLAY") || getenv("WT_PRESS") || getenv("WT_SCRIPT")) != NULL;
    return m;
}

static int id_supported(uint32_t id) {
    if (g_supported_id_count < 0) return 1;
    for (int i = 0; i < g_supported_id_count; i++) if (g_supported_ids[i] == id) return 1;
    return 0;
}

int nnhid_player_connected(uint32_t id) {
    hid_setup();
    if (id > 7 || !(g_supported_styles & STYLE_FULLKEY) || !id_supported(id)) return 0;
    if (nnhid_x_synth_mode() == 1 && id == 0) return nnhid_x_present(g_source[id]);
    if (nnhid_x_synth_mode() == 2 && id == 1) return nnhid_x_present(g_source[id]);
    if (id == 0 && scripted_run()) return 1;
    if ((int)id == g_keyboard_player) return 1;
    if (nnhid_sdl_on()) return nnpad_present((int)id);
    return nnhid_x_present(g_source[id]);
}

int display_mouse_hold(void);
static int kb_down(int vk) {
    if (!vk) return 0;
    if (g_kb_test_on) return g_kb_test[vk & 0xff];
    if ((vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON ||
         vk == VK_XBUTTON1 || vk == VK_XBUTTON2) && display_mouse_hold()) return 0;
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

static int key_for(uint32_t id, int vk, int kbidx) {
    int down = 0;
    if (id == 0) down = nnhid_scripted(vk) || nnhid_script_key(vk) || nnhid_seq_key(vk);
    if (!down && (int)id == g_keyboard_player) {
        int real = nnhid_sdl_on() ? nnpad_kb_vk(kbidx) : vk;
        down = real && nnhid_keyboard_ours() && (kb_down(real & 0xff) || kb_down((real >> 8) & 0xff));
    }
    return down;
}

int nnhid_key(int vk) {
    return nnhid_scripted(vk) || nnhid_script_key(vk) || nnhid_seq_key(vk) ||
           (nnhid_keyboard_ours() && (GetAsyncKeyState(vk) & 0x8000) != 0);
}

static void fill_pad(uint64_t out, uint32_t id, int style_is_fullkey) {
    memset((void *)(uintptr_t)out, 0, 0x28);
    wr64(out, (uint64_t)nnhid_sampling_inc());
    if (id > 7 || !style_is_fullkey) return;
    static long long l1_ticks;
    if (id == 0) {
        nnhid_fight_shot_poll(1);
        if (nnhid_mark_seen("fight")) l1_ticks++;
        nnhid_seq_tick();
    }
    if (!nnhid_player_connected(id)) return;

    static const struct { int vk, bit; } map[] = {
        {'Z', BTN_A}, {'X', BTN_B}, {'C', BTN_X}, {'V', BTN_Y}, {'Q', BTN_L}, {'E', BTN_R},
        {'A', BTN_ZL}, {'S', BTN_ZR}, {VK_RETURN, BTN_PLUS}, {VK_BACK, BTN_MINUS},
        {'J', BTN_LEFT}, {'I', BTN_UP}, {'L', BTN_RIGHT}, {'K', BTN_DOWN},
        {0, BTN_STICK_L}, {0, BTN_STICK_R},
    };
    uint64_t buttons = 0;
    int lx = 0, ly = 0, rx = 0, ry = 0, wired = 1, prompts_used = -1;

    if (!(nnhid_x_synth_mode() == 1 && id == 0) && !(nnhid_x_synth_mode() == 2 && id == 1) &&
        ((int)id == g_keyboard_player || (id == 0 && scripted_run()))) {
        for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
            if (key_for(id, map[i].vk, map[i].bit)) buttons |= 1ull << map[i].bit;
        }
        lx = (key_for(id, VK_RIGHT, 18) - key_for(id, VK_LEFT, 16)) * STICK_MAX;
        ly = (key_for(id, VK_UP, 17) - key_for(id, VK_DOWN, 19)) * STICK_MAX;
        if (nnhid_sdl_on()) {
            rx = (key_for(id, 0, 22) - key_for(id, 0, 20)) * STICK_MAX;
            ry = (key_for(id, 0, 21) - key_for(id, 0, 23)) * STICK_MAX;
        }
        if (lx && ly) { lx = lx * 23170 / STICK_MAX; ly = ly * 23170 / STICK_MAX; }
        if (rx && ry) { rx = rx * 23170 / STICK_MAX; ry = ry * 23170 / STICK_MAX; }
        if ((lx || ly) && key_for(id, 0, 24)) { lx = lx * 2 / 5; ly = ly * 2 / 5; }
        int mx, my;
        if (nnhid_sdl_on() && (int)id == g_keyboard_player && nnhid_mouse_stick(&mx, &my)) {
            if (g_used == 0 && abs(mx) <= STICK_MAX / 4 && abs(my) <= STICK_MAX / 4) mx = my = 0;
            rx += mx; ry += my;
            if (rx > STICK_MAX) rx = STICK_MAX; else if (rx < -STICK_MAX) rx = -STICK_MAX;
            if (ry > STICK_MAX) ry = STICK_MAX; else if (ry < -STICK_MAX) ry = -STICK_MAX;
        }
        if (buttons || lx || ly || abs(rx) > STICK_MAX / 4 || abs(ry) > STICK_MAX / 4) prompts_used = 1;
    }

    if (nnhid_sdl_on()) {
        NnPadState ps;
        if (nnpad_get((int)id, &ps)) {
            wired = ps.wired;
            if (nnhid_devices_live()) {
                if (ps.buttons || abs(ps.lx) > STICK_MAX / 2 || abs(ps.ly) > STICK_MAX / 2 ||
                    abs(ps.rx) > STICK_MAX / 2 || abs(ps.ry) > STICK_MAX / 2) prompts_used = 0;
                buttons |= ps.buttons;
                if (ps.lx || ps.ly) { lx = ps.lx; ly = ps.ly; }
                if (ps.rx || ps.ry || (!rx && !ry)) { rx = ps.rx; ry = ps.ry; }
            }
        }
    } else {
        nnhid_x_read(g_source[id], &buttons, &lx, &ly, &rx, &ry, &wired, g_label_layout);
    }

    if (id == 0) {
        void prompts_tick(void); static int polls;
        int changed = prompts_used >= 0 && prompts_used != g_used;
        if (changed) { g_used = prompts_used; nnpad_prompts_used(g_used); }
        if (changed || !(++polls & 15)) prompts_tick();
        nnhid_record_or_replay(&buttons, &lx, &ly, &rx, &ry);
    }

    if (lx < -STICK_MAX / 2) buttons |= 1ull << BTN_SL_LEFT;
    else if (lx > STICK_MAX / 2) buttons |= 1ull << BTN_SL_RIGHT;
    if (ly > STICK_MAX / 2) buttons |= 1ull << BTN_SL_UP;
    else if (ly < -STICK_MAX / 2) buttons |= 1ull << BTN_SL_DOWN;
    if (rx < -STICK_MAX / 2) buttons |= 1ull << (BTN_SL_LEFT + 4);
    else if (rx > STICK_MAX / 2) buttons |= 1ull << (BTN_SL_RIGHT + 4);
    if (ry > STICK_MAX / 2) buttons |= 1ull << (BTN_SL_UP + 4);
    else if (ry < -STICK_MAX / 2) buttons |= 1ull << (BTN_SL_DOWN + 4);

    wr64(out + 8, nnhid_tick_latch(id, buttons));
    wr32(out + 0x10, (uint32_t)lx); wr32(out + 0x14, (uint32_t)ly);
    wr32(out + 0x18, (uint32_t)rx); wr32(out + 0x1c, (uint32_t)ry);
    wr32(out + 0x20, wired ? 3 : 1);
}
int pcmenu_gate(uint32_t id, uint64_t buttons);
static void pad_gate(uint64_t out, uint32_t id) {
    if (pcmenu_gate(id, rd64(out + 8))) memset((void *)(uintptr_t)(out + 8), 0, 0x18);
}

uint32_t nnhid_menu_pad(void) {
    NnPadState ps;
    return nnhid_sdl_on() && nnhid_devices_live() && nnpad_get(0, &ps) ? (uint32_t)ps.buttons & 0xffff : 0;
}

void nnhid_menu_read(uint64_t *buttons, int *lx, int *ly, int swap_ab) {
    static const struct { int vk, bit; } map[] = {
        {'Z', BTN_A}, {'X', BTN_B}, {'J', BTN_LEFT}, {'I', BTN_UP}, {'L', BTN_RIGHT}, {'K', BTN_DOWN},
        {0, BTN_PLUS}, {0, BTN_MINUS}
    };
    uint64_t b = 0;
    int x = (key_for(0, VK_RIGHT, 18) - key_for(0, VK_LEFT, 16)) * STICK_MAX;
    int y = (key_for(0, VK_UP, 17) - key_for(0, VK_DOWN, 19)) * STICK_MAX;
    NnPadState ps;
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (key_for(0, map[i].vk, map[i].bit)) b |= 1ull << map[i].bit;
    }
    if (nnhid_sdl_on() && nnhid_devices_live() && nnpad_get(0, &ps)) {
        b |= swap_ab ? (ps.buttons & ~3ull) | (ps.buttons & 1) << 1 | (ps.buttons >> 1 & 1) : ps.buttons;
        if (ps.lx || ps.ly) { x = ps.lx; y = ps.ly; }
    }
    *buttons = b; *lx = x; *ly = y;
}

int nnhid_menu_key(int vk) { return nnhid_key(vk); }

static void hid_InitializeNpad(Ctx *c) { (void)c; hid_setup(); }
static void hid_SetSupportedNpadStyleSet(Ctx *c) { g_supported_styles = (uint32_t)A0; }
static void hid_SetSupportedNpadIdType(Ctx *c) {
    int n = A1 > 16 ? 16 : (int)A1;
    for (int i = 0; i < n; i++) g_supported_ids[i] = rd32(A0 + (uint64_t)i * 4);
    g_supported_id_count = n;
}
void hid_GetNpadStyleSet(Ctx *c) { RET(nnhid_player_connected(rd32(A0)) ? STYLE_FULLKEY : 0); }
void hid_GetNpadState_FullKey(Ctx *c) { fill_pad(A0, rd32(A1), 1); pad_gate(A0, rd32(A1)); }
static void hid_GetNpadState_Other(Ctx *c) { fill_pad(A0, rd32(A1), 0); }
void hid_GetPlayerLedPattern(Ctx *c) {
    static const uint8_t led[8] = {1, 3, 7, 15, 9, 5, 13, 6};
    uint32_t id = rd32(A0);
    RET(id < 8 && nnhid_player_connected(id) ? led[id] : 0);
}
static void hid_joycon_only(Ctx *c) { hid_setup(); (void)c; }
static void hid_DisconnectNpad(Ctx *c) {
    uint32_t id = rd32(A0);
    if (id > 7) return;
    if (nnhid_sdl_on()) { nnpad_disconnect((int)id); return; }
    nnhid_x_disconnect(g_source[id]);
}
static void hid_InitializeTouchScreen(Ctx *c) { (void)c; g_touch_ready = 1; }
static void hid_GetTouchScreenState(Ctx *c) {
    memset((void *)(uintptr_t)A0, 0, 0x290);
    wr64(A0, (uint64_t)nnhid_sampling_inc());
}
static void hid_InitializeKeyboard(Ctx *c) { (void)c; }
static void hid_GetKeyboardState(Ctx *c) {
    memset((void *)(uintptr_t)A0, 0, 0x30);
    wr64(A0, (uint64_t)nnhid_sampling_inc());
}

void nnhid_test_set_mode(int on) { g_pad_test = on; if (on) { os_setenv("WT_REC", "/dev/null", 1); hid_setup(); } }
void nnhid_test_set_kb(int on) {
    static int saved = -2;
    if (on && saved == -2) saved = g_keyboard_player;
    memset(g_kb_test, 0, sizeof(g_kb_test));
    g_kb_test_on = on;
    if (on) g_keyboard_player = 0; else if (saved != -2) { g_keyboard_player = saved; saved = -2; }
}
void nnhid_test_key(int vk, int down) { g_kb_test[vk & 0xff] = (unsigned char)(down != 0); }

__attribute__((weak)) int nnhid_pad_selftest(void) { return 0; }

#define H(n) "_ZN2nn3hid" n
static const ImportDef hid_imports[] = {
    {H("18InitializeKeyboardEv"), hid_InitializeKeyboard},
    {H("16GetKeyboardStateEPNS0_13KeyboardStateE"), hid_GetKeyboardState},
    {H("14InitializeNpadEv"), hid_InitializeNpad},
    {H("24SetSupportedNpadStyleSetENS_4util10BitFlagSetILi32ENS0_12NpadStyleTagEEE"), hid_SetSupportedNpadStyleSet},
    {H("22SetSupportedNpadIdTypeEPKjm"), hid_SetSupportedNpadIdType},
    {H("18SetNpadJoyHoldTypeENS0_15NpadJoyHoldTypeE"), hid_joycon_only},
    {H("15GetNpadStyleSetERKj"), hid_GetNpadStyleSet},
    {H("12GetNpadStateEPNS0_16NpadFullKeyStateERKj"), hid_GetNpadState_FullKey},
    {H("12GetNpadStateEPNS0_16NpadJoyDualStateERKj"), hid_GetNpadState_Other},
    {H("12GetNpadStateEPNS0_16NpadJoyLeftStateERKj"), hid_GetNpadState_Other},
    {H("12GetNpadStateEPNS0_17NpadJoyRightStateERKj"), hid_GetNpadState_Other},
    {H("12GetNpadStateEPNS0_17NpadHandheldStateERKj"), hid_GetNpadState_Other},
    {H("21InitializeTouchScreenEv"), hid_InitializeTouchScreen},
    {H("19GetTouchScreenStateILm16EEEvPNS0_16TouchScreenStateIXT_EEE"), hid_GetTouchScreenState},
    {H("21GetSixAxisSensorStateEPNS0_18SixAxisSensorStateERKNS0_19SixAxisSensorHandleE"), hid_GetSixAxisSensorState},
    {H("18StartSixAxisSensorERKNS0_19SixAxisSensorHandleE"), hid_StartSixAxisSensor},
    {H("18SendVibrationValueERKNS0_21VibrationDeviceHandleERKNS0_14VibrationValueE"), hid_SendVibrationValue},
    {H("25InitializeVibrationDeviceERKNS0_21VibrationDeviceHandleE"), hid_InitializeVibrationDevice},
};

void register_hid_imports(void) {
    register_imports(hid_imports, (int)(sizeof(hid_imports) / sizeof(hid_imports[0])));
}
