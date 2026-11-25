/*
 * CerezaPC cvk — NVN texture formats -> Vulkan formats.
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 *
 * From the old engine's table (nvn_vk_fmt.c tex_vkfmt), without its globals. Decisions:
 *   - ASTC is decoded on the CPU to RGBA8 (milestone M2, tex_astc.c); desktop GPUs have no ASTC;
 *   - DEPTH24_STENCIL8 / DEPTH24 are made as D32_SFLOAT(_S8_UINT): AMD has no D24 and 24-bit depth lost geometry on
 *     NVIDIA in the old engine (session 14); the extra precision does not change a correct result.
 */
#include "cvk_internal.h"

/* NVN formats 0x01..0x30 and 0x6D..0x78: comps components of kind i (UNORM SNORM UINT SINT FLOAT for 8, 16, 32 bit) */
static VkFormat comp_fmt(int comps, int i) {
    static const int b8[4] = {VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8B8_UNORM, VK_FORMAT_R8G8B8A8_UNORM};
    static const int b16[4] = {VK_FORMAT_R16_UNORM, VK_FORMAT_R16G16_UNORM, VK_FORMAT_R16G16B16_UNORM,
                               VK_FORMAT_R16G16B16A16_UNORM};
    static const int b32[4] = {VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32B32_UINT,
                               VK_FORMAT_R32G32B32A32_UINT};
    /* offsets from the UNORM (8/16 bit) or UINT (32 bit) format: UNORM 0 SNORM 1 UINT 4 SINT 5 SFLOAT 6 (8/16 bit);
     * 32 bit: UINT 0 SINT 1 SFLOAT 2 */
    static const struct { uint8_t w, o; } m[12] = {{8, 0}, {8, 1}, {8, 4}, {8, 5}, {16, 6}, {16, 0},
                                                   {16, 1}, {16, 4}, {16, 5}, {32, 2}, {32, 0}, {32, 1}};
    const int *base = m[i].w == 8 ? b8 : m[i].w == 16 ? b16 : b32;
    return (VkFormat)(base[comps - 1] + m[i].o);
}

VkFormat cvk_vkformat(int nf) {
    if ((nf >= 0x01 && nf <= 0x30) || (nf >= 0x6D && nf <= 0x78)) {
        int comps = nf >= 0x6D ? 4 : (nf - 1) / 12 + 1;
        int i = nf >= 0x6D ? nf - 0x6D : (nf - 1) % 12;
        if (comps == 3) comps = 4;                         /* 3-component textures are stored with 4 (M2 expands) */
        return comp_fmt(comps, i);
    }
    if (nf >= 0x79 && nf <= 0x94) return nf >= 0x87 ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;     /* ASTC */
    switch (nf) {
    case 0x31: return VK_FORMAT_S8_UINT;
    case 0x32: return VK_FORMAT_D16_UNORM;
    case 0x33: return VK_FORMAT_D32_SFLOAT;
    case 0x34: return VK_FORMAT_D32_SFLOAT;
    case 0x35: return VK_FORMAT_D32_SFLOAT_S8_UINT;
    case 0x36: return VK_FORMAT_D32_SFLOAT_S8_UINT;
    case 0x37: case 0x38: return VK_FORMAT_R8G8B8A8_SRGB;
    case 0x39: return VK_FORMAT_R4G4B4A4_UNORM_PACK16;
    case 0x3A: case 0x3B: return VK_FORMAT_R5G5B5A1_UNORM_PACK16;
    case 0x3C: return VK_FORMAT_R5G6B5_UNORM_PACK16;
    case 0x3D: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    case 0x3E: return VK_FORMAT_A2B10G10R10_UINT_PACK32;
    case 0x3F: return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    case 0x40: return VK_FORMAT_E5B9G9R9_UFLOAT_PACK32;
    case 0x41: return VK_FORMAT_BC1_RGB_UNORM_BLOCK;
    case 0x42: return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    case 0x43: return VK_FORMAT_BC2_UNORM_BLOCK;
    case 0x44: return VK_FORMAT_BC3_UNORM_BLOCK;
    case 0x45: return VK_FORMAT_BC1_RGB_SRGB_BLOCK;
    case 0x46: return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
    case 0x47: return VK_FORMAT_BC2_SRGB_BLOCK;
    case 0x48: return VK_FORMAT_BC3_SRGB_BLOCK;
    case 0x49: return VK_FORMAT_BC4_UNORM_BLOCK;
    case 0x4A: return VK_FORMAT_BC4_SNORM_BLOCK;
    case 0x4B: return VK_FORMAT_BC5_UNORM_BLOCK;
    case 0x4C: return VK_FORMAT_BC5_SNORM_BLOCK;
    case 0x4D: return VK_FORMAT_BC7_UNORM_BLOCK;
    case 0x4E: return VK_FORMAT_BC7_SRGB_BLOCK;
    case 0x4F: return VK_FORMAT_BC6H_SFLOAT_BLOCK;
    case 0x50: return VK_FORMAT_BC6H_UFLOAT_BLOCK;
    case 0x95: return VK_FORMAT_B5G6R5_UNORM_PACK16;
    case 0x99: case 0x9A: return VK_FORMAT_B8G8R8A8_UNORM;
    case 0x9B: case 0x9C: return VK_FORMAT_B8G8R8A8_SRGB;
    default: return VK_FORMAT_UNDEFINED;
    }
}

