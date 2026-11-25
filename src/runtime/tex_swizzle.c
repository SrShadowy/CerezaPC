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

static size_t bl_size(int wbytes, int gobs_x_in, int hrows, int depth, int bw_log2, int bh_log2, int bd_log2) {
    size_t bw = bw_log2 > 0 && bw_log2 <= 5 ? (size_t)bw_log2 : 0;
    size_t blk_gobs_x = (size_t)1 << bw;
    size_t gobs_x = gobs_x_in ? (size_t)gobs_x_in : ((size_t)wbytes + 63) / 64;
    if (bw > 0 && (gobs_x & (blk_gobs_x - 1))) {
        gobs_x = (gobs_x + blk_gobs_x - 1) & ~(blk_gobs_x - 1);
    }
    size_t pitch = gobs_x * 64;
    size_t rows = 8 << bh_log2;
    size_t slices = (size_t)1 << bd_log2;
    rows = ((size_t)hrows + rows - 1) / rows * rows;
    slices = ((size_t)depth + slices - 1) / slices * slices;
    return pitch * rows * slices;
}

size_t tex_bl_size_padded(int wbytes, int gobs_x, int hrows, int depth, int bw_log2, int bh_log2, int bd_log2) {
    return bl_size(wbytes, gobs_x, hrows, depth, bw_log2, bh_log2, bd_log2);
}

size_t tex_bl_size(int wbytes, int hrows, int depth, int bh_log2, int bd_log2) {
    return tex_bl_size_padded(wbytes, 0, hrows, depth, 0, bh_log2, bd_log2);
}

size_t tex_bl_offset_ext(int x, int y, int z, int wbytes, int gobs_x_in, int hrows, int bw_log2, int bh_log2, int bd_log2) {
    size_t bw = bw_log2 > 0 && bw_log2 <= 5 ? (size_t)bw_log2 : 0;
    size_t bh = bh_log2 >= 0 && bh_log2 <= 5 ? (size_t)bh_log2 : 0;
    size_t bd = bd_log2 >= 0 && bd_log2 <= 5 ? (size_t)bd_log2 : 0;
    size_t blk_gobs_x = (size_t)1 << bw;
    size_t gobs_x = gobs_x_in ? (size_t)gobs_x_in : ((size_t)wbytes + 63) / 64;
    if (bw > 0 && (gobs_x & (blk_gobs_x - 1))) {
        gobs_x = (gobs_x + blk_gobs_x - 1) & ~(blk_gobs_x - 1);
    }
    /* The block width only pads the row to a whole number of blocks: the GOBs of a block row still follow each other
     * one GOB wide (as the Maxwell TIC and Eden read them; interleaving them scrambled the game's BC1 UI atlases). */
    bw = 0;
    blk_gobs_x = 1;
    size_t block_bytes = (size_t)512 << (bw + bh + bd);
    size_t blocks_x = gobs_x >> bw;
    size_t rob = block_bytes * blocks_x;
    size_t slice = rob * (((size_t)hrows + (8 << bh) - 1) >> (3 + bh));

    size_t bz = (size_t)z >> bd;
    size_t gz_in_blk = (size_t)z & (((size_t)1 << bd) - 1);
    size_t by = (size_t)y >> (3 + bh);
    size_t gy_in_blk = ((size_t)y >> 3) & (((size_t)1 << bh) - 1);
    size_t gx = (size_t)x >> 6;
    size_t bx = gx >> bw;
    size_t gx_in_blk = gx & (blk_gobs_x - 1);

    size_t block_offset = bz * slice + by * rob + bx * block_bytes;
    size_t gob_in_blk = (((gz_in_blk << bh) + gy_in_blk) << bw) + gx_in_blk;

    return block_offset + (gob_in_blk << 9) + gob_offset(x & 63, y & 7);
}

size_t tex_bl_offset(int x, int y, int z, int wbytes, int hrows, int bh_log2, int bd_log2) {
    return tex_bl_offset_ext(x, y, z, wbytes, 0, hrows, 0, bh_log2, bd_log2);
}

