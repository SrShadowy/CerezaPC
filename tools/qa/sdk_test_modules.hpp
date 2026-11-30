#pragma once
#include <cstdint>

namespace cereza::qa {

void run_core_tests();
void run_time_tests();
void run_gameplay_tests();
void run_graphics_tests();
void run_runtime_tests();
void run_world_tests();
void run_game_state_tests();
void run_infos_tests();
void run_saves_tests();

} // namespace cereza::qa

extern "C" {
void run_c_api_tests(std::uint64_t sim_tm_vaddr, float expected_clock_override);
}
