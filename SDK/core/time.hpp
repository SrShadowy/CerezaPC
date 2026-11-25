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

// Endereços virtuais encapsulados (para diagnóstico e mapeamento de testes)
[[nodiscard]] u64 get_time_manager_vaddr() noexcept;
[[nodiscard]] u64 get_clock_override_vaddr() noexcept;
[[nodiscard]] u64 get_tick_freq_vaddr() noexcept;

} // namespace sdk
} // namespace cereza