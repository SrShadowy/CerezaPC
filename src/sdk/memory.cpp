#include "../../SDK/core/memory.hpp"
#include "guest_internal.hpp"
#include <array>
#include <cstring>

#if defined(__linux__)
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace cereza::sdk::internal {

namespace {

struct GuestRegion {
    uint64_t guest_vaddr{0};
    uint8_t* host_ptr{nullptr};
    uint64_t size{0};
};

constexpr size_t MAX_GUEST_REGIONS = 16;
std::array<GuestRegion, MAX_GUEST_REGIONS> g_regions{};
size_t g_region_count = 0;

constexpr uint64_t MIN_SWITCH_USER_ADDR = 0x0008000000ULL;
constexpr uint64_t MAX_SWITCH_USER_ADDR = 0x7FFFFFFFFFULL;

bool check_host_pages_mapped(const void* ptr, uint64_t size) noexcept {
    if (ptr == nullptr || size == 0) {
        return false;
    }
#if defined(__linux__)
    const long raw_page = sysconf(_SC_PAGESIZE);
    const uintptr_t page_size = (raw_page > 0) ? static_cast<uintptr_t>(raw_page) : 4096U;
    const uintptr_t start = reinterpret_cast<uintptr_t>(ptr);
    const uintptr_t end = start + static_cast<uintptr_t>(size);
    if (end < start) {
        return false;
    }
    const uintptr_t page_begin = start & ~(page_size - 1U);
    const uintptr_t page_end = (end + page_size - 1U) & ~(page_size - 1U);
    const size_t num_pages = (page_end - page_begin) / page_size;
    if (num_pages == 0 || num_pages > 64) {
        return false;
    }
    unsigned char vec[64]{};
    return mincore(reinterpret_cast<void*>(page_begin), num_pages * page_size, vec) == 0;
#else
    (void)size;
    return true;
#endif
}

template <typename T>
bool read_guest_pod(uint64_t guest_vaddr, T& out_val) noexcept {
    const void* host_ptr = resolve_guest_range(guest_vaddr, sizeof(T));
    if (host_ptr == nullptr) {
        return false;
    }
    std::memcpy(&out_val, host_ptr, sizeof(T));
    return true;
}

template <typename T>
bool write_guest_pod(uint64_t guest_vaddr, T val) noexcept {
    void* host_ptr = resolve_guest_range(guest_vaddr, sizeof(T));
    if (host_ptr == nullptr) {
        return false;
    }
    std::memcpy(host_ptr, &val, sizeof(T));
    return true;
}

} // namespace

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
    return (vaddr >= MIN_SWITCH_USER_ADDR) && (vaddr <= MAX_SWITCH_USER_ADDR);
}

void register_guest_region(uint64_t guest_vaddr, uint8_t* host_ptr, uint64_t size) noexcept {
    if (host_ptr == nullptr || size == 0) {
        return;
    }
    for (size_t i = 0; i < g_region_count; ++i) {
        if (g_regions[i].guest_vaddr == guest_vaddr) {
            g_regions[i].host_ptr = host_ptr;
            g_regions[i].size = size;
            return;
        }
    }
    if (g_region_count < MAX_GUEST_REGIONS) {
        g_regions[g_region_count++] = GuestRegion{guest_vaddr, host_ptr, size};
    }
}

void reset_guest_regions() noexcept {
    g_region_count = 0;
}

void* resolve_guest_raw(uint64_t vaddr) noexcept {
    return resolve_guest_range(vaddr, 1);
}

void* resolve_guest_range(uint64_t vaddr, uint64_t size) noexcept {
    if (vaddr == 0 || size == 0) {
        return nullptr;
    }
    if (vaddr + size < vaddr) {
        return nullptr;
    }

    for (size_t i = 0; i < g_region_count; ++i) {
        const GuestRegion& reg = g_regions[i];
        if (vaddr >= reg.guest_vaddr) {
            const uint64_t off = vaddr - reg.guest_vaddr;
            if (off <= reg.size && size <= (reg.size - off)) {
                return reg.host_ptr + off;
            }
        }
    }

    if (g_guest_memory_base != nullptr) {
        if (vaddr < MIN_SWITCH_USER_ADDR) {
            return g_guest_memory_base + vaddr;
        }
        return nullptr;
    }

    if (!is_valid_guest_vaddr(vaddr)) {
        return nullptr;
    }

    void* direct_ptr = reinterpret_cast<void*>(vaddr);
    if (!check_host_pages_mapped(direct_ptr, size)) {
        return nullptr;
    }
    return direct_ptr;
}

