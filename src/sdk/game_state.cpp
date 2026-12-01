#include "../../SDK/gameplay/state.hpp"
#include "../../SDK/core/runtime.hpp"
#include "../../SDK/core/memory.hpp"
#include <cstdio>

namespace cereza::sdk {

namespace {

// O jogo usa -1 (0xFFFFFFFF) como "campo ainda nao inicializado" nos contadores de
// estado; observado em 0x71050c1eb4 no boot da rota de dano. Nao e um valor valido.
bool read_state_u32(u64 vaddr, u32& out) noexcept {
    if (!read_guest_u32(vaddr, out)) {
        return false;
    }
    return out != 0xFFFFFFFFu;
}

} // namespace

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

    // shortcut: os campos de vitalidade descobertos empiricamente em 2026-11-30
    // (rota de dano) sao inteiros u32, nao floats. Ler como u32 e converter para
    // o f32 do snapshot; se um campo float for confirmado depois, parametrizar o
    // tipo por endereço em CEREZA_STATE_ADDRS.
    const u64 health_addr = runtime_resolve(GameAddress::CEREZA_HEALTH);
    u32 health_raw = 0;
    if (health_addr != 0 && read_state_u32(health_addr, health_raw)) {
        snapshot.cereza_health = static_cast<f32>(health_raw);
        snapshot.health_valid = true;
    }

    const u64 magic_addr = runtime_resolve(GameAddress::CEREZA_MAGIC);
    u32 magic_raw = 0;
    if (magic_addr != 0 && read_state_u32(magic_addr, magic_raw)) {
        snapshot.magic_gauge = static_cast<f32>(magic_raw);
        snapshot.magic_valid = true;
    }

    const u64 stamina_addr = runtime_resolve(GameAddress::CHESHIRE_STAMINA);
    u32 stamina_raw = 0;
    if (stamina_addr != 0 && read_state_u32(stamina_addr, stamina_raw)) {
        snapshot.cheshire_stamina = static_cast<f32>(stamina_raw);
        snapshot.stamina_valid = true;
    }

    const u64 cereza_cond_addr = runtime_resolve(GameAddress::CEREZA_CONDITION);
    if (cereza_cond_addr != 0 && read_state_u32(cereza_cond_addr, snapshot.cereza_condition)) {
        snapshot.cereza_cond_valid = true;
    }

    const u64 cheshire_cond_addr = runtime_resolve(GameAddress::CHESHIRE_CONDITION);
    if (cheshire_cond_addr != 0 && read_state_u32(cheshire_cond_addr, snapshot.cheshire_condition)) {
        snapshot.cheshire_cond_valid = true;
    }

    const u64 items_addr = runtime_resolve(GameAddress::ITEM_COUNT);
    if (items_addr != 0 && read_state_u32(items_addr, snapshot.item_count)) {
        snapshot.items_valid = true;
    }

    const u64 play_time_addr = runtime_resolve(GameAddress::PLAY_TIME);
    if (play_time_addr != 0 && read_state_u32(play_time_addr, snapshot.play_time_seconds)) {
        snapshot.play_time_valid = true;
    }

    return snapshot;
}

} // namespace cereza::sdk
