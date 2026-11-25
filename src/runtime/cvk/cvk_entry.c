/*
 * CerezaPC cvk — engine lifecycle and the NVN entry-point table.
 * Linux First: POSIX / C11. Budget: <= 300 lines (orchestrator).
 *
 * cvk_pick(name) answers the game's nvnDeviceGetProcAddress / nvnBootstrapLoader for every name cvk implements.
 * Names it does not implement fall through (nvn_stub.c) to the shared state/builder helpers of nvn_vk and, after them,
 * to the MISSING report: with renderer = cereza nothing is ever taken from the Eden bridge.
 */
#include <string.h>

#include "cvk.h"
#include "cereza_log.h"

static int g_active;

int cvk_start(void *sdl_window) {
    if (!sdl_window) {
        LOG_E("CVK", "no game window: the engine cannot start");
        return 0;
    }
    /* M1 creates the Vulkan device and the swapchain here. */
    LOG_I("CVK", "cvk engine selected (renderer = cereza); device bring-up is milestone M1");
    g_active = 0;
    return g_active;
}

int cvk_is_active(void) {
    return g_active;
}

typedef struct {
    const char *name;
    ImportFn fn;
} CvkEntry;

/* Filled milestone by milestone (M1 device / queue / window, M2 textures, M3 programs, M4 command buffers ...). */
static const CvkEntry k_entries[] = {
    {NULL, NULL},
};

ImportFn cvk_pick(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; k_entries[i].name; i++) {
        if (strcmp(name, k_entries[i].name) == 0) return k_entries[i].fn;
    }
    return NULL;
}

void cvk_report(FILE *out) {
    if (!out) return;
    fprintf(out, "cvk: %s\n", g_active ? "active" : "not active (renderer = cereza, device not started)");
}
