#pragma once
#include <cstdint>
#include "types.hpp"

namespace cereza::sdk {

// Assinaturas de funções livres públicas de memória (detalhes de guest 100% ocultos)
void set_guest_memory_base(u8* base) noexcept;
[[nodiscard]] bool is_guest_memory_ready() noexcept;
[[nodiscard]] bool is_valid_guest_addr(u64 guest_vaddr) noexcept;
[[nodiscard]] bool is_guest_addr_readable(u64 guest_vaddr, u64 size = 4) noexcept;

void map_guest_region(u64 guest_vaddr, u8* host_ptr, u64 size) noexcept;
void clear_guest_regions() noexcept;

[[nodiscard]] bool read_guest_u32(u64 guest_vaddr, u32& out_val) noexcept;
[[nodiscard]] bool read_guest_u64(u64 guest_vaddr, u64& out_val) noexcept;
[[nodiscard]] bool read_guest_f32(u64 guest_vaddr, f32& out_val) noexcept;
[[nodiscard]] bool write_guest_f32(u64 guest_vaddr, f32 val) noexcept;

} // namespace cereza::sdk
