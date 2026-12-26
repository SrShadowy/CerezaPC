#pragma once
#include <cstdint>
#include "types.hpp"

namespace cereza {

enum class DrawFrameRateType : u32 {
    FPS_30  = 0,
    FPS_60  = 1,
    FPS_120 = 2,
    DYNAMIC = 3
};

enum class MotionFrameRateType : u32 {
    FIXED_30 = 0,
    FIXED_60 = 1,
    MEASURED = 2
};

struct TimeState {
    f32 delta_time{1.0f / 60.0f};
    f32 time_scale{1.0f};
    f32 unscaled_delta{1.0f / 60.0f};
    u64 frame_count{0};
    DrawFrameRateType draw_rate{DrawFrameRateType::FPS_60};
    MotionFrameRateType motion_rate{MotionFrameRateType::MEASURED};
};

// Retrato instantâneo do relógio vivo (FrameClock) na memória guest do jogo
struct GuestTimeSnapshot {
    u64 last_tick{0};
    u64 tick_frequency{0};
    f32 frame_step{1.0f};
    f32 delta_seconds{1.0f / 60.0f};
    f32 measured_ms{1000.0f / 60.0f};
    f32 measured_delta_seconds{1.0f / 60.0f};
    f32 target_period_ms{1000.0f / 60.0f};
    f32 owed_step{0.0f};
    f32 accum_ms{0.0f};
    f32 clock_override{-1.0f};
    f32 elapsed_seconds{0.0f};
    u32 sample_count{0};
    u32 main_tick_count{0};
    bool valid{false};
    u8 reserved[3]{};
};

// The step of a recorded or replayed run (tools/qa/route.sh): the frame step that held, the one that differs from it and
// for how many frames in a row it did.
struct SteadyFrameStep {
    f32 held{1.0f};
    f32 candidate{0.0f};
    u32 run{0};
};

namespace sdk {

// Assinaturas de funções livres no namespace cereza::sdk
[[nodiscard]] f32 get_target_fps(DrawFrameRateType type) noexcept;
[[nodiscard]] f32 compute_delta_time(DrawFrameRateType type, f32 scale = 1.0f) noexcept;
void step_time(TimeState& state, f32 measured_dt) noexcept;
void set_target_draw_rate(TimeState& state, DrawFrameRateType rate) noexcept;
[[nodiscard]] bool is_variable_rate(DrawFrameRateType type) noexcept;

// Leitura empírica e controle do delta time vivo da engine PlatinumGames
[[nodiscard]] GuestTimeSnapshot read_game_time() noexcept;
[[nodiscard]] bool read_game_delta_time(f32& out_delta_seconds) noexcept;
[[nodiscard]] bool read_measured_delta_time(f32& out_delta_seconds) noexcept;
[[nodiscard]] bool set_game_clock_override(f32 step_multiplier) noexcept;
[[nodiscard]] bool sync_time_state_from_game(TimeState& state) noexcept;

// 60 fps by real time (graphics.ini cutscene_fps = 60): the frame step from the time the game's clock measured for this
// frame against the period of its mode, clamped to [1/16, 2]; false when nothing was measured yet. The upper bound is
// the console's own step at 30 fps; a requested_step above it (4 in the game's 15 fps mode) raises it.
[[nodiscard]] bool compute_real_time_frame_step(f32 measured_ms, f32 period_ms, f32& out_step,
                                                f32 requested_step = 0.0f) noexcept;
// Writes that step into the TimeManager the frame clock was given (its x0) and clears the clock's carried step and
// accumulated time; with fallback_to_one a frame with nothing measured gets step 1. True when written.
[[nodiscard]] bool apply_real_time_frame_step(u64 time_manager_vaddr, bool fallback_to_one,
                                              f32 requested_step = 0.0f) noexcept;
// Recorded and replayed runs: the real-time step rounded to 1/8, taken only once it held for 8 frames in a row, so a
// hitch or a short frame does not move the game's time (the same input lands on the same game frame in every run).
[[nodiscard]] f32 next_steady_frame_step(SteadyFrameStep& state, f32 real_step) noexcept;
// Writes that step as apply_real_time_frame_step does (a frame with nothing measured keeps the held step).
[[nodiscard]] bool apply_steady_frame_step(u64 time_manager_vaddr, SteadyFrameStep& state) noexcept;
// Recorded and replayed runs: a fixed step whatever the clock measured (one game frame per input poll), carried step
// and accumulated time cleared, so neither a hitch nor a stretch at 30 fps moves the game's time. True when written.
[[nodiscard]] bool apply_fixed_frame_step(u64 time_manager_vaddr, f32 step) noexcept;
// The game's 30 fps mode (state flags bit 23); without the flags: requested step >= 1.5 and no fixed rate.
[[nodiscard]] bool game_in_30fps_mode(u32 fixed_rate_arg, f32 requested_step) noexcept;
[[nodiscard]] bool read_game_clock_override(f32& out_value) noexcept;     // >= 0: the game overrides the step itself
[[nodiscard]] bool read_time_probe(u64 time_manager_vaddr, f32& out_measured_ms, f32& out_period_ms,
                                   f32& out_frame_step, f32& out_clock_override) noexcept;

// Endereços virtuais encapsulados (para diagnóstico e mapeamento de testes)
[[nodiscard]] u64 get_time_manager_vaddr() noexcept;
[[nodiscard]] u64 get_clock_override_vaddr() noexcept;
[[nodiscard]] u64 get_tick_freq_vaddr() noexcept;

} // namespace sdk
} // namespace cereza