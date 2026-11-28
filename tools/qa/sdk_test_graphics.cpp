#include "sdk_test_modules.hpp"
#include "../../SDK/cereza_sdk.hpp"
#include <cassert>
#include <cstring>
#include <iostream>

namespace cereza::qa {
namespace {

void test_render_settings() {
    cereza::RenderSettings gfx{};
    assert(!cereza::sdk::gfx_is_low_vram_active(gfx));
    assert(std::strcmp(cereza::sdk::gfx_graphic_mode_name(gfx.mode), "Docked") == 0);

    gfx.vram_profile = cereza::VramProfile::LOW_VRAM;
    assert(cereza::sdk::gfx_is_low_vram_active(gfx));
    assert(std::strcmp(cereza::sdk::gfx_vram_profile_name(gfx.vram_profile), "Low-VRAM (GTX 1050 2GB)") == 0);

    cereza::u32 w = 0;
    cereza::u32 h = 0;
    cereza::sdk::gfx_set_resolution_scale(gfx, 1.2f);
    cereza::sdk::gfx_compute_effective_resolution(gfx, w, h);
    assert(w == 1920 && h == 1080);

    // Escalas fora do intervalo [0.5, 4.0] são ignoradas
    cereza::sdk::gfx_set_resolution_scale(gfx, 0.1f);
    assert(gfx.resolution_scale == 1.2f);
}

void test_model_lod_and_manager() {
    using cereza::ModelDetail;
    assert(cereza::sdk::model_lod_forced_level(ModelDetail::GAME, cereza::MODEL_LOD_BY_DISTANCE) == -1);
    assert(cereza::sdk::model_lod_forced_level(ModelDetail::GAME, 2) == 2);
    assert(cereza::sdk::model_lod_forced_level(ModelDetail::HIGHEST, cereza::MODEL_LOD_BY_DISTANCE) ==
           cereza::MODEL_LOD_FINEST);
    assert(cereza::sdk::model_lod_forced_level(ModelDetail::HIGHEST, 1) == 1);
    assert(cereza::sdk::model_detail_from_abi(2) == ModelDetail::HIGHEST);
    assert(cereza::sdk::model_detail_from_abi(0) == ModelDetail::GAME);
    assert(std::strcmp(cereza::sdk::model_detail_name(ModelDetail::HIGHEST), "highest") == 0);

    cereza::sdk::clear_guest_regions();
    cereza::sdk::set_guest_memory_base(nullptr);

    constexpr cereza::u64 MAIN = 0x7100000000ULL;
    constexpr cereza::u8 SELECTOR_SIG[32] = {
        0xeb, 0x2b, 0xb9, 0x6d, 0xe9, 0x23, 0x01, 0x6d, 0xf9, 0x1b, 0x00, 0xf9, 0xfd, 0x7b, 0x02, 0xa9,
        0xfd, 0x83, 0x00, 0x91, 0xf8, 0x5f, 0x04, 0xa9, 0xf6, 0x57, 0x05, 0xa9, 0xf4, 0x4f, 0x06, 0xa9};
    alignas(16) cereza::u8 sim_selector[64]{};
    std::memcpy(sim_selector, SELECTOR_SIG, sizeof(SELECTOR_SIG));
    cereza::sdk::map_guest_region(MAIN + 0x142c8d8ULL, sim_selector, sizeof(sim_selector));
    assert(cereza::sdk::find_model_lod_selector() == MAIN + 0x142c8d8ULL);

    alignas(8) cereza::u64 sim_manager_ptr = 0x7160000000ULL;
    alignas(16) cereza::u8 sim_manager[0x400]{};
    const cereza::i32 by_distance = -1;
    std::memcpy(sim_manager + 0x350, &by_distance, sizeof(by_distance));
    cereza::sdk::map_guest_region(
        MAIN + 0x50be1a0ULL,
        reinterpret_cast<cereza::u8*>(&sim_manager_ptr),
        sizeof(sim_manager_ptr)
    );
    cereza::sdk::map_guest_region(sim_manager_ptr, sim_manager, sizeof(sim_manager));

    cereza::i32 forced = 0;
    assert(cereza::sdk::get_model_manager_vaddr() == sim_manager_ptr);
    assert(cereza::sdk::read_model_manager_forced_level(forced) && forced == -1);

    cereza::sdk::clear_guest_regions();
}

} // namespace

void run_graphics_tests() {
    test_render_settings();
    test_model_lod_and_manager();
    std::cout << "  ✅ Resolução, perfil Low-VRAM, seletor de LOD e gerente de modelos validados.\n";
}

} // namespace cereza::qa
