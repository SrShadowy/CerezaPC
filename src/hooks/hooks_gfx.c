/* CerezaPC: Graphics ABI Exports and Native Hooks (Linux First) */
#include <stdlib.h>
#include <string.h>
#include "hooks_common.h"
#include "hooks_gfx.h"
#include "hooks_resolve.h"
#include "../../SDK/cereza_sdk_c.h"

#define MODEL_LOD_GAME    1
#define MODEL_LOD_HIGHEST 2

/* ABI globals imported by runtime (pcmenu.c / options UI). */
DLLEXPORT volatile int game_model_lod;

static void init_model_lod_env(void) {
    if (game_model_lod != 0) {
        return;
    }
    const char *env = getenv("WT_MODEL_LOD");
    game_model_lod = (env != NULL && strcmp(env, "highest") == 0) ? MODEL_LOD_HIGHEST : MODEL_LOD_GAME;
}

/* model_lod (docs/re_notes.md, "LOD de modelos"). The lifter points the calls of the game's model LOD selector here
 * (recomp_eh.py, signature from SDK/symbols.toml); the SDK finds the original and decides the forced level it gets in
 * w6 (graphics/model_lod.hpp: model_lod_forced_level). */
void h_model_lod(Ctx *c) {
    static CerezaGuestFn orig;                 /* the selector runs on parallel jobs: resolved once, then only read */
    CerezaGuestFn fn = __atomic_load_n(&orig, __ATOMIC_ACQUIRE);
    if (fn == NULL) {
        fn = hooks_find_lifted_fn(cereza_sdk_model_lod_selector());
        __atomic_store_n(&orig, fn, __ATOMIC_RELEASE);
    }
    init_model_lod_env();
    c->x[6] = (uint32_t)cereza_sdk_model_lod_forced_level((uint32_t)game_model_lod, (int32_t)c->x[6]);
    if (fn != NULL) {
        fn(c);
    }
}
