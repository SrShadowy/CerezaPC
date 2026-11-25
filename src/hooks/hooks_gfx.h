#ifndef CEREZA_HOOKS_GFX_H
#define CEREZA_HOOKS_GFX_H

#include <stdint.h>
#include "runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

DLLEXPORT extern volatile int game_model_lod;

void h_model_lod(Ctx *c);

#ifdef __cplusplus
}
#endif

#endif /* CEREZA_HOOKS_GFX_H */
