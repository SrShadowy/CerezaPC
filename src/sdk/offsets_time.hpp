#pragma once
#include <cstdint>
#include "offsets.hpp"

namespace cereza::sdk::internal {

// Layout empirico do FrameClock / TimeManager (docs/re_notes.md, secao 6).
// Unico consumidor: src/sdk/time.cpp. Alterar um destes offsets recompila so essa unidade.

inline constexpr uint64_t TIME_MANAGER_OFFSET       = 0x1db5750ULL;
inline constexpr uint64_t TIME_CLOCK_OVERRIDE_OFFSET = 0x1d5bbd8ULL;
inline constexpr uint64_t TIME_TICK_FREQ_OFFSET     = 0x50ccae8ULL;
inline constexpr uint64_t TIME_STATE_FLAGS_OFFSET    = 0x1db5260ULL;   // u32; bit 23 = modo 30 fps do jogo
inline constexpr uint32_t TIME_STATE_FLAG_30FPS      = 1u << 23;

inline constexpr uint64_t TIME_LAST_TICK_OFF        = 0x108ULL;
inline constexpr uint64_t TIME_FRAME_STEP_OFF       = 0x110ULL;
inline constexpr uint64_t TIME_OWED_STEP_OFF        = 0x114ULL;
inline constexpr uint64_t TIME_ACCUM_MS_OFF        = 0x118ULL;
inline constexpr uint64_t TIME_TARGET_PERIOD_MS_OFF = 0x11cULL;
inline constexpr uint64_t TIME_MEASURED_MS_OFF     = 0x120ULL;
inline constexpr uint64_t TIME_SAMPLE_COUNT_OFF    = 0x124ULL;
inline constexpr uint64_t TIME_ELAPSED_SECONDS_OFF = 0x184ULL;
inline constexpr uint64_t TIME_FRAME_COUNTER_OFF   = 0x18cULL;
inline constexpr uint64_t TIME_MAIN_TICK_COUNT_OFF = 0x1a0ULL;

inline constexpr float    TIME_NOMINAL_FPS           = 60.0f;
inline constexpr float    TIME_STEP_MIN              = 0.0625f;
// O passo conta ticks de 60 Hz. O console entrega 2.0 por quadro a 30 fps e 4.0 no modo de 15 fps (carregamentos):
// tetos menores que esses deixam o jogo em camera lenta. O excedente de um hitch e descartado.
inline constexpr float    TIME_STEP_MAX              = 2.0f;
inline constexpr float    TIME_STEP_15FPS_MAX        = 4.0f;
inline constexpr float    TIME_STEP_30FPS_THRESHOLD  = 1.5f;
inline constexpr float    TIME_STEADY_STEP_GRID       = 8.0f;   // rotas gravadas: passos em 1/8
inline constexpr uint32_t TIME_STEADY_STEP_FRAMES    = 8;      // quadros que um passo novo deve sustentar

} // namespace cereza::sdk::internal
