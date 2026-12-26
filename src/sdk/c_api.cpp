// The C entry points of the mini-SDK (SDK/cereza_sdk_c.h): thin forwards to cereza::sdk, so the C side of the port
// (hooks, runtime) uses the SDK's logic and offsets instead of its own copies.
#include "../../SDK/cereza_sdk_c.h"
#include "../../SDK/core/time.hpp"
#include "../../SDK/core/runtime.hpp"
#include "../../SDK/core/probe.hpp"
#include "../../SDK/gameplay/world.hpp"
#include "../../SDK/gameplay/state.hpp"
#include "../../SDK/graphics/model_lod.hpp"
#include "../../SDK/storage/saves.hpp"
#include "infos_export.hpp"
#include <cstring>

using namespace cereza;

static_assert(sizeof(CerezaWorldSnapshot) == sizeof(WorldSnapshot),
              "CerezaWorldSnapshot (C) e WorldSnapshot (C++) devem ter o mesmo layout");
static_assert(sizeof(CerezaGameStateSnapshot) == sizeof(GameStateSnapshot),
              "CerezaGameStateSnapshot (C) e GameStateSnapshot (C++) devem ter o mesmo layout");

extern "C" {

int32_t cereza_sdk_model_lod_forced_level(uint32_t game_model_lod, int32_t game_level) {
    return sdk::model_lod_forced_level(sdk::model_detail_from_abi(game_model_lod), game_level);
}

uint64_t cereza_sdk_model_lod_selector(void) {
    return sdk::find_model_lod_selector();
}

int cereza_sdk_time_apply_real_step(uint64_t time_manager_vaddr, int fallback_to_one, float requested_step) {
    return sdk::apply_real_time_frame_step(time_manager_vaddr, fallback_to_one != 0, requested_step) ? 1 : 0;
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

int cereza_sdk_runtime_init(void) {
    return sdk::runtime_initialize() ? 1 : 0;
}

void cereza_sdk_runtime_reset(void) {
    sdk::runtime_reset();
}

uint64_t cereza_sdk_runtime_resolve(uint32_t address_id) {
    return sdk::runtime_resolve(static_cast<GameAddress>(address_id));
}

int cereza_sdk_runtime_ready(uint32_t address_id) {
    return sdk::runtime_is_ready(static_cast<GameAddress>(address_id)) ? 1 : 0;
}

int cereza_sdk_runtime_capture(uint32_t address_id, uint64_t guest_vaddr) {
    return sdk::runtime_capture(static_cast<GameAddress>(address_id), guest_vaddr) ? 1 : 0;
}

uint64_t cereza_sdk_runtime_read_pointer(uint64_t guest_vaddr) {
    return sdk::runtime_read_pointer(guest_vaddr);
}

int cereza_sdk_runtime_probe(uint64_t guest_vaddr, uint64_t size) {
    return sdk::runtime_probe(guest_vaddr, size) ? 1 : 0;
}

uint64_t cereza_sdk_runtime_anchor(uint32_t anchor_id) {
    return sdk::runtime_anchor(static_cast<GameAnchor>(anchor_id));
}

uint64_t cereza_sdk_runtime_find_signature(uint32_t signature_id) {
    return sdk::runtime_find_signature(static_cast<GameSignature>(signature_id));
}

uint32_t cereza_sdk_save_count(const char* save_dir) {
    return sdk::storage_count_slots(save_dir);
}

int cereza_sdk_save_area_name(const char* save_dir, uint32_t slot, char* out, uint32_t cap) {
    if (out == nullptr || cap == 0) {
        return 0;
    }
    SaveSlotSummary summary{};
    if (!sdk::storage_read_slot_summary(save_dir, slot, summary)) {
        return 0;
    }
    uint32_t n = 0;
    while (n + 1 < cap && summary.area_name[n] != '\0') {
        out[n] = summary.area_name[n];
        ++n;
    }
    out[n] = '\0';
    return 1;
}

int cereza_sdk_world_read(CerezaWorldSnapshot* out) {
    if (out == nullptr) {
        return 0;
    }
    const WorldSnapshot snapshot = sdk::read_world_state();
    std::memcpy(out, &snapshot, sizeof(snapshot));
    return 1;
}

int cereza_sdk_world_map_key(uint32_t map_id, char* out, uint32_t cap) {
    return sdk::format_map_key(map_id, out, cap) ? 1 : 0;
}

int cereza_sdk_world_chapter_key(uint32_t chapter, char* out, uint32_t cap) {
    return sdk::format_chapter_key(chapter, out, cap) ? 1 : 0;
}

int cereza_sdk_game_state_read(CerezaGameStateSnapshot* out) {
    if (out == nullptr) {
        return 0;
    }
    const GameStateSnapshot snapshot = sdk::read_game_state();
    std::memcpy(out, &snapshot, sizeof(snapshot));
    return 1;
}

int cereza_sdk_game_state_play_time(uint32_t seconds, char* out, uint32_t cap) {
    return sdk::format_play_time(seconds, out, cap) ? 1 : 0;
}

uint64_t cereza_sdk_probe_dump(const char* path, uint64_t guest_vaddr, uint64_t size) {
    return sdk::probe_dump_region(path, guest_vaddr, size);
}

int cereza_sdk_infos_write(const char* path) {
    return sdk::write_infos(path) ? 1 : 0;
}

void cereza_sdk_infos_tick(void) {
    sdk::infos_tick();
}

} // extern "C"
