#pragma once
#include <cstdint>
#include "../core/types.hpp"
#include "../core/memory.hpp"

namespace cereza::gfx {

enum class GraphicMode : u32 {
    HANDHELD = 0,
    DOCKED   = 1,
    CUSTOM_PC = 2
};

enum class VramProfile : u32 {
    AUTO = 0,
    LOW_VRAM,     // Força transcodificação ASTC -> BC7 para placas de 2 GB (GTX 1050)
    UNCOMPRESSED  // RGBA8 bruto para GPUs com 6GB+ VRAM
};

struct RenderSettings {
    GraphicMode mode{GraphicMode::DOCKED};
    VramProfile vram_profile{VramProfile::AUTO};
    f32 resolution_scale{1.0f};
    u32 target_width{1600};
    u32 target_height{900};
    bool vsync{true};
    u32 anisotropic_filter{16};
};

inline constexpr u64 GRAPHIC_MODE_STR_OFFSET  = 0x19e651fULL;
inline constexpr u64 GRAPHIC_CONFIG_FN_OFFSET = 0x13f37d4ULL;

// Offsets de inicialização gráfica e NVN descobertos via engenharia reversa
inline constexpr u64 NVN_DEVICE_INIT_FN_OFFSET      = 0x15555e4ULL;
inline constexpr u64 NVN_PROGRAM_INIT_FN_OFFSET     = 0x155ea9cULL;
inline constexpr u64 NVN_SHADER_VALIDATE_FN_OFFSET  = 0x155ed98ULL;
inline constexpr u64 RENDERER_BOOTSTRAP_FN_OFFSET   = 0x0ffb430ULL;
inline constexpr u64 PIPELINE_SETUP_FN_OFFSET       = 0x10450e0ULL;
inline constexpr u64 WORKER_DISPATCH_FN_OFFSET      = 0x153f890ULL;

// Identificadores de propriedades NVN DeviceInfo requeridas pelo motor
enum class NvnDeviceInfoPname : u32 {
    ANISOTROPY_MAX         = 0x13,
    MIPMAP_LEVELS_MAX      = 0x14,
    SHADER_CODE_MAJOR_MAX  = 0x2e,
    SHADER_CODE_MAJOR_MIN  = 0x2f,
    SHADER_CODE_MINOR_MAX  = 0x30,
    SHADER_CODE_MINOR_MIN  = 0x31
};

[[nodiscard]] inline bool is_low_vram_active(const RenderSettings& s) noexcept {
    return s.vram_profile == VramProfile::LOW_VRAM;
}

} // namespace cereza::gfx
