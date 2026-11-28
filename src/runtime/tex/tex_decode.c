/* tex_decode.c - NVN texture formats, layout dispatcher and software decoder API.
 * Pure C11/POSIX implementation.
 * Modular budget: <= 450 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "tex_decode.h"
#include "tex_internal.h"

enum {
    GL_R8_ = 0x8229, GL_R8_SNORM_ = 0x8F94, GL_R8UI_ = 0x8232, GL_R8I_ = 0x8231, GL_R16F_ = 0x822D, GL_R16_ = 0x822A, GL_R16_SNORM_ = 0x8F98,
    GL_R16UI_ = 0x8234, GL_R16I_ = 0x8233, GL_R32F_ = 0x822E, GL_R32UI_ = 0x8236, GL_R32I_ = 0x8235,
    GL_RG8_ = 0x822B, GL_RG8_SNORM_ = 0x8F95, GL_RG8UI_ = 0x8238, GL_RG8I_ = 0x8237, GL_RG16F_ = 0x822F, GL_RG16_ = 0x822C, GL_RG16_SNORM_ = 0x8F99,
    GL_RG16UI_ = 0x823A, GL_RG16I_ = 0x8239, GL_RG32F_ = 0x8230, GL_RG32UI_ = 0x823C, GL_RG32I_ = 0x823B,
    GL_RGB8_ = 0x8051, GL_RGB8_SNORM_ = 0x8F96, GL_RGB8UI_ = 0x8D7D, GL_RGB8I_ = 0x8D8F, GL_RGB16F_ = 0x881B, GL_RGB16_ = 0x8054, GL_RGB16_SNORM_ = 0x8F9A,
    GL_RGB16UI_ = 0x8D77, GL_RGB16I_ = 0x8D89, GL_RGB32F_ = 0x8815, GL_RGB32UI_ = 0x8D71, GL_RGB32I_ = 0x8D83,
    GL_RGBA8_ = 0x8058, GL_RGBA8_SNORM_ = 0x8F97, GL_RGBA8UI_ = 0x8D7C, GL_RGBA8I_ = 0x8D8E, GL_RGBA16F_ = 0x881A, GL_RGBA16_ = 0x805B, GL_RGBA16_SNORM_ = 0x8F9B,
    GL_RGBA16UI_ = 0x8D76, GL_RGBA16I_ = 0x8D88, GL_RGBA32F_ = 0x8814, GL_RGBA32UI_ = 0x8D70, GL_RGBA32I_ = 0x8D82,
    GL_UNSIGNED_BYTE_ = 0x1401, GL_BYTE_ = 0x1400, GL_UNSIGNED_SHORT_ = 0x1403, GL_SHORT_ = 0x1402, GL_UNSIGNED_INT_ = 0x1405, GL_INT_ = 0x1404,
    GL_FLOAT_ = 0x1406, GL_HALF_FLOAT_ = 0x140B,
    GL_RED_ = 0x1903, GL_RG_ = 0x8227, GL_RGB_ = 0x1907, GL_RGBA_ = 0x1908, GL_BGR_ = 0x80E0, GL_BGRA_ = 0x80E1,
    GL_RED_INTEGER_ = 0x8D94, GL_RG_INTEGER_ = 0x8228, GL_RGB_INTEGER_ = 0x8D98, GL_RGBA_INTEGER_ = 0x8D99,
    GL_DEPTH_COMPONENT_ = 0x1902, GL_DEPTH_STENCIL_ = 0x84F9, GL_STENCIL_INDEX_ = 0x1901,
    GL_STENCIL_INDEX8_ = 0x8D48, GL_DEPTH_COMPONENT16_ = 0x81A5, GL_DEPTH_COMPONENT24_ = 0x81A6, GL_DEPTH_COMPONENT32F_ = 0x8CAC,
    GL_DEPTH24_STENCIL8_ = 0x88F0, GL_DEPTH32F_STENCIL8_ = 0x8CAD, GL_UNSIGNED_INT_24_8_ = 0x84FA, GL_FLOAT_32_UNSIGNED_INT_24_8_REV_ = 0x8DAD,
    GL_SRGB8_ = 0x8C41, GL_SRGB8_ALPHA8_ = 0x8C43, GL_RGBA4_ = 0x8056, GL_RGB5_ = 0x8050, GL_RGB5_A1_ = 0x8057, GL_RGB565_ = 0x8D62,
    GL_RGB10_A2_ = 0x8059, GL_RGB10_A2UI_ = 0x906F, GL_R11F_G11F_B10F_ = 0x8C3A, GL_RGB9_E5_ = 0x8C3D,
    GL_UNSIGNED_SHORT_4_4_4_4_ = 0x8033, GL_UNSIGNED_SHORT_5_5_5_1_ = 0x8034, GL_UNSIGNED_SHORT_1_5_5_5_REV_ = 0x8366,
    GL_UNSIGNED_SHORT_5_6_5_ = 0x8363, GL_UNSIGNED_SHORT_5_6_5_REV_ = 0x8364, GL_UNSIGNED_INT_2_10_10_10_REV_ = 0x8368,
    GL_UNSIGNED_INT_10F_11F_11F_REV_ = 0x8C3B, GL_UNSIGNED_INT_5_9_9_9_REV_ = 0x8C3E,
    GL_COMPRESSED_RGB_S3TC_DXT1_ = 0x83F0, GL_COMPRESSED_RGBA_S3TC_DXT1_ = 0x83F1, GL_COMPRESSED_RGBA_S3TC_DXT3_ = 0x83F2, GL_COMPRESSED_RGBA_S3TC_DXT5_ = 0x83F3,
    GL_COMPRESSED_SRGB_S3TC_DXT1_ = 0x8C4C, GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_ = 0x8C4D, GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_ = 0x8C4E, GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_ = 0x8C4F,
    GL_COMPRESSED_RED_RGTC1_ = 0x8DBB, GL_COMPRESSED_SIGNED_RED_RGTC1_ = 0x8DBC, GL_COMPRESSED_RG_RGTC2_ = 0x8DBD, GL_COMPRESSED_SIGNED_RG_RGTC2_ = 0x8DBE,
    GL_COMPRESSED_RGBA_BPTC_UNORM_ = 0x8E8C, GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM_ = 0x8E8D, GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT_ = 0x8E8E, GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT_ = 0x8E8F,
    GL_COMPRESSED_RGBA_ASTC_4x4_ = 0x93B0, GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_ = 0x93D0
};

static TexFormat g_fmt[TEX_FMT_COUNT];
static int g_fmt_ready;

static void fmt_set_default_swz(TexFormat *f) {
    f->swz[0] = TEX_SWZ_R;
    f->swz[1] = f->ncomp >= 2 ? TEX_SWZ_G : TEX_SWZ_ZERO;
    f->swz[2] = f->ncomp >= 3 ? TEX_SWZ_B : TEX_SWZ_ZERO;
    f->swz[3] = f->ncomp >= 4 ? TEX_SWZ_A : TEX_SWZ_ONE;
}

static void fmt_build(void) {
    static const char *k_comp[4] = {"R", "RG", "RGB", "RGBA"};
    static const char *k_t12[12] = {"8", "8SN", "8UI", "8I", "16F", "16", "16SN", "16UI", "16I", "32F", "32UI", "32I"};
    static const uint16_t k_int12[4][12] = {
        {GL_R8_, GL_R8_SNORM_, GL_R8UI_, GL_R8I_, GL_R16F_, GL_R16_, GL_R16_SNORM_, GL_R16UI_, GL_R16I_, GL_R32F_, GL_R32UI_, GL_R32I_},
        {GL_RG8_, GL_RG8_SNORM_, GL_RG8UI_, GL_RG8I_, GL_RG16F_, GL_RG16_, GL_RG16_SNORM_, GL_RG16UI_, GL_RG16I_, GL_RG32F_, GL_RG32UI_, GL_RG32I_},
        {GL_RGB8_, GL_RGB8_SNORM_, GL_RGB8UI_, GL_RGB8I_, GL_RGB16F_, GL_RGB16_, GL_RGB16_SNORM_, GL_RGB16UI_, GL_RGB16I_, GL_RGB32F_, GL_RGB32UI_, GL_RGB32I_},
        {GL_RGBA8_, GL_RGBA8_SNORM_, GL_RGBA8UI_, GL_RGBA8I_, GL_RGBA16F_, GL_RGBA16_, GL_RGBA16_SNORM_, GL_RGBA16UI_, GL_RGBA16I_, GL_RGBA32F_, GL_RGBA32UI_, GL_RGBA32I_}};
    static const uint16_t k_type12[12] = {GL_UNSIGNED_BYTE_, GL_BYTE_, GL_UNSIGNED_BYTE_, GL_BYTE_, GL_HALF_FLOAT_, GL_UNSIGNED_SHORT_, GL_SHORT_, GL_UNSIGNED_SHORT_, GL_SHORT_, GL_FLOAT_, GL_UNSIGNED_INT_, GL_INT_};
    static const uint8_t k_size12[12] = {1, 1, 1, 1, 2, 2, 2, 2, 2, 4, 4, 4}, k_isint12[12] = {0, 0, 1, 1, 0, 0, 0, 1, 1, 0, 1, 1};
    static const uint8_t k_snorm12[12] = {0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0}, k_float12[12] = {0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0};
    static const uint16_t k_pix[4] = {GL_RED_, GL_RG_, GL_RGB_, GL_RGBA_}, k_pixint[4] = {GL_RED_INTEGER_, GL_RG_INTEGER_, GL_RGB_INTEGER_, GL_RGBA_INTEGER_};
    static const uint8_t k_astc[14][2] = {{4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}, {8, 5}, {8, 6}, {8, 8}, {10, 5}, {10, 6}, {10, 8}, {10, 10}, {12, 10}, {12, 12}};
    static const char *k_astc_name[14] = {"ASTC_4x4", "ASTC_5x4", "ASTC_5x5", "ASTC_6x5", "ASTC_6x6", "ASTC_8x5", "ASTC_8x6", "ASTC_8x8", "ASTC_10x5", "ASTC_10x6", "ASTC_10x8", "ASTC_10x10", "ASTC_12x10", "ASTC_12x12"};
    static const char *k_astc_name_srgb[14] = {"ASTC_4x4_SRGB", "ASTC_5x4_SRGB", "ASTC_5x5_SRGB", "ASTC_6x5_SRGB", "ASTC_6x6_SRGB", "ASTC_8x5_SRGB", "ASTC_8x6_SRGB", "ASTC_8x8_SRGB", "ASTC_10x5_SRGB", "ASTC_10x6_SRGB", "ASTC_10x8_SRGB", "ASTC_10x10_SRGB", "ASTC_12x10_SRGB", "ASTC_12x12_SRGB"};
    static char names[48][16];
    memset(g_fmt, 0, sizeof g_fmt);
    for (int nf = 0; nf < TEX_FMT_COUNT; nf++) {
        TexFormat *f = &g_fmt[nf];
        f->nvn = (uint16_t)nf; f->name = "?"; f->bw = f->bh = 1; f->bpb = 1; f->ncomp = 4;
        if (nf == 0) { f->name = "NONE"; f->bpb = 0; continue; }
        if ((nf >= 0x01 && nf <= 0x30) || (nf >= 0x6D && nf <= 0x78) || (nf >= 0x51 && nf <= 0x68)) {
            int comps, t, ui2f = nf >= 0x51 && nf <= 0x68;
            if (nf >= 0x6D) { comps = 4; t = nf - 0x6D; }
            else if (ui2f) { static const uint8_t m[6] = {2, 3, 7, 8, 10, 11}; comps = (nf - 0x51) / 6 + 1; t = m[(nf - 0x51) % 6]; }
            else { comps = (nf - 1) / 12 + 1; t = (nf - 1) % 12; }
            if (nf < 0x51) { sprintf(names[nf - 1], "%s%s", k_comp[comps - 1], k_t12[t]); f->name = names[nf - 1]; }
            else if (nf >= 0x6D) { f->name = (const char *[]){"RGBX8", "RGBX8SN", "RGBX8UI", "RGBX8I", "RGBX16F", "RGBX16", "RGBX16SN", "RGBX16UI", "RGBX16I", "RGBX32F", "RGBX32UI", "RGBX32I"}[t]; }
            else f->name = "UI2F/I2F (vertex only)";
            f->gl_internal = k_int12[comps - 1][t]; f->gl_format = k_isint12[t] ? k_pixint[comps - 1] : k_pix[comps - 1]; f->gl_type = k_type12[t];
            f->bpb = (uint8_t)(comps * k_size12[t]); f->ncomp = (uint8_t)(nf >= 0x6D ? 3 : comps);
            f->is_int = k_isint12[t]; f->snorm = k_snorm12[t]; f->is_float = k_float12[t];
            fmt_set_default_swz(f);
            continue;
        }
        if (nf >= 0x79 && nf <= 0x94) {
            int i = (nf - 0x79) % 14;
            f->srgb = nf >= 0x87; f->name = f->srgb ? k_astc_name_srgb[i] : k_astc_name[i];
            f->bw = k_astc[i][0]; f->bh = k_astc[i][1]; f->bpb = 16; f->compressed = 1; f->codec = TEX_CODEC_ASTC;
            f->gl_internal = (uint16_t)((f->srgb ? GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_ : GL_COMPRESSED_RGBA_ASTC_4x4_) + i);
            f->sw_decode = 1; f->gl_sw_internal = f->srgb ? GL_SRGB8_ALPHA8_ : GL_RGBA8_;
            fmt_set_default_swz(f);
            continue;
        }
#define U(nm, in, fo, ty, b, nc) (f->name = nm, f->gl_internal = in, f->gl_format = fo, f->gl_type = ty, f->bpb = b, f->ncomp = nc)
#define BCF(nm, in, b, nc, cd) (f->name = nm, f->gl_internal = in, f->bpb = b, f->bw = f->bh = 4, f->compressed = 1, f->codec = cd, f->ncomp = nc)
        switch (nf) {
        case 0x31: U("STENCIL8", GL_STENCIL_INDEX8_, GL_STENCIL_INDEX_, GL_UNSIGNED_BYTE_, 1, 1); f->kind = TEX_KIND_STENCIL; f->is_int = 1; break;
        case 0x32: U("DEPTH16", GL_DEPTH_COMPONENT16_, GL_DEPTH_COMPONENT_, GL_UNSIGNED_SHORT_, 2, 1); f->kind = TEX_KIND_DEPTH; break;
        case 0x33: U("DEPTH24", GL_DEPTH_COMPONENT24_, GL_DEPTH_COMPONENT_, GL_UNSIGNED_INT_, 4, 1); f->kind = TEX_KIND_DEPTH; break;
        case 0x34: U("DEPTH32F", GL_DEPTH_COMPONENT32F_, GL_DEPTH_COMPONENT_, GL_FLOAT_, 4, 1); f->kind = TEX_KIND_DEPTH; f->is_float = 1; break;
        case 0x35: U("DEPTH24_STENCIL8", GL_DEPTH24_STENCIL8_, GL_DEPTH_STENCIL_, GL_UNSIGNED_INT_24_8_, 4, 2); f->kind = TEX_KIND_DEPTH_STENCIL; break;
        case 0x36: U("DEPTH32F_STENCIL8", GL_DEPTH32F_STENCIL8_, GL_DEPTH_STENCIL_, GL_FLOAT_32_UNSIGNED_INT_24_8_REV_, 8, 2); f->kind = TEX_KIND_DEPTH_STENCIL; f->is_float = 1; break;
        case 0x37: U("RGBX8_SRGB", GL_SRGB8_ALPHA8_, GL_RGBA_, GL_UNSIGNED_BYTE_, 4, 3); f->srgb = 1; break;
        case 0x38: U("RGBA8_SRGB", GL_SRGB8_ALPHA8_, GL_RGBA_, GL_UNSIGNED_BYTE_, 4, 4); f->srgb = 1; break;
        case 0x39: U("RGBA4", GL_RGBA4_, GL_RGBA_, GL_UNSIGNED_SHORT_4_4_4_4_, 2, 4); break;
        case 0x3A: U("RGB5", GL_RGB5_, GL_RGBA_, GL_UNSIGNED_SHORT_5_5_5_1_, 2, 3); break;
        case 0x3B: U("RGB5A1", GL_RGB5_A1_, GL_RGBA_, GL_UNSIGNED_SHORT_5_5_5_1_, 2, 4); break;
        case 0x3C: U("RGB565", GL_RGB565_, GL_RGB_, GL_UNSIGNED_SHORT_5_6_5_, 2, 3); break;
        case 0x3D: U("RGB10A2", GL_RGB10_A2_, GL_RGBA_, GL_UNSIGNED_INT_2_10_10_10_REV_, 4, 4); break;
        case 0x3E: U("RGB10A2UI", GL_RGB10_A2UI_, GL_RGBA_INTEGER_, GL_UNSIGNED_INT_2_10_10_10_REV_, 4, 4); f->is_int = 1; break;
        case 0x3F: U("R11G11B10F", GL_R11F_G11F_B10F_, GL_RGB_, GL_UNSIGNED_INT_10F_11F_11F_REV_, 4, 3); f->is_float = 1; break;
        case 0x40: U("RGB9E5F", GL_RGB9_E5_, GL_RGB_, GL_UNSIGNED_INT_5_9_9_9_REV_, 4, 3); f->is_float = 1; break;
        case 0x41: BCF("RGB_DXT1", GL_COMPRESSED_RGB_S3TC_DXT1_, 8, 3, TEX_CODEC_BC1); break;
        case 0x42: BCF("RGBA_DXT1", GL_COMPRESSED_RGBA_S3TC_DXT1_, 8, 4, TEX_CODEC_BC1); break;
        case 0x43: BCF("RGBA_DXT3", GL_COMPRESSED_RGBA_S3TC_DXT3_, 16, 4, TEX_CODEC_BC2); break;
        case 0x44: BCF("RGBA_DXT5", GL_COMPRESSED_RGBA_S3TC_DXT5_, 16, 4, TEX_CODEC_BC3); break;
        case 0x45: BCF("RGB_DXT1_SRGB", GL_COMPRESSED_SRGB_S3TC_DXT1_, 8, 3, TEX_CODEC_BC1); f->srgb = 1; break;
        case 0x46: BCF("RGBA_DXT1_SRGB", GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_, 8, 4, TEX_CODEC_BC1); f->srgb = 1; break;
        case 0x47: BCF("RGBA_DXT3_SRGB", GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_, 16, 4, TEX_CODEC_BC2); f->srgb = 1; break;
        case 0x48: BCF("RGBA_DXT5_SRGB", GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_, 16, 4, TEX_CODEC_BC3); f->srgb = 1; break;
        case 0x49: BCF("RGTC1_UNORM", GL_COMPRESSED_RED_RGTC1_, 8, 1, TEX_CODEC_BC4); break;
        case 0x4A: BCF("RGTC1_SNORM", GL_COMPRESSED_SIGNED_RED_RGTC1_, 8, 1, TEX_CODEC_BC4); f->snorm = 1; break;
        case 0x4B: BCF("RGTC2_UNORM", GL_COMPRESSED_RG_RGTC2_, 16, 2, TEX_CODEC_BC5); break;
        case 0x4C: BCF("RGTC2_SNORM", GL_COMPRESSED_SIGNED_RG_RGTC2_, 16, 2, TEX_CODEC_BC5); f->snorm = 1; break;
        case 0x4D: BCF("BPTC_UNORM", GL_COMPRESSED_RGBA_BPTC_UNORM_, 16, 4, TEX_CODEC_BC7); break;
        case 0x4E: BCF("BPTC_UNORM_SRGB", GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM_, 16, 4, TEX_CODEC_BC7); f->srgb = 1; break;
        case 0x4F: BCF("BPTC_SFLOAT", GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT_, 16, 3, TEX_CODEC_BC6H); f->is_float = 1; f->snorm = 1; break;
        case 0x50: BCF("BPTC_UFLOAT", GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT_, 16, 3, TEX_CODEC_BC6H); f->is_float = 1; break;
        case 0x95: U("BGR565", GL_RGB565_, GL_BGR_, GL_UNSIGNED_SHORT_5_6_5_REV_, 2, 3); break;
        case 0x96: U("BGR5", GL_RGB5_, GL_BGRA_, GL_UNSIGNED_SHORT_1_5_5_5_REV_, 2, 3); break;
        case 0x97: U("BGR5A1", GL_RGB5_A1_, GL_BGRA_, GL_UNSIGNED_SHORT_1_5_5_5_REV_, 2, 4); break;
        case 0x98: U("A1BGR5", GL_RGB5_A1_, GL_RGBA_, GL_UNSIGNED_SHORT_5_5_5_1_, 2, 4); break;
        case 0x99: U("BGRX8", GL_RGB8_, GL_BGRA_, GL_UNSIGNED_BYTE_, 4, 3); break;
        case 0x9A: U("BGRA8", GL_RGBA8_, GL_BGRA_, GL_UNSIGNED_BYTE_, 4, 4); break;
        case 0x9B: U("BGRX8_SRGB", GL_SRGB8_ALPHA8_, GL_BGRA_, GL_UNSIGNED_BYTE_, 4, 3); f->srgb = 1; break;
        case 0x9C: U("BGRA8_SRGB", GL_SRGB8_ALPHA8_, GL_BGRA_, GL_UNSIGNED_BYTE_, 4, 4); f->srgb = 1; break;
        }
#undef U
#undef BCF
        fmt_set_default_swz(f);
    }
    g_fmt_ready = 1;
}

const TexFormat *tex_format(int nvn_format) {
    if (!g_fmt_ready) fmt_build();
    if (nvn_format < 0 || nvn_format >= TEX_FMT_COUNT) return NULL;
    return &g_fmt[nvn_format];
}

static int mipdim(int v, int l) { v >>= l; return v > 0 ? v : 1; }

int tex_layout(TexLayout *L, int target, int nf, int width, int height, int depth, int levels, int flags, size_t stride, int packaged_bh_log2, int packaged_bw_log2) {
    const TexFormat *f = tex_format(nf);
    int ok = (f != NULL);
    if (!f) f = tex_format(TEX_FMT_RGBA8);
    memset(L, 0, sizeof *L);
    L->target = target; L->format = nf; L->flags = flags;
    L->width = width > 0 ? width : 1; L->height = height > 0 ? height : 1; L->depth = depth > 0 ? depth : 1;
    L->bpb = f->bpb; L->bw = f->bw; L->bh = f->bh;
    L->is3d = (target == TEX_TARGET_3D);
    L->layers = (target == TEX_TARGET_CUBEMAP || target == TEX_TARGET_CUBEMAP_ARRAY) ? 6 * (target == TEX_TARGET_CUBEMAP_ARRAY ? L->depth : 1) : L->is3d ? 1 : L->depth;
    L->linear = (flags & (TEX_FLAG_LINEAR | TEX_FLAG_LINEAR_RENDER_TARGET)) != 0;
    if (L->linear) {
        L->levels = 1;
        L->lvl_w[0] = L->width; L->lvl_h[0] = L->height; L->lvl_d[0] = L->depth;
        L->lvl_wb[0] = (L->width + L->bw - 1) / L->bw; L->lvl_hb[0] = (L->height + L->bh - 1) / L->bh;
        L->stride = stride ? stride : (size_t)L->lvl_wb[0] * L->bpb;
        L->layer_size = L->layer_stride = L->size = L->data_size = L->lvl_size[0] = L->stride * (size_t)L->lvl_hb[0] * (size_t)L->depth;
        L->lvl_linear_size[0] = (size_t)L->lvl_wb[0] * L->bpb * L->lvl_hb[0] * L->depth;
        L->alignment = 32;
        return ok ? 0 : -1;
    }
    int maxdim = L->width > L->height ? L->width : L->height;
    if (L->is3d && L->depth > maxdim) maxdim = L->depth;
    int maxl = 1;
    while ((1 << maxl) <= maxdim) maxl++;
    L->levels = levels > 0 ? (levels < maxl ? levels : maxl) : 1;
    L->bh_log2 = packaged_bh_log2 >= 0 ? packaged_bh_log2 : (L->is3d ? 0 : tex_rule_block_height_log2((L->height + L->bh - 1) / L->bh));
    L->bd_log2 = L->is3d ? tex_rule_block_depth_log2(L->depth) : 0;
    L->bw_log2 = packaged_bw_log2 > 0 && packaged_bw_log2 <= 5 ? packaged_bw_log2 : 0;
    size_t offset = 0;
    for (int l = 0; l < L->levels; l++) {
        int w = mipdim(L->width, l), h = mipdim(L->height, l), d = L->is3d ? mipdim(L->depth, l) : 1;
        int wb = (w + L->bw - 1) / L->bw, hb = (h + L->bh - 1) / L->bh;
        L->lvl_w[l] = w; L->lvl_h[l] = h; L->lvl_d[l] = d;
        L->lvl_wb[l] = wb; L->lvl_hb[l] = hb;
        int bh = tex_rule_mip_block_height_log2(hb, L->bh_log2);
        int bd = L->is3d ? tex_rule_mip_block_depth_log2(d, L->bd_log2) : 0;
        L->lvl_bh_log2[l] = bh; L->lvl_bd_log2[l] = bd;
        int gobs = ((size_t)wb * L->bpb + 63) / 64;
        int bw = L->bw_log2;
        if (bw > 0 && gobs >= (1 << bw)) {
            L->lvl_bw_log2[l] = bw;
            L->lvl_gobs_x[l] = (gobs + (1 << bw) - 1) / (1 << bw) * (1 << bw);
        } else {
            L->lvl_bw_log2[l] = 0;
            L->lvl_gobs_x[l] = 0;
        }
        size_t sz = tex_bl_size_padded(wb * L->bpb, L->lvl_gobs_x[l], hb, d, L->lvl_bw_log2[l], bh, bd);
        L->lvl_offset[l] = offset; L->lvl_size[l] = sz;
        L->lvl_linear_size[l] = (size_t)wb * L->bpb * hb * d;
        offset += sz;
    }
    L->layer_size = offset;
    size_t blk = (size_t)512 << (L->bh_log2 + L->bd_log2 + (L->lvl_gobs_x[0] ? L->bw_log2 : 0));
    L->layer_stride = (offset + blk - 1) / blk * blk;
    L->size = L->layer_stride * (size_t)L->layers;
    L->data_size = L->layers == 1 ? L->layer_size : L->size;
    L->alignment = blk;
    return ok ? 0 : -1;
}

float tex_half_to_float(uint16_t h) {
    uint32_t sign = (uint32_t)(h & 0x8000) << 16, exp = (h >> 10) & 0x1F, mant = h & 0x3FF, bits;
    float r;
    if (exp == 0) {
        if (mant == 0) bits = sign;
        else { int e = 113; while (!(mant & 0x400)) { mant <<= 1; e--; } mant &= 0x3FF; bits = sign | ((uint32_t)e << 23) | (mant << 13); }
    } else if (exp == 31) bits = sign | 0x7F800000u | (mant << 13);
    else bits = sign | ((exp + 112) << 23) | (mant << 13);
    memcpy(&r, &bits, 4);
    return r;
}

uint16_t tex_float_to_half(float f) {
    uint32_t b, sign, exp, mant;
    memcpy(&b, &f, 4);
    sign = (b >> 16) & 0x8000; exp = (b >> 23) & 0xFF; mant = b & 0x7FFFFF;
    if (exp == 255) return (uint16_t)(sign | 0x7C00 | (mant ? 0x200 : 0));
    if (exp > 142) return (uint16_t)(sign | 0x7C00);
    if (exp < 103) return (uint16_t)sign;
    if (exp < 113) { mant |= 0x800000; mant >>= (113 - exp); return (uint16_t)(sign | ((mant + 0x1000) >> 13)); }
    return (uint16_t)(sign | ((exp - 112) << 10) | ((mant + 0x1000) >> 13));
}

int tex_decode_block_rgba8(int nf, const uint8_t *blk, uint8_t *out, int pitch) {
    const TexFormat *f = tex_format(nf);
    if (!f) return -1;
    switch (f->codec) {
    case TEX_CODEC_BC1: bc1_block(blk, out, pitch, 0, f->ncomp == 4); return 0;
    case TEX_CODEC_BC2:
        bc1_block(blk + 8, out, pitch, 1, 0);
        for (int i = 0; i < 16; i++) {
            int a = (blk[i >> 1] >> ((i & 1) * 4)) & 15;
            out[(i >> 2) * pitch + (i & 3) * 4 + 3] = (uint8_t)(a | (a << 4));
        }
        return 0;
    case TEX_CODEC_BC3: {
        int a[16];
        bc1_block(blk + 8, out, pitch, 1, 0);
        bc4_block(blk, a, 0);
        for (int i = 0; i < 16; i++) out[(i >> 2) * pitch + (i & 3) * 4 + 3] = (uint8_t)a[i];
        return 0;
    }
    case TEX_CODEC_BC4: bc45_to_rgba8(blk, out, pitch, 0, f->snorm); return 0;
    case TEX_CODEC_BC5: bc45_to_rgba8(blk, out, pitch, 1, f->snorm); return 0;
    case TEX_CODEC_BC6H: {
        float v[48];
        bc6h_block(blk, v, f->snorm);
        for (int i = 0; i < 16; i++) {
            uint8_t *p = out + (i >> 2) * pitch + (i & 3) * 4;
            for (int c = 0; c < 3; c++) {
                float x = v[i * 3 + c];
                p[c] = (uint8_t)(x <= 0 ? 0 : x >= 1 ? 255 : (int)(x * 255.0f + 0.5f));
            }
            p[3] = 255;
        }
        return 0;
    }
    case TEX_CODEC_BC7: bc7_block(blk, out, pitch); return 0;
    case TEX_CODEC_ASTC: astc_block(blk, out, pitch, f->bw, f->bh, f->srgb); return 0;
    }
    return -1;
}

int tex_decode_rgba8(int nf, const void *src, int w, int h, uint8_t *dst) {
    const TexFormat *f = tex_format(nf);
    if (!f || !f->codec) return -1;
    int wb = (w + f->bw - 1) / f->bw;
    int hb = (h + f->bh - 1) / f->bh;
    int pitch = w * 4;
    uint8_t tmp[12 * 12 * 4];

    for (int by = 0; by < hb; by++) {
        for (int bx = 0; bx < wb; bx++) {
            const uint8_t *blk = (const uint8_t *)src + ((size_t)by * wb + bx) * f->bpb;
            int x0 = bx * f->bw, y0 = by * f->bh;
            if (x0 + f->bw <= w && y0 + f->bh <= h) {
                tex_decode_block_rgba8(nf, blk, dst + (size_t)y0 * pitch + x0 * 4, pitch);
            } else {
                int cw = w - x0 < f->bw ? w - x0 : f->bw;
                int ch = h - y0 < f->bh ? h - y0 : f->bh;
                tex_decode_block_rgba8(nf, blk, tmp, f->bw * 4);
                for (int y = 0; y < ch; y++) {
                    memcpy(dst + (size_t)(y0 + y) * pitch + x0 * 4, tmp + y * f->bw * 4, (size_t)cw * 4);
                }
            }
        }
    }
    return 0;
}

int tex_decode_rgba32f(int nf, const void *src, int w, int h, float *dst) {
    const TexFormat *f = tex_format(nf);
    if (!f || !f->codec) return -1;
    int wb = (w + f->bw - 1) / f->bw, hb = (h + f->bh - 1) / f->bh;
    for (int by = 0; by < hb; by++) {
        for (int bx = 0; bx < wb; bx++) {
            const uint8_t *blk = (const uint8_t *)src + ((size_t)by * wb + bx) * f->bpb;
            int x0 = bx * f->bw, y0 = by * f->bh;
            int cw = w - x0 < f->bw ? w - x0 : f->bw;
            int ch = h - y0 < f->bh ? h - y0 : f->bh;
            float tmp[12 * 12 * 4];
            if (f->codec == TEX_CODEC_BC6H) {
                float v[48];
                bc6h_block(blk, v, f->snorm);
                for (int i = 0; i < 16; i++) {
                    tmp[i * 4] = v[i * 3]; tmp[i * 4 + 1] = v[i * 3 + 1];
                    tmp[i * 4 + 2] = v[i * 3 + 2]; tmp[i * 4 + 3] = 1.0f;
                }
            } else if ((f->codec == TEX_CODEC_BC4 || f->codec == TEX_CODEC_BC5) && f->snorm) {
                int r[16], g[16];
                bc4_block(blk, r, 1);
                if (f->codec == TEX_CODEC_BC5) bc4_block(blk + 8, g, 1);
                for (int i = 0; i < 16; i++) {
                    tmp[i * 4] = r[i] / 4445.0f;
                    tmp[i * 4 + 1] = (f->codec == TEX_CODEC_BC5) ? g[i] / 4445.0f : 0.0f;
                    tmp[i * 4 + 2] = 0.0f; tmp[i * 4 + 3] = 1.0f;
                }
            } else {
                uint8_t t8[12 * 12 * 4];
                tex_decode_block_rgba8(nf, blk, t8, f->bw * 4);
                for (int i = 0; i < f->bw * f->bh * 4; i++) tmp[i] = t8[i] / 255.0f;
            }
            for (int y = 0; y < ch; y++) {
                for (int x = 0; x < cw; x++) {
                    memcpy(dst + ((size_t)(y0 + y) * w + x0 + x) * 4, tmp + (y * f->bw + x) * 4, 16);
                }
            }
        }
    }
    return 0;
}

static inline uint8_t f2u8(float f) { return (uint8_t)(f <= 0 ? 0 : f >= 1 ? 255 : (int)(f * 255.0f + 0.5f)); }
static inline float u11f(uint32_t v) {
    uint32_t e = v >> 6, m = v & 63;
    if (e == 0) return m / 64.0f * (1.0f / 16384.0f);
    if (e == 31) return m ? 0.0f : 1e30f;
    return (float)ldexp(1.0 + m / 64.0, (int)e - 15);
}
static inline float u10f(uint32_t v) {
    uint32_t e = v >> 5, m = v & 31;
    if (e == 0) return m / 32.0f * (1.0f / 16384.0f);
    if (e == 31) return m ? 0.0f : 1e30f;
    return (float)ldexp(1.0 + m / 32.0, (int)e - 15);
}
static inline int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static inline uint8_t rep8(int v, int b) {
    int r = v << (8 - b);
    switch (b) { case 1: return v ? 255 : 0; case 2: return r | (r >> 2) | (r >> 4) | (r >> 6); case 3: return r | (r >> 3) | (r >> 6); default: return r | (r >> b); }
}

int tex_convert_rgba8(int nf, const void *src, int w, int h, uint8_t *dst) {
    const TexFormat *f = tex_format(nf);
    if (!f || f->codec) return -1;
    size_t n = (size_t)w * h;
    const uint8_t *s = (const uint8_t *)src;
    if ((nf >= 0x01 && nf <= 0x30) || (nf >= 0x6D && nf <= 0x78)) {
        int sz = (f->gl_type == GL_UNSIGNED_BYTE_ || f->gl_type == GL_BYTE_) ? 1 : (f->gl_type == GL_UNSIGNED_SHORT_ || f->gl_type == GL_SHORT_ || f->gl_type == GL_HALF_FLOAT_) ? 2 : 4;
        int comps = f->bpb / sz;
        for (size_t i = 0; i < n; i++) {
            uint8_t *d = dst + i * 4;
            const uint8_t *p = s + i * f->bpb;
            d[0] = d[1] = d[2] = 0; d[3] = 255;
            for (int c = 0; c < comps && c < 4; c++) {
                const uint8_t *q = p + c * sz;
                int v;
                if (f->is_float) d[c] = f2u8(sz == 2 ? tex_half_to_float((uint16_t)(q[0] | q[1] << 8)) : (*(const float *)q));
                else if (f->is_int) { v = sz == 1 ? (f->gl_type == GL_BYTE_ ? (int8_t)q[0] : q[0]) : sz == 2 ? (f->gl_type == GL_SHORT_ ? (int16_t)(q[0] | q[1] << 8) : (q[0] | q[1] << 8)) : (int)rd32le(q); d[c] = (uint8_t)clamp255(v); }
                else if (f->snorm) { v = sz == 1 ? (int8_t)q[0] : (int16_t)(q[0] | q[1] << 8) >> 8; if (v < -127) v = -127; d[c] = (uint8_t)(((v * 35 + 4445) * 255 + 4445) / 8890); }
                else d[c] = sz == 1 ? q[0] : q[1];
            }
            if (nf >= 0x6D) d[3] = 255;
        }
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        uint8_t *d = dst + i * 4;
        const uint8_t *p = s + i * f->bpb;
        uint32_t v = f->bpb == 2 ? (uint32_t)(p[0] | p[1] << 8) : f->bpb >= 4 ? rd32le(p) : p[0];
        d[3] = 255;
        switch (nf) {
        case 0x31: d[0] = p[0]; d[1] = d[2] = 0; break;
        case 0x32: d[0] = d[1] = d[2] = (uint8_t)(v >> 8); break;
        case 0x33: d[0] = d[1] = d[2] = (uint8_t)(v >> 16); break;
        case 0x34: d[0] = d[1] = d[2] = f2u8(*(const float *)p); break;
        case 0x35: d[0] = d[1] = d[2] = (uint8_t)(v >> 24); d[3] = (uint8_t)(v & 0xFF); break;
        case 0x36: d[0] = d[1] = d[2] = f2u8(*(const float *)p); d[3] = p[4]; break;
        case 0x37: case 0x38: d[0] = p[0]; d[1] = p[1]; d[2] = p[2]; d[3] = nf == 0x38 ? p[3] : 255; break;
        case 0x39: d[0] = rep8(v >> 12, 4); d[1] = rep8((v >> 8) & 15, 4); d[2] = rep8((v >> 4) & 15, 4); d[3] = rep8(v & 15, 4); break;
        case 0x3A: case 0x3B: d[0] = rep8(v >> 11, 5); d[1] = rep8((v >> 6) & 31, 5); d[2] = rep8((v >> 1) & 31, 5); d[3] = nf == 0x3B ? ((v & 1) ? 255 : 0) : 255; break;
        case 0x3C: d[0] = rep8(v >> 11, 5); d[1] = rep8((v >> 5) & 63, 6); d[2] = rep8(v & 31, 5); break;
        case 0x3D: case 0x3E: d[0] = (uint8_t)((v & 1023) >> 2); d[1] = (uint8_t)(((v >> 10) & 1023) >> 2); d[2] = (uint8_t)(((v >> 20) & 1023) >> 2); d[3] = rep8(v >> 30, 2); break;
        case 0x3F: d[0] = f2u8(u11f(v & 2047)); d[1] = f2u8(u11f((v >> 11) & 2047)); d[2] = f2u8(u10f(v >> 22)); break;
        case 0x40: { float sc = (float)ldexp(1.0, (int)(v >> 27) - 15 - 9); d[0] = f2u8((v & 511) * sc); d[1] = f2u8(((v >> 9) & 511) * sc); d[2] = f2u8(((v >> 18) & 511) * sc); } break;
        case 0x95: d[2] = rep8(v >> 11, 5); d[1] = rep8((v >> 5) & 63, 6); d[0] = rep8(v & 31, 5); break;
        case 0x96: case 0x97: d[2] = rep8(v >> 11, 5); d[1] = rep8((v >> 6) & 31, 5); d[0] = rep8((v >> 1) & 31, 5); d[3] = nf == 0x97 ? ((v & 1) ? 255 : 0) : 255; break;
        case 0x98: d[0] = rep8(v & 31, 5); d[1] = rep8((v >> 5) & 31, 5); d[2] = rep8((v >> 10) & 31, 5); d[3] = (v >> 15) ? 255 : 0; break;
        case 0x99: case 0x9A: case 0x9B: case 0x9C: d[0] = p[2]; d[1] = p[1]; d[2] = p[0]; d[3] = (nf == 0x9A || nf == 0x9C) ? p[3] : 255; break;
        default: return -1;
        }
    }
    return 0;
}
