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

// Leituras tipadas de POD. Implementadas com memcpy em src/sdk/memory.cpp, respeitando
// strict-aliasing; nenhum offset ou resolucao de endereco vaza para este header.
[[nodiscard]] bool read_guest_u8(u64 guest_vaddr, u8& out_val) noexcept;
[[nodiscard]] bool read_guest_u16(u64 guest_vaddr, u16& out_val) noexcept;
[[nodiscard]] bool read_guest_u32(u64 guest_vaddr, u32& out_val) noexcept;
[[nodiscard]] bool read_guest_u64(u64 guest_vaddr, u64& out_val) noexcept;
[[nodiscard]] bool read_guest_i32(u64 guest_vaddr, i32& out_val) noexcept;
[[nodiscard]] bool read_guest_f32(u64 guest_vaddr, f32& out_val) noexcept;
[[nodiscard]] bool read_guest_f64(u64 guest_vaddr, f64& out_val) noexcept;

// Ponteiro guest de 64 bits (base de uma cadeia de ponteiros descoberta em runtime).
[[nodiscard]] bool read_guest_ptr(u64 guest_vaddr, u64& out_val) noexcept;

// Blocos e strings delimitadas: a leitura para no NUL ou no limite da capacidade.
[[nodiscard]] bool read_guest_bytes(u64 guest_vaddr, u8* out, u64 size) noexcept;
[[nodiscard]] bool read_guest_cstring(u64 guest_vaddr, char* out, u64 capacity) noexcept;

// Escritas tipadas (uso cirurgico em hooks e testes sinteticos).
[[nodiscard]] bool write_guest_u32(u64 guest_vaddr, u32 val) noexcept;
[[nodiscard]] bool write_guest_u64(u64 guest_vaddr, u64 val) noexcept;
[[nodiscard]] bool write_guest_f32(u64 guest_vaddr, f32 val) noexcept;

} // namespace cereza::sdk
