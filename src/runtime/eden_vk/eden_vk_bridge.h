/*
 * CerezaPC Eden Vulkan Engine — C Interface Contract
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 120 lines.
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <SDL3/SDL.h>

#include "runtime_abi.h"

typedef void (*ImportFn)(Ctx *c);

#ifdef __cplusplus
extern "C" {
#endif

/* Engine Lifecycle */
int eden_vk_init(SDL_Window *sdl_window);
void eden_vk_shutdown(void);
int eden_vk_is_active(void);

/* Presentation */
void eden_vk_present_texture(uint64_t gpu_addr, int width, int height, int format);

/* NVN API Import Dispatcher */
ImportFn eden_vk_pick(const char *name);

/* Cache Invalidation & GPU Sync */
void eden_vk_notify_cpu_write(uint64_t addr, uint64_t size);
void eden_vk_flush_cache(uint64_t addr, uint64_t size);
void eden_vk_map_memory(uint64_t cpu_addr, uint64_t size);

#ifdef __cplusplus
}
#endif