bool is_guest_range_accessible(uint64_t vaddr, uint64_t size) noexcept {
    return resolve_guest_range(vaddr, size) != nullptr;
}

} // namespace cereza::sdk::internal

namespace cereza::sdk {

void set_guest_memory_base(u8* base) noexcept {
    internal::set_simulated_guest_base(base);
}

bool is_guest_memory_ready() noexcept {
    if (internal::get_guest_memory_base() != nullptr) {
        return true;
    }
    // Pronto quando a imagem do jogo esta mapeada na base de main. Nao depende de
    // nenhum offset de dominio, para nao acoplar este modulo ao de tempo (Regra 2).
    return internal::is_guest_range_accessible(internal::GUEST_MAIN_MODULE_BASE, sizeof(u32));
}

bool is_valid_guest_addr(u64 guest_vaddr) noexcept {
    return internal::is_valid_guest_vaddr(guest_vaddr);
}

bool is_guest_addr_readable(u64 guest_vaddr, u64 size) noexcept {
    return internal::is_guest_range_accessible(guest_vaddr, size);
}

void map_guest_region(u64 guest_vaddr, u8* host_ptr, u64 size) noexcept {
    internal::register_guest_region(guest_vaddr, host_ptr, size);
}

void clear_guest_regions() noexcept {
    internal::reset_guest_regions();
}

bool read_guest_u8(u64 guest_vaddr, u8& out_val) noexcept {
    return internal::read_guest_pod<u8>(guest_vaddr, out_val);
}

bool read_guest_u16(u64 guest_vaddr, u16& out_val) noexcept {
    return internal::read_guest_pod<u16>(guest_vaddr, out_val);
}

bool read_guest_u32(u64 guest_vaddr, u32& out_val) noexcept {
    return internal::read_guest_pod<u32>(guest_vaddr, out_val);
}

bool read_guest_u64(u64 guest_vaddr, u64& out_val) noexcept {
    return internal::read_guest_pod<u64>(guest_vaddr, out_val);
}

bool read_guest_i32(u64 guest_vaddr, i32& out_val) noexcept {
    return internal::read_guest_pod<i32>(guest_vaddr, out_val);
}

bool read_guest_f32(u64 guest_vaddr, f32& out_val) noexcept {
    return internal::read_guest_pod<f32>(guest_vaddr, out_val);
}

bool read_guest_f64(u64 guest_vaddr, f64& out_val) noexcept {
    return internal::read_guest_pod<f64>(guest_vaddr, out_val);
}

bool read_guest_ptr(u64 guest_vaddr, u64& out_val) noexcept {
    return internal::read_guest_pod<u64>(guest_vaddr, out_val);
}

bool read_guest_bytes(u64 guest_vaddr, u8* out, u64 size) noexcept {
    if (out == nullptr || size == 0) {
        return false;
    }
    const void* src = internal::resolve_guest_range(guest_vaddr, size);
    if (src == nullptr) {
        return false;
    }
    std::memcpy(out, src, static_cast<size_t>(size));
    return true;
}

bool read_guest_cstring(u64 guest_vaddr, char* out, u64 capacity) noexcept {
    if (out == nullptr || capacity == 0) {
        return false;
    }
    out[0] = '\0';
    for (u64 i = 0; i + 1 < capacity; ++i) {
        u8 c = 0;
        if (!internal::read_guest_pod<u8>(guest_vaddr + i, c)) {
            return false;
        }
        out[i] = static_cast<char>(c);
        if (c == 0) {
            return true;
        }
    }
    out[capacity - 1] = '\0';
    return true;
}

bool write_guest_u32(u64 guest_vaddr, u32 val) noexcept {
    return internal::write_guest_pod<u32>(guest_vaddr, val);
}

bool write_guest_u64(u64 guest_vaddr, u64 val) noexcept {
    return internal::write_guest_pod<u64>(guest_vaddr, val);
}

bool write_guest_f32(u64 guest_vaddr, f32 val) noexcept {
    return internal::write_guest_pod<f32>(guest_vaddr, val);
}

} // namespace cereza::sdk