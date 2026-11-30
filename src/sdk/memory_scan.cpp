#include "memory_scan.hpp"
#include "guest_internal.hpp"
#include "offsets.hpp"
#include <cstring>

namespace cereza::sdk::internal {

namespace {

constexpr uint64_t GUEST_PAGE = 0x1000ULL;

} // namespace

bool signature_matches(uint64_t vaddr, const uint32_t* words, uint32_t count) noexcept {
    if (words == nullptr || count == 0) {
        return false;
    }
    const uint64_t bytes = static_cast<uint64_t>(count) * sizeof(uint32_t);
    const void* code = resolve_guest_range(vaddr, bytes);
    if (code == nullptr) {
        return false;
    }
    return std::memcmp(code, words, static_cast<size_t>(bytes)) == 0;
}

uint64_t find_signature_in_text(const uint32_t* words, uint32_t count, uint64_t hint_vaddr) noexcept {
    if (words == nullptr || count == 0) {
        return 0;
    }
    if (hint_vaddr != 0 && signature_matches(hint_vaddr, words, count)) {
        return hint_vaddr;
    }

    const uint64_t begin = GUEST_MAIN_MODULE_BASE;
    const uint64_t end = begin + MAIN_TEXT_SIZE;
    for (uint64_t page = begin; page < end; page += GUEST_PAGE) {
        const uint64_t span = (end - page < GUEST_PAGE) ? (end - page) : GUEST_PAGE;
        const auto* words_at_page = static_cast<const uint32_t*>(resolve_guest_range(page, span));
        if (words_at_page == nullptr) {
            continue;
        }
        for (uint64_t i = 0; i < span / sizeof(uint32_t); ++i) {
            if (words_at_page[i] != words[0]) {
                continue;
            }
            const uint64_t hit = page + i * sizeof(uint32_t);
            if (signature_matches(hit, words, count)) {
                return hit;
            }
        }
    }
    return 0;
}

} // namespace cereza::sdk::internal
