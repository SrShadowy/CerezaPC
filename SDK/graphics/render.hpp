#pragma once
#include <cstdint>
#include "../core/types.hpp"

namespace cereza {

enum class GraphicMode : u32 {
    HANDHELD  = 0,
    DOCKED    = 1,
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

enum class NvnDeviceInfoPname : u32 {
    ANISOTROPY_MAX         = 0x13,
    MIPMAP_LEVELS_MAX      = 0x14,
    SHADER_CODE_MAJOR_MAX  = 0x2e,
    SHADER_CODE_MAJOR_MIN  = 0x2f,
    SHADER_CODE_MINOR_MAX  = 0x30,
    SHADER_CODE_MINOR_MIN  = 0x31
};

namespace sdk {

// Assinaturas de funções livres no namespace cereza::sdk
[[nodiscard]] bool gfx_is_low_vram_active(const RenderSettings& settings) noexcept;
[[nodiscard]] const char* gfx_vram_profile_name(VramProfile profile) noexcept;
[[nodiscard]] const char* gfx_graphic_mode_name(GraphicMode mode) noexcept;
void gfx_compute_effective_resolution(const RenderSettings& settings, u32& out_w, u32& out_h) noexcept;
void gfx_set_resolution_scale(RenderSettings& settings, f32 scale) noexcept;

} // namespace sdk
} // namespace cereza
