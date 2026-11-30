#pragma once
#include <cstdint>
#include "types.hpp"

namespace cereza::sdk {

// Snapshot numerico para descoberta empirica (Fase 4). Escreve em `path` um arquivo
// CZSP1: para cada pagina legivel de 4 KiB, um u64 little-endian com o endereco
// absoluto seguido de 4096 bytes. `tools/qa/state_probe.py` le e compara dois dumps.
// Nenhum endereco/offset do jogo vaza para este header: a faixa e fornecida por quem chama.
// Uso exclusivo em QA; nao faz parte do caminho quente do frame.
[[nodiscard]] u64 probe_dump_region(const char* path, u64 guest_vaddr, u64 size) noexcept;

} // namespace cereza::sdk
