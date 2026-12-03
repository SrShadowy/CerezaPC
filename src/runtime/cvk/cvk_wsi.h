/*
 * CerezaPC cvk — window-system integration: what the engine needs from the game window, per platform.
 *   cvk_wsi_sdl.c    Linux / macOS: the window is an SDL_Window * (display_sdl_window.c)
 *   cvk_wsi_win32.c  Windows: the window is a Win32 HWND (display_win32.c); VK_KHR_win32_surface, no SDL video
 * Exactly one of the two is compiled (each is guarded by _WIN32 as a whole).
 */
#ifndef CVK_WSI_H
#define CVK_WSI_H

#include <stdint.h>
#include <vulkan/vulkan.h>

/* the instance extensions a surface on this window needs; NULL (logged) when the platform gives none */
const char *const *cvk_wsi_instance_extensions(uint32_t *count);
/* a surface on the window; 1 = made (a failure is logged) */
int cvk_wsi_create_surface(void *window, VkInstance inst, VkSurfaceKHR *out);
/* the window's client size in pixels; *w and *h are left as they are when it cannot be read */
void cvk_wsi_size_in_pixels(void *window, int *w, int *h);
/* the video driver's name ("wayland", "x11", "cocoa", "windows"), NULL when not known */
const char *cvk_wsi_video_driver(void);

#endif
