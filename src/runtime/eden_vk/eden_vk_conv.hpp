// CerezaPC Eden Vulkan Engine — NVN <-> Maxwell3D / TIC / TSC Converters
// Linux First: C++23, zero <windows.h> leakage. Budget: <= 120 lines.

#pragma once

#include <cstdint>
#include "eden_vk_state.hpp"
#include "../nvn_vk/nvn_vk_state.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/textures/texture.h"

namespace Cereza::Eden {

Tegra::RenderTargetFormat NvnToRenderTargetFormat(int fmt);
Tegra::DepthFormat NvnToDepthFormat(int fmt);
size_t NvnToMaxwellStage(int nvn_stage);

struct TexSubresourceLayout {
    size_t mip_offset{0}, mip_size{0}, layer_stride{0};
    uint32_t wb{1}, hb{1}, ld{1};
    uint8_t bh_log2{0}, bd_log2{0};
    uint8_t bpb{4}, bw{1}, bh{1};
};

TexSubresourceLayout ComputeTexSubresourceLayout(const BridgeTexture& tex, int level);
void ComputeTextureLayout(BridgeTexture& tex, const NvnVkTexBuilder& b);
void FillTicEntry(const BridgeTexture& tex, const NvnVkTexView* view, Tegra::Texture::TICEntry& tic);
void FillTscEntry(const NvnVkSamplerParams& smp, Tegra::Texture::TSCEntry& tsc);
void WriteTextureTexels(BridgeTexture& tex, const NvnVkTexView* view, const int32_t region[6],
                        const void* data, int64_t row_stride, int64_t img_stride);

void ConvertVertexAttrib(uint32_t packed, Tegra::Engines::Maxwell3D::Regs::VertexAttribute& out);

void ApplyBlendState(Tegra::Engines::Maxwell3D& m3d, const uint8_t b[8]);
void ApplyColorState(Tegra::Engines::Maxwell3D& m3d, const uint8_t b[4]);
void ApplyChannelMaskState(Tegra::Engines::Maxwell3D& m3d, uint32_t mask);
void ApplyPolygonState(Tegra::Engines::Maxwell3D& m3d, const uint8_t b[4]);
void ApplyDepthStencilState(Tegra::Engines::Maxwell3D& m3d, uint64_t ds);
void ApplyMultisampleState(Tegra::Engines::Maxwell3D& m3d, const uint8_t ms[24]);
void EnsureCbuf2Bound(BridgeState& state, Tegra::Engines::Maxwell3D& m3d, size_t stage_idx);

} // namespace Cereza::Eden
