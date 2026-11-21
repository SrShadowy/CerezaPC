#include "../../SDK/graphics/render.hpp"
#include "offsets.hpp"
#include <cmath>

namespace cereza::sdk {

bool gfx_is_low_vram_active(const RenderSettings& settings) noexcept {
    return settings.vram_profile == VramProfile::LOW_VRAM;
}

const char* gfx_vram_profile_name(VramProfile profile) noexcept {
    switch (profile) {
        case VramProfile::AUTO:         return "Auto";
        case VramProfile::LOW_VRAM:     return "Low-VRAM (GTX 1050 2GB)";
        case VramProfile::UNCOMPRESSED: return "Uncompressed (6GB+)";
    }
    return "Unknown";
}

const char* gfx_graphic_mode_name(GraphicMode mode) noexcept {
    switch (mode) {
        case GraphicMode::HANDHELD:  return "Handheld";
        case GraphicMode::DOCKED:    return "Docked";
        case GraphicMode::CUSTOM_PC: return "Custom PC";
    }
    return "Unknown";
}

void gfx_compute_effective_resolution(const RenderSettings& settings, u32& out_w, u32& out_h) noexcept {
    const f32 scale = (settings.resolution_scale > 0.1f) ? settings.resolution_scale : 1.0f;
    out_w = static_cast<u32>(std::round(static_cast<f32>(settings.target_width) * scale));
    out_h = static_cast<u32>(std::round(static_cast<f32>(settings.target_height) * scale));
}

void gfx_set_resolution_scale(RenderSettings& settings, f32 scale) noexcept {
    if (scale >= 0.5f && scale <= 4.0f) {
        settings.resolution_scale = scale;
    }
}

} // namespace cereza::sdk
