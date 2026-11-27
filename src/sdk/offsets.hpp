#pragma once
#include <cstdint>

namespace cereza::sdk::internal {

// Endereços Base dos Módulos no Espaço Virtual do Nintendo Switch (ARM64)
inline constexpr uint64_t GUEST_MAIN_MODULE_BASE = 0x7100000000ULL;
inline constexpr uint64_t GUEST_SDK_MODULE_BASE  = 0x7500000000ULL;

// Offsets de Strings e Funções Descobertos via Engenharia Reversa
inline constexpr uint64_t TIME_DRAW_FPS_TYPE_STR_OFFSET   = 0x19d5572ULL;
inline constexpr uint64_t TIME_MOTION_FPS_TYPE_STR_OFFSET = 0x19c59ffULL;
inline constexpr uint64_t TIME_FPS_CONFIG_FN_OFFSET       = 0x13f3810ULL;

// Subsistema de Tempo e Delta Time (FrameClock / TimeManager em main)
inline constexpr uint64_t TIME_MANAGER_OFFSET             = 0x1db5750ULL;
inline constexpr uint64_t TIME_CLOCK_OVERRIDE_OFFSET      = 0x1d5bbd8ULL;
inline constexpr uint64_t TIME_TICK_FREQ_OFFSET           = 0x50ccae8ULL;
inline constexpr uint64_t TIME_CLOCK_INIT_FN_OFFSET       = 0x146ed9cULL;
inline constexpr uint64_t TIME_CLOCK_UPDATE_FN_OFFSET     = 0x146f1b4ULL;
inline constexpr uint64_t TIME_CLOCK_PROPAGATE_FN_OFFSET  = 0x146f2d0ULL;

// Layout interno de FrameClock relativo a TIME_MANAGER_OFFSET
inline constexpr uint64_t TIME_LAST_TICK_OFF              = 0x108ULL;
inline constexpr uint64_t TIME_FRAME_STEP_OFF             = 0x110ULL;
inline constexpr uint64_t TIME_OWED_STEP_OFF              = 0x114ULL;
inline constexpr uint64_t TIME_ACCUM_MS_OFF               = 0x118ULL;
inline constexpr uint64_t TIME_TARGET_PERIOD_MS_OFF       = 0x11cULL;
inline constexpr uint64_t TIME_MEASURED_MS_OFF            = 0x120ULL;
inline constexpr uint64_t TIME_SAMPLE_COUNT_OFF           = 0x124ULL;
inline constexpr uint64_t TIME_ELAPSED_SECONDS_OFF        = 0x184ULL;
inline constexpr uint64_t TIME_FRAME_COUNTER_OFF          = 0x18cULL;
inline constexpr uint64_t TIME_MAIN_TICK_COUNT_OFF        = 0x1a0ULL;
inline constexpr float    TIME_NOMINAL_FPS                = 60.0f;
inline constexpr uint64_t TIME_STATE_FLAGS_OFFSET         = 0x1db5260ULL;   // u32; bit 23 = the game's 30 fps mode
inline constexpr uint32_t TIME_STATE_FLAG_30FPS           = 1u << 23;
inline constexpr float    TIME_STEP_MIN                   = 0.0625f;
inline constexpr float    TIME_STEP_MAX                   = 2.0f;
inline constexpr float    TIME_STEP_30FPS_THRESHOLD       = 1.5f;
inline constexpr float    TIME_STEADY_STEP_GRID           = 8.0f;           // recorded / replayed runs: steps in 1/8
inline constexpr uint32_t TIME_STEADY_STEP_FRAMES         = 8;              // frames a new step must hold to be taken

inline constexpr uint64_t CEREZA_CONTROLLER_STR_OFFSET  = 0x19bb832ULL;
inline constexpr uint64_t CEREZA_INIT_FN_OFFSET         = 0x0ad2894ULL;

inline constexpr uint64_t CHESHIRE_BEHAVIOR_STR_OFFSET  = 0x19bb9e9ULL;

inline constexpr uint64_t CAMERA_OFFSET_STR_OFFSET      = 0x19c0418ULL;
inline constexpr uint64_t CAMERA_CONFIG_FN_OFFSET_1     = 0x01afcd0ULL;
inline constexpr uint64_t CAMERA_CONFIG_FN_OFFSET_2     = 0x0240944ULL;

inline constexpr uint64_t GRAPHIC_MODE_STR_OFFSET       = 0x19e651fULL;
inline constexpr uint64_t GRAPHIC_CONFIG_FN_OFFSET      = 0x13f37d4ULL;

inline constexpr uint64_t NVN_DEVICE_INIT_FN_OFFSET     = 0x15555e4ULL;
inline constexpr uint64_t NVN_PROGRAM_INIT_FN_OFFSET    = 0x155ea9cULL;
inline constexpr uint64_t NVN_SHADER_VALIDATE_FN_OFFSET = 0x155ed98ULL;
inline constexpr uint64_t RENDERER_BOOTSTRAP_FN_OFFSET  = 0x0ffb430ULL;
inline constexpr uint64_t PIPELINE_SETUP_FN_OFFSET      = 0x10450e0ULL;
inline constexpr uint64_t WORKER_DISPATCH_FN_OFFSET     = 0x153f890ULL;

// LOD de modelos (docs/re_notes.md, "LOD de modelos"; symbols.toml [sdk.graphics])
inline constexpr uint64_t MAIN_TEXT_SIZE                = 0x1583f70ULL;
inline constexpr uint64_t MODEL_LOD_SELECTOR_FN_OFFSET  = 0x142c8d8ULL;   // the selector (w6 = forced level)
inline constexpr uint64_t MODEL_MANAGER_PTR_OFFSET      = 0x50be1a0ULL;   // .bss: the model manager
inline constexpr uint64_t MODEL_MANAGER_FORCED_LOD_OFF  = 0x350ULL;       // i32, -1 = by distance (reset every frame)
// The selector's first 8 instructions, unique in .text (symbols.toml model_lod_selector_sig, read by the lifter)
inline constexpr uint32_t MODEL_LOD_SELECTOR_SIG[8] = {
    0x6DB92BEBu, 0x6D0123E9u, 0xF9001BF9u, 0xA9027BFDu, 0x910083FDu, 0xA9045FF8u, 0xA90557F6u, 0xA9064FF4u,
};

inline constexpr uint64_t SAVE_GAMEDATA_STR_OFFSET      = 0x19bdedfULL;
inline constexpr uint64_t SAVE_SLOTDATA_STR_OFFSET      = 0x19e4c4eULL;
inline constexpr uint64_t SAVE_HANDLER_FN_OFFSET        = 0x1541084ULL;

} // namespace cereza::sdk::internal
