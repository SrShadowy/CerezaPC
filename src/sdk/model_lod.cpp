#include "../../SDK/graphics/model_lod.hpp"
#include "../../SDK/core/memory.hpp"
#include "../../SDK/core/log.hpp"
#include "guest_internal.hpp"
#include "offsets.hpp"
#include <atomic>
#include <cstring>

namespace cereza::sdk {

namespace {

constexpr u64 GUEST_PAGE = 0x1000ULL;

bool signature_at(u64 vaddr) noexcept {
    const void* code = internal::resolve_guest_range(vaddr, sizeof internal::MODEL_LOD_SELECTOR_SIG);
    return code != nullptr &&
           std::memcmp(code, internal::MODEL_LOD_SELECTOR_SIG, sizeof internal::MODEL_LOD_SELECTOR_SIG) == 0;
}

// The whole of .text, a page at a time (the selector's known offset is tried first by the caller).
u64 scan_text() noexcept {
    const u64 begin = internal::GUEST_MAIN_MODULE_BASE;
    const u64 end = begin + internal::MAIN_TEXT_SIZE;
    for (u64 page = begin; page < end; page += GUEST_PAGE) {
        const u64 span = (end - page < GUEST_PAGE) ? end - page : GUEST_PAGE;
        const auto* words = static_cast<const u32*>(internal::resolve_guest_range(page, span));
        if (words == nullptr) {
            continue;
        }
        for (u64 i = 0; i < span / 4; ++i) {
            if (words[i] == internal::MODEL_LOD_SELECTOR_SIG[0] && signature_at(page + i * 4)) {
                return page + i * 4;
            }
        }
    }
    return 0;
}

} // namespace

i32 model_lod_forced_level(ModelDetail detail, i32 game_level) noexcept {
    if (detail == ModelDetail::HIGHEST && game_level < 0) {
        return MODEL_LOD_FINEST;
    }
    return game_level;
}

ModelDetail model_detail_from_abi(u32 value) noexcept {
    return value == static_cast<u32>(ModelDetail::HIGHEST) ? ModelDetail::HIGHEST : ModelDetail::GAME;
}

const char* model_detail_name(ModelDetail detail) noexcept {
    return detail == ModelDetail::HIGHEST ? "highest" : "game";
}

u64 find_model_lod_selector() noexcept {
    static std::atomic<u64> found{0};
    static std::atomic<bool> searched{false};
    if (searched.load(std::memory_order_acquire)) {
        return found.load(std::memory_order_relaxed);
    }
    const u64 known = internal::GUEST_MAIN_MODULE_BASE + internal::MODEL_LOD_SELECTOR_FN_OFFSET;
    const u64 hit = signature_at(known) ? known : scan_text();
    found.store(hit, std::memory_order_relaxed);
    searched.store(true, std::memory_order_release);       /* two threads may search at once: same answer */
    if (hit != 0) {
        log::info("ModelLod", "seletor de LOD de modelos em 0x%llx", static_cast<unsigned long long>(hit));
    } else {
        log::error("ModelLod", "seletor de LOD de modelos nao encontrado no .text");
    }
    return hit;
}

u64 get_model_manager_vaddr() noexcept {
    u64 manager = 0;
    if (!read_guest_u64(internal::GUEST_MAIN_MODULE_BASE + internal::MODEL_MANAGER_PTR_OFFSET, manager)) {
        return 0;
    }
    return manager;
}

bool read_model_manager_forced_level(i32& out_level) noexcept {
    const u64 manager = get_model_manager_vaddr();
    u32 raw = 0;
    if (manager == 0 || !read_guest_u32(manager + internal::MODEL_MANAGER_FORCED_LOD_OFF, raw)) {
        return false;
    }
    out_level = static_cast<i32>(raw);
    return true;
}

} // namespace cereza::sdk
