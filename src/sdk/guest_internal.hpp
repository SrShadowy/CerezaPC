#pragma once
#include <cstdint>
#include <type_traits>
#include "offsets.hpp"

namespace cereza::sdk::internal {

extern "C" {
    extern uint8_t* g_guest_memory_base;
}

void set_simulated_guest_base(uint8_t* base) noexcept;
[[nodiscard]] uint8_t* get_guest_memory_base() noexcept;
[[nodiscard]] bool is_valid_guest_vaddr(uint64_t vaddr) noexcept;
[[nodiscard]] bool is_guest_range_accessible(uint64_t vaddr, uint64_t size) noexcept;
[[nodiscard]] void* resolve_guest_raw(uint64_t vaddr) noexcept;
[[nodiscard]] void* resolve_guest_range(uint64_t vaddr, uint64_t size) noexcept;

void register_guest_region(uint64_t guest_vaddr, uint8_t* host_ptr, uint64_t size) noexcept;
void reset_guest_regions() noexcept;

template <typename T>
[[nodiscard]] inline T* resolve_guest_ptr(uint64_t vaddr) noexcept {
    return reinterpret_cast<T*>(resolve_guest_raw(vaddr));
}

template <typename T>
[[nodiscard]] inline T* resolve_main_offset(uint64_t offset) noexcept {
    return resolve_guest_ptr<T>(GUEST_MAIN_MODULE_BASE + offset);
}

template <typename T>
[[nodiscard]] inline T* resolve_sdk_offset(uint64_t offset) noexcept {
    return resolve_guest_ptr<T>(GUEST_SDK_MODULE_BASE + offset);
}

} // namespace cereza::sdk::internal
