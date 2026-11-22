/* CerezaPC: Thin Exception Handling & Landing-Pad Resume Shim (Linux First)
 * Delegates domain overrides and hooks to modular units in src/hooks/. */
#include "game_shim.c"
#include "hooks_common.h"
#include "hooks_input.h"
#include "hooks_timing.h"
#include "hooks_debug.h"
#include "hooks_geo.h"
#include "hooks_gfx.h"
#include "hooks_ui.h"

typedef struct {
    uint64_t lp;
    void (*fn)(Ctx *, uint64_t);
} NroResume;

extern const NroResume resume_table_main[];
extern const int resume_count_main;

static void (*host_catch_call)(Ctx *, void (*)(Ctx *, uint64_t));

void nro_catch_call(Ctx *c, void (*body)(Ctx *, uint64_t)) {
    if (host_catch_call) {
        host_catch_call(c, body);
    }
}

DLLEXPORT void game_eh_bind(void (*catch_call)(Ctx *, void (*)(Ctx *, uint64_t)), const NroResume **table, int *count) {
    host_catch_call = catch_call;
    *table = resume_table_main;
    *count = resume_count_main;
}
