#pragma once
#include <cstdint>

namespace cereza::sdk::internal {

// Endereços Base dos Módulos no Espaço Virtual do Nintendo Switch (ARM64)
inline constexpr uint64_t GUEST_MAIN_MODULE_BASE = 0x7100000000ULL;
inline constexpr uint64_t GUEST_SDK_MODULE_BASE  = 0x7500000000ULL;

// Offsets de Strings e Funções Descobertos via Engenharia Reversa
inline constexpr uint64_t TIME_DRAW_FPS_TYPE_STR_OFFSET = 0x19d5572ULL;
inline constexpr uint64_t TIME_FPS_CONFIG_FN_OFFSET     = 0x13f3810ULL;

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

inline constexpr uint64_t SAVE_GAMEDATA_STR_OFFSET      = 0x19bdedfULL;
inline constexpr uint64_t SAVE_SLOTDATA_STR_OFFSET      = 0x19e4c4eULL;
inline constexpr uint64_t SAVE_HANDLER_FN_OFFSET        = 0x1541084ULL;

} // namespace cereza::sdk::internal
