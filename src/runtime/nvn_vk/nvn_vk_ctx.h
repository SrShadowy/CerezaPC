/*
 * CerezaPC NVN Vulkan 1.3 Backend — Subsystem Contract
 * Budget: <= 120 lines. Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include "runtime.h"
#include "hostrt.h"
#include "tex_decode.h"

enum {
    K_NVN_TEX   = 0x5854564e,
    K_NVN_PROG  = 0x5250564e,
    K_NVN_CMD   = 0x4443564e,
    K_NVN_WIN   = 0x4e57564e,
    K_NVN_QUEUE = 0x5551564e,
    K_NVN_SYNC  = 0x5953564e,
    K_NVN_DEV   = 0x5645444e,
    K_NVN_SMP   = 0x504d534e
};

typedef struct NvnVkTexture {
    int width, height, depth, levels, format, target, flags;
    uint64_t pool, offset;
    uint8_t *guest_mem;
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    VkFormat vk_format;
    VkImageLayout current_layout;
    uint32_t upload_gen;
} NvnVkTexture;

typedef struct NvnVkSampler {
    VkSampler sampler;
    int min_filter, mag_filter, wrap_s, wrap_t, wrap_r;
} NvnVkSampler;

typedef struct NvnVkWindow {
    int count, interval, active_index;
    NvnVkTexture *textures[8];
} NvnVkWindow;

typedef struct NvnVkCmdBuf {
    VkCommandBuffer cmd;
    int recording;
    NvnVkTexture *bound_rt;
} NvnVkCmdBuf;

typedef struct NvnVkSync {
    VkFence fence;
    int signaled;
} NvnVkSync;

typedef struct NvnVkContext {
    VkInstance instance;
    VkPhysicalDevice phys_device;
    VkDevice device;
    VkQueue graphics_queue;
    uint32_t queue_family;
    VkSurfaceKHR surface;
    VkSwapchainKHR swapchain;
    VkExtent2D swap_extent;
    VkFormat swap_format;
    uint32_t swap_count;
    VkImage swap_images[8];
    VkImageView swap_views[8];
    VkCommandPool cmd_pool;
    VkCommandBuffer present_cmd;
    VkSemaphore sem_image_avail, sem_render_done;
    VkFence present_fence;
    VkBuffer staging_buf;
    VkDeviceMemory staging_mem;
    void *staging_mapped;
    size_t staging_size;
    SDL_Window *sdl_window;
    int initialized, dynamic_rendering_supported, sync2_supported;
} NvnVkContext;

extern NvnVkContext g_nvn_vk;

/* Core lifecycle */
int nvn_vk_device_init(SDL_Window *window);
void nvn_vk_device_shutdown(void);
void nvn_vk_start(void *hwnd);
void nvn_vk_report(FILE *out);
unsigned nvn_vk_held_ms(void);
void nvn_vk_memory_written(uint64_t addr, uint64_t size);

/* Swapchain & Presentation */
int nvn_vk_swapchain_init(int width, int height);
void nvn_vk_swapchain_destroy(void);
void nvn_vk_present_texture(NvnVkWindow *win, int tex_idx);

/* Textures & Images */
int nvn_vk_tex_init(NvnVkTexture *tex);
void nvn_vk_tex_upload(NvnVkTexture *tex);
void nvn_vk_tex_destroy(NvnVkTexture *tex);
VkFormat nvn_vk_map_format(int nvn_format);
int nvn_vk_sampler_init(NvnVkSampler *smp);
void nvn_vk_sampler_destroy(NvnVkSampler *smp);

/* Commands & Pipeline */
void nvn_vk_cmd_begin(NvnVkCmdBuf *c);
void nvn_vk_cmd_end(NvnVkCmdBuf *c);
void nvn_vk_cmd_set_render_targets(NvnVkCmdBuf *c, NvnVkTexture *rt);
void nvn_vk_cmd_clear_color(NvnVkCmdBuf *c, float r, float g, float b, float a);
void nvn_vk_cmd_submit(NvnVkCmdBuf *c);
ImportFn nvn_vk_pick(const char *name);
ImportFn nvn_vk_pick_cmd(const char *name);
