#pragma once
#include <cstdint>
#include "offsets.hpp"

namespace cereza::sdk::internal {

// Ancoras de descoberta: enderecos virtuais relativos a main (strings de formatacao /
// localizacao e uma funcao). Sao METADADOS, nao codigo do jogo: o catalogo gerado e
// SDK/symbols.toml [sdk.state_anchors], produzido por tools/qa/extract_symbols.py
// a partir do main.elf local. tools/qa/anchors_sync.py valida esta copia contra ele.
// vaddr = offset de arquivo - 0x1000 (docs/re_notes.md; confirmado no boot_trace).
// Nao sao offsets de estado: servem de ponto de partida para xrefs/watchpoints com
// o jogo aberto (docs/sdk_game_state_analysis.md, secoes 2.2 e 6).

inline constexpr uint64_t ANCHOR_CEREZA_CONTROLLER_STR = 0x19bb832ULL;
inline constexpr uint64_t ANCHOR_CHESHIRE_BEHAVIOR_STR  = 0x19bb9e9ULL;
inline constexpr uint64_t ANCHOR_SAVE_GAMEDATA_STR      = 0x19bdedfULL;
inline constexpr uint64_t ANCHOR_SAVE_SLOTDATA_STR     = 0x19e4c4eULL;
inline constexpr uint64_t ANCHOR_SAVE_THREAD_FN         = 0x153f890ULL;

inline constexpr uint64_t ANCHOR_CHAPTER_NAME_FMT      = 0x19cbbebULL;  // "CORE_CHAPTER_NAME_%02d"
inline constexpr uint64_t ANCHOR_CHAPTER_FMT          = 0x19e1a5eULL;  // "CORE_CHAPTER_%02d"
inline constexpr uint64_t ANCHOR_CHAPTER_100           = 0x19e4a06ULL;
inline constexpr uint64_t ANCHOR_MAP_NAME_FMT          = 0x19d1eb7ULL;  // "CORE_MAP_NAME_%04d"
inline constexpr uint64_t ANCHOR_MAP_NAME_COMPOUND     = 0x19eb3f6ULL;  // "CORE_MAP_NAME_%02d%02d"
inline constexpr uint64_t ANCHOR_MAP_RUB_FMT          = 0x19ecdd4ULL;
inline constexpr uint64_t ANCHOR_CHAPTER_RUB_FMT      = 0x19ecdebULL;
inline constexpr uint64_t ANCHOR_CULLING_AREA_NAME     = 0x19d66f2ULL;
inline constexpr uint64_t ANCHOR_CULLING_AREA_LOWER    = 0x19ec740ULL;
inline constexpr uint64_t ANCHOR_DISPLAY_TIME          = 0x19d9ccfULL;

inline constexpr uint64_t ANCHOR_MAGIC_GAUGE_HUD       = 0x19c1b93ULL;
inline constexpr uint64_t ANCHOR_ITEM_LIFE_BEHAVIOR    = 0x19c0244ULL;
inline constexpr uint64_t ANCHOR_ITEM_MAGIC_BEHAVIOR   = 0x19c1c08ULL;
inline constexpr uint64_t ANCHOR_ITEM_OBTAIN_HUD      = 0x19c26acULL;
inline constexpr uint64_t ANCHOR_CONDITION_PRESET      = 0x19bd3dfULL;

} // namespace cereza::sdk::internal
