#include "sdk_test_modules.hpp"
#include "../../SDK/cereza_sdk.hpp"
#include <cstring>
#include <iostream>

namespace {

void run_c_bridge_suite() {
    constexpr cereza::u64 SIM_TM = 0x7171000000ULL;
    alignas(16) cereza::u8 sim_tm[0x200]{};
    const cereza::f32 period_ms = 1000.0f / 60.0f;
    std::memcpy(sim_tm + 0x120, &period_ms, sizeof(period_ms));
    std::memcpy(sim_tm + 0x11c, &period_ms, sizeof(period_ms));

    alignas(8) cereza::f32 sim_override = 0.75f;
    cereza::sdk::map_guest_region(SIM_TM, sim_tm, sizeof(sim_tm));
    cereza::sdk::map_guest_region(
        cereza::sdk::get_clock_override_vaddr(),
        reinterpret_cast<cereza::u8*>(&sim_override),
        sizeof(sim_override)
    );

    run_c_api_tests(SIM_TM, 0.75f);
    cereza::sdk::clear_guest_regions();
}

} // namespace

int main() {
    std::cout << "===================================================================\n";
    std::cout << "  CerezaPC — Suíte de Testes Empíricos do Mini-SDK (Orquestra C++20)\n";
    std::cout << "===================================================================\n\n";

    cereza::qa::run_core_tests();
    cereza::qa::run_time_tests();
    cereza::qa::run_gameplay_tests();
    cereza::qa::run_graphics_tests();
    cereza::qa::run_runtime_tests();
    cereza::qa::run_world_tests();
    cereza::qa::run_game_state_tests();
    cereza::qa::run_infos_tests();
    cereza::qa::run_saves_tests();
    run_c_bridge_suite();

    std::cout << "\n===================================================================\n";
    std::cout << "  🚀 100% DOS TESTES EMPÍRICOS PASSARAM! ZERO REGRESSÃO DETECTADA. \n";
    std::cout << "===================================================================\n";
    return 0;
}
