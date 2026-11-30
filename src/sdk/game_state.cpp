#include "../../SDK/gameplay/state.hpp"
#include "../../SDK/core/runtime.hpp"
#include "../../SDK/core/memory.hpp"
#include <cstdio>

namespace cereza::sdk {

bool format_play_time(u32 seconds, char* out, u64 cap) noexcept {
    if (out == nullptr || cap == 0) {
        return false;
    }
    const u32 hours = seconds / 3600u;
    const u32 minutes = (seconds % 3600u) / 60u;
    const u32 secs = seconds % 60u;
    const int written = std::snprintf(out, static_cast<size_t>(cap),
                                      "%02u:%02u:%02u", hours, minutes, secs);
    return written > 0 && static_cast<u64>(written) < cap;
}

GameStateSnapshot read_game_state() noexcept {
    GameStateSnapshot snapshot{};

    const u64 health_addr = runtime_resolve(GameAddress::CEREZA_HEALTH);
    if (health_addr != 0 && read_guest_f32(health_addr, snapshot.cereza_health)) {
        snapshot.health_valid = true;
    }

    const u64 magic_addr = runtime_resolve(GameAddress::CEREZA_MAGIC);
    if (magic_addr != 0 && read_guest_f32(magic_addr, snapshot.magic_gauge)) {
        snapshot.magic_valid = true;
    }

    const u64 stamina_addr = runtime_resolve(GameAddress::CHESHIRE_STAMINA);
    if (stamina_addr != 0 && read_guest_f32(stamina_addr, snapshot.cheshire_stamina)) {
        snapshot.stamina_valid = true;
    }

    const u64 cereza_cond_addr = runtime_resolve(GameAddress::CEREZA_CONDITION);
    if (cereza_cond_addr != 0 && read_guest_u32(cereza_cond_addr, snapshot.cereza_condition)) {
        snapshot.cereza_cond_valid = true;
    }

    const u64 cheshire_cond_addr = runtime_resolve(GameAddress::CHESHIRE_CONDITION);
    if (cheshire_cond_addr != 0 && read_guest_u32(cheshire_cond_addr, snapshot.cheshire_condition)) {
        snapshot.cheshire_cond_valid = true;
    }

    const u64 items_addr = runtime_resolve(GameAddress::ITEM_COUNT);
    if (items_addr != 0 && read_guest_u32(items_addr, snapshot.item_count)) {
        snapshot.items_valid = true;
    }

    const u64 play_time_addr = runtime_resolve(GameAddress::PLAY_TIME);
    if (play_time_addr != 0 && read_guest_u32(play_time_addr, snapshot.play_time_seconds)) {
        snapshot.play_time_valid = true;
    }

    return snapshot;
}

} // namespace cereza::sdk
