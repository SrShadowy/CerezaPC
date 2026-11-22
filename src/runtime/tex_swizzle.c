/* CerezaPC Tegra Block-Linear Swizzling & Deswizzling Engine
 * Pure C11/POSIX implementation.
 * Budget: <= 450 lines. */
#include <string.h>
#include "tex_decode.h"
#include "tex_internal.h"

static inline size_t gob_offset(int x, int y) {
    return (size_t)(((x & 32) << 3) | ((y & 6) << 5) | ((x & 16) << 1) | ((y & 1) << 4) | (x & 15));
}

int tex_rule_block_height_log2(int hrows) {
    int h = hrows + hrows / 2;
    return h >= 128 ? 4 : h >= 64 ? 3 : h >= 32 ? 2 : h >= 16 ? 1 : 0;
}

int tex_rule_block_depth_log2(int depth) {
    int d = depth + depth / 2;
    return d >= 16 ? 4 : d >= 8 ? 3 : d >= 4 ? 2 : d >= 2 ? 1 : 0;
}

int tex_rule_mip_block_height_log2(int hrows, int bh0) {
    while (bh0 > 0 && hrows <= (8 << bh0) / 2) {
        bh0--;
    }
    return bh0;
}

int tex_rule_mip_block_depth_log2(int depth, int bd0) {
    while (bd0 > 0 && depth <= (1 << bd0) / 2) {
        bd0--;
    }
    return bd0;
}

static size_t bl_size(int wbytes, int gobs_x, int hrows, int depth, int bh_log2, int bd_log2) {
    size_t pitch = gobs_x ? (size_t)gobs_x * 64 : ((size_t)wbytes + 63) / 64 * 64;
    size_t rows = 8 << bh_log2;
    size_t slices = (size_t)1 << bd_log2;
    rows = ((size_t)hrows + rows - 1) / rows * rows;
    slices = ((size_t)depth + slices - 1) / slices * slices;
    return pitch * rows * slices;
}

size_t tex_bl_size_padded(int wbytes, int gobs_x, int hrows, int depth, int bh_log2, int bd_log2) {
    return bl_size(wbytes, gobs_x, hrows, depth, bh_log2, bd_log2);
}

size_t tex_bl_size(int wbytes, int hrows, int depth, int bh_log2, int bd_log2) {
    return tex_bl_size_padded(wbytes, 0, hrows, depth, bh_log2, bd_log2);
}

size_t tex_bl_offset(int x, int y, int z, int wbytes, int hrows, int bh_log2, int bd_log2) {
    size_t gobs_x = ((size_t)wbytes + 63) / 64;
    size_t block = (size_t)512 << (bh_log2 + bd_log2);
    size_t rob = block * gobs_x;
    size_t slice = rob * (((size_t)hrows + (8 << bh_log2) - 1) >> (3 + bh_log2));
    int gy = y >> 3;
    return (size_t)(z >> bd_log2) * slice + (size_t)(gy >> bh_log2) * rob + (size_t)(x >> 6) * block
         + (size_t)(z & ((1 << bd_log2) - 1)) * ((size_t)512 << bh_log2)
         + (size_t)(gy & ((1 << bh_log2) - 1)) * 512 + gob_offset(x & 63, y & 7);
}

static void bl_row(uint8_t *lin, uint8_t *bl, int wbytes, int y, size_t block, int to_linear) {
    int x = 0;
    while (x < wbytes) {
        int n = 16 - (x & 15);
        if (n > wbytes - x) n = wbytes - x;
        uint8_t *g = bl + (size_t)(x >> 6) * block + gob_offset(x & 63, y & 7);
        if (to_linear) {
            memcpy(lin + x, g, (size_t)n);
        } else {
            memcpy(g, lin + x, (size_t)n);
        }
        x += n;
    }
}

static void bl_copy(void *linear, void *bl, int wbytes, int gobs_x_in, int hrows, int depth, int bh_log2, int bd_log2, int to_linear) {
    size_t gobs_x = gobs_x_in ? (size_t)gobs_x_in : ((size_t)wbytes + 63) / 64;
    size_t block = (size_t)512 << (bh_log2 + bd_log2);
    size_t rob = block * gobs_x;
    size_t slice = rob * (((size_t)hrows + (8 << bh_log2) - 1) >> (3 + bh_log2));
    for (int z = 0; z < depth; z++) {
        for (int y = 0; y < hrows; y++) {
            int gy = y >> 3;
            uint8_t *b = (uint8_t *)bl + (size_t)(z >> bd_log2) * slice + (size_t)(gy >> bh_log2) * rob
                       + (size_t)(z & ((1 << bd_log2) - 1)) * ((size_t)512 << bh_log2)
                       + (size_t)(gy & ((1 << bh_log2) - 1)) * 512;
            bl_row((uint8_t *)linear + ((size_t)z * hrows + y) * wbytes, b, wbytes, y, block, to_linear);
        }
    }
}

void tex_bl_to_linear(void *dst, const void *src, int wbytes, int hrows, int depth, int bh_log2, int bd_log2) {
    bl_copy(dst, (void *)src, wbytes, 0, hrows, depth, bh_log2, bd_log2, 1);
}

void tex_linear_to_bl(void *dst, const void *src, int wbytes, int hrows, int depth, int bh_log2, int bd_log2) {
    bl_copy((void *)src, dst, wbytes, 0, hrows, depth, bh_log2, bd_log2, 0);
}

void tex_deswizzle_level(const TexLayout *L, int level, const void *src, void *dst) {
    int wbytes = L->lvl_wb[level] * L->bpb;
    if (L->linear) {
        for (int y = 0; y < L->lvl_hb[level]; y++) {
            memcpy((uint8_t *)dst + (size_t)y * wbytes, (const uint8_t *)src + (size_t)y * L->stride, (size_t)wbytes);
        }
        return;
    }
    bl_copy(dst, (void *)src, wbytes, L->lvl_gobs_x[level], L->lvl_hb[level], L->lvl_d[level], L->lvl_bh_log2[level], L->lvl_bd_log2[level], 1);
}

void tex_swizzle_level(const TexLayout *L, int level, const void *src, void *dst) {
    int wbytes = L->lvl_wb[level] * L->bpb;
    if (L->linear) {
        for (int y = 0; y < L->lvl_hb[level]; y++) {
            memcpy((uint8_t *)dst + (size_t)y * L->stride, (const uint8_t *)src + (size_t)y * wbytes, (size_t)wbytes);
        }
        return;
    }
    bl_copy((void *)src, dst, wbytes, L->lvl_gobs_x[level], L->lvl_hb[level], L->lvl_d[level], L->lvl_bh_log2[level], L->lvl_bd_log2[level], 0);
}
