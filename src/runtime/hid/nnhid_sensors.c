/* CerezaPC nn::hid SixAxis motion sensors & vibration subsystem
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 350 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "nnhid_internal.h"

static inline uint64_t sensors_time_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
}

static struct {
    int ever;
    int connected;
    int started;
    uint64_t since;
    int64_t base;
    int64_t last;
} g_six[8];

static int g_seven_ready;
static int g_gc_test_mounted;
static uint64_t g_gc_erm[8];

void hid_GetSixAxisSensorState(Ctx *c) {
    uint64_t o = A0;
    uint32_t handle = rd32(A1);
    uint32_t kind = handle & 0xff;
    uint32_t id = (handle >> 8) & 0xff;
    float f;

    if ((kind != 3 && kind != 8) || id > 7) return;

    if (nnhid_player_connected(id)) {
        uint64_t now = sensors_time_ms();
        if (!g_six[id].connected) {
            g_six[id].connected = 1;
            g_six[id].since = now;
            g_six[id].base = g_six[id].last;
        }
        g_six[id].last = g_six[id].base + 1 + (int64_t)((now - g_six[id].since) / 5);
        g_six[id].ever = 1;
    } else {
        g_six[id].connected = 0;
    }

    if (!g_six[id].ever) return;

    memset((void *)(uintptr_t)o, 0, 0x60);
    wr64(o, 5000000); /* delta time 5ms, ns */
    wr64(o + 8, (uint64_t)g_six[id].last);

    {
        NnPadState ps;
        if (nnhid_sdl_on() && nnpad_get((int)id, &ps) && ps.has_motion) {
            memcpy((void *)(uintptr_t)(o + 0x10), ps.accel, 12);
            memcpy((void *)(uintptr_t)(o + 0x1c), ps.gyro, 12);
        } else {
            f = -1.0f;
            memcpy((void *)(uintptr_t)(o + 0x18), &f, 4); /* z gravity at rest */
        }
    }

    f = 1.0f;
    memcpy((void *)(uintptr_t)(o + 0x34), &f, 4);
    memcpy((void *)(uintptr_t)(o + 0x44), &f, 4);
    memcpy((void *)(uintptr_t)(o + 0x54), &f, 4);
    wr32(o + 0x58, 1); /* connected */
}

void hid_StartSixAxisSensor(Ctx *c) {
    uint32_t handle = rd32(A0);
    uint32_t id = (handle >> 8) & 0xff;
    uint32_t dev = (handle >> 16) & 0xff;

    if (!(id < 8 || id == 0x10 || id == 0x20) || dev > 2) {
        guest_trap("nn::hid::StartSixAxisSensor with an invalid handle", c->x[30] - 4);
    }
    if (id < 8) g_six[id].started = 1;
}

void hid_IsSixAxisSensorAtRest(Ctx *c) {
    uint32_t handle = rd32(A0);
    uint32_t id = (handle >> 8) & 0xff;
    uint32_t dev = (handle >> 16) & 0xff;

    if (!(id < 8 || id == 0x10 || id == 0x20) || dev > 2) {
        guest_trap("nn::hid::IsSixAxisSensorAtRest with an invalid handle", c->x[30] - 4);
    }

    if (nnhid_sdl_on() && id < 8) {
        NnPadState ps;
        if (nnpad_get((int)id, &ps) && ps.has_motion) {
            float total = fabsf(ps.gyro[0]) + fabsf(ps.gyro[1]) + fabsf(ps.gyro[2]);
            RET(total < 0.02f);
            return;
        }
    }
    RET(1);
}

void hid_InitializeSevenSixAxisSensor(Ctx *c) {
    (void)c;
    g_seven_ready = 1;
}

void hid_IsSevenSixAxisSensorAtRest(Ctx *c) {
    if (!g_seven_ready) {
        guest_trap("nn::hid::IsSevenSixAxisSensorAtRest before InitializeSevenSixAxisSensor", c->x[30] - 4);
    }
    RET(1);
}

/* Vibration handling */
static struct {
    float v[4];
    int set;
} g_vib[8][2];

static const float g_vib_default[4] = {0.0f, 160.0f, 0.0f, 320.0f};

