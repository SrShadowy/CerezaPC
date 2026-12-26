#include "../../SDK/cereza_sdk_c.h"
#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>

void run_c_api_tests(uint64_t sim_tm_vaddr, float expected_clock_override) {
    assert(cereza_sdk_model_lod_forced_level(1U, -1) == -1);
    assert(cereza_sdk_model_lod_forced_level(2U, -1) == 0);
    assert(cereza_sdk_model_lod_forced_level(2U, 2) == 2);
    assert(cereza_sdk_model_lod_selector() != 0ULL);

    assert(cereza_sdk_time_in_30fps_mode(0U, 2.0f) == 1);
    assert(cereza_sdk_time_in_30fps_mode(0U, 1.0f) == 0);

    assert(cereza_sdk_time_apply_real_step(sim_tm_vaddr, 0, 0.0f) == 1);
    assert(cereza_sdk_time_apply_steady_step(sim_tm_vaddr, NULL) == 0);

    CerezaSteadyStep steady = {1.0f, 0.0f, 0U};
    assert(cereza_sdk_time_apply_steady_step(sim_tm_vaddr, &steady) == 1);
    assert(fabsf(steady.held - 1.0f) < 1e-4f);

    assert(cereza_sdk_time_apply_fixed_step(sim_tm_vaddr, 1.5f) == 1);

    assert(cereza_sdk_time_clock_override(NULL) == 0);
    float clock_override = 0.0f;
    assert(cereza_sdk_time_clock_override(&clock_override) == 1);
    assert(fabsf(clock_override - expected_clock_override) < 1e-4f);

    assert(cereza_sdk_time_probe(sim_tm_vaddr, NULL) == 0);
    CerezaTimeProbe probe = {0};
    assert(cereza_sdk_time_probe(sim_tm_vaddr, &probe) == 1);
    assert(fabsf(probe.frame_step - 1.5f) < 1e-4f);
    assert(fabsf(probe.clock_override - expected_clock_override) < 1e-4f);

    printf("  ✅ Ponte C11 do mini-SDK (SDK/cereza_sdk_c.h) validada com sucesso.\n");
}
