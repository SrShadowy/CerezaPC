/* CerezaPC: HUD placement ABI export (Linux First) */
#include "hooks_common.h"
#include "hooks_ui.h"

/* ABI global toggled live by runtime/pcmenu.c (HUD layout option). */
DLLEXPORT volatile int game_hud_centre = -1;