static int vib_slot(uint32_t handle, uint32_t *id, uint32_t *dev) {
    *id = (handle >> 8) & 0xff;
    *dev = (handle >> 16) & 0xff;
    return ((handle & 0xff) == 3 && *id < 8 && *dev < 2);
}

void nnhid_vib_apply(uint32_t id) {
    if (nnhid_sdl_on()) {
        float lo = 0, hi = 0;
        for (int d = 0; d < 2; d++) {
            if (g_vib[id][d].set) {
                if (g_vib[id][d].v[0] > lo) lo = g_vib[id][d].v[0];
                if (g_vib[id][d].v[2] > hi) hi = g_vib[id][d].v[2];
            }
        }
        if (!nnhid_devices_live()) lo = hi = 0;
        nnpad_rumble((int)id, lo, hi);
        return;
    }

    if (id < 4) {
        float low = 0, high = 0;
        for (int d = 0; d < 2; d++) {
            if (g_vib[id][d].set) {
                if (g_vib[id][d].v[0] > low) low = g_vib[id][d].v[0];
                if (g_vib[id][d].v[2] > high) high = g_vib[id][d].v[2];
            }
        }
        if (!nnhid_devices_live()) low = high = 0;
        uint16_t l = (uint16_t)(low >= 1.0f ? 65535 : (low <= 0 ? 0 : (int)(low * 65535.0f)));
        uint16_t r = (uint16_t)(high >= 1.0f ? 65535 : (high <= 0 ? 0 : (int)(high * 65535.0f)));
        nnhid_x_set_vib((int)id, l, r);
    }
}

void hid_InitializeVibrationDevice(Ctx *c) {
    uint32_t id, dev;
    if (vib_slot(rd32(A0), &id, &dev)) {
        memcpy(g_vib[id][dev].v, g_vib_default, sizeof(g_vib_default));
        g_vib[id][dev].set = 1;
    }
}

void hid_SendVibrationValue(Ctx *c) {
    uint32_t id, dev;
    if (!vib_slot(rd32(A0), &id, &dev)) return;
    memcpy(g_vib[id][dev].v, (void *)(uintptr_t)A1, 16);
    g_vib[id][dev].set = 1;
    nnhid_vib_apply(id);
}

void hid_GetActualVibrationValue(Ctx *c) {
    uint32_t id, dev;
    const float *v = g_vib_default;
    if (vib_slot(rd32(A1), &id, &dev) && g_vib[id][dev].set && nnhid_player_connected(id)) {
        v = g_vib[id][dev].v;
    }
    memcpy((void *)(uintptr_t)A0, v, 16);
}

static int gc_handle_check(Ctx *c, uint32_t handle, const char *what) {
    uint32_t style = handle & 0xff;
    uint32_t id = (handle >> 8) & 0xff;
    uint32_t dev = (handle >> 16) & 0xff;
    if (!((style >= 3 && style <= 8) || style == 13 || style == 32 || style == 33) ||
        !(id < 8 || id == 0x10 || id == 0x20) || dev > 2) {
        guest_trap(what, c->x[30] - 4);
    }
    return (style == 8 && id == 7 && g_gc_test_mounted);
}

void hid_SendVibrationGcErmCommand(Ctx *c) {
    uint32_t handle = rd32(A0);
    uint32_t id = (handle >> 8) & 0xff;
    uint64_t command = rd64(A1);

    if (!gc_handle_check(c, handle, "nn::hid::SendVibrationGcErmCommand with an invalid handle")) return;
    if (command > 2) return;
    g_gc_erm[id] = command;

    if (id < 4) {
        uint16_t v = (command == 1 && nnhid_devices_live()) ? 65535 : 0;
        nnhid_x_set_vib((int)id, v, v);
    }
}

void hid_GetActualVibrationGcErmCommand(Ctx *c) {
    uint32_t handle = rd32(A1);
    uint32_t id = (handle >> 8) & 0xff;
    uint64_t out = A0;
    int mounted = gc_handle_check(c, handle, "nn::hid::GetActualVibrationGcErmCommand with an invalid handle");
    wr64(out, mounted ? g_gc_erm[id] : 0);
}
