#include "../../SDK/core/memory.hpp"
#include "guest_internal.hpp"
#include <cstring>

namespace cereza::sdk::internal {

extern "C" {
    uint8_t* g_guest_memory_base = nullptr;
}

void set_simulated_guest_base(uint8_t* base) noexcept {
    g_guest_memory_base = base;
}

uint8_t* get_guest_memory_base() noexcept {
    return g_guest_memory_base;
}

bool is_valid_guest_vaddr(uint64_t vaddr) noexcept {
    if (vaddr == 0) {
        return false;
    }
    // Faixa válida do espaço virtual de usuário do Nintendo Switch (AArch64)
    constexpr uint64_t MIN_SWITCH_USER_ADDR = 0x0008000000ULL;
    constexpr uint64_t MAX_SWITCH_USER_ADDR = 0x7FFFFFFFFFULL;
    return (vaddr >= MIN_SWITCH_USER_ADDR) && (vaddr <= MAX_SWITCH_USER_ADDR);
}

void* resolve_guest_raw(uint64_t vaddr) noexcept {
    if (g_guest_memory_base == nullptr || vaddr == 0) {
        return reinterpret_cast<void*>(vaddr);
    }
    return reinterpret_cast<void*>(g_guest_memory_base + vaddr);
}

} // namespace cereza::sdk::internal

namespace cereza::sdk {

void set_guest_memory_base(u8* base) noexcept {
    internal::set_simulated_guest_base(base);
}

bool is_guest_memory_ready() noexcept {
    return internal::get_guest_memory_base() != nullptr;
}

bool is_valid_guest_addr(u64 guest_vaddr) noexcept {
    return internal::is_valid_guest_vaddr(guest_vaddr);
}

bool read_guest_u32(u64 guest_vaddr, u32& out_val) noexcept {
    if (!is_valid_guest_addr(guest_vaddr) && internal::get_guest_memory_base() == nullptr) {
        return false;
    }
    void* host_ptr = internal::resolve_guest_raw(guest_vaddr);
    if (!host_ptr) {
        return false;
    }
    std::memcpy(&out_val, host_ptr, sizeof(u32));
    return true;
}

} // namespace cereza::sdk
