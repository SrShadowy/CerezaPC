#pragma once
#include <cstdint>
#include "types.hpp"

namespace cereza::sdk {

// Assinaturas de funções livres públicas de memória (detalhes de guest 100% ocultos)
void set_guest_memory_base(u8* base) noexcept;
[[nodiscard]] bool is_guest_memory_ready() noexcept;
[[nodiscard]] bool is_valid_guest_addr(u64 guest_vaddr) noexcept;
[[nodiscard]] bool read_guest_u32(u64 guest_vaddr, u32& out_val) noexcept;

} // namespace cereza::sdk
