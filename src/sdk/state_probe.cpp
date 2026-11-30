#include "../../SDK/core/probe.hpp"
#include "../../SDK/core/memory.hpp"
#include <cstdio>

namespace cereza::sdk {

namespace {

constexpr u64 GUEST_PAGE = 0x1000ULL;
constexpr u8 MAGIC[6] = {'C', 'Z', 'S', 'P', '1', '\n'};

// Buffer estatico: zero alocacao dinamica, mesmo varrendo dezenas de MiB (Regra 5.4).
alignas(8) u8 g_page_buffer[GUEST_PAGE]{};

} // namespace

u64 probe_dump_region(const char* path, u64 guest_vaddr, u64 size) noexcept {
    if (path == nullptr || path[0] == '\0' || size == 0) {
        return 0;
    }
    const u64 end = guest_vaddr + size;
    if (end < guest_vaddr) {
        return 0;
    }

    std::FILE* out = std::fopen(path, "wb");
    if (out == nullptr) {
        return 0;
    }
    if (std::fwrite(MAGIC, 1, sizeof MAGIC, out) != sizeof MAGIC) {
        std::fclose(out);
        return 0;
    }

    u64 pages = 0;
    const u64 begin = guest_vaddr & ~(GUEST_PAGE - 1ULL);
    for (u64 page = begin; page < end; page += GUEST_PAGE) {
        if (!read_guest_bytes(page, g_page_buffer, GUEST_PAGE)) {
            continue;                       // pagina nao mapeada: simplesmente ausente do snapshot
        }
        u8 header[8]{};
        for (u32 i = 0; i < 8; ++i) {
            header[i] = static_cast<u8>((page >> (8 * i)) & 0xFFu);
        }
        if (std::fwrite(header, 1, sizeof header, out) != sizeof header) {
            break;
        }
        if (std::fwrite(g_page_buffer, 1, GUEST_PAGE, out) != GUEST_PAGE) {
            break;
        }
        ++pages;
    }

    std::fclose(out);
    return pages;
}

} // namespace cereza::sdk
