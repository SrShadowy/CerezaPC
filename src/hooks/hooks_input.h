#ifndef CEREZA_HOOKS_INPUT_H
#define CEREZA_HOOKS_INPUT_H

#include <stdint.h>
#include "runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

DLLEXPORT extern uint8_t game_rebind[2][16];
DLLEXPORT extern uint8_t game_rebind_on[2];
DLLEXPORT extern volatile int game_rebind_live;

void h_rebind_pads(Ctx *c);
void h_rebind_menu_pads(Ctx *c);
void h_prompt_number(Ctx *c);
void h_action_mask(Ctx *c);
void h_control_type(Ctx *c);
void h_text_symbol(Ctx *c);

#ifdef __cplusplus
}
#endif

#endif /* CEREZA_HOOKS_INPUT_H */
