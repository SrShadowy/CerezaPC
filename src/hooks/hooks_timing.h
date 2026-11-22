#ifndef CEREZA_HOOKS_TIMING_H
#define CEREZA_HOOKS_TIMING_H

#include <stdint.h>
#include "runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

DLLEXPORT extern volatile int game_cutscene_fps;

void h_fps_mode_set(Ctx *c);
void h_main_pass(Ctx *c);
void h_step_kind(Ctx *c);
void h_frame_clock(Ctx *c);

uint32_t fps_ci(Ctx *c, uint64_t key, uint64_t field, uint32_t wb, int k, int sign);
int fps_cf(Ctx *c, uint64_t key, uint64_t field, float w, int sign);
float fps_fs(Ctx *c, uint64_t key, uint64_t field);
void fps_ease(Ctx *c, int r);
void fps_ease_map(Ctx *c, int r);

#ifdef __cplusplus
}
#endif

#endif /* CEREZA_HOOKS_TIMING_H */
