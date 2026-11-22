#ifndef CEREZA_HOOKS_GFX_H
#define CEREZA_HOOKS_GFX_H

#include <stdint.h>
#include "runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct { volatile uint64_t dst, prev; } GameMvPair;

DLLEXPORT extern volatile int game_model_lod;
DLLEXPORT extern volatile int game_fsr_w;
DLLEXPORT extern volatile int game_fsr_h;
DLLEXPORT extern volatile int game_fsr_phases;
DLLEXPORT extern GameMvPair game_mv_pairs[1 << 16];

void h_model_lod(Ctx *c);
void h_res_select(Ctx *c);
void h_gfx_setup(Ctx *c);
void h_camera_perspective(Ctx *c);
void h_camera_fov(Ctx *c);
void h_cam_upload(Ctx *c);
void h_palette_upload(Ctx *c);

#ifdef __cplusplus
}
#endif

#endif /* CEREZA_HOOKS_GFX_H */