static void bl_copy(void *linear, void *bl, int wbytes, int gobs_x_in, int hrows, int depth, int bw_log2, int bh_log2, int bd_log2, int to_linear) {
    size_t bw = bw_log2 > 0 && bw_log2 <= 5 ? (size_t)bw_log2 : 0;
    size_t bh = bh_log2 >= 0 && bh_log2 <= 5 ? (size_t)bh_log2 : 0;
    size_t bd = bd_log2 >= 0 && bd_log2 <= 5 ? (size_t)bd_log2 : 0;
    size_t blk_gobs_x = (size_t)1 << bw;
    size_t gobs_x = gobs_x_in ? (size_t)gobs_x_in : ((size_t)wbytes + 63) / 64;
    if (bw > 0 && (gobs_x & (blk_gobs_x - 1))) {
        gobs_x = (gobs_x + blk_gobs_x - 1) & ~(blk_gobs_x - 1);
    }
    /* The block width only pads the row to a whole number of blocks: the GOBs of a block row still follow each other
     * one GOB wide (as the Maxwell TIC and Eden read them; interleaving them scrambled the game's BC1 UI atlases). */
    bw = 0;
    blk_gobs_x = 1;
    size_t block_bytes = (size_t)512 << (bw + bh + bd);
    size_t blocks_x = gobs_x >> bw;
    size_t rob = block_bytes * blocks_x;
    size_t slice = rob * (((size_t)hrows + (8 << bh) - 1) >> (3 + bh));

    for (int z = 0; z < depth; z++) {
        size_t bz = (size_t)z >> bd;
        size_t gz_in_blk = (size_t)z & (((size_t)1 << bd) - 1);
        for (int y = 0; y < hrows; y++) {
            size_t by = (size_t)y >> (3 + bh);
            size_t gy_in_blk = ((size_t)y >> 3) & (((size_t)1 << bh) - 1);
            size_t base_row = bz * slice + by * rob + (((gz_in_blk << bh) + gy_in_blk) << (bw + 9));
            uint8_t *lin_row = (uint8_t *)linear + ((size_t)z * hrows + y) * (size_t)wbytes;
            int x = 0;
            while (x < wbytes) {
                int n = 16 - (x & 15);
                if (n > wbytes - x) {
                    n = wbytes - x;
                }
                size_t gx = (size_t)x >> 6;
                size_t bx = gx >> bw;
                size_t gx_in_blk = gx & (blk_gobs_x - 1);
                size_t gob_ptr = base_row + bx * block_bytes + (gx_in_blk << 9);
                uint8_t *g = (uint8_t *)bl + gob_ptr + gob_offset(x & 63, y & 7);
                if (to_linear) {
                    memcpy(lin_row + x, g, (size_t)n);
                } else {
                    memcpy(g, lin_row + x, (size_t)n);
                }
                x += n;
            }
        }
    }
}

void tex_bl_to_linear(void *dst, const void *src, int wbytes, int hrows, int depth, int bh_log2, int bd_log2) {
    bl_copy(dst, (void *)src, wbytes, 0, hrows, depth, 0, bh_log2, bd_log2, 1);
}

void tex_linear_to_bl(void *dst, const void *src, int wbytes, int hrows, int depth, int bh_log2, int bd_log2) {
    bl_copy((void *)src, dst, wbytes, 0, hrows, depth, 0, bh_log2, bd_log2, 0);
}

void tex_deswizzle_level(const TexLayout *L, int level, const void *src, void *dst) {
    int wbytes = L->lvl_wb[level] * L->bpb;
    if (L->linear) {
        for (int y = 0; y < L->lvl_hb[level]; y++) {
            memcpy((uint8_t *)dst + (size_t)y * wbytes, (const uint8_t *)src + (size_t)y * L->stride, (size_t)wbytes);
        }
        return;
    }
    bl_copy(dst, (void *)src, wbytes, L->lvl_gobs_x[level], L->lvl_hb[level], L->lvl_d[level],
            L->lvl_bw_log2[level], L->lvl_bh_log2[level], L->lvl_bd_log2[level], 1);
}

void tex_swizzle_level(const TexLayout *L, int level, const void *src, void *dst) {
    int wbytes = L->lvl_wb[level] * L->bpb;
    if (L->linear) {
        for (int y = 0; y < L->lvl_hb[level]; y++) {
            memcpy((uint8_t *)dst + (size_t)y * L->stride, (const uint8_t *)src + (size_t)y * wbytes, (size_t)wbytes);
        }
        return;
    }
    bl_copy((void *)src, dst, wbytes, L->lvl_gobs_x[level], L->lvl_hb[level], L->lvl_d[level],
            L->lvl_bw_log2[level], L->lvl_bh_log2[level], L->lvl_bd_log2[level], 0);
}
