/*
 * CerezaPC Eden Vulkan 1.3 Bridge — Format & Fixed-Function State Conversions
 * Linux First: Pure POSIX / C++23, zero <windows.h> leakage.
 * Budget: <= 300 lines.
 */

#include "eden_vk_conv.hpp"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/textures/texture.h"

namespace Cereza::Eden {

namespace {
using Regs = Tegra::Engines::Maxwell3D::Regs;
using VA = Regs::VertexAttribute;
using RTF = Tegra::RenderTargetFormat;

Regs::Blend::Equation MapBlendEq(uint8_t eq) {
    switch (eq) {
    case 2: return Regs::Blend::Equation::Subtract_D3D;
    case 3: return Regs::Blend::Equation::ReverseSubtract_D3D;
    case 4: return Regs::Blend::Equation::Min_D3D;
    case 5: return Regs::Blend::Equation::Max_D3D;
    default: return Regs::Blend::Equation::Add_D3D;
    }
}

Regs::Blend::Factor MapBlendFactor(uint8_t f) {
    if ((f >= 1 && f <= 0xB) || (f >= 0x10 && f <= 0x13)) return static_cast<Regs::Blend::Factor>(f);
    switch (f) {
    case 0x61: return Regs::Blend::Factor::BlendFactor_D3D;
    case 0x62: return Regs::Blend::Factor::OneMinusBlendFactor_D3D;
    case 0x63: return Regs::Blend::Factor::BothSourceAlpha_D3D;
    case 0x64: return Regs::Blend::Factor::OneMinusBothSourceAlpha_D3D;
    default: return Regs::Blend::Factor::Zero_D3D;
    }
}

Regs::ComparisonOp MapCmp(uint32_t fn) {
    return (fn >= 1 && fn <= 8) ? static_cast<Regs::ComparisonOp>(fn) : Regs::ComparisonOp::Always_D3D;
}

Regs::StencilOp::Op MapStencilOp(uint32_t op) {
    return (op >= 1 && op <= 8) ? static_cast<Regs::StencilOp::Op>(op) : Regs::StencilOp::Op::Keep_D3D;
}

Tegra::Texture::MsaaMode MapMsaa(uint8_t samples) {
    switch (samples) {
    case 2: return Tegra::Texture::MsaaMode::Msaa2x1;
    case 4: return Tegra::Texture::MsaaMode::Msaa2x2;
    case 8: return Tegra::Texture::MsaaMode::Msaa4x2;
    case 16: return Tegra::Texture::MsaaMode::Msaa4x4;
    default: return Tegra::Texture::MsaaMode::Msaa1x1;
    }
}

VA::Size MapAttribSize(int comps, int bits) {
    static constexpr VA::Size kSz[3][4] = {
        {VA::Size::Size_R8, VA::Size::Size_R8_G8, VA::Size::Size_R8_G8_B8, VA::Size::Size_R8_G8_B8_A8},
        {VA::Size::Size_R16, VA::Size::Size_R16_G16, VA::Size::Size_R16_G16_B16, VA::Size::Size_R16_G16_B16_A16},
        {VA::Size::Size_R32, VA::Size::Size_R32_G32, VA::Size::Size_R32_G32_B32, VA::Size::Size_R32_G32_B32_A32},
    };
    int bi = (bits == 8) ? 0 : (bits == 16) ? 1 : 2;
    int ci = (comps >= 1 && comps <= 4) ? (comps - 1) : 3;
    return kSz[bi][ci];
}
} // namespace

Tegra::RenderTargetFormat NvnToRenderTargetFormat(int fmt) {
    static constexpr RTF kR[12] = {
        RTF::R8_UNORM, RTF::R8_SNORM, RTF::R8_UINT, RTF::R8_SINT,
        RTF::R16_FLOAT, RTF::R16_UNORM, RTF::R16_SNORM, RTF::R16_UINT,
        RTF::R16_SINT, RTF::R32_FLOAT, RTF::R32_UINT, RTF::R32_SINT,
    };
    static constexpr RTF kRG[12] = {
        RTF::R8G8_UNORM, RTF::R8G8_SNORM, RTF::R8G8_UINT, RTF::R8G8_SINT,
        RTF::R16G16_FLOAT, RTF::R16G16_UNORM, RTF::R16G16_SNORM, RTF::R16G16_UINT,
        RTF::R16G16_SINT, RTF::R32G32_FLOAT, RTF::R32G32_UINT, RTF::R32G32_SINT,
    };
    static constexpr RTF kRGBA[12] = {
        RTF::A8B8G8R8_UNORM, RTF::A8B8G8R8_SNORM, RTF::A8B8G8R8_UINT, RTF::A8B8G8R8_SINT,
        RTF::R16G16B16A16_FLOAT, RTF::R16G16B16A16_UNORM, RTF::R16G16B16A16_SNORM, RTF::R16G16B16A16_UINT,
        RTF::R16G16B16A16_SINT, RTF::R32G32B32A32_FLOAT, RTF::R32G32B32A32_UINT, RTF::R32G32B32A32_SINT,
    };
    if (fmt >= 0x01 && fmt <= 0x0C) return kR[fmt - 0x01];
    if (fmt >= 0x0D && fmt <= 0x18) return kRG[fmt - 0x0D];
    if (fmt >= 0x25 && fmt <= 0x30) return kRGBA[fmt - 0x25];
    switch (fmt) {
    case 0x00: return RTF::NONE;
    case 0x37: return RTF::X8B8G8R8_SRGB;
    case 0x38: return RTF::A8B8G8R8_SRGB;
    case 0x3A: return RTF::X1R5G5B5_UNORM;
    case 0x3B: return RTF::A1R5G5B5_UNORM;
    case 0x3C: return RTF::R5G6B5_UNORM;
    case 0x3D: return RTF::A2B10G10R10_UNORM;
    case 0x3E: return RTF::A2B10G10R10_UINT;
    case 0x3F: return RTF::B10G11R11_FLOAT;
    case 0x6D: return RTF::X8B8G8R8_UNORM;
    case 0x71: return RTF::R16G16B16X16_FLOAT;
    case 0x76: return RTF::R32G32B32X32_FLOAT;
    case 0x95: return RTF::R5G6B5_UNORM;
    case 0x96: return RTF::X1R5G5B5_UNORM;
    case 0x97: return RTF::A1R5G5B5_UNORM;
    case 0x99: return RTF::X8R8G8B8_UNORM;
    case 0x9A: return RTF::A8R8G8B8_UNORM;
    case 0x9B: return RTF::X8R8G8B8_SRGB;
    case 0x9C: return RTF::A8R8G8B8_SRGB;
    default: return RTF::A8B8G8R8_UNORM;
    }
}

Tegra::DepthFormat NvnToDepthFormat(int fmt) {
    switch (fmt) {
    case 0x31: return Tegra::DepthFormat::S8_UINT;
    case 0x32: return Tegra::DepthFormat::Z16_UNORM;
    case 0x33: return Tegra::DepthFormat::X8Z24_UNORM;
    case 0x34: return Tegra::DepthFormat::Z32_FLOAT;
    case 0x35: return Tegra::DepthFormat::S8Z24_UNORM;
    case 0x36: return Tegra::DepthFormat::Z32_FLOAT_X24S8_UINT;
    default: return Tegra::DepthFormat::Z32_FLOAT;
    }
}

size_t NvnToMaxwellStage(int nvn_stage) {
    static constexpr size_t kMap[6] = {0, 4, 3, 1, 2, 5};
    return (nvn_stage >= 0 && nvn_stage < 6) ? kMap[nvn_stage] : 4;
}

void ConvertVertexAttrib(uint32_t packed, Regs::VertexAttribute& out) {
    int nf = static_cast<int>(packed & 0xFFu);
    out.hex = 0;
    out.buffer.Assign((packed >> 8) & 0x1Fu);
    out.constant.Assign(nf == 0 ? 1u : 0u);
    out.offset.Assign(packed >> 14);
    if (nf == 0) return;

    if ((nf >= 0x01 && nf <= 0x30) || (nf >= 0x6D && nf <= 0x78)) {
        int comps = (nf >= 0x6D) ? 4 : ((nf - 1) / 12 + 1);
        int t = (nf >= 0x6D) ? (nf - 0x6D) : ((nf - 1) % 12);
        static constexpr int bits[12] = {8, 8, 8, 8, 16, 16, 16, 16, 16, 32, 32, 32};
        static constexpr VA::Type types[12] = {
            VA::Type::UNorm, VA::Type::SNorm, VA::Type::UInt, VA::Type::SInt,
            VA::Type::Float, VA::Type::UNorm, VA::Type::SNorm, VA::Type::UInt,
            VA::Type::SInt, VA::Type::Float, VA::Type::UInt, VA::Type::SInt,
        };
        out.size.Assign(MapAttribSize(comps, bits[t]));
        out.type.Assign(types[t]);
        return;
    }
    if (nf >= 0x51 && nf <= 0x68) {
        int comps = (nf - 0x51) / 6 + 1;
        int sub = (nf - 0x51) % 6;
        static constexpr int bits[6] = {8, 8, 16, 16, 32, 32};
        static constexpr VA::Type types[6] = {
            VA::Type::UScaled, VA::Type::SScaled, VA::Type::UScaled,
            VA::Type::SScaled, VA::Type::UInt, VA::Type::SInt,
        };
        out.size.Assign(MapAttribSize(comps, bits[sub]));
        out.type.Assign(types[sub]);
        return;
    }
    switch (nf) {
    case 0x3D: out.size.Assign(VA::Size::Size_A2_B10_G10_R10); out.type.Assign(VA::Type::UNorm); break;
    case 0x3E: out.size.Assign(VA::Size::Size_A2_B10_G10_R10); out.type.Assign(VA::Type::UInt); break;
    case 0x3F: out.size.Assign(VA::Size::Size_B10_G11_R11); out.type.Assign(VA::Type::Float); break;
    case 0x69: case 0x6A: case 0x6B: case 0x6C:
        out.size.Assign(VA::Size::Size_A2_B10_G10_R10);
        out.type.Assign((nf == 0x69) ? VA::Type::SNorm : (nf == 0x6A) ? VA::Type::SInt
                        : (nf == 0x6B) ? VA::Type::UScaled : VA::Type::SScaled);
        break;
    case 0x99: case 0x9A: case 0x9B: case 0x9C:
        out.size.Assign(VA::Size::Size_R8_G8_B8_A8);
        out.type.Assign(VA::Type::UNorm);
        out.bgra.Assign(1);
        break;
    default: out.size.Assign(VA::Size::Size_R32_G32_B32_A32); out.type.Assign(VA::Type::Float); break;
    }
}

void ApplyBlendState(Tegra::Engines::Maxwell3D& m3d, const uint8_t b[8]) {
    uint32_t target = b[0] & 7u;
    m3d.regs.blend_per_target_enabled = 1;
    auto& dst = m3d.regs.blend_per_target[target];
    dst.separate_alpha = 1;
    dst.color_source = MapBlendFactor(b[1]);
    dst.color_dest = MapBlendFactor(b[2]);
    dst.alpha_source = MapBlendFactor(b[3]);
    dst.alpha_dest = MapBlendFactor(b[4]);
    dst.color_op = MapBlendEq(b[5]);
    dst.alpha_op = MapBlendEq(b[6]);
    if (target == 0) {
        m3d.regs.blend.separate_alpha = 1;
        m3d.regs.blend.color_source = dst.color_source;
        m3d.regs.blend.color_dest = dst.color_dest;
        m3d.regs.blend.alpha_source = dst.alpha_source;
        m3d.regs.blend.alpha_dest = dst.alpha_dest;
        m3d.regs.blend.color_op = dst.color_op;
        m3d.regs.blend.alpha_op = dst.alpha_op;
    }
}

void ApplyColorState(Tegra::Engines::Maxwell3D& m3d, const uint8_t b[4]) {
    for (size_t i = 0; i < 8; ++i) m3d.regs.blend.enable[i] = (b[0] >> i) & 1u;
    m3d.regs.logic_op.enable = (b[1] != 3) ? 1u : 0u;
    m3d.regs.logic_op.op = static_cast<Regs::LogicOp::Op>(0x1500u + (b[1] & 0xFu));
    uint32_t af = (b[2] >= 1 && b[2] <= 8) ? b[2] : 8u;
    m3d.regs.alpha_test_enabled = (af != 8u) ? 1u : 0u;
    m3d.regs.alpha_test_func = static_cast<Regs::ComparisonOp>(af);
}

void ApplyChannelMaskState(Tegra::Engines::Maxwell3D& m3d, uint32_t mask) {
    m3d.regs.color_mask_common = 0;
    for (size_t i = 0; i < 8; ++i) {
        uint32_t m = (mask >> (i * 4)) & 0xFu;
        m3d.regs.color_mask[i].R.Assign(m & 1u);
        m3d.regs.color_mask[i].G.Assign((m >> 1) & 1u);
        m3d.regs.color_mask[i].B.Assign((m >> 2) & 1u);
        m3d.regs.color_mask[i].A.Assign((m >> 3) & 1u);
    }
}

void ApplyPolygonState(Tegra::Engines::Maxwell3D& m3d, const uint8_t b[4]) {
    m3d.regs.gl_cull_test_enabled = (b[0] != 0) ? 1u : 0u;
    m3d.regs.gl_cull_face = (b[0] == 1) ? Regs::CullFace::Front
                          : (b[0] == 3) ? Regs::CullFace::FrontAndBack : Regs::CullFace::Back;
    m3d.regs.gl_front_face = (b[1] == 0)
        ? Regs::FrontFace::ClockWise : Regs::FrontFace::CounterClockWise;
    Regs::PolygonMode pm = (b[2] == 0) ? Regs::PolygonMode::Point
                         : (b[2] == 1) ? Regs::PolygonMode::Line : Regs::PolygonMode::Fill;
    m3d.regs.polygon_mode_front = pm;
    m3d.regs.polygon_mode_back = pm;
    m3d.regs.polygon_offset_point_enable = b[3] & 1u;
    m3d.regs.polygon_offset_line_enable = (b[3] >> 1) & 1u;
    m3d.regs.polygon_offset_fill_enable = (b[3] >> 2) & 1u;
}

void ApplyDepthStencilState(Tegra::Engines::Maxwell3D& m3d, uint64_t ds) {
    m3d.regs.depth_test_enable = (ds >> 0) & 1u;
    m3d.regs.depth_write_enabled = (ds >> 1) & 1u;
    m3d.regs.stencil_enable = (ds >> 2) & 1u;
    m3d.regs.stencil_two_side_enable = 1;
    m3d.regs.depth_test_func = MapCmp(static_cast<uint32_t>((ds >> 4) & 0xFu));
    m3d.regs.stencil_front_op.func = MapCmp(static_cast<uint32_t>((ds >> 8) & 0xFu));
    m3d.regs.stencil_back_op.func = MapCmp(static_cast<uint32_t>((ds >> 12) & 0xFu));
    m3d.regs.stencil_front_op.fail = MapStencilOp(static_cast<uint32_t>((ds >> 16) & 0xFu));
    m3d.regs.stencil_front_op.zfail = MapStencilOp(static_cast<uint32_t>((ds >> 20) & 0xFu));
    m3d.regs.stencil_front_op.zpass = MapStencilOp(static_cast<uint32_t>((ds >> 24) & 0xFu));
    m3d.regs.stencil_back_op.fail = MapStencilOp(static_cast<uint32_t>((ds >> 28) & 0xFu));
    m3d.regs.stencil_back_op.zfail = MapStencilOp(static_cast<uint32_t>((ds >> 32) & 0xFu));
    m3d.regs.stencil_back_op.zpass = MapStencilOp(static_cast<uint32_t>((ds >> 36) & 0xFu));
}

void ApplyMultisampleState(Tegra::Engines::Maxwell3D& m3d, const uint8_t ms[24]) {
    m3d.regs.anti_alias_enable = ms[0] & 1u;
    m3d.regs.anti_alias_alpha_control.alpha_to_coverage.Assign(ms[1] & 1u);
    m3d.regs.anti_alias_samples_mode = MapMsaa(ms[4]);
}

} // namespace Cereza::Eden
