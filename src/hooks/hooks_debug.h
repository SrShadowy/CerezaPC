#ifndef CEREZA_HOOKS_DEBUG_H
#define CEREZA_HOOKS_DEBUG_H

#include <stdint.h>
#include "runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

DLLEXPORT extern volatile int game_presence[4];

void hooks_debug_tick(Ctx *c);
void hooks_debug_pad_menu(void);
void test_witch_time(Ctx *c);
void fps_census(Ctx *c, uint64_t site, uint64_t field, uint64_t v, int code);

#ifdef __cplusplus
}
#endif

#endif /* CEREZA_HOOKS_DEBUG_H */
