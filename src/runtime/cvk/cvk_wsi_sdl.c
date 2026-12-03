/*
 * CerezaPC cvk — window-system integration on SDL3 (Linux, macOS): the game window is an SDL_Window *.
 * Windows: cvk_wsi_win32.c. Contract: cvk_wsi.h.
 */
#ifndef _WIN32
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include "cvk_wsi.h"
#include "cereza_log.h"

const char *const *cvk_wsi_instance_extensions(uint32_t *count) {
    Uint32 n = 0;
    const char *const *exts = SDL_Vulkan_GetInstanceExtensions(&n);
    if (!exts) {
        LOG_E("CVK", "SDL gives no Vulkan instance extensions: %s", SDL_GetError());
        return NULL;
    }
    *count = n;
    return exts;
}

int cvk_wsi_create_surface(void *window, VkInstance inst, VkSurfaceKHR *out) {
    if (!SDL_Vulkan_CreateSurface((SDL_Window *)window, inst, NULL, out)) {
        LOG_E("CVK", "SDL_Vulkan_CreateSurface failed: %s", SDL_GetError());
        return 0;
    }
    return 1;
}

void cvk_wsi_size_in_pixels(void *window, int *w, int *h) {
    SDL_GetWindowSizeInPixels((SDL_Window *)window, w, h);
}

const char *cvk_wsi_video_driver(void) {
    return SDL_GetCurrentVideoDriver();
}
#endif
