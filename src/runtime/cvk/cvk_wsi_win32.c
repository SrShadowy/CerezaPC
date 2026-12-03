/*
 * CerezaPC cvk — window-system integration on Win32: the game window is the HWND display_win32.c makes (its own
 * window thread and message loop), so SDL's video subsystem is not involved. The surface comes from
 * VK_KHR_win32_surface, which vulkan-1.dll exports. Linux / macOS: cvk_wsi_sdl.c. Contract: cvk_wsi.h.
 */
#ifdef _WIN32
#include <windows.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_win32.h>

#include "cvk_wsi.h"
#include "cereza_log.h"

const char *const *cvk_wsi_instance_extensions(uint32_t *count) {
    static const char *const exts[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    *count = 2;
    return exts;
}

int cvk_wsi_create_surface(void *window, VkInstance inst, VkSurfaceKHR *out) {
    VkWin32SurfaceCreateInfoKHR ci = {
        .sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,
        .hinstance = GetModuleHandleA(NULL),
        .hwnd = (HWND)window,
    };
    VkResult r = vkCreateWin32SurfaceKHR(inst, &ci, NULL, out);
    if (r != VK_SUCCESS) {
        LOG_E("CVK", "vkCreateWin32SurfaceKHR failed (VkResult %d)", (int)r);
        return 0;
    }
    return 1;
}

void cvk_wsi_size_in_pixels(void *window, int *w, int *h) {
    RECT r;
    if (window && GetClientRect((HWND)window, &r)) {      /* the client area, in pixels (the process is DPI aware) */
        *w = r.right - r.left;
        *h = r.bottom - r.top;
    }
}

const char *cvk_wsi_video_driver(void) {
    return "windows";
}
#endif
