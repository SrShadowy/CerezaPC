#pragma once
#include <cstdint>

namespace cereza::sdk::internal {

// Varredura de assinaturas AOB no .text de main. Toda resolucao de endereco guest
// fica em src/sdk/: nenhum detalhe vaza para os headers publicos em SDK/.

[[nodiscard]] bool signature_matches(uint64_t vaddr, const uint32_t* words, uint32_t count) noexcept;

// Tenta o endereco conhecido primeiro; se nao bater, percorre o .text pagina a pagina.
// Retorna 0 quando nao encontra.
[[nodiscard]] uint64_t find_signature_in_text(const uint32_t* words, uint32_t count,
                                               uint64_t hint_vaddr = 0) noexcept;

} // namespace cereza::sdk::internal
