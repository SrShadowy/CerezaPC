#pragma once
#include <cstdint>
#include "types.hpp"

namespace cereza {

// Identificadores simbolicos de enderecos guest. Os offsets e a resolucao ficam
// exclusivamente em src/sdk/runtime.cpp: a interface publica nao conhece enderecos
// virtuais do jogo nem detalhes de memoria guest.

enum class GameAddress : u32 {
    TIME_MANAGER = 0,
    CLOCK_OVERRIDE,
    TICK_FREQUENCY,
    MODEL_LOD_SELECTOR,
    MODEL_MANAGER,
    SAVE_MANAGER,
    WORLD_STATE,
    CEREZA_ENTITY,
    CHESHIRE_ENTITY,
    INVENTORY,
    PLAY_TIME,
    MAP_NAME,          // endereco de uma string NUL-terminada com o nome do mapa na guest
    MAP_ID,             // endereco de um u32 com o ID do mapa/area (chave CORE_MAP_NAME_%04d)

    // Escalares descobertos por diff de snapshots com o jogo aberto (Fase 4).
    // Cada endereco e UM valor isolado, nao o ponteiro de uma struct da engine.
    CEREZA_HEALTH,       // f32
    CEREZA_MAGIC,        // f32
    CEREZA_CONDITION,    // u32
    CHESHIRE_STAMINA,    // f32
    CHESHIRE_CONDITION,  // u32
    ITEM_COUNT,          // u32
    COUNT
};

// WORLD_STATE aponta para um u32 de capitulo/fase; MAP_ID para um u32 de area;
// MAP_NAME para uma string. Cada endereco e capturado isoladamente (runtime_capture),
// sem presumir layout de struct da engine. Ver docs/sdk_game_state_analysis.md.

enum class AddressSource : u32 {
    UNKNOWN = 0,
    STATIC_LAYOUT,    // offset conhecido, confirmado por leitura
    SIGNATURE,        // assinatura AOB encontrada no .text
    POINTER_CHAIN,   // resolvido por cadeia de ponteiros
    CAPTURED          // capturado empiricamente com o jogo aberto (QA / hooks)
};

struct AddressRecord {
    u64 vaddr{0};
    AddressSource source{AddressSource::UNKNOWN};
    bool readable{false};
    u8 reserved[3]{};
};

// Ancoras de descoberta (strings e funcoes catalogadas). Um watchpoint ou busca de
// xrefs parte daqui; os offsets de cada uma vivem em src/sdk/game_anchors.hpp.
enum class GameAnchor : u32 {
    CEREZA_CONTROLLER_STR = 0,
    CHESHIRE_BEHAVIOR_STR,
    SAVE_GAMEDATA_STR,
    SAVE_SLOTDATA_STR,
    SAVE_THREAD_FN,
    CHAPTER_NAME_FMT,
    CHAPTER_FMT,
    MAP_NAME_FMT,
    MAP_NAME_COMPOUND,
    DISPLAY_TIME,
    MAGIC_GAUGE_HUD,
    ITEM_LIFE_BEHAVIOR,
    ITEM_MAGIC_BEHAVIOR,
    ITEM_OBTAIN_HUD,
    CONDITION_PRESET,
    COUNT
};

enum class GameSignature : u32 {
    MODEL_LOD_SELECTOR = 0,
    COUNT
};

inline constexpr u32 GAME_ADDRESS_COUNT   = static_cast<u32>(GameAddress::COUNT);
inline constexpr u32 GAME_ANCHOR_COUNT   = static_cast<u32>(GameAnchor::COUNT);
inline constexpr u32 GAME_SIGNATURE_COUNT = static_cast<u32>(GameSignature::COUNT);

namespace sdk {

// Ciclo de vida: resolve os enderecos conhecidos uma unica vez, com o jogo aberto.
// Seguro chamar varias vezes e de varias threads.
[[nodiscard]] bool runtime_initialize() noexcept;
void runtime_reset() noexcept;                         // testes / reinicio controlado
[[nodiscard]] u32 runtime_ready_count() noexcept;
[[nodiscard]] const char* runtime_address_name(GameAddress id) noexcept;

// Resolucao e consulta
[[nodiscard]] u64 runtime_resolve(GameAddress id) noexcept;
[[nodiscard]] AddressRecord runtime_query(GameAddress id) noexcept;
[[nodiscard]] bool runtime_is_ready(GameAddress id) noexcept;

// Captura empirica: registra um endereco descoberto por watchpoint / diff de snapshots.
[[nodiscard]] bool runtime_capture(GameAddress id, u64 guest_vaddr) noexcept;

// Primitivas de descoberta (dependem do jogo aberto para funcionar de fato).
[[nodiscard]] u64 runtime_read_pointer(u64 guest_vaddr) noexcept;
[[nodiscard]] bool runtime_probe(u64 guest_vaddr, u64 size = 4) noexcept;
[[nodiscard]] u64 runtime_anchor(GameAnchor anchor) noexcept;
[[nodiscard]] const char* runtime_anchor_name(GameAnchor anchor) noexcept;
[[nodiscard]] u64 runtime_find_signature(GameSignature sig) noexcept;

} // namespace sdk
} // namespace cereza