VkImageAspectFlags cvk_aspect(VkFormat f) {
    switch (f) {
    case VK_FORMAT_D16_UNORM: case VK_FORMAT_X8_D24_UNORM_PACK32: case VK_FORMAT_D32_SFLOAT:
        return VK_IMAGE_ASPECT_DEPTH_BIT;
    case VK_FORMAT_S8_UINT:
        return VK_IMAGE_ASPECT_STENCIL_BIT;
    case VK_FORMAT_D24_UNORM_S8_UINT: case VK_FORMAT_D32_SFLOAT_S8_UINT:
        return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    default:
        return VK_IMAGE_ASPECT_COLOR_BIT;
    }
}

/* NVN vertex attribute formats -> Vulkan (Eden bridge ConvertVertexAttrib's table). *kind: 0 float / normalized,
 * 1 unsigned integer, 2 signed integer (the shader then reads uvec4 / ivec4: MxIn.int_attrs / sint_attrs). */
VkFormat cvk_vertex_format(int nf, int *kind) {
    *kind = 0;
    if ((nf >= 0x01 && nf <= 0x30) || (nf >= 0x6D && nf <= 0x78)) {
        int comps = nf >= 0x6D ? 4 : (nf - 1) / 12 + 1;
        int i = nf >= 0x6D ? nf - 0x6D : (nf - 1) % 12;
        static const uint8_t ints[12] = {0, 0, 1, 2, 0, 0, 0, 1, 2, 0, 1, 2};
        *kind = ints[i];
        return comp_fmt(comps, i);
    }
    if (nf >= 0x51 && nf <= 0x68) {                       /* integers read as float (UI2F / I2F) */
        int comps = (nf - 0x51) / 6 + 1, sub = (nf - 0x51) % 6;
        static const int b8[4] = {VK_FORMAT_R8_USCALED, VK_FORMAT_R8G8_USCALED, VK_FORMAT_R8G8B8_USCALED,
                                  VK_FORMAT_R8G8B8A8_USCALED};
        static const int b16[4] = {VK_FORMAT_R16_USCALED, VK_FORMAT_R16G16_USCALED, VK_FORMAT_R16G16B16_USCALED,
                                   VK_FORMAT_R16G16B16A16_USCALED};
        if (sub < 4) return (VkFormat)((sub < 2 ? b8 : b16)[comps - 1] + (sub & 1));   /* SSCALED follows USCALED */
        /* shortcut: 32-bit integers as float have no Vulkan format; read as integers (wrong values if ever used) */
        *kind = sub == 4 ? 1 : 2;
        return comp_fmt(comps, sub == 4 ? 10 : 11);
    }
    switch (nf) {
    case 0x3D: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    case 0x3E: *kind = 1; return VK_FORMAT_A2B10G10R10_UINT_PACK32;
    case 0x3F: return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    case 0x69: return VK_FORMAT_A2B10G10R10_SNORM_PACK32;
    case 0x6A: *kind = 2; return VK_FORMAT_A2B10G10R10_SINT_PACK32;
    case 0x6B: return VK_FORMAT_A2B10G10R10_USCALED_PACK32;
    case 0x6C: return VK_FORMAT_A2B10G10R10_SSCALED_PACK32;
    case 0x99: case 0x9A: case 0x9B: case 0x9C: return VK_FORMAT_B8G8R8A8_UNORM;
    default: return VK_FORMAT_UNDEFINED;
    }
}
