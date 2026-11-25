#ifndef CEREZA_HOOKS_TIMING_H
#define CEREZA_HOOKS_TIMING_H

#include <stdint.h>
#include "runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

DLLEXPORT extern volatile int game_cutscene_fps;

void h_frame_clock(Ctx *c);

#ifdef __cplusplus
}
#endif

#endif /* CEREZA_HOOKS_TIMING_H */
