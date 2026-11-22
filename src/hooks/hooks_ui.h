#ifndef CEREZA_HOOKS_UI_H
#define CEREZA_HOOKS_UI_H

#include <stdint.h>
#include "runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

DLLEXPORT extern volatile int game_hud_centre;
DLLEXPORT extern volatile int game_opt_five;

float hooks_aspect_want(void);

void h_screen_docked(Ctx *c);
void h_screen_handheld(Ctx *c);
void h_screen_w(Ctx *c);
void h_target_w(Ctx *c);
void h_target_h(Ctx *c);
void h_clip_cmd(Ctx *c);
void h_ui_ortho(Ctx *c);
uint32_t wt_ui_w_bits(void);
uint32_t wt_ui_h_bits(void);
void h_capture_quad(Ctx *c);
void h_gauss_quad(Ctx *c);
void h_ui_pos(Ctx *c);
void h_ui_w(Ctx *c);
void h_ui_h(Ctx *c);
void wt_ui_mark(Ctx *c, int x, int y);
void h_aim_pos(Ctx *c);
void h_ui_element(Ctx *c);

void h_ui_file(Ctx *c);
void h_tabs_ctor(Ctx *c);
void h_tabs_dtor(Ctx *c);
void h_tabs_select(Ctx *c);
void h_options_list(Ctx *c);

#ifdef __cplusplus
}
#endif

#endif /* CEREZA_HOOKS_UI_H */
