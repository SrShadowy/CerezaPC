// The C entry points of the mini-SDK (SDK/cereza_sdk_c.h): thin forwards to cereza::sdk, so the C side of the port
// (hooks, runtime) uses the SDK's logic and offsets instead of its own copies.
#include "../../SDK/cereza_sdk_c.h"
#include "../../SDK/core/time.hpp"
#include "../../SDK/graphics/model_lod.hpp"

using namespace cereza;

extern "C" {

int32_t cereza_sdk_model_lod_forced_level(uint32_t game_model_lod, int32_t game_level) {
    return sdk::model_lod_forced_level(sdk::model_detail_from_abi(game_model_lod), game_level);
}

uint64_t cereza_sdk_model_lod_selector(void) {
    return sdk::find_model_lod_selector();
}

int cereza_sdk_time_apply_real_step(uint64_t time_manager_vaddr, int fallback_to_one) {
    return sdk::apply_real_time_frame_step(time_manager_vaddr, fallback_to_one != 0) ? 1 : 0;
}

int cereza_sdk_time_apply_steady_step(uint64_t time_manager_vaddr, CerezaSteadyStep* state) {
    if (state == nullptr) {
        return 0;
    }
    SteadyFrameStep s{state->held, state->candidate, state->run};
    const bool written = sdk::apply_steady_frame_step(time_manager_vaddr, s);
    state->held = s.held;
    state->candidate = s.candidate;
    state->run = s.run;
    return written ? 1 : 0;
}

int cereza_sdk_time_apply_fixed_step(uint64_t time_manager_vaddr, float step) {
    return sdk::apply_fixed_frame_step(time_manager_vaddr, step) ? 1 : 0;
}

int cereza_sdk_time_in_30fps_mode(uint32_t fixed_rate_arg, float requested_step) {
    return sdk::game_in_30fps_mode(fixed_rate_arg, requested_step) ? 1 : 0;
}

int cereza_sdk_time_clock_override(float* out_value) {
    if (out_value == nullptr) {
        return 0;
    }
    return sdk::read_game_clock_override(*out_value) ? 1 : 0;
}

int cereza_sdk_time_probe(uint64_t time_manager_vaddr, CerezaTimeProbe* out) {
    if (out == nullptr) {
        return 0;
    }
    return sdk::read_time_probe(time_manager_vaddr, out->measured_ms, out->target_period_ms,
                                out->frame_step, out->clock_override) ? 1 : 0;
}

} // extern "C"
