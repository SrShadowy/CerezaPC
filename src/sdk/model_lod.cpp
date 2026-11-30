#include "../../SDK/graphics/model_lod.hpp"
#include "../../SDK/core/memory.hpp"
#include "../../SDK/core/log.hpp"
#include "guest_internal.hpp"
#include "memory_scan.hpp"
#include "offsets.hpp"
#include <atomic>

namespace cereza::sdk {

namespace {

// Offsets exclusivos deste dominio (docs/re_notes.md, "LOD de modelos"). Ficam no .cpp
// para que altera-los recompile apenas esta unidade (Regra 3 do AGENTS.md).
constexpr u64 MODEL_LOD_SELECTOR_FN_OFFSET  = 0x142c8d8ULL;
constexpr u64 MODEL_MANAGER_PTR_OFFSET      = 0x50be1a0ULL;   // .bss: o gerente de modelos
constexpr u64 MODEL_MANAGER_FORCED_LOD_OFF  = 0x350ULL;       // i32, -1 = por distancia

// As 8 primeiras instrucoes do seletor, unicas no .text (symbols.toml model_lod_selector_sig).
constexpr u32 MODEL_LOD_SELECTOR_SIG[8] = {
    0x6DB92BEBu, 0x6D0123E9u, 0xF9001BF9u, 0xA9027BFDu,
    0x910083FDu, 0xA9045FF8u, 0xA90557F6u, 0xA9064FF4u,
};

constexpr u32 MODEL_LOD_SELECTOR_SIG_WORDS = 8;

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

    const u64 hint = internal::GUEST_MAIN_MODULE_BASE + MODEL_LOD_SELECTOR_FN_OFFSET;
    const u64 hit = internal::find_signature_in_text(
        MODEL_LOD_SELECTOR_SIG, MODEL_LOD_SELECTOR_SIG_WORDS, hint);

    found.store(hit, std::memory_order_relaxed);
    searched.store(true, std::memory_order_release);       // duas threads podem buscar: mesma resposta
    if (hit != 0) {
        log::info("ModelLod", "seletor de LOD de modelos em 0x%llx", static_cast<unsigned long long>(hit));
    } else {
        log::error("ModelLod", "seletor de LOD de modelos nao encontrado no .text");
    }
    return hit;
}

u64 get_model_manager_vaddr() noexcept {
    u64 manager = 0;
    if (!read_guest_u64(internal::GUEST_MAIN_MODULE_BASE + MODEL_MANAGER_PTR_OFFSET, manager)) {
        return 0;
    }
    return manager;
}

bool read_model_manager_forced_level(i32& out_level) noexcept {
    const u64 manager = get_model_manager_vaddr();
    u32 raw = 0;
    if (manager == 0 || !read_guest_u32(manager + MODEL_MANAGER_FORCED_LOD_OFF, raw)) {
        return false;
    }
    out_level = static_cast<i32>(raw);
    return true;
}

} // namespace cereza::sdk
