/*
 * CerezaPC cvk — the project's own NVN -> Vulkan 1.3 graphics engine (public contract).
 * Linux First: POSIX / C11. Budget: <= 120 lines.
 *
 * Selected with `renderer = cereza` in config/graphics.ini (gfx_options()->renderer == GFX_RENDERER_CEREZA).
 * While it is being built the Eden bridge (renderer = vulkan) stays the default and the reference to compare against;
 * it is removed once cvk matches it (plan: ~/.claude/plans/jolly-soaring-sky.md, milestones M0..M8).
 *
 * Design rules taken from the bugs already solved (each one is a regression test for cvk):
 *   1. storage buffers are sized from the game's descriptor in c0 (graphics 0x110 + 0x100 * hw stage, compute 0x310);
 *   2. what compute writes is visible to the next GPU reader (barrier) and to the CPU when it reads (copy back);
 *   3. a depth-stencil texture sampled in NVN STENCIL mode is a stencil view (fog mask: texelFetch(..).x & 16);
 *   4. every viewport is flipped (y + h, -h) and NVN's winding is used as is (no culled scene);
 *   5. one image per guest address with views of it: render target and texture agree on block height and size;
 *   6. CPU writes to guest memory are found with the kernel write watch (GetWriteWatch over userfaultfd).
 */
#ifndef CEREZA_CVK_H
#define CEREZA_CVK_H

#include <stdint.h>
#include <stdio.h>

#include "runtime.h"
#include "hostrt.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Starts the engine on the game window (an SDL_Window *). Returns 1 when the device is up. */
int cvk_start(void *sdl_window);

/* 1 once cvk_start succeeded. */
int cvk_is_active(void);

/* The implementation of an NVN entry point by name, or NULL when cvk has none (the caller reports it as MISSING). */
ImportFn cvk_pick(const char *name);

/* One summary line for the end-of-run report. */
void cvk_report(FILE *out);

#ifdef __cplusplus
}
#endif

#endif /* CEREZA_CVK_H */
