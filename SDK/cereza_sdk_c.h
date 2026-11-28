/* cereza_sdk_c.h — the C entry points of the CerezaPC mini-SDK, for the C side of the port (src/hooks, src/runtime).
 * Each one forwards to the C++ function named beside it (namespace cereza::sdk); the logic, the offsets and the guest
 * addresses stay in src/sdk. Budget: <= 120 lines. */
#ifndef CEREZA_SDK_C_H
#define CEREZA_SDK_C_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* graphics/model_lod.hpp */
int32_t cereza_sdk_model_lod_forced_level(uint32_t game_model_lod, int32_t game_level);   /* model_lod_forced_level */
uint64_t cereza_sdk_model_lod_selector(void);                                              /* find_model_lod_selector */

/* core/time.hpp */
typedef struct CerezaSteadyStep {      /* SteadyFrameStep; start it as {1.0f, 0.0f, 0} */
    float held;
    float candidate;
    uint32_t run;
} CerezaSteadyStep;
typedef struct CerezaTimeProbe {
    float measured_ms;
    float target_period_ms;
    float frame_step;
    float clock_override;
} CerezaTimeProbe;

int cereza_sdk_time_apply_real_step(uint64_t time_manager_vaddr, int fallback_to_one);     /* apply_real_time_frame_step */
int cereza_sdk_time_apply_steady_step(uint64_t time_manager_vaddr, CerezaSteadyStep *state);  /* apply_steady_frame_step */
int cereza_sdk_time_apply_fixed_step(uint64_t time_manager_vaddr, float step);           /* apply_fixed_frame_step */
int cereza_sdk_time_in_30fps_mode(uint32_t fixed_rate_arg, float requested_step);          /* game_in_30fps_mode */
int cereza_sdk_time_clock_override(float *out_value);                                      /* read_game_clock_override */
int cereza_sdk_time_probe(uint64_t time_manager_vaddr, CerezaTimeProbe *out);              /* read_time_probe */

#ifdef __cplusplus
}
#endif

#endif /* CEREZA_SDK_C_H */
