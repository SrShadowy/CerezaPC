#pragma once
#include <cstdint>

namespace cereza::sdk::internal {

// Contrato comum de layout guest. Somente constantes compartilhadas por TODAS as unidades
// ficam aqui: os offsets de cada dominio vivem no .cpp (ou header interno) que os usa, para que
// alterar um offset recompile apenas aquela unidade de traducao (Regra 3 do AGENTS.md).

inline constexpr uint64_t GUEST_MAIN_MODULE_BASE = 0x7100000000ULL;
inline constexpr uint64_t GUEST_SDK_MODULE_BASE  = 0x7500000000ULL;

// Tamanho do .text de main (docs/re_notes.md, secao 2). Usado pela varredura de assinaturas.
inline constexpr uint64_t MAIN_TEXT_SIZE = 0x1583f70ULL;

} // namespace cereza::sdk::internal
