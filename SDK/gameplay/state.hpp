#pragma once
#include <cstdint>
#include "../core/types.hpp"

namespace cereza {

// Retrato do estado de jogo lido de enderecos capturados pela Fase 4
// (tools/qa/state_probe.py -> runtime_capture). Cada endereco e um escalar
// isolado: nenhum layout de struct da engine e presumido. Um campo cujo endereco
// ainda nao foi descoberto fica com o flag valid = false.

struct GameStateSnapshot {
    f32 cereza_health{0.0f};
    f32 magic_gauge{0.0f};
    f32 cheshire_stamina{0.0f};
    u32 cereza_condition{0};
    u32 cheshire_condition{0};
    u32 item_count{0};
    u32 play_time_seconds{0};
    bool health_valid{false};
    bool magic_valid{false};
    bool stamina_valid{false};
    bool cereza_cond_valid{false};
    bool cheshire_cond_valid{false};
    bool items_valid{false};
    bool play_time_valid{false};
    u8 reserved{0};
};

namespace sdk {

// Formatador puro de "horas totais" em HH:MM:SS; nao le memoria guest.
[[nodiscard]] bool format_play_time(u32 seconds, char* out, u64 cap) noexcept;

// Le vida, magia, stamina, condicoes, itens e tempo de jogo dos enderecos capturados.
[[nodiscard]] GameStateSnapshot read_game_state() noexcept;

} // namespace sdk
} // namespace cereza
