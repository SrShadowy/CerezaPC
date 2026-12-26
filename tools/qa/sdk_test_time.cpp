#include "sdk_test_modules.hpp"
#include "../../SDK/cereza_sdk.hpp"
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>

namespace cereza::qa {
namespace {

void test_time_state_and_unmapped() {
    assert(cereza::sdk::get_target_fps(cereza::DrawFrameRateType::FPS_30) == 30.0f);
    assert(cereza::sdk::get_target_fps(cereza::DrawFrameRateType::FPS_60) == 60.0f);
    assert(cereza::sdk::get_target_fps(cereza::DrawFrameRateType::FPS_120) == 120.0f);
    assert(cereza::sdk::is_variable_rate(cereza::DrawFrameRateType::DYNAMIC));
    assert(!cereza::sdk::is_variable_rate(cereza::DrawFrameRateType::FPS_60));
    assert(std::fabs(cereza::sdk::compute_delta_time(cereza::DrawFrameRateType::FPS_60, 0.5f) - (0.5f / 60.0f)) < 1e-4f);

    cereza::TimeState tstate{};
    assert(tstate.frame_count == 0);
    cereza::sdk::step_time(tstate, 1.0f / 60.0f);
    assert(tstate.frame_count == 1);
    assert(std::fabs(tstate.delta_time - (1.0f / 60.0f)) < 0.0001f);

    tstate.time_scale = 0.5f;
    cereza::sdk::step_time(tstate, 1.0f / 60.0f);
    assert(std::fabs(tstate.delta_time - (0.5f / 60.0f)) < 0.0001f);

    cereza::sdk::set_target_draw_rate(tstate, cereza::DrawFrameRateType::FPS_120);
    assert(tstate.draw_rate == cereza::DrawFrameRateType::FPS_120);

    cereza::sdk::clear_guest_regions();
    cereza::sdk::set_guest_memory_base(nullptr);
    assert(!cereza::sdk::is_guest_memory_ready());
    cereza::f32 unmapped_dt = 0.0f;
    assert(!cereza::sdk::read_game_delta_time(unmapped_dt));
    assert(!cereza::sdk::read_game_time().valid);
}

void test_live_frame_clock() {
    alignas(16) cereza::u8 sim_time_mgr[0x200]{};
    alignas(8) cereza::f32 sim_clock_override = -1.0f;
    alignas(8) cereza::u64 sim_tick_freq = 19200000ULL;

    cereza::sdk::map_guest_region(cereza::sdk::get_time_manager_vaddr(), sim_time_mgr, sizeof(sim_time_mgr));
    cereza::sdk::map_guest_region(
        cereza::sdk::get_clock_override_vaddr(),
        reinterpret_cast<cereza::u8*>(&sim_clock_override),
        sizeof(sim_clock_override)
    );
    cereza::sdk::map_guest_region(
        cereza::sdk::get_tick_freq_vaddr(),
        reinterpret_cast<cereza::u8*>(&sim_tick_freq),
        sizeof(sim_tick_freq)
    );
    assert(cereza::sdk::is_guest_addr_readable(cereza::sdk::get_time_manager_vaddr() + 0x110ULL, 4));

    auto write_f32 = [&](cereza::u64 off, cereza::f32 v) { std::memcpy(sim_time_mgr + off, &v, sizeof(v)); };
    auto write_u32 = [&](cereza::u64 off, cereza::u32 v) { std::memcpy(sim_time_mgr + off, &v, sizeof(v)); };
    auto write_u64 = [&](cereza::u64 off, cereza::u64 v) { std::memcpy(sim_time_mgr + off, &v, sizeof(v)); };

    write_u64(0x108ULL, 123456789ULL);
    write_f32(0x110ULL, 1.0f);
    write_f32(0x11cULL, 1000.0f / 60.0f);
    write_f32(0x120ULL, 1000.0f / 60.0f);
    write_u32(0x124ULL, 1U);
    write_f32(0x184ULL, 42.5f);
    write_u32(0x1a0ULL, 2550U);

    cereza::f32 live_dt = 0.0f;
    assert(cereza::sdk::read_game_delta_time(live_dt));
    assert(std::fabs(live_dt - (1.0f / 60.0f)) < 0.0001f);

    cereza::GuestTimeSnapshot snap = cereza::sdk::read_game_time();
    assert(snap.valid);
    assert(snap.last_tick == 123456789ULL);
    assert(snap.tick_frequency == 19200000ULL);
    assert(snap.main_tick_count == 2550U);
    assert(std::fabs(snap.elapsed_seconds - 42.5f) < 0.0001f);
    assert(std::fabs(snap.delta_seconds - (1.0f / 60.0f)) < 0.0001f);

    write_f32(0x110ULL, 0.5f);
    write_f32(0x120ULL, 1000.0f / 120.0f);
    cereza::f32 measured_dt = 0.0f;
    assert(cereza::sdk::read_game_delta_time(live_dt));
    assert(cereza::sdk::read_measured_delta_time(measured_dt));
    assert(std::fabs(live_dt - (1.0f / 120.0f)) < 0.0001f);
    assert(std::fabs(measured_dt - (1.0f / 120.0f)) < 0.0001f);

    assert(cereza::sdk::set_game_clock_override(0.5f));
    cereza::f32 read_override = 0.0f;
    assert(cereza::sdk::read_game_clock_override(read_override));
    assert(std::fabs(read_override - 0.5f) < 0.0001f);

    cereza::TimeState tstate{};
    assert(cereza::sdk::sync_time_state_from_game(tstate));
    assert(tstate.frame_count == 2550ULL);
    assert(tstate.draw_rate == cereza::DrawFrameRateType::FPS_60);
    assert(std::fabs(tstate.delta_time - (1.0f / 120.0f)) < 0.0001f);

    cereza::sdk::clear_guest_regions();
}

void test_frame_steps_and_30fps() {
    cereza::f32 step = 0.0f;
    assert(cereza::sdk::compute_real_time_frame_step(1000.0f / 60.0f, 1000.0f / 60.0f, step));
    assert(std::fabs(step - 1.0f) < 1e-4f);
    assert(cereza::sdk::compute_real_time_frame_step(1000.0f / 30.0f, 1000.0f / 60.0f, step));
    assert(std::fabs(step - 2.0f) < 1e-3f);
    assert(cereza::sdk::compute_real_time_frame_step(500.0f, 1000.0f / 60.0f, step) && step == 2.0f);
    assert(!cereza::sdk::compute_real_time_frame_step(0.0f, 1000.0f / 60.0f, step));

    constexpr cereza::u64 SIM_TM = 0x7170000000ULL;
    alignas(16) cereza::u8 sim_tm[0x200]{};
    auto tm_f32 = [&](cereza::u64 off) { cereza::f32 v; std::memcpy(&v, sim_tm + off, sizeof(v)); return v; };
    auto tm_set = [&](cereza::u64 off, cereza::f32 v) { std::memcpy(sim_tm + off, &v, sizeof(v)); };

    cereza::sdk::map_guest_region(SIM_TM, sim_tm, sizeof(sim_tm));
    tm_set(0x120, 1000.0f / 60.0f);
    tm_set(0x11c, 1000.0f / 60.0f);
    tm_set(0x114, 0.5f);
    tm_set(0x118, 9.0f);
    assert(cereza::sdk::apply_real_time_frame_step(SIM_TM, false));
    assert(std::fabs(tm_f32(0x110) - 1.0f) < 1e-4f && tm_f32(0x114) == 0.0f && tm_f32(0x118) == 0.0f);

    tm_set(0x120, 0.0f);
    assert(!cereza::sdk::apply_real_time_frame_step(SIM_TM, false));
    assert(cereza::sdk::apply_real_time_frame_step(SIM_TM, true) && tm_f32(0x110) == 1.0f);

    // Um quadro a 30 fps avanca 2 ticks, como no console; um hitch de 500 ms para no mesmo teto.
    tm_set(0x120, 1000.0f / 30.0f);
    assert(cereza::sdk::apply_real_time_frame_step(SIM_TM, false));
    assert(std::fabs(tm_f32(0x110) - 2.0f) < 1e-3f);
    tm_set(0x120, 500.0f);
    assert(cereza::sdk::apply_real_time_frame_step(SIM_TM, false, 1.0f));
    assert(tm_f32(0x110) == 2.0f && tm_f32(0x114) == 0.0f && tm_f32(0x118) == 0.0f);

    // Modo de 15 fps do jogo (pede 4.0): o teto sobe ate 4 e nao passa dele.
    tm_set(0x120, 1000.0f / 15.0f);
    assert(cereza::sdk::apply_real_time_frame_step(SIM_TM, false, 4.0f));
    assert(std::fabs(tm_f32(0x110) - 4.0f) < 1e-3f);
    tm_set(0x120, 500.0f);
    assert(cereza::sdk::apply_real_time_frame_step(SIM_TM, false, 9.0f) && tm_f32(0x110) == 4.0f);

    // Quadros normais a 144 fps mantem o passo fracionario (6.94 / 16.67 = 0.417).
    tm_set(0x120, 1000.0f / 144.0f);
    assert(cereza::sdk::apply_real_time_frame_step(SIM_TM, false));
    assert(std::fabs(tm_f32(0x110) - (60.0f / 144.0f)) < 1e-3f);

    cereza::SteadyFrameStep steady{};
    assert(cereza::sdk::next_steady_frame_step(steady, 2.0f) == 1.0f);
    assert(cereza::sdk::next_steady_frame_step(steady, 0.874f) == 1.0f);
    for (int i = 0; i < 7; i++) {
        assert(cereza::sdk::next_steady_frame_step(steady, 1.98f) == 1.0f);
    }
    assert(cereza::sdk::next_steady_frame_step(steady, 2.01f) == 2.0f);
    assert(cereza::sdk::next_steady_frame_step(steady, 1.0f) == 2.0f);

    tm_set(0x120, 1000.0f / 60.0f);
    tm_set(0x114, 0.5f);
    assert(cereza::sdk::apply_steady_frame_step(SIM_TM, steady) && tm_f32(0x110) == 2.0f && tm_f32(0x114) == 0.0f);
    tm_set(0x120, 0.0f);
    assert(cereza::sdk::apply_steady_frame_step(SIM_TM, steady) && tm_f32(0x110) == 2.0f);

    tm_set(0x120, 1000.0f / 30.0f);
    tm_set(0x114, 0.5f);
    tm_set(0x118, 9.0f);
    assert(cereza::sdk::apply_fixed_frame_step(SIM_TM, 1.0f));
    assert(tm_f32(0x110) == 1.0f && tm_f32(0x114) == 0.0f && tm_f32(0x118) == 0.0f);

    assert(cereza::sdk::game_in_30fps_mode(0, 2.0f));
    assert(!cereza::sdk::game_in_30fps_mode(0, 1.0f));

    alignas(8) cereza::u32 sim_flags = 1u << 23;
    cereza::sdk::map_guest_region(0x7101db5260ULL, reinterpret_cast<cereza::u8*>(&sim_flags), sizeof(sim_flags));
    assert(cereza::sdk::game_in_30fps_mode(1, 1.0f));
    sim_flags = 0;
    assert(!cereza::sdk::game_in_30fps_mode(0, 2.0f));

    cereza::sdk::clear_guest_regions();
}

} // namespace

void run_time_tests() {
    std::cout << "[5/6] Testando Módulo de Tempo, FrameClock e Passo de Quadro...\n";
    test_time_state_and_unmapped();
    test_live_frame_clock();
    test_frame_steps_and_30fps();
    std::cout << "  ✅ TimeState, FrameClock vivo, passo estável e modo 30 fps validados.\n";
}

} // namespace cereza::qa
