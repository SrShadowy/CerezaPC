/*
 * CerezaPC Eden Vulkan 1.3 Bridge — Texture Layout, TIC & TSC Descriptors
 * Linux First: Pure POSIX / C++23, zero <windows.h> leakage.
 * Budget: <= 300 lines.
 */

#include <algorithm>
#include <cmath>
#include <cstring>

#include "eden_vk_conv.hpp"
#include "video_core/textures/texture.h"

namespace Cereza::Eden {

namespace {
using TT = Tegra::Texture::TextureFormat;
using CT = Tegra::Texture::ComponentType;
using SW = Tegra::Texture::SwizzleSource;

struct NvnTexFmtInfo {
    TT fmt;
    CT r, g, b, a;
    uint8_t is_srgb, is_bgra, is_rgbx, is_depth;
    uint8_t bpb, bw, bh;
};

struct SpecFmtRow {
    uint8_t nvn;
    NvnTexFmtInfo info;
};

constexpr NvnTexFmtInfo BasicFmt(TT f, CT c, uint8_t bpb, uint8_t rgbx = 0) {
    return {f, c, c, c, c, 0, 0, rgbx, 0, bpb, 1, 1};
}

constexpr NvnTexFmtInfo BcFmt(TT f, CT c, uint8_t bpb, uint8_t srgb = 0, uint8_t rgbx = 0) {
    return {f, c, c, c, c, srgb, 0, rgbx, 0, bpb, 4, 4};
}

NvnTexFmtInfo MapTexFormat(int nf) {
    if ((nf >= 0x01 && nf <= 0x30) || (nf >= 0x6D && nf <= 0x78)) {
        int comps = (nf >= 0x6D) ? 4 : ((nf - 1) / 12 + 1);
        int t = (nf >= 0x6D) ? (nf - 0x6D) : ((nf - 1) % 12);
        static constexpr CT ct[12] = {
            CT::UNORM, CT::SNORM, CT::UINT, CT::SINT, CT::FLOAT, CT::UNORM,
            CT::SNORM, CT::UINT, CT::SINT, CT::FLOAT, CT::UINT, CT::SINT,
        };
        static constexpr uint8_t sz[12] = {1, 1, 1, 1, 2, 2, 2, 2, 2, 4, 4, 4};
        TT tf = TT::A8B8G8R8;
        if (comps == 1) tf = (t < 4) ? TT::R8 : (t < 9) ? TT::R16 : TT::R32;
        else if (comps == 2) tf = (t < 4) ? TT::G8R8 : (t < 9) ? TT::R16G16 : TT::R32G32;
        else if (comps == 3 && t == 9) tf = TT::R32G32B32;
        else tf = (t < 4) ? TT::A8B8G8R8 : (t < 9) ? TT::R16G16B16A16 : TT::R32G32B32A32;
        return BasicFmt(tf, ct[t], static_cast<uint8_t>(comps * sz[t]), nf >= 0x6D ? 1 : 0);
    }
    if (nf >= 0x79 && nf <= 0x94) {
        static constexpr TT astc_tf[14] = {
            TT::ASTC_2D_4X4, TT::ASTC_2D_5X4, TT::ASTC_2D_5X5, TT::ASTC_2D_6X5,
            TT::ASTC_2D_6X6, TT::ASTC_2D_8X5, TT::ASTC_2D_8X6, TT::ASTC_2D_8X8,
            TT::ASTC_2D_10X5, TT::ASTC_2D_10X6, TT::ASTC_2D_10X8, TT::ASTC_2D_10X10,
            TT::ASTC_2D_12X10, TT::ASTC_2D_12X12,
        };
        static constexpr uint8_t astc_dim[14][2] = {
            {4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}, {8, 5}, {8, 6},
            {8, 8}, {10, 5}, {10, 6}, {10, 8}, {10, 10}, {12, 10}, {12, 12},
        };
        int i = (nf - 0x79) % 14;
        return {astc_tf[i], CT::UNORM, CT::UNORM, CT::UNORM, CT::UNORM,
                static_cast<uint8_t>(nf >= 0x87), 0, 0, 0, 16, astc_dim[i][0], astc_dim[i][1]};
    }
    static constexpr SpecFmtRow kSpec[] = {
        {0x31, BasicFmt(TT::R8, CT::UINT, 1)},
        {0x32, {TT::Z16, CT::UNORM, CT::UINT, CT::UINT, CT::UINT, 0, 0, 0, 1, 2, 1, 1}},
        {0x33, {TT::X8Z24, CT::UNORM, CT::UINT, CT::UINT, CT::UINT, 0, 0, 0, 1, 4, 1, 1}},
        {0x34, {TT::Z32, CT::FLOAT, CT::UINT, CT::UINT, CT::UINT, 0, 0, 0, 1, 4, 1, 1}},
        {0x35, {TT::S8Z24, CT::UNORM, CT::UINT, CT::UINT, CT::UINT, 0, 0, 0, 1, 4, 1, 1}},
        {0x36, {TT::Z32_X24S8, CT::FLOAT, CT::UINT, CT::UNORM, CT::UNORM, 0, 0, 0, 1, 8, 1, 1}},
        {0x37, {TT::A8B8G8R8, CT::UNORM, CT::UNORM, CT::UNORM, CT::UNORM, 1, 0, 1, 0, 4, 1, 1}},
        {0x38, {TT::A8B8G8R8, CT::UNORM, CT::UNORM, CT::UNORM, CT::UNORM, 1, 0, 0, 0, 4, 1, 1}},
        {0x39, BasicFmt(TT::A4B4G4R4, CT::UNORM, 2)},
        {0x3A, BasicFmt(TT::A1B5G5R5, CT::UNORM, 2, 1)},
        {0x3B, BasicFmt(TT::A1B5G5R5, CT::UNORM, 2)},
        {0x3C, BasicFmt(TT::B5G6R5, CT::UNORM, 2, 1)},
        {0x3D, BasicFmt(TT::A2B10G10R10, CT::UNORM, 4)},
        {0x3E, BasicFmt(TT::A2B10G10R10, CT::UINT, 4)},
        {0x3F, BasicFmt(TT::B10G11R11, CT::FLOAT, 4)},
        {0x40, BasicFmt(TT::E5B9G9R9, CT::FLOAT, 4)},
        {0x41, BcFmt(TT::DXT1, CT::UNORM, 8, 0, 1)}, {0x42, BcFmt(TT::DXT1, CT::UNORM, 8)},
        {0x43, BcFmt(TT::DXT23, CT::UNORM, 16)},     {0x44, BcFmt(TT::DXT45, CT::UNORM, 16)},
        {0x45, BcFmt(TT::DXT1, CT::UNORM, 8, 1, 1)}, {0x46, BcFmt(TT::DXT1, CT::UNORM, 8, 1)},
        {0x47, BcFmt(TT::DXT23, CT::UNORM, 16, 1)},  {0x48, BcFmt(TT::DXT45, CT::UNORM, 16, 1)},
        {0x49, BcFmt(TT::DXN1, CT::UNORM, 8)},       {0x4A, BcFmt(TT::DXN1, CT::SNORM, 8)},
        {0x4B, BcFmt(TT::DXN2, CT::UNORM, 16)},      {0x4C, BcFmt(TT::DXN2, CT::SNORM, 16)},
        {0x4D, BcFmt(TT::BC7U, CT::UNORM, 16)},      {0x4E, BcFmt(TT::BC7U, CT::UNORM, 16, 1)},
        {0x4F, BcFmt(TT::BC6H_S16, CT::FLOAT, 16)},  {0x50, BcFmt(TT::BC6H_U16, CT::FLOAT, 16)},
        {0x95, {TT::B5G6R5, CT::UNORM, CT::UNORM, CT::UNORM, CT::UNORM, 0, 1, 1, 0, 2, 1, 1}},
        {0x96, {TT::A1B5G5R5, CT::UNORM, CT::UNORM, CT::UNORM, CT::UNORM, 0, 1, 1, 0, 2, 1, 1}},
        {0x97, {TT::A1B5G5R5, CT::UNORM, CT::UNORM, CT::UNORM, CT::UNORM, 0, 1, 0, 0, 2, 1, 1}},
        {0x98, BasicFmt(TT::A5B5G5R1, CT::UNORM, 2)},
        {0x99, {TT::A8B8G8R8, CT::UNORM, CT::UNORM, CT::UNORM, CT::UNORM, 0, 1, 1, 0, 4, 1, 1}},
        {0x9A, {TT::A8B8G8R8, CT::UNORM, CT::UNORM, CT::UNORM, CT::UNORM, 0, 1, 0, 0, 4, 1, 1}},
        {0x9B, {TT::A8B8G8R8, CT::UNORM, CT::UNORM, CT::UNORM, CT::UNORM, 1, 1, 1, 0, 4, 1, 1}},
        {0x9C, {TT::A8B8G8R8, CT::UNORM, CT::UNORM, CT::UNORM, CT::UNORM, 1, 1, 0, 0, 4, 1, 1}},
    };
    for (const auto& r : kSpec) if (r.nvn == nf) return r.info;
    return BasicFmt(TT::A8B8G8R8, CT::UNORM, 4);
}

uint8_t RuleBlockLog2(int dim, int mul_shift) {
    int v = dim + dim / 2;
    return v >= (16 << mul_shift) ? 4 : v >= (8 << mul_shift) ? 3 : v >= (4 << mul_shift) ? 2 : v >= (2 << mul_shift) ? 1 : 0;
}

SW MapSwizzle(uint8_t swz, bool is_int, bool bgra, bool rgbx) {
    if (bgra) swz = (swz == 2) ? 4 : (swz == 4) ? 2 : swz;
    if (rgbx && swz == 5) swz = 1;
    static constexpr SW kSwz[6] = {SW::Zero, SW::OneFloat, SW::R, SW::G, SW::B, SW::A};
    if (swz == 1 && is_int) return SW::OneInt;
    return swz < 6 ? kSwz[swz] : SW::Zero;
}

Tegra::Texture::TextureType MapTarget(int nvn_target) {
    using Ty = Tegra::Texture::TextureType;
    static constexpr Ty kTgt[11] = {
        Ty::Texture1D, Ty::Texture2D, Ty::Texture3D, Ty::Texture1DArray,
        Ty::Texture2DArray, Ty::Texture2D, Ty::Texture2DArray, Ty::Texture2DNoMipmap,
        Ty::TextureCubemap, Ty::TextureCubeArray, Ty::Texture1DBuffer,
    };
    return (nvn_target >= 0 && nvn_target < 11) ? kTgt[nvn_target] : Ty::Texture2D;
}
} // namespace

TexSubresourceLayout ComputeTexSubresourceLayout(const BridgeTexture& tex, int level) {
    TexSubresourceLayout out{};
    auto fm = MapTexFormat(tex.format);
    out.bpb = fm.bpb;
    out.bw = fm.bw;
    out.bh = fm.bh;
    bool is3d = (tex.target == 2);
    if (tex.is_linear) {
        out.wb = static_cast<uint32_t>((tex.width + fm.bw - 1) / fm.bw);
        out.hb = static_cast<uint32_t>((tex.height + fm.bh - 1) / fm.bh);
        out.ld = 1u;
        uint32_t row_bytes = tex.stride > 0 ? tex.stride : ((out.wb * fm.bpb + 31u) & ~31u);
        out.layer_stride = static_cast<size_t>(row_bytes) * out.hb;
        out.mip_size = out.layer_stride;
        return out;
    }
    int levels = std::max(1, tex.levels);
    int target_lvl = std::clamp(level, 0, levels - 1);
    size_t layer_sz = 0;
    for (int l = 0; l < levels; ++l) {
        size_t wb = static_cast<size_t>((std::max(1, tex.width >> l) + fm.bw - 1) / fm.bw);
        size_t hb = static_cast<size_t>((std::max(1, tex.height >> l) + fm.bh - 1) / fm.bh);
        size_t ld = is3d ? static_cast<size_t>(std::max(1, tex.depth >> l)) : 1u;
        int lbh = tex.bh_log2, lbd = tex.bd_log2;
        while (lbh > 0 && hb <= static_cast<size_t>((8 << lbh) / 2)) lbh--;
        while (lbd > 0 && ld <= static_cast<size_t>((1 << lbd) / 2)) lbd--;
        size_t gx = (wb * fm.bpb + 63u) / 64u;
        size_t gy = (hb + (8u << lbh) - 1) / (8u << lbh);
        size_t gz = (ld + (1u << lbd) - 1) / (1u << lbd);
        size_t sz = (gx * 64u) * (gy * (8u << lbh)) * (gz << lbd);
        if (l == target_lvl) {
            out.mip_offset = layer_sz;
            out.mip_size = sz;
            out.wb = static_cast<uint32_t>(wb);
            out.hb = static_cast<uint32_t>(hb);
            out.ld = static_cast<uint32_t>(ld);
            out.bh_log2 = static_cast<uint8_t>(lbh);
            out.bd_log2 = static_cast<uint8_t>(lbd);
        }
        layer_sz += sz;
    }
    size_t align_blk = 512ull << (tex.bh_log2 + tex.bd_log2);
    out.layer_stride = (layer_sz + align_blk - 1) & ~(align_blk - 1);
    return out;
}

void ComputeTextureLayout(BridgeTexture& tex, const NvnVkTexBuilder& b) {
    tex.width = b.width > 0 ? b.width : 1;
    tex.height = b.height > 0 ? b.height : 1;
    tex.depth = b.depth > 0 ? b.depth : 1;
    tex.levels = b.levels > 0 ? b.levels : 1;
    tex.format = b.format;
    tex.target = b.target;
    tex.flags = b.flags;
    tex.samples = b.samples > 0 ? b.samples : 1;
    tex.dsmode = b.dsmode;
    tex.pool_guest = b.pool;
    tex.offset = b.offset;
    std::memcpy(tex.swz, b.swz, 4);

    auto fm = MapTexFormat(tex.format);
    tex.is_linear = (b.flags & 0x50) != 0 ? 1 : 0;
    if (tex.is_linear) {
        size_t row_blk = static_cast<size_t>((tex.width + fm.bw - 1) / fm.bw);
        tex.stride = b.stride > 0 ? static_cast<uint32_t>(b.stride)
                                  : static_cast<uint32_t>((row_blk * fm.bpb + 31u) & ~31ull);
        tex.bw_log2 = tex.bh_log2 = tex.bd_log2 = 0;
        size_t hrows = static_cast<size_t>((tex.height + fm.bh - 1) / fm.bh);
        tex.size = static_cast<size_t>(tex.stride) * hrows * static_cast<size_t>(tex.depth);
        return;
    }

    int hrows = (tex.height + fm.bh - 1) / fm.bh;
    bool is3d = (tex.target == 2);
    tex.bw_log2 = (b.has_layout && b.layout[1] <= 5) ? b.layout[1] : 0;
    tex.bh_log2 = b.has_layout ? static_cast<uint8_t>(b.layout[0] & 7u)
                               : (is3d ? 0 : RuleBlockLog2(hrows, 3));
    tex.bd_log2 = is3d ? RuleBlockLog2(tex.depth, 0) : 0;
    tex.stride = 0;

    int layers = (tex.target == 8 && tex.depth == 1) ? 6 : (is3d ? 1 : tex.depth);
    tex.size = ComputeTexSubresourceLayout(tex, 0).layer_stride * static_cast<size_t>(std::max(1, layers));
}

void FillTicEntry(const BridgeTexture& tex, const NvnVkTexView* view,
                  Tegra::Texture::TICEntry& tic) {
    std::memset(&tic, 0, sizeof(tic));
    int fmt = (view && (view->set & 4) && view->format) ? view->format : tex.format;
    int target = (view && (view->set & 0x20)) ? view->target : tex.target;
    int min_lvl = (view && (view->set & 1)) ? std::max(0, static_cast<int>(view->lvl0)) : 0;
    int num_lvl = (view && (view->set & 1) && view->nlvl > 0) ? view->nlvl : tex.levels;
    int max_lvl = std::clamp(min_lvl + num_lvl - 1, 0, std::max(0, tex.levels - 1));
    int base_lay = (view && (view->set & 2)) ? std::max(0, static_cast<int>(view->lay0)) : 0;
    int num_lay = (view && (view->set & 2) && view->nlay > 0) ? view->nlay : tex.depth;

    auto fm = MapTexFormat(fmt);
    bool is_int = (fm.r == CT::UINT || fm.r == CT::SINT);
    const uint8_t* swz = (view && (view->set & 8)) ? view->swz : tex.swz;
    tic.format.Assign(fm.fmt);
    tic.r_type.Assign(fm.r);
    tic.g_type.Assign(fm.g);
    tic.b_type.Assign(fm.b);
    tic.a_type.Assign(fm.a);
    // NVN depth-stencil mode STENCIL (1) on a D24S8 / D32FS8 texture reads the stencil channel. Eden builds a stencil
    // view of such an image when no swizzle component is R (R = depth, G = stencil), so R becomes G. Without this the
    // fog mask (texelFetch(...).x & 16) tested bits of the depth float: horizontal stripes in the fog.
    int dsmode = (view && (view->set & 0x10)) ? view->dsmode : tex.dsmode;
    bool stencil_view = dsmode == 1 && (fmt == 0x35 || fmt == 0x36);
    auto source = [&](uint8_t s) {
        SW mapped = MapSwizzle(s, is_int, fm.is_bgra, fm.is_rgbx);
        return (stencil_view && mapped == SW::R) ? SW::G : mapped;
    };
    tic.x_source.Assign(source(swz[0]));
    tic.y_source.Assign(source(swz[1]));
    tic.z_source.Assign(source(swz[2]));
    tic.w_source.Assign(source(swz[3]));

    tic.address_low = static_cast<uint32_t>(tex.gpu_addr & 0xFFFFFFFFu);
    tic.address_high.Assign(static_cast<uint32_t>((tex.gpu_addr >> 32) & 0xFFFFu));
    tic.layer_base_0_2.Assign(static_cast<uint32_t>(base_lay & 7));
    tic.layer_base_3_7.Assign(static_cast<uint32_t>((base_lay >> 3) & 0x1F));
    tic.layer_base_8_10.Assign(static_cast<uint32_t>((base_lay >> 8) & 7));
    tic.srgb_conversion.Assign(fm.is_srgb);
    tic.depth_texture.Assign(fm.is_depth);
    tic.normalized_coords.Assign(target == 7 ? 0u : 1u);
    tic.texture_type.Assign(MapTarget(target));
    auto msaa = Tegra::Texture::MsaaMode::Msaa1x1;
    if (tex.samples == 2) msaa = Tegra::Texture::MsaaMode::Msaa2x1;
    else if (tex.samples == 4) msaa = Tegra::Texture::MsaaMode::Msaa2x2;
    else if (tex.samples == 8) msaa = Tegra::Texture::MsaaMode::Msaa4x2;
    else if (tex.samples == 16) msaa = Tegra::Texture::MsaaMode::Msaa4x4;
    tic.msaa_mode.Assign(msaa);

    if (target == 10) {
        uint32_t wm1 = static_cast<uint32_t>(std::max(1, tex.width) - 1);
        tic.header_version.Assign(Tegra::Texture::TICHeaderVersion::OneDBuffer);
        tic.buffer_low_width_minus_one.Assign(wm1 & 0xFFFFu);
        tic.buffer_high_width_minus_one.Assign((wm1 >> 16) & 0xFFFFu);
    } else if (tex.is_linear) {
        tic.header_version.Assign(Tegra::Texture::TICHeaderVersion::Pitch);
        tic.pitch_high.Assign(std::max<uint32_t>(1u, tex.stride >> 5));
        tic.width_minus_one.Assign(static_cast<uint32_t>(std::max(1, tex.width) - 1));
    } else {
        tic.header_version.Assign(Tegra::Texture::TICHeaderVersion::BlockLinear);
        tic.block_width.Assign(tex.bw_log2);
        tic.block_height.Assign(tex.bh_log2);
        tic.block_depth.Assign(tex.bd_log2);
        tic.width_minus_one.Assign(static_cast<uint32_t>(std::max(1, tex.width) - 1));
    }
    tic.height_minus_1.Assign(static_cast<uint32_t>(std::max(1, tex.height) - 1));
    int dm1 = (target == 2) ? (std::max(1, tex.depth) - 1)
            : (target == 3 || target == 4 || target == 6) ? (std::max(1, num_lay) - 1)
            : (target == 9) ? (std::max(1, num_lay / 6) - 1) : 0;
    tic.depth_minus_1.Assign(static_cast<uint32_t>(dm1));
    tic.max_mip_level.Assign(tex.is_linear ? 0u : static_cast<uint32_t>(std::clamp(tex.levels - 1, 0, 15)));
    tic.res_min_mip_level.Assign(tex.is_linear ? 0u : static_cast<uint32_t>(std::clamp(min_lvl, 0, 15)));
    tic.res_max_mip_level.Assign(tex.is_linear ? 0u : static_cast<uint32_t>(std::clamp(max_lvl, min_lvl, 15)));
}

void FillTscEntry(const NvnVkSamplerParams& smp, Tegra::Texture::TSCEntry& tsc) {
    using WM = Tegra::Texture::WrapMode;
    using TF = Tegra::Texture::TextureFilter;
    using MF = Tegra::Texture::TextureMipmapFilter;
    static constexpr WM wrap_lut[8] = {
        WM::Clamp, WM::Wrap, WM::MirrorOnceClampOGL, WM::MirrorOnceClampToEdge,
        WM::MirrorOnceBorder, WM::Border, WM::Mirror, WM::ClampToEdge,
    };
    static constexpr TF min_lut[6] = {
        TF::Nearest, TF::Linear, TF::Nearest, TF::Linear, TF::Nearest, TF::Linear,
    };
    static constexpr MF mip_lut[6] = {
        MF::None, MF::None, MF::Nearest, MF::Nearest, MF::Linear, MF::Linear,
    };
    std::memset(&tsc, 0, sizeof(tsc));
    tsc.wrap_u.Assign(wrap_lut[smp.ws & 7u]);
    tsc.wrap_v.Assign(wrap_lut[smp.wt & 7u]);
    tsc.wrap_p.Assign(wrap_lut[smp.wr & 7u]);
    tsc.depth_compare_enabled.Assign(smp.cmode != 0 ? 1u : 0u);
    tsc.depth_compare_func.Assign(static_cast<Tegra::Texture::DepthCompareFunc>(
        (smp.cfunc >= 1 && smp.cfunc <= 8) ? (smp.cfunc - 1u) : 1u));
    tsc.mag_filter.Assign(smp.mag == 0 ? TF::Nearest : TF::Linear);
    uint8_t mf = smp.min < 6 ? smp.min : 1;
    tsc.min_filter.Assign(min_lut[mf]);
    tsc.mipmap_filter.Assign(mip_lut[mf]);
    tsc.reduction_filter.Assign(static_cast<Tegra::Texture::SamplerReduction>(
        smp.reduction < 3 ? smp.reduction : 0));
    uint32_t aniso = smp.aniso >= 16.0f ? 4u : smp.aniso >= 8.0f ? 3u
                   : smp.aniso >= 4.0f ? 2u : smp.aniso >= 2.0f ? 1u : 0u;
    tsc.max_anisotropy.Assign(aniso);
    tsc.mip_lod_bias.Assign(static_cast<uint32_t>(std::lround(smp.bias * 256.0f)) & 0x1FFFu);
    tsc.min_lod_clamp.Assign(static_cast<uint32_t>(std::clamp<int32_t>(std::lround(smp.lodmin * 256.0f), 0, 0xFFF)));
    tsc.max_lod_clamp.Assign(static_cast<uint32_t>(std::clamp<int32_t>(std::lround(smp.lodmax * 256.0f), 0, 0xFFF)));
    std::memcpy(tsc.border_color.data(), smp.border, 16);
}

} // namespace Cereza::Eden
