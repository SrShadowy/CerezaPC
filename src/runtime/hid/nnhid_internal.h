/* CerezaPC nn::hid internal subsystem contract
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 120 lines. */
#ifndef CEREZA_NNHID_INTERNAL_H
#define CEREZA_NNHID_INTERNAL_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdio.h>
#include "runtime.h"
#include "nnpad.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define RET(v) (c->x[0] = (uint64_t)(v))

#define STYLE_FULLKEY 1u
#define STICK_MAX 32767

enum {
    BTN_A = 0, BTN_B, BTN_X, BTN_Y, BTN_STICK_L, BTN_STICK_R,
    BTN_L, BTN_R, BTN_ZL, BTN_ZR, BTN_PLUS, BTN_MINUS,
    BTN_LEFT, BTN_UP, BTN_RIGHT, BTN_DOWN,
    BTN_SL_LEFT, BTN_SL_UP, BTN_SL_RIGHT, BTN_SL_DOWN
};

#ifndef VK_LBUTTON
#define VK_LBUTTON 0x01
#define VK_RBUTTON 0x02
#define VK_MBUTTON 0x04
#define VK_XBUTTON1 0x05
#define VK_XBUTTON2 0x06
#define VK_BACK 0x08
#define VK_RETURN 0x0D
#define VK_ESCAPE 0x1B
#define VK_SPACE 0x20
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_F1 0x70
#endif

#ifndef _WIN32
void *GetForegroundWindow(void);
uint32_t GetWindowThreadProcessId(void *h, uint32_t *pid);
int16_t GetAsyncKeyState(int vk);
#endif

int64_t nnhid_sampling_inc(void);
uint64_t nnhid_tick_latch(uint32_t id, uint64_t buttons);  /* nnhid_tick.c: WT_INT_STEP */
int64_t nnhid_sampling_get(void);
int     nnhid_devices_live(void);
int     nnhid_sdl_on(void);
int     nnhid_player_connected(uint32_t id);
int     nnhid_key(int vk);
int     nnhid_keyboard_ours(void);
int     nnhid_mouse_stick(int *ox, int *oy);

/* Scripting & Replay (nnhid_script.c / nnhid_replay.c) */
int     nnhid_scripted(int vk);
int     nnhid_script_key(int vk);
int     nnhid_seq_key(int vk);
void    nnhid_seq_tick(void);
int     nnhid_mark_seen(const char *what);
int     nnhid_frame_draws_seen(void);
void    nnhid_record_or_replay(uint64_t *buttons, int *lx, int *ly, int *rx, int *ry);
void    nnhid_fight_shot_poll(int ticks);
int64_t nnhid_seq_polls(void);

/* XInput Fallback & Synthetic Pad (nnhid_xinput.c) */
void nnhid_x_init(void);
int  nnhid_x_present(int slot);
int  nnhid_x_read(int slot, uint64_t *buttons, int *lx, int *ly, int *rx, int *ry, int *wired, int label_layout);
void nnhid_x_disconnect(int slot);
void nnhid_x_set_vib(int slot, uint16_t left, uint16_t right);
int  nnhid_x_synth_mode(void);
void nnhid_x_set_synth_mode(int mode);

/* Sensors & Vibration (nnhid_sensors.c) */
void hid_GetSixAxisSensorState(Ctx *c);
void hid_StartSixAxisSensor(Ctx *c);
void hid_IsSixAxisSensorAtRest(Ctx *c);
void hid_IsSevenSixAxisSensorAtRest(Ctx *c);
void hid_InitializeSevenSixAxisSensor(Ctx *c);
void hid_InitializeVibrationDevice(Ctx *c);
void hid_SendVibrationValue(Ctx *c);
void hid_GetActualVibrationValue(Ctx *c);
void hid_SendVibrationGcErmCommand(Ctx *c);
void hid_GetActualVibrationGcErmCommand(Ctx *c);
void nnhid_vib_apply(uint32_t id);

/* Npad state access for selftests */
void hid_GetNpadStyleSet(Ctx *c);
void hid_GetNpadState_FullKey(Ctx *c);
void hid_GetPlayerLedPattern(Ctx *c);
void nnhid_test_set_mode(int on);
void nnhid_test_set_kb(int on);
void nnhid_test_key(int vk, int down);
void nnhid_test_mouse_mode(int on);
void nnhid_test_mouse(int dx, int dy);

#endif /* CEREZA_NNHID_INTERNAL_H */
