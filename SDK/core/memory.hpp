#pragma once
#include <cstdint>
#include <type_traits>
#include "types.hpp"

namespace cereza::memory {

inline constexpr u64 MAIN_MODULE_BASE = 0x7100000000ULL;
inline constexpr u64 SDK_MODULE_BASE  = 0x7500000000ULL;

extern "C" {
    extern u8* g_guest_memory_base;
}

template <typename T>
[[nodiscard]] inline T* resolve_guest_ptr(u64 guest_vaddr) noexcept {
    if (g_guest_memory_base == nullptr || guest_vaddr == 0) {
        return reinterpret_cast<T*>(guest_vaddr);
    }
    return reinterpret_cast<T*>(g_guest_memory_base + guest_vaddr);
}

template <typename T>
[[nodiscard]] inline T* resolve_main_offset(u64 offset) noexcept {
    return resolve_guest_ptr<T>(MAIN_MODULE_BASE + offset);
}

template <typename T>
[[nodiscard]] inline T* resolve_sdk_offset(u64 offset) noexcept {
    return resolve_guest_ptr<T>(SDK_MODULE_BASE + offset);
}

template <typename T>
class GMemPtr {
public:
    constexpr GMemPtr() noexcept : m_vaddr(0) {}
    constexpr explicit GMemPtr(u64 vaddr) noexcept : m_vaddr(vaddr) {}

    [[nodiscard]] T* get() const noexcept {
        return resolve_guest_ptr<T>(m_vaddr);
    }

    [[nodiscard]] T* operator->() const noexcept {
        return get();
    }

    [[nodiscard]] T& operator*() const noexcept {
        return *get();
    }

    [[nodiscard]] constexpr u64 vaddr() const noexcept {
        return m_vaddr;
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return m_vaddr != 0;
    }

private:
    u64 m_vaddr{0};
};

} // namespace cereza::memory
